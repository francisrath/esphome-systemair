#pragma once

#include <array>
#include <deque>
#include <functional>
#include <vector>

#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"
#include "esphome/core/gpio.h"
#include "esphome/core/helpers.h"
#include "panel_bus.h"

#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

namespace esphome::systemair {

// Protocol addresses (Systemair's Modbus variable list number - 1).
static constexpr uint16_t REG_MODBUS_ADDRESS = 17000;
static constexpr uint16_t REG_MODBUS_BAUD_RATE = 17001;
static constexpr uint16_t REG_MODBUS_PARITY = 17002;
static constexpr uint16_t REG_UNIT_MODEL = 8020;  // ASCII, one character per register
static constexpr uint16_t UNIT_MODEL_LENGTH = 20;
static constexpr uint16_t REG_USER_MODE_CHANGE_REQUEST = 1161;
static constexpr uint16_t USER_MODE_REQUEST_AUTO = 1;  // 1161 takes the mode + 1
// Auto only holds while one of these is on; otherwise the unit drops back to Manual on its next control cycle.
static constexpr uint16_t REG_HUMIDITY_DEMAND_CONTROL = 1034;
static constexpr uint16_t REG_CO2_DEMAND_CONTROL = 1043;
static constexpr uint16_t REG_AIRFLOW_REGULATION_TYPE = 1273;  // 4 = External
static constexpr uint16_t REG_WEEK_SCHEDULE_ACTIVE = 8603;  // takes the user mode + 1 (modes 0-6), clears itself

static constexpr uint8_t OFFLINE_AFTER = 5;  // consecutive failed requests before the unit counts as offline

enum ValueType : uint8_t {
  VALUE_U16,
  VALUE_S16,
  VALUE_U32_LOW_FIRST,  // two registers, low word first
};

/// One value the hub polls for an entity.
class SystemairItem {
 public:
  SystemairItem(uint16_t address, ValueType type) : address_(address), type_(type) {}
  uint16_t get_address() const { return this->address_; }
  uint8_t get_register_count() const { return this->type_ == VALUE_U32_LOW_FIRST ? 2 : 1; }
  int32_t decode(const uint16_t *registers) const;
  virtual void on_value(int32_t raw) = 0;
  /// Pass a polled value on only when it changed, to keep the log and Home Assistant quiet.
  void update(int32_t raw) {
    if (this->known_ && raw == this->last_)
      return;
    this->known_ = true;
    this->last_ = raw;
    this->on_value(raw);
  }
  void forget() { this->known_ = false; }

 protected:
  uint16_t address_;
  ValueType type_;
  bool known_{false};
  int32_t last_{0};
};

/// An item that hands its value to a callback (used by the climate entity).
class SystemairCallbackItem : public SystemairItem {
 public:
  SystemairCallbackItem(uint16_t address, ValueType type, std::function<void(int32_t)> &&callback)
      : SystemairItem(address, type), callback_(std::move(callback)) {}
  void on_value(int32_t raw) override { this->callback_(raw); }

 protected:
  std::function<void(int32_t)> callback_;
};

enum class Port : uint8_t { AUTO, MODBUS, PANEL };

/// Hub for a Systemair SAVE unit, on its external Modbus port or on its panel bus (the RJ sockets). Polls the
/// registers its entities need, grouped into contiguous reads, and sends their writes. It talks Modbus RTU itself:
/// fc 3 reads, fc 6 writes and, on the panel bus, the control panel's fc 0x41 bulk read, one request at a time.
///
/// With port: auto it first listens for up to 12 s: a panel-bus packet means the panel bus, silence the external port.
///
/// External port: it reads one register with the configured settings and, with auto_configure, tries every baud
/// rate and parity the unit supports: per combination it broadcasts the slave address, the configured parity and
/// the configured baud rate. The unit accepts broadcast writes whatever its own address is (new units ship at slave
/// address 0, which never answers).
///
/// Panel bus: it joins like a SAVE CONNECT module at a free address and sends one request per turn; see
/// panel_bus.h. Then, on either port, it reads the unit model and starts polling.
class Systemair : public PollingComponent, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void update() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void add_item(SystemairItem *item) { this->items_.push_back(item); }
  /// Poll what Auto needs (demand control, week schedule, external airflow). Called by the entities that offer Auto.
  void track_auto_conditions();
  /// 1 if the unit can hold Auto, 0 if not, -1 while not known yet.
  int8_t auto_allowed() const;
  void add_on_auto_allowed_callback(std::function<void(bool)> &&callback) {
    this->auto_callbacks_.push_back(std::move(callback));
  }
  /// Write a register, unless it already holds the value: some writes act even then (7000 restarts the filter timer,
  /// 17000-17002 reapply the port settings). When the register isn't polled it reads it first. `force` skips the
  /// check, for writes that trigger something.
  void write_register(uint16_t address, uint16_t value, bool force = false);
  void set_address(uint8_t address) { this->address_ = address; }
  void set_reply_timeout(uint16_t ms) { this->reply_timeout_ms_ = ms; }
  void set_auto_configure(bool auto_configure) { this->auto_configure_ = auto_configure; }
  void set_port(Port port) { this->port_ = port; }
  void set_panel_address(uint8_t address) { this->panel_address_ = address; }
  void set_flow_control_pin(GPIOPin *pin) { this->flow_control_pin_ = pin; }
#ifdef USE_TEXT_SENSOR
  void set_model_text_sensor(text_sensor::TextSensor *sensor) { this->model_text_sensor_ = sensor; }
  void set_status_text_sensor(text_sensor::TextSensor *sensor) { this->status_text_sensor_ = sensor; }
#endif

