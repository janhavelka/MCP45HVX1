// Pins and part of the examples, for Arduino and ESP-IDF. Change them for your board.
#pragma once

#include <MCP45HVX1/Config.h>

// The chip that the examples use. Address by its pins A0 and A1, 0x3C to 0x3F. Also as build define.
#ifndef MCP45HVX1_I2C_ADDRESS
#define MCP45HVX1_I2C_ADDRESS 0x3C
#endif
// 7: MCP45HV31, 8: MCP45HV51. The chip has no identity, so nobody can find a wrong number here. Also as build define.
#ifndef MCP45HVX1_BITS
#define MCP45HVX1_BITS 8
#endif

namespace board {

constexpr int I2C_SDA = 8;
constexpr int I2C_SCL = 9;
constexpr unsigned char I2C_ADDRESS = MCP45HVX1_I2C_ADDRESS;
static_assert(MCP45HVX1_I2C_ADDRESS >= 0x3C && MCP45HVX1_I2C_ADDRESS <= 0x3F, "An MCP45HVX1 has an address from 0x3C to 0x3F");
constexpr MCP45HVX1::Resolution RESOLUTION = MCP45HVX1_BITS == 7 ? MCP45HVX1::Resolution::Bits7 : MCP45HVX1::Resolution::Bits8;
static_assert(MCP45HVX1_BITS == 7 || MCP45HVX1_BITS == 8, "7 for an MCP45HV31, 8 for an MCP45HV51");
constexpr MCP45HVX1::ResistanceOption RESISTANCE = MCP45HVX1::ResistanceOption::R10K;  // only for the ohms that the console shows

}  // namespace board
