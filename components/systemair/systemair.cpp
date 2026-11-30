#include "systemair.h"

#include <algorithm>
#include <array>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::systemair {

static const char *const TAG = "systemair";

// Baud rate index (register 17001) -> baud rate. Parity (register 17002): 0 none, 1 even, 2 odd.
static constexpr std::array<uint32_t, 11> BAUD_RATES = {1200,  2400,  4800,  9600,  14400, 19200,
                                                        28800, 38400, 57600, 76800, 115200};
static constexpr uint8_t NUM_COMBINATIONS = BAUD_RATES.size() * 3;
static constexpr uint32_t SCAN_REPLY_TIMEOUT_MS = 120;  // replies measured within 94 ms
static constexpr uint32_t SETTLE_TIME_MS = 100;         // changes measured to apply within 31 ms
static constexpr uint32_t EVENT_TIMEOUT_MS = 3000;      // guard against a request that never resolves
static constexpr uint8_t CHECK_TRIES = 2;
static constexpr size_t MAX_QUEUE = 32;
static constexpr uint32_t MAX_GAP = 32;  // unused registers a read may span to join two ranges
static constexpr uint8_t OFFLINE_AFTER = 5;  // consecutive failed requests before the unit counts as offline

// With a control panel the bus carries hundreds of packets a second; without one the unit only polls free addresses,
// as rarely as about every 10 s. One valid packet decides it, since the external port is silent until spoken to.
static constexpr uint32_t LISTEN_MAX_MS = 12000;
static constexpr uint32_t LISTEN_AFTER_FIRST_MS = 1500;  // keep listening to see which addresses are taken
static constexpr uint32_t PANEL_REPLY_TIMEOUT_MS = 300;    // the unit answers straight away
static constexpr uint32_t PANEL_MODEL_TIMEOUT_MS = 25000;  // the first turn comes with a sweep, about every 10 s
static constexpr uint32_t PANEL_TURN_TIMEOUT_MS = 30000;
static constexpr uint32_t PANEL_JOIN_GAP_MS = 500;  // joined devices get a turn every few ms
// Free addresses to try, most likely free first: SAVE CONNECT takes 2 and the control panel 14.
static constexpr std::array<uint8_t, 13> PANEL_ADDRESSES = {3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 15, 2};

// Most likely first: 115200 8N1 (service manual default), 19200 and 9600 8E1 (Modbus convention), 1200 8N1
// (older units), 19200 and 9600 8N1, then the rest from the highest baud rate down. Encoded as index * 3 + parity.
static const std::array<uint8_t, NUM_COMBINATIONS> &scan_order() {
  static std::array<uint8_t, NUM_COMBINATIONS> order{};
  static bool built = false;
  if (!built) {
    static constexpr std::array<uint8_t, 6> FIRST = {10 * 3 + 0, 5 * 3 + 1, 3 * 3 + 1, 0 * 3 + 0, 5 * 3 + 0, 3 * 3 + 0};
    uint8_t n = 0;
    for (uint8_t c : FIRST)
      order[n++] = c;
    for (int b = BAUD_RATES.size() - 1; b >= 0; b--) {
      for (uint8_t p = 0; p < 3; p++) {
        uint8_t c = b * 3 + p;
        bool listed = false;
        for (uint8_t f : FIRST)
          listed |= f == c;
        if (!listed)
          order[n++] = c;
      }
    }
    built = true;
  }
  return order;
}

static const char *parity_name(uint8_t parity) {
  switch (parity) {
    case 1:
      return "even";
    case 2:
      return "odd";
    default:
      return "none";
  }
}

// Length of an RTU reply (with CRC) from its first bytes; 0 while not known yet.
static size_t rtu_reply_length(const uint8_t *frame, size_t len) {
  if (len < 3)
    return 0;
  if (frame[1] & 0x80)
    return 5;
  if (frame[1] == 0x03)
    return 5 + frame[2];
  return 8;  // a write's echo
}

int32_t SystemairItem::decode(const uint16_t *registers) const {
  switch (this->type_) {
    case VALUE_S16:
      return int16_t(registers[0]);
    case VALUE_U32_LOW_FIRST:
      return int32_t(uint32_t(registers[0]) | (uint32_t(registers[1]) << 16));
    default:
      return registers[0];
  }
}

