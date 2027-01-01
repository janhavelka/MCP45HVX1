// Diagnostic console of the MCP45HVX1 on ESP-IDF. Its commands are in examples/common/Mcp45hvx1Console.cpp.
#include "BoardConfig.h"
#include "Mcp45hvx1Console.h"
#include "testkit/testkit_i2c_port.h"
#include "testkit/testkit_port.h"

namespace {
testkit::BoardPort port;
testkit::BoardI2c bus;
Mcp45hvx1Console console({port, bus, MCP45HVX1::GIT_COMMIT, MCP45HVX1::GIT_STATUS, board::I2C_ADDRESS, board::RESOLUTION, board::RESISTANCE});
}  // namespace

extern "C" void app_main() {
  port.begin();
  (void)bus.begin(board::I2C_SDA, board::I2C_SCL);  // the console tells an error
  console.start();
  while (true) console.poll();
}
