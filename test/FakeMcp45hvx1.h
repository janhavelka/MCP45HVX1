// Registers, address pointer and faults of an MCP45HV31 or MCP45HV51 behind the I2C callbacks of the driver.
// Written from DS20005304B with literal numbers, not with the command table of the driver.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "MCP45HVX1/Status.h"

struct FakeChip {
  uint8_t address;
  uint8_t max;
  uint8_t wiper;
  uint8_t tcon;
  uint8_t pointer;
  bool isPowered = true;
  int other = -1;          // Not -1: another kind of device. It takes every byte and always answers this one.
  int connectedMoves = 0;  // How often a command moved the wiper while A, W or B was connected.

  FakeChip(uint8_t itsAddress, uint8_t itsMax) : address(itsAddress), max(itsMax) { restart(); }

  // Power-on or brown-out reset (Table 4-6, Figure 7-4 note 4).
  void restart() {
    wiper = max == 0x7F ? 0x3F : 0x7F;
    tcon = 0xFF;
    pointer = 0x00;
  }

  // Return the length of the acknowledged prefix. A write needs its data
  // byte before it can change a register.
  size_t write(const uint8_t* data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
      const uint8_t old = wiper;
      switch (data[i] & 0xFC) {
        case 0x00:
        case 0x40:
          pointer = data[i] >> 4;
          if (++i == size) return i;
          if (pointer == 0x04) {
            tcon = data[i] | 0xF0;
          } else {
            wiper = data[i] & max;
          }
          break;
        case 0x04:
          pointer = 0x00;
          if (wiper < max) ++wiper;
          break;
        case 0x08:
          pointer = 0x00;
          if (wiper > 0) --wiper;
          break;
        case 0x0C:
        case 0x4C:
          pointer = data[i] >> 4;
          break;
        default:
          return i;
      }
      // TCON F8h alone opens all three. A shutdown (bit 3 at 0) connects W to B.
      if (wiper != old && tcon != 0xF8) ++connectedMoves;
    }
    return size;
  }

  size_t generalCall(const uint8_t* data, size_t size) {
    // DS20005304B §6.2.7 permits one command. Bit 0 selects Hardware General Call.
    if (size == 0) return 0;
    const uint8_t op = data[0] & 0xFD;
    switch (op) {
      case 0x80:
      case 0xC0:
      case 0x84:
      case 0x88: {
        uint8_t command[2] = {static_cast<uint8_t>(op & 0x7F), 0};
        const bool payload = (op == 0x80 || op == 0xC0) && size > 1;
        if (payload) command[1] = data[1];
        return write(command, payload ? 2 : 1);
      }
      default:
        return 0;
    }
  }
};

struct FakeWire {
  using Status = ::MCP45HVX1::Status;
  using Err = ::MCP45HVX1::Err;

  struct Frame {
    uint8_t address;
    std::vector<uint8_t> sent;
    size_t asked;
  };

  std::vector<FakeChip> chips;
  std::vector<Frame> frames;
  uint32_t clock = 0;
  uint8_t highByte = 0x00;     // First byte of each answer.
  void (*during)() = nullptr;  // Called while a transfer is on its way.
  struct Fault {
    size_t transfer = 0;  // One-based frame number, zero disables injection.
    size_t heard = 0;     // The chip takes so many bytes before the failure.
    Status status = Status::Ok();
  } fault;

  // The transfer after the next `skip` ones fails.
  void failLater(size_t skip, size_t heard, const Status& status) {
    fault = {frames.size() + 1 + skip, heard, status};
  }

  static uint32_t nowMs(void* user) { return static_cast<FakeWire*>(user)->clock; }

  static Status write(uint8_t addr, const uint8_t* data, size_t size, uint32_t timeout,
                      void* user) {
    return writeRead(addr, data, size, nullptr, 0, timeout, user);
  }

  static Status writeRead(uint8_t addr, const uint8_t* data, size_t size, uint8_t* rx,
                          size_t asked, uint32_t, void* user) {
    auto& wire = *static_cast<FakeWire*>(user);
    wire.frames.push_back({addr, {}, asked});
    if (size) wire.frames.back().sent.assign(data, data + size);
    if (wire.during) wire.during();
    const bool fail = wire.frames.size() == wire.fault.transfer;
    if (fail) {
      wire.fault.transfer = 0;
      if (wire.fault.heard == 0) return wire.fault.status;
      if (size > wire.fault.heard) size = wire.fault.heard;
    }

    bool found = false;
    for (FakeChip& chip : wire.chips) {
      if (!chip.isPowered || (addr != 0x00 && chip.address != addr)) continue;
      found = true;
      if (chip.other >= 0) {
        for (size_t i = 0; i < asked && !fail; ++i) rx[i] = static_cast<uint8_t>(chip.other);
        continue;
      }
      const size_t ack = addr == 0x00 ? chip.generalCall(data, size) : chip.write(data, size);
      if (ack != size) return Status::Error(Err::I2C_NACK_DATA, "Command rejected", static_cast<int32_t>(ack));
      const uint8_t value = chip.pointer == 0x04 ? chip.tcon : chip.wiper;
      for (size_t i = 0; i < asked && !fail; ++i) rx[i] = i % 2 == 0 ? wire.highByte : value;
    }
    if (!found) return Status::Error(Err::I2C_NACK_ADDR, "No chip at address");
    return fail ? wire.fault.status : Status::Ok();
  }
};