void Systemair::setup() {
  if (this->flow_control_pin_ != nullptr) {
    this->flow_control_pin_->setup();
    this->flow_control_pin_->digital_write(false);
  }
  this->uart_baud_rate_ = this->parent_->get_baud_rate();
  this->uart_parity_ = this->parent_->get_parity();
  for (uint8_t i = 0; i < BAUD_RATES.size(); i++) {
    if (BAUD_RATES[i] == this->uart_baud_rate_)
      this->target_baud_index_ = i;
  }
  this->target_parity_ = this->uart_parity_ == uart::UART_CONFIG_PARITY_EVEN  ? 1
                         : this->uart_parity_ == uart::UART_CONFIG_PARITY_ODD ? 2
                                                                              : 0;
  if (this->port_ == Port::MODBUS) {
    this->check();
    return;
  }
  this->high_freq_.start();
  this->set_uart_(115200, 1);  // the panel bus is 115200 8E1
  ESP_LOGI(TAG, "Listening for the panel bus");
  this->enter_(State::LISTEN);
}

void Systemair::build_ranges_() {
  // Nearby registers share one read, gaps included (at most 125 registers, the Modbus limit). The unit reads a
  // register it doesn't have as 0, without an error, and reads have no side effects, so a short gap costs only a
  // few bytes on the wire while every read saved is a whole request.
  std::vector<Range> wanted;
  for (auto *item : this->items_)
    wanted.push_back({item->get_address(), item->get_register_count()});
  std::sort(wanted.begin(), wanted.end(), [](const Range &a, const Range &b) { return a.start < b.start; });
  for (const auto &w : wanted) {
    if (!this->ranges_.empty()) {
      Range &last = this->ranges_.back();
      const uint32_t end = uint32_t(last.start) + last.count;
      if (w.start <= end + MAX_GAP && uint32_t(w.start) + w.count - last.start <= 125) {
        last.count = std::max<uint32_t>(end, uint32_t(w.start) + w.count) - last.start;
        continue;
      }
    }
    this->ranges_.push_back(w);
  }
}

void Systemair::update() {
  if (this->is_checking())
    return;
  if (this->ranges_.empty())
    this->build_ranges_();  // here, not in setup(): every entity has registered its items by the first poll
  if (this->panel_) {
    const bool ok = millis() - this->panel_last_turn_ < PANEL_TURN_TIMEOUT_MS;
    if (ok != this->panel_ok_) {
      this->panel_ok_ = ok;
      if (ok) {
        ESP_LOGI(TAG, "Panel bus: turns are back");
        this->publish_status_("OK (panel bus)");
      } else {
        ESP_LOGW(TAG, "Panel bus: no turn for 30 s");
        this->publish_status_("No turn on the panel bus");
        // Don't replay old writes (a mode request from an hour ago) when turns come back.
        this->writes_.clear();
        this->pending_writes_.clear();
      }
    }
  }
  if (!this->reads_.empty() || !this->bulk_.empty())
    return;  // the last poll is still queued
  if (this->panel_ && !this->bulk_unsupported_) {
    this->build_bulk_();
    return;
  }
  for (const auto &range : this->ranges_)
    this->read_(range.start, range.count);
}

void Systemair::build_bulk_() {
  // Panel bus: every polled range in one bulk read, like the control panel does. Ranges past the limits fall back
  // to single reads.
  this->bulk_ = {panel_bus::UNIT, panel_bus::FC_BULK_READ, 0};
  uint16_t total = 0;
  for (const auto &range : this->ranges_) {
    if (this->bulk_[2] < panel_bus::BULK_MAX_PAIRS && total + range.count <= panel_bus::BULK_MAX_REGISTERS) {
      this->bulk_.insert(this->bulk_.end(), {uint8_t(range.start >> 8), uint8_t(range.start),
                                             uint8_t(range.count >> 8), uint8_t(range.count)});
      this->bulk_[2]++;
      total += range.count;
    } else {
      this->read_(range.start, range.count);
    }
  }
}