  /// Run the check (and auto-configuration) again, for example from a button.
  void check();
  /// True while the start-up check or auto-configuration runs.
  bool is_checking() const { return this->state_ != State::IDLE; }
  /// True while polled values are current: past the start-up check, and the unit answers.
  bool is_responding() const {
    return !this->is_checking() && this->failures_ < OFFLINE_AFTER && (!this->panel_ || this->panel_ok_);
  }
  /// The unit model as read at start-up, empty until then.
  const std::string &get_model() const { return this->model_; }

 protected:
  enum class State : uint8_t {
    IDLE,
    LISTEN,       // port auto or panel: listen for panel-bus traffic
    CHECK,        // probe with the configured settings
    SCAN_START,   // next combination: switch our UART, broadcast the address
    SCAN_PARITY,  // broadcast the configured parity
    SCAN_BAUD,    // switch to the configured parity, broadcast the configured baud rate
    SCAN_SETTLE,  // switch to the configured baud rate, give the unit time to apply it
    SCAN_PROBE,   // probe with the configured settings
    MODEL,        // read the unit model
  };
  enum class Event : uint8_t { NONE, SENT, ANSWERED, FAILED };
  struct Range {
    uint16_t start;
    uint16_t count;
    std::vector<uint16_t> values{};  // last values read, empty until the first read
  };
  // An RTU frame without CRC: slave address, fc 3 or 6, register, count or value.
  using Request = std::array<uint8_t, 6>;

  // Requests and replies, either port.
  void queue_(uint8_t slave, uint8_t function, uint16_t reg, uint16_t value);
  void read_(uint16_t start, uint16_t count);
  void transmit_(const uint8_t *data, size_t len);
  void send_next_();
  void receive_();
  void on_reply_(const uint8_t *frame, size_t len);
  void on_failure_();
  void on_answer_();
  void on_read_(uint16_t start, const uint16_t *registers, uint16_t count, bool ok);
  void build_bulk_();
  void on_bulk_reply_(const uint8_t *frame, size_t len);
  uint16_t *cached_(uint16_t reg);
  void resolve_pending_(uint16_t start, const uint16_t *registers, uint16_t count);
  // Panel bus.
  void panel_start_();
  void on_panel_frame_(const uint8_t *frame, size_t len);
  // Start-up check and auto-configuration.
  void build_ranges_();
  void enter_(State state);
  void set_uart_(uint32_t baud_rate, uint8_t parity);
  void finish_();
  void publish_status_(const char *status);

  std::vector<SystemairItem *> items_;
  std::array<int32_t, 4> auto_conditions_{-1, -1, -1, -1};  // 1034, 1043, 1273, 8603; -1 while unknown
  bool tracking_auto_{false};
  int8_t auto_allowed_last_{-1};
  std::vector<std::function<void(bool)>> auto_callbacks_;
  std::vector<Range> ranges_;
  uint8_t address_{1};
  uint16_t reply_timeout_ms_{100};
  bool auto_configure_{false};
  Port port_{Port::AUTO};
  GPIOPin *flow_control_pin_{nullptr};
  State state_{State::IDLE};
  Event event_{Event::NONE};
  uint32_t state_since_{0};
  uint32_t sent_at_{0};
  uint8_t tries_{0};
  uint8_t combination_{0};
  int8_t target_baud_index_{-1};
  uint8_t target_parity_{0};
  uint32_t uart_baud_rate_{0};  // the configured UART settings, restored after listening
  uart::UARTParityOptions uart_parity_{uart::UART_CONFIG_PARITY_NONE};

  std::deque<Request> writes_;  // sent before reads
  std::deque<Request> reads_;
  std::vector<std::pair<uint16_t, uint16_t>> pending_writes_;  // waiting for a read of their register
  std::vector<uint8_t> bulk_;          // panel bus: the next bulk read (fc 0x41) without CRC, empty if none
  std::vector<uint8_t> current_bulk_;  // the bulk read waiting for its reply
  Request current_{};
  bool waiting_{false};  // for the reply to current_
  uint32_t last_activity_{0};
  uint8_t rx_[panel_bus::MAX_FRAME];
  size_t rx_len_{0};

  bool panel_{false};         // talking over the panel bus
  uint8_t panel_address_{0};  // our bus address; 0 picks a free one
  uint16_t panel_seen_{0};    // bit per bus address that answered a turn while we listened
  int panel_other_{-1};       // another device that just took its turn: its next frame is its request
  bool panel_ok_{false};      // turns are coming
  uint32_t panel_frames_{0};
  uint32_t panel_first_at_{0};
  uint32_t panel_turns_{0};
  uint32_t panel_last_turn_{0};
  uint32_t timeouts_{0};
  uint8_t failures_{0};          // consecutive failed requests after start-up
  std::string model_;
  bool rx_more_{false};          // more received bytes follow the frame being handled
  bool bulk_unsupported_{false};  // the unit rejected a bulk read
  panel_bus::Parser panel_parser_;
  HighFrequencyLoopRequester high_freq_;
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *model_text_sensor_{nullptr};
  text_sensor::TextSensor *status_text_sensor_{nullptr};
#endif
};

}  // namespace esphome::systemair
