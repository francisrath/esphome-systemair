// Host check of the panel-bus framing: c++ -std=c++17 -I components tests/panel_bus_test.cpp && ./a.out
#include <cassert>
#include <cstdio>

#include "systemair/panel_bus.h"

using namespace esphome::systemair::panel_bus;

int main() {
  // Standard Modbus CRC vector: 01 03 00 00 00 01 -> 84 0A.
  const uint8_t read[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
  assert(crc16(read, sizeof(read)) == 0x0A84);

  // Turn offer to the control panel (14), as captured: sync, length 6, 0e 64 01 01 + CRC.
  uint8_t pkt[64];
  const uint8_t offer[] = {0x0e, FC_TOKEN, TOKEN_OFFER, UNIT};
  const size_t len = pack(pkt, offer, sizeof(offer));
  assert(len == 14 && pkt[6] == 0 && pkt[7] == 6);

  // Garbage, a broken packet, then the offer: the parser resyncs and returns the offer once.
  Parser p;
  const uint8_t junk[] = {0x00, 0xee, 0x8e, 0x01, 0xee};
  int frames = 0;
  for (uint8_t b : junk)
    frames += p.feed(b);
  uint8_t bad[64];
  memcpy(bad, pkt, len);
  bad[len - 1] ^= 0xFF;
  for (size_t i = 0; i < len; i++)
    frames += p.feed(bad[i]);
  assert(frames == 0 && p.crc_errors == 1);
  for (size_t i = 0; i < len; i++)
    frames += p.feed(pkt[i]);
  assert(frames == 1 && p.size() == 6);
  assert(is_offer(p.frame(), p.size(), 0x0e) && !is_offer(p.frame(), p.size(), 3));

  // A device's answer.
  const uint8_t busy[] = {UNIT, FC_TOKEN, TOKEN_BUSY, 3};
  pack(pkt, busy, sizeof(busy));
  for (size_t i = 0; i < 14; i++)
    p.feed(pkt[i]);
  assert(token_answer_from(p.frame(), p.size()) == 3);

  puts("panel_bus ok");
}