void Systemair::on_bulk_reply_(const uint8_t *frame, size_t len) {
  const auto &request = this->current_bulk_;
  if (frame[1] == (panel_bus::FC_BULK_READ | 0x80)) {
    ESP_LOGW(TAG, "Panel bus: the unit doesn't support bulk reads, falling back to single reads");
    this->bulk_unsupported_ = true;
    return;
  }
  const uint16_t total = encode_uint16(frame[2], frame[3]);
  if (frame[1] != panel_bus::FC_BULK_READ || len != 6u + 2 * total) {
    ESP_LOGW(TAG, "Panel bus: unexpected reply to a bulk read");
    return;
  }
  uint16_t registers[panel_bus::BULK_MAX_REGISTERS];
  uint16_t at = 0;
  for (size_t p = 3; p + 4 <= request.size(); p += 4) {
    const uint16_t start = encode_uint16(request[p], request[p + 1]);
    const uint16_t count = encode_uint16(request[p + 2], request[p + 3]);
    if (at + count > total)
      break;
    for (uint16_t i = 0; i < count; i++)
      registers[i] = encode_uint16(frame[4 + 2 * (at + i)], frame[5 + 2 * (at + i)]);
    this->on_read_(start, registers, count, true);
    at += count;
  }
}

// ---- Requests and replies ----

void Systemair::queue_(uint8_t slave, uint8_t function, uint16_t reg, uint16_t value) {
  // Only writes are capped: a poll queues one read per range, and update() skips a poll while reads are queued.
  auto &queue = function == 0x06 ? this->writes_ : this->reads_;
  if (function == 0x06 && queue.size() >= MAX_QUEUE) {
    ESP_LOGW(TAG, "Write queue full, dropping the write to register %u", reg);
    return;
  }
  queue.push_back({slave, function, uint8_t(reg >> 8), uint8_t(reg), uint8_t(value >> 8), uint8_t(value)});
}

void Systemair::read_(uint16_t start, uint16_t count) {
  this->queue_(this->panel_ ? panel_bus::UNIT : this->address_, 0x03, start, count);
}

uint16_t *Systemair::cached_(uint16_t reg) {
  for (auto &range : this->ranges_) {
    if (reg >= range.start && reg < range.start + range.count)
      return range.values.empty() ? nullptr : &range.values[reg - range.start];
  }
  return nullptr;
}

void Systemair::track_auto_conditions() {
  if (this->tracking_auto_)
    return;
  this->tracking_auto_ = true;
  static constexpr std::array<uint16_t, 4> REGS = {REG_HUMIDITY_DEMAND_CONTROL, REG_CO2_DEMAND_CONTROL,
                                                   REG_AIRFLOW_REGULATION_TYPE, REG_WEEK_SCHEDULE_ACTIVE};
  for (size_t i = 0; i < REGS.size(); i++) {
    this->add_item(new SystemairCallbackItem(REGS[i], VALUE_U16, [this, i](int32_t v) {
      this->auto_conditions_[i] = i == 2 ? v == 4 : v != 0;
      const int8_t allowed = this->auto_allowed();
      if (allowed >= 0 && allowed != this->auto_allowed_last_) {
        this->auto_allowed_last_ = allowed;
        for (auto &callback : this->auto_callbacks_)
          callback(allowed);
      }
    }));
  }
}

int8_t Systemair::auto_allowed() const {
  bool all_known = true;
  for (int32_t condition : this->auto_conditions_) {
    if (condition == 1)
      return 1;
    if (condition < 0)
      all_known = false;
  }
  return all_known ? 0 : -1;
}

void Systemair::write_register(uint16_t address, uint16_t value, bool force) {
  // The entity has already shown the new value. Publish the next poll's values even if unchanged, so a write the
  // unit refused shows up.
  for (auto *item : this->items_)
    item->forget();
  if (address == REG_USER_MODE_CHANGE_REQUEST && value == USER_MODE_REQUEST_AUTO && this->auto_allowed() == 0) {
    ESP_LOGW(TAG, "Not switching to Auto: the unit needs demand control, a week schedule or external airflow for it");
    return;
  }
  if (this->is_checking()) {
    // The start-up check or auto-configuration owns the line, and a write now could upset it.
    ESP_LOGW(TAG, "Still connecting to the unit, dropping the write to register %u", address);
    return;
  }
  const uint8_t slave = this->panel_ ? panel_bus::UNIT : this->address_;
  // The mode request is a trigger and reads back as 0 once applied, so it always goes out.
  if (force || address == REG_USER_MODE_CHANGE_REQUEST) {
    this->queue_(slave, 0x06, address, value);
    return;
  }
  if (uint16_t *cached = this->cached_(address)) {
    if (*cached == value) {
      ESP_LOGD(TAG, "Register %u already holds %u, not writing", address, value);
      return;
    }
    *cached = value;  // the next poll corrects it if the unit refuses the value
    this->queue_(slave, 0x06, address, value);
    return;
  }
  // Not polled: read it first, ahead of the polls; on_read_() decides.
  for (auto &pending : this->pending_writes_) {
    if (pending.first == address) {
      pending.second = value;
      return;
    }
  }
  if (this->writes_.size() >= MAX_QUEUE) {
    ESP_LOGW(TAG, "Write queue full, dropping the write to register %u", address);
    return;
  }
  this->pending_writes_.emplace_back(address, value);
  this->writes_.push_back({slave, 0x03, uint8_t(address >> 8), uint8_t(address), 0, 1});
}

