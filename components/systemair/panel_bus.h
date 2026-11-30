#pragma once

// Framing of the SAVE unit's panel bus (the RJ sockets for the control panel and SAVE CONNECT), measured on a
// VSR 500. 115200 8E1. Every packet is a fixed sync header, a 16-bit big-endian length and a Modbus RTU frame with
// CRC. The unit (address 1) hands out turns with `[device] 64 01 01`; a device answers `01 64 01 [device]` (nothing
// to send) or `01 64 03 [device]` followed by one ordinary Modbus request to address 1, which the unit answers
// straight away. New devices join by answering the unit's sweep of free addresses, about every 10 s.
//
// No ESPHome dependencies, so tests/panel_bus_test.cpp can build it on the host.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace esphome::systemair::panel_bus {

static constexpr uint8_t SYNC[6] = {0xee, 0x8e, 0x7e, 0x9f, 0xd7, 0xae};
static constexpr uint8_t UNIT = 1;
static constexpr uint8_t FC_TOKEN = 0x64;
static constexpr uint8_t TOKEN_OFFER = 0x01;
static constexpr uint8_t TOKEN_IDLE = 0x01;
static constexpr uint8_t TOKEN_BUSY = 0x03;
static constexpr size_t MAX_FRAME = 540;  // a bulk read of 262 registers replies with 530 bytes
static constexpr uint8_t FC_BULK_READ = 0x41;   // [n] then n x {start, count}; reply [total:2] then the values
static constexpr uint16_t BULK_MAX_REGISTERS = 262;  // the unit's reply buffer is 530 bytes
static constexpr uint8_t BULK_MAX_PAIRS = 44;       // what the control panel sends

inline uint16_t crc16(const uint8_t *data, size_t len) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++)
      crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
  }
  return crc;
}

/// Write one packet for `body` (an RTU frame without CRC) to `out`. Returns the packet length, 10 + len.
inline size_t pack(uint8_t *out, const uint8_t *body, size_t len) {
  const size_t frame = len + 2;
  memcpy(out, SYNC, sizeof(SYNC));
  out[6] = frame >> 8;
  out[7] = frame & 0xFF;
  memcpy(out + 8, body, len);
  const uint16_t crc = crc16(body, len);
  out[8 + len] = crc & 0xFF;
  out[9 + len] = crc >> 8;
  return 10 + len;
}

/// Byte-wise packet parser. feed() returns true when frame() holds a complete frame with a valid CRC.
class Parser {
 public:
  bool feed(uint8_t b) {
    if (this->state_ < sizeof(SYNC)) {
      this->state_ = b == SYNC[this->state_] ? this->state_ + 1 : (b == SYNC[0] ? 1 : 0);
      return false;
    }
    if (this->state_ == 6) {
      this->want_ = uint16_t(b) << 8;
      this->state_ = 7;
      return false;
    }
    if (this->state_ == 7) {
      this->want_ |= b;
      this->got_ = 0;
      this->state_ = this->want_ >= 4 && this->want_ <= MAX_FRAME ? 8 : 0;
      return false;
    }
    this->buf_[this->got_++] = b;
    if (this->got_ < this->want_)
      return false;
    this->state_ = 0;
    if (crc16(this->buf_, this->want_ - 2) != (this->buf_[this->want_ - 2] | this->buf_[this->want_ - 1] << 8)) {
      this->crc_errors++;
      return false;
    }
    return true;
  }
  const uint8_t *frame() const { return this->buf_; }
  size_t size() const { return this->want_; }

  uint32_t crc_errors{0};

 protected:
  uint8_t state_{0};
  uint16_t want_{0};
  uint16_t got_{0};
  uint8_t buf_[MAX_FRAME];
};

/// The unit offers `device` a turn.
inline bool is_offer(const uint8_t *f, size_t n, uint8_t device) {
  return n == 6 && f[0] == device && f[1] == FC_TOKEN && f[2] == TOKEN_OFFER && f[3] == UNIT;
}

/// A device answers a turn offer: returns its address, or -1 for any other frame.
inline int token_answer_from(const uint8_t *f, size_t n) {
  return n == 6 && f[0] == UNIT && f[1] == FC_TOKEN ? f[3] : -1;
}

}  // namespace esphome::systemair::panel_bus