void Systemair::transmit_(const uint8_t *data, size_t len) {
  if (this->flow_control_pin_ != nullptr)
    this->flow_control_pin_->digital_write(true);
  this->write_array(data, len);
  this->flush();  // waits until the last bit is out
  if (this->flow_control_pin_ != nullptr)
    this->flow_control_pin_->digital_write(false);
}

void Systemair::send_next_() {
  // External port: the next request once the line has been quiet for 3.5 characters.
  if (this->waiting_ || millis() - this->last_activity_ < 2 + 4 * 11 * 1000 / this->parent_->get_baud_rate())
    return;
  auto &queue = this->writes_.empty() ? this->reads_ : this->writes_;
  if (queue.empty())
    return;
  this->current_ = queue.front();
  queue.pop_front();
  uint8_t frame[8];
  memcpy(frame, this->current_.data(), 6);
  const uint16_t crc = panel_bus::crc16(frame, 6);
  frame[6] = crc & 0xFF;
  frame[7] = crc >> 8;
  this->transmit_(frame, sizeof(frame));
  this->last_activity_ = this->sent_at_ = millis();
  if (this->current_[0] == 0) {
    if (this->state_ != State::IDLE)
      this->event_ = Event::SENT;  // a broadcast gets no reply
  } else {
    this->waiting_ = true;
    this->rx_len_ = 0;
  }
}

void Systemair::receive_() {
  const bool panel = this->panel_ || this->state_ == State::LISTEN;
  // At most a few chunks per loop: the panel bus never goes quiet, so reading until it does could hold the loop.
  uint8_t buf[64];
  size_t available;
  for (int chunk = 0; chunk < 4 && (available = this->available()) > 0; chunk++) {
    const size_t n = std::min(available, sizeof(buf));
    if (!this->read_array(buf, n))
      break;
    this->last_activity_ = millis();
    for (size_t i = 0; i < n; i++) {
      if (panel) {
        this->rx_more_ = i + 1 < n;
        if (this->panel_parser_.feed(buf[i]))
          this->on_panel_frame_(this->panel_parser_.frame(), this->panel_parser_.size());
      } else if (this->waiting_ && this->rx_len_ < sizeof(this->rx_)) {
        this->rx_[this->rx_len_++] = buf[i];
      }
    }
  }
  if (!panel && this->waiting_) {
    const size_t want = rtu_reply_length(this->rx_, this->rx_len_);
    if (want != 0 && this->rx_len_ >= want) {
      this->waiting_ = false;
      if (this->rx_[0] == this->current_[0] &&
          panel_bus::crc16(this->rx_, want - 2) == (this->rx_[want - 2] | this->rx_[want - 1] << 8)) {
        this->on_reply_(this->rx_, want);
      } else {
        ESP_LOGW(TAG, "Bad reply to fc %u, register %u", this->current_[1],
                 encode_uint16(this->current_[2], this->current_[3]));
        this->on_failure_();
      }
    }
  }
  const uint32_t timeout = this->panel_                                                         ? PANEL_REPLY_TIMEOUT_MS
                           : this->state_ >= State::SCAN_START && this->state_ <= State::SCAN_PROBE ? SCAN_REPLY_TIMEOUT_MS
                                                                                                  : this->reply_timeout_ms_;
  // Count from the last byte received, so a slow reply that is still arriving isn't cut off.
  const uint32_t since = !this->panel_ && this->rx_len_ > 0 ? this->last_activity_ : this->sent_at_;
  if (this->waiting_ && millis() - since > timeout) {
    this->waiting_ = false;
    this->timeouts_++;
    ESP_LOGD(TAG, "No reply to fc %u, register %u", this->current_[1],
             encode_uint16(this->current_[2], this->current_[3]));
    this->on_failure_();
  }
}

void Systemair::on_reply_(const uint8_t *frame, size_t len) {
  const uint16_t start = encode_uint16(this->current_[2], this->current_[3]);
  const uint16_t count = encode_uint16(this->current_[4], this->current_[5]);
  const uint8_t function = this->current_[1];
  if (frame[1] == (function | 0x80)) {
    ESP_LOGW(TAG, "Unit rejected fc %u, register %u (exception %u)", function, start, frame[2]);
    if (function == 0x03)
      this->on_read_(start, nullptr, 0, false);
    return;
  }
  if (function != 0x03)
    return;  // a write's echo
  if (frame[1] != 0x03 || frame[2] != 2 * count || len != 5u + 2 * count) {
    ESP_LOGW(TAG, "Unexpected reply to a read of register %u", start);
    this->on_failure_();
    return;
  }
  uint16_t registers[125];
  for (uint16_t i = 0; i < count; i++)
    registers[i] = encode_uint16(frame[3 + 2 * i], frame[4 + 2 * i]);
  this->on_read_(start, registers, count, true);
}

void Systemair::on_failure_() {
  // A read-before-write that failed: write anyway rather than lose the change.
  if (this->current_[1] == 0x03)
    this->resolve_pending_(encode_uint16(this->current_[2], this->current_[3]), nullptr, 0);
  if (this->state_ != State::IDLE) {
    this->event_ = Event::FAILED;
  } else if (++this->failures_ == OFFLINE_AFTER) {
    ESP_LOGW(TAG, "The unit stopped answering");
    this->publish_status_("No reply");
    this->status_set_warning();
  }
}

void Systemair::on_answer_() {
  if (this->failures_ >= OFFLINE_AFTER) {
    ESP_LOGI(TAG, "The unit answers again");
    this->publish_status_(this->panel_ ? "OK (panel bus)" : "OK");
    this->status_clear_warning();
  }
  this->failures_ = 0;
}

void Systemair::resolve_pending_(uint16_t start, const uint16_t *registers, uint16_t count) {
  // registers == nullptr: the read failed or was rejected, so write without knowing.
  for (size_t i = 0; i < this->pending_writes_.size(); i++) {
    const auto [address, value] = this->pending_writes_[i];
    if (address < start || address >= start + std::max<uint16_t>(count, 1))
      continue;
    this->pending_writes_.erase(this->pending_writes_.begin() + i);
    if (registers != nullptr && registers[address - start] == value) {
      ESP_LOGD(TAG, "Register %u already holds %u, not writing", address, value);
    } else {
      this->queue_(this->panel_ ? panel_bus::UNIT : this->address_, 0x06, address, value);
    }
    return;
  }
}

void Systemair::on_read_(uint16_t start, const uint16_t *registers, uint16_t count, bool ok) {
  this->resolve_pending_(start, ok ? registers : nullptr, count);
  if (this->state_ == State::IDLE) {
    this->on_answer_();
    if (!ok)
      return;
    for (auto &range : this->ranges_) {
      if (range.start == start && range.count == count)
        range.values.assign(registers, registers + count);
    }
    for (auto *item : this->items_) {
      const uint16_t address = item->get_address();
      if (address >= start && address + item->get_register_count() <= start + count)
        item->update(item->decode(&registers[address - start]));
    }
    return;
  }
  if (start == REG_MODBUS_ADDRESS) {
    // Even an exception response means the port is talking.
    this->event_ = Event::ANSWERED;
  } else if (start == REG_UNIT_MODEL) {
    if (ok) {
      std::string model;
      for (uint16_t i = 0; i < count && (registers[i] & 0xFF) != 0; i++)
        model += char(registers[i] & 0xFF);
      ESP_LOGI(TAG, "Unit: %s", model.c_str());
#ifdef USE_TEXT_SENSOR
      if (this->model_text_sensor_ != nullptr)
        this->model_text_sensor_->publish_state(model);
#endif
    }
    this->event_ = Event::ANSWERED;
  }
}

// ---- Panel bus ----

void Systemair::panel_start_() {
  this->panel_ = true;
  if (this->panel_address_ == 0) {
    for (uint8_t address : PANEL_ADDRESSES) {
      if (!(this->panel_seen_ & (1u << address))) {
        this->panel_address_ = address;
        break;
      }
    }
  }
  if (this->panel_address_ == 0) {
    ESP_LOGE(TAG, "Panel bus: every address is taken");
    this->publish_status_("No free address on the panel bus");
    this->state_ = State::IDLE;
    return;
  }
  ESP_LOGI(TAG, "Panel bus: joining as address %u", this->panel_address_);
  this->enter_(State::MODEL);
}

void Systemair::on_panel_frame_(const uint8_t *frame, size_t len) {
  if (this->panel_frames_++ == 0)
    this->panel_first_at_ = millis();
  const int from = panel_bus::token_answer_from(frame, len);
  if (from >= 0 && from < 16)
    this->panel_seen_ |= 1u << from;
  if (!this->panel_)
    return;
  // The unit answers a request before anything else, so a token frame while we wait means no reply is coming.
  if (this->waiting_ && len >= 2 && frame[1] == panel_bus::FC_TOKEN) {
    this->waiting_ = false;
    this->timeouts_++;
    ESP_LOGD(TAG, "Panel bus: no reply to fc %u, register %u", this->current_[1],
             encode_uint16(this->current_[2], this->current_[3]));
    this->on_failure_();
  }
  // Log what the control panel and other devices send, except their polls: that is how a button on the panel
  // maps to registers.
  if (from >= 0 && from != this->panel_address_ && frame[2] == panel_bus::TOKEN_BUSY) {
    this->panel_other_ = from;
    return;
  }
  if (this->panel_other_ >= 0 && frame[1] != panel_bus::FC_TOKEN) {
    const uint8_t function = frame[1];
    if (function != 0x03 && function != 0x04 && function != panel_bus::FC_BULK_READ) {
      char hex[format_hex_pretty_size(64)];
      ESP_LOGI(TAG, "Panel bus: device %d sent %s", this->panel_other_,
               format_hex_pretty_to(hex, frame, std::min<size_t>(len - 2, 64), ' '));
    }
    this->panel_other_ = -1;
    return;
  }
  if (panel_bus::is_offer(frame, len, this->panel_address_)) {
    // An offer with more bytes behind it is old (the loop was busy) and someone else is talking now: let it pass.
    if (this->rx_more_ || this->available() > 0)
      return;
    // Our turn: answer at once (SAVE CONNECT answers within 0.2 ms; about 4 ms has worked too), with the next
    // request right behind the answer.
    // An offer long after the last one is the unit's sweep, which is how a device joins. Answer it with "nothing to
    // send": answering the sweep with a request gets that one request through but leaves us out of the rotation.
    // Joined or not is told from timing alone.
    const bool joined = millis() - this->panel_last_turn_ < PANEL_JOIN_GAP_MS;
    // Writes first, then the bulk poll, then single reads.
    const bool bulk = this->writes_.empty() && !this->bulk_.empty();
    auto &queue = this->writes_.empty() ? this->reads_ : this->writes_;
    const bool send = joined && !this->waiting_ && (bulk || !queue.empty());
    const uint8_t answer[] = {panel_bus::UNIT, panel_bus::FC_TOKEN, send ? panel_bus::TOKEN_BUSY : panel_bus::TOKEN_IDLE,
                              this->panel_address_};
    uint8_t out[24 + 3 + 4 * panel_bus::BULK_MAX_PAIRS];
    size_t n = panel_bus::pack(out, answer, sizeof(answer));
    if (send && bulk) {
      this->current_bulk_ = std::move(this->bulk_);
      this->bulk_.clear();
      this->current_ = {panel_bus::UNIT, panel_bus::FC_BULK_READ, 0, 0, 0, 0};
      n += panel_bus::pack(out + n, this->current_bulk_.data(), this->current_bulk_.size());
    } else if (send) {
      this->current_ = queue.front();
      queue.pop_front();
      n += panel_bus::pack(out + n, this->current_.data(), this->current_.size());
    }
    if (send) {
      this->waiting_ = true;
      this->sent_at_ = millis();
    }
    this->transmit_(out, n);
    this->panel_turns_++;
    this->panel_last_turn_ = millis();
    return;
  }
  // The unit answers a request before it hands out the next turn, so its next frame is our reply. Skip the
  // control panel's own bulk reads unless we sent one.
  const bool bulk = this->current_[1] == panel_bus::FC_BULK_READ;
  if (this->waiting_ && len >= 5 && frame[0] == panel_bus::UNIT && frame[1] != panel_bus::FC_TOKEN &&
      (frame[1] != panel_bus::FC_BULK_READ || bulk)) {
    this->waiting_ = false;
    if (bulk)
      this->on_bulk_reply_(frame, len);
    else
      this->on_reply_(frame, len);
  }
}

// ---- Start-up check and auto-configuration ----

void Systemair::check() {
  this->reads_.clear();
  this->bulk_.clear();
  this->writes_.clear();
  this->pending_writes_.clear();
  this->waiting_ = false;
  if (this->panel_) {
    this->enter_(State::MODEL);
    return;
  }
  if (this->state_ == State::LISTEN)
    return;
  this->tries_ = 0;
  ESP_LOGI(TAG, "Checking Modbus: ID=%u", this->address_);
  this->enter_(State::CHECK);
}

void Systemair::enter_(State state) {
  this->state_ = state;
  this->event_ = Event::NONE;
  this->state_since_ = millis();
  const uint8_t combination = scan_order()[this->combination_ % NUM_COMBINATIONS];
  switch (state) {
    case State::LISTEN:
      this->panel_frames_ = 0;
      this->panel_seen_ = 0;
      break;
    case State::CHECK:
    case State::SCAN_PROBE:
      this->read_(REG_MODBUS_ADDRESS, 1);
      break;
    case State::SCAN_START:
      ESP_LOGI(TAG, "Trying baud=%" PRIu32 ", parity=%s (%u/%u)", BAUD_RATES[combination / 3],
               parity_name(combination % 3), this->combination_ + 1, NUM_COMBINATIONS);
      this->set_uart_(BAUD_RATES[combination / 3], combination % 3);
      this->queue_(0, 0x06, REG_MODBUS_ADDRESS, this->address_);
      break;
    case State::SCAN_PARITY:
      this->queue_(0, 0x06, REG_MODBUS_PARITY, this->target_parity_);
      break;
    case State::SCAN_BAUD:
      this->set_uart_(BAUD_RATES[combination / 3], this->target_parity_);
      this->queue_(0, 0x06, REG_MODBUS_BAUD_RATE, this->target_baud_index_);
      break;
    case State::SCAN_SETTLE:
      this->set_uart_(BAUD_RATES[this->target_baud_index_], this->target_parity_);
      break;
    case State::MODEL:
      this->read_(REG_UNIT_MODEL, UNIT_MODEL_LENGTH);
      break;
    case State::IDLE:
      break;
  }
}

void Systemair::loop() {
  this->receive_();
  if (!this->panel_ && this->state_ != State::LISTEN)
    this->send_next_();
  if (this->state_ == State::IDLE)
    return;
  const uint32_t now = millis();
  if (this->state_ == State::LISTEN) {
    const bool heard = this->panel_frames_ > 0;
    if (heard ? now - this->panel_first_at_ < LISTEN_AFTER_FIRST_MS : now - this->state_since_ < LISTEN_MAX_MS)
      return;
    if (heard || this->port_ == Port::PANEL) {
      ESP_LOGI(TAG, "Panel bus: %" PRIu32 " packets in %" PRIu32 " ms", this->panel_frames_, now - this->state_since_);
      this->panel_start_();
    } else {
      ESP_LOGI(TAG, "No panel-bus traffic: using the external Modbus port");
      this->parent_->set_baud_rate(this->uart_baud_rate_);
      this->parent_->set_parity(this->uart_parity_);
      this->parent_->load_settings(false);
      this->high_freq_.stop();
      this->state_ = State::IDLE;
      this->check();
    }
    return;
  }
  const uint32_t timeout = this->panel_ ? PANEL_MODEL_TIMEOUT_MS : EVENT_TIMEOUT_MS;
  if (this->event_ == Event::NONE && now - this->state_since_ > timeout)
    this->event_ = Event::FAILED;
  if (this->state_ == State::SCAN_SETTLE) {
    if (now - this->state_since_ >= SETTLE_TIME_MS)
      this->enter_(State::SCAN_PROBE);
    return;
  }
  if (this->event_ == Event::NONE)
    return;
  const Event event = this->event_;

  switch (this->state_) {
    case State::CHECK:
      if (event == Event::ANSWERED) {
        ESP_LOGI(TAG, "Modbus OK");
        this->publish_status_("OK");
        this->enter_(State::MODEL);
      } else if (++this->tries_ < CHECK_TRIES) {
        this->enter_(State::CHECK);
      } else if (this->auto_configure_ && this->target_baud_index_ >= 0) {
        ESP_LOGW(TAG, "No reply. Starting auto-config of the Modbus port");
        this->combination_ = 0;
        this->enter_(State::SCAN_START);
      } else {
        ESP_LOGE(TAG, "No reply from the unit. Check wiring and settings, or enable auto_configure");
        this->publish_status_("No reply");
        this->finish_();
      }
      break;
    case State::SCAN_START:
      this->enter_(State::SCAN_PARITY);
      break;
    case State::SCAN_PARITY:
      // Let the unit switch parity before talking to it in the new one.
      if (now - this->sent_at_ < SETTLE_TIME_MS)
        return;
      this->enter_(State::SCAN_BAUD);
      break;
    case State::SCAN_BAUD:
      this->enter_(State::SCAN_SETTLE);
      break;
    case State::SCAN_PROBE:
      if (event == Event::ANSWERED) {
        const uint8_t c = scan_order()[this->combination_];
        // A broadcast never reveals the old ID, and the unit doesn't check the parity bit's value, so even and
        // odd can't be told apart.
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "Found unit on ID=0 or unknown, baud=%" PRIu32 ", parity=%s%s. Set to ID=%u, baud=%" PRIu32
                 ", parity=%s",
                 BAUD_RATES[c / 3], parity_name(c % 3), c % 3 ? " (or the other of even/odd)" : "", this->address_,
                 BAUD_RATES[this->target_baud_index_], parity_name(this->target_parity_));
        ESP_LOGW(TAG, "%s", msg);
        this->publish_status_(msg);
        this->enter_(State::MODEL);
      } else if (++this->combination_ < NUM_COMBINATIONS) {
        this->enter_(State::SCAN_START);
      } else {
        ESP_LOGE(TAG, "Auto-config found no working setting. Check A/B, GND and that this device is on the unit's "
                      "Modbus port, then power-cycle the unit and run the check again");
        this->publish_status_("No reply: auto-config found no working setting");
        this->finish_();
      }
      break;
    case State::MODEL:
      if (this->panel_) {
        this->panel_ok_ = event == Event::ANSWERED;
        char msg[48];
        snprintf(msg, sizeof(msg),
                 event == Event::ANSWERED ? "OK (panel bus, address %u)" : "No reply on the panel bus (address %u)",
                 this->panel_address_);
        if (event != Event::ANSWERED)
          ESP_LOGE(TAG, "%s", msg);
        this->publish_status_(msg);
      }
      this->finish_();
      break;
    default:
      break;
  }
}

void Systemair::set_uart_(uint32_t baud_rate, uint8_t parity) {
  this->parent_->set_baud_rate(baud_rate);
  this->parent_->set_parity(parity == 1   ? uart::UART_CONFIG_PARITY_EVEN
                            : parity == 2 ? uart::UART_CONFIG_PARITY_ODD
                                          : uart::UART_CONFIG_PARITY_NONE);
  this->parent_->load_settings(false);
}

void Systemair::finish_() {
  this->state_ = State::IDLE;
  ESP_LOGI(TAG, "Handing over to regular polling");
  this->update();
}

void Systemair::publish_status_(const char *status) {
#ifdef USE_TEXT_SENSOR
  if (this->status_text_sensor_ != nullptr)
    this->status_text_sensor_->publish_state(status);
#endif
}

void Systemair::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Systemair:\n"
                "  Port: %s\n"
                "  Address: %u\n"
                "  Auto-configure: %s\n"
                "  Polled registers: %u in %u reads\n"
                "  Timeouts: %" PRIu32,
                this->panel_                    ? "panel bus"
                : this->port_ == Port::MODBUS   ? "external Modbus port"
                : this->state_ == State::LISTEN ? "detecting"
                                                : "external Modbus port (detected)",
                this->panel_ ? this->panel_address_ : this->address_, YESNO(this->auto_configure_),
                (unsigned) this->items_.size(), (unsigned) this->ranges_.size(), this->timeouts_);
  LOG_PIN("  Flow control pin: ", this->flow_control_pin_);
  if (this->panel_)
    ESP_LOGCONFIG(TAG, "  Panel bus: %" PRIu32 " turns, %" PRIu32 " CRC errors", this->panel_turns_,
                  this->panel_parser_.crc_errors);
  LOG_UPDATE_INTERVAL(this);
}

}  // namespace esphome::systemair
