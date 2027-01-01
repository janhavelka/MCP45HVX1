#include "Mcp45hvx1Console.h"

#include <iterator>

#include "Mcp45hvx1Bus.h"

using namespace testkit;
namespace mcp = ::MCP45HVX1;  // the driver class has the name of its namespace
namespace cmd = ::MCP45HVX1::cmd;
using mcp::Err;
using mcp::RegisterSnapshot;
using mcp::Status;
using Driver = mcp::MCP45HVX1;

namespace {

constexpr uint32_t TRANSFER_MS = 50;  // limit of one transfer
/// A, W and B open. F0h would not do it: with R0HW = 0 the chip connects W to B, whatever the other bits say (4.3.1.2).
constexpr uint8_t OPEN = cmd::TCON_RESERVED_MASK | cmd::TCON_R0HW;

Mcp45hvx1Console* app = nullptr;
Driver& chip() { return app->driver; }

// ---------------------------------------------------------------- names
// BUSY without DRIVER_ is a word of the console and means its job.
constexpr const char* ERRORS[] = {"OK",          "NOT_INITIALIZED", "INVALID_CONFIG", "I2C_ERROR",     "TIMEOUT",       "INVALID_PARAM",
                                  "DEVICE_NOT_FOUND", "REGISTER_MISMATCH", "DRIVER_BUSY", "IN_PROGRESS", "UNSUPPORTED", "I2C_NACK_ADDR",
                                  "I2C_NACK_DATA", "I2C_TIMEOUT",   "I2C_BUS",        "OFFLINE",       "STATE_UNKNOWN"};
static_assert(std::size(ERRORS) == static_cast<size_t>(Err::STATE_UNKNOWN) + 1);
constexpr const char* DRIVER_STATES[] = {"UNINIT", "READY", "DEGRADED", "OFFLINE"};
constexpr const char* RESISTANCES[] = {"5k", "10k", "50k", "100k"};
constexpr mcp::ResistanceOption RESISTANCE_OPTIONS[] = {mcp::ResistanceOption::R5K, mcp::ResistanceOption::R10K, mcp::ResistanceOption::R50K,
                                                        mcp::ResistanceOption::R100K};
// In the order of the row "mode".
constexpr const char* MODES[] = {"pot", "bw", "aw", "float", "shutdown"};
constexpr mcp::TerminalMode MODE_VALUES[] = {mcp::TerminalMode::Potentiometer, mcp::TerminalMode::RheostatBToW, mcp::TerminalMode::RheostatAToW,
                                             mcp::TerminalMode::WiperFloating, mcp::TerminalMode::Shutdown};
constexpr mcp::Terminal TERMINALS[] = {mcp::Terminal::A, mcp::Terminal::W, mcp::Terminal::B};
constexpr uint8_t TERMINAL_BITS[] = {cmd::TCON_R0A, cmd::TCON_R0W, cmd::TCON_R0B};

template <size_t N, class E>
const char* nameOf(const char* const (&names)[N], E e) {
  return static_cast<size_t>(e) < N ? names[static_cast<size_t>(e)] : "unknown";
}
const char* yesNo(bool yes) { return yes ? "yes" : "no"; }
const char* onOff(bool on) { return on ? "on" : "off"; }
const char* nameOf(mcp::Resolution r) { return r == mcp::Resolution::Bits7 ? "hv31" : "hv51"; }
const char* nameOf(mcp::ResistanceOption r) {
  for (size_t i = 0; i < std::size(RESISTANCES); ++i) {
    if (RESISTANCE_OPTIONS[i] == r) return RESISTANCES[i];
  }
  return "unknown";
}
const char* modeOf(uint8_t tcon) {
  if (tcon == OPEN) return "open";
  const mcp::TerminalMode mode = Driver::decodeTcon(tcon).mode;
  for (size_t i = 0; i < std::size(MODES); ++i) {
    if (MODE_VALUES[i] == mode) return MODES[i];
  }
  return "custom";
}

Result answer(const Status& s) {
  if (s.ok() || s.inProgress()) return {};
  return {nameOf(ERRORS, s.code), static_cast<int32_t>(s.code), s.detail, s.msg};
}
uint8_t maxCode() { return chip().getDeviceInfo().maxWiperCode; }

// ---------------------------------------------------------------- registers
/// Another value than expected: the chip may have restarted, so the driver must not trust what it remembers.
Status wrong(const char* text, int32_t found = 0) {
  chip().invalidateDeviceState();
  return Status::Error(Err::REGISTER_MISMATCH, text, found);
}
Status compare(const RegisterSnapshot& wanted, const RegisterSnapshot& found) {
  if (found.wiper != wanted.wiper) return wrong("The wiper is at another place", found.wiper);
  if (found.tcon != wanted.tcon) return wrong("The terminals are set in another way", found.tcon);
  return Status::Ok();
}
Status expect(const RegisterSnapshot& wanted) {
  RegisterSnapshot found;
  const Status s = chip().readSnapshot(found);
  return s.ok() ? compare(wanted, found) : s;
}
/// After a write: its error, or what the chip has then.
Status leads(const Status& written, const RegisterSnapshot& wanted) { return written.ok() ? expect(wanted) : written; }

/// The old values, for every row that changes or tests them. If the driver knows another value, nobody has written what is there
/// now: after a restart all terminals are connected, and nothing may move the wiper then or put these values back later.
Status readOld(Call& c, RegisterSnapshot& old) {
  const mcp::SettingsSnapshot known = chip().getSettings();
  const Status s = chip().readSnapshot(old);
  const bool isOld = (!known.cachedWiperKnown || known.cachedWiper == old.wiper) && (!known.cachedTconKnown || known.cachedTcon == old.tcon);
  if (!s.ok() || isOld) return s;
  c.value("wiper", old.wiper);
  c.hexValue("tcon", old.tcon, 2);
  return wrong("Nothing was written, the chip may have restarted", old.wiper);
}

/// Puts both registers to these values. One transfer opens the terminals and moves the wiper, so no restart comes in between.
/// Nothing is connected before the chip has shown that the wiper is there. After an error all of it can be sent again.
Status moveTo(const RegisterSnapshot& to) {
  const mcp::RegisterCommand commands[] = {{cmd::Command::WriteData, cmd::REG_TCON0, OPEN}, {cmd::Command::WriteData, cmd::REG_WIPER0, to.wiper}};
  const Status s = leads(chip().sendCommands(commands, std::size(commands)), {to.wiper, OPEN});
  return s.ok() ? leads(chip().writeTcon(to.tcon), to) : s;
}

void showWiper(Call& c, const Result& r, uint8_t code) {
  const mcp::DeviceInfo info = chip().getDeviceInfo();
  const auto round = [](float value) { return static_cast<uint32_t>(value + 0.5F); };
  c.value("wiper", r, code);
  c.value("frac", r, round(Driver::fractionFromCode(code, info.resolution) * 10000), named("position", 4));
  c.value("bw_ohm", r, round(Driver::resistanceBToWOhms(code, info.resistance, info.resolution)), named("B to W, nominal", 0, "ohm"));
  c.value("aw_ohm", r, round(Driver::resistanceAToWOhms(code, info.resistance, info.resolution)), named("A to W, nominal", 0, "ohm"));
}
void showHex(Call& c, const Result& r, const char* key, uint8_t value) { r.ok() ? c.hexValue(key, value, 2) : c.notRead(key, r); }
/// a, w and b are the bits. In mode shutdown the chip does not look at them: A is open and W is at B.
void showTcon(Call& c, const Result& r, uint8_t tcon) {
  showHex(c, r, "tcon", tcon);
  c.value("mode", r, modeOf(tcon));
  c.value("a", r, onOff(tcon & cmd::TCON_R0A), named("bit of A"));
  c.value("w", r, onOff(tcon & cmd::TCON_R0W), named("bit of W"));
  c.value("b", r, onOff(tcon & cmd::TCON_R0B), named("bit of B"));
}

/// For every row that writes: reads both registers, writes, reads them again. change() makes the old values to the wanted ones.
template <class Change, class Write>
Result changed(Call& c, Change&& change, Write&& write) {
  RegisterSnapshot wanted, found;
  Status s = readOld(c, wanted);
  if (s.ok()) {
    change(wanted);
    s = write();
  }
  if (s.ok()) {
    s = chip().readSnapshot(found);
    c.value("wiper", answer(s), found.wiper);
    showHex(c, answer(s), "tcon", found.tcon);
    if (s.ok()) s = compare(wanted, found);
  }
  c.verified(s.ok());
  return answer(s);
}
void step(RegisterSnapshot& r, int steps) {
  const int code = r.wiper + steps;
  r.wiper = static_cast<uint8_t>(code < 0 ? 0 : code > maxCode() ? maxCode() : code);
}

// ---------------------------------------------------------------- state
Result showState(Call& c) {
  const mcp::SettingsSnapshot s = chip().getSettings();
  c.value("state", nameOf(DRIVER_STATES, s.state));
  c.value("unproven", yesNo(s.hardwareStateUncertain), named("wiper or terminals unproven"));
  return {};
}
Result health(Call& c) {
  const mcp::SettingsSnapshot s = chip().getSettings();
  c.value("state", nameOf(DRIVER_STATES, s.state));
  c.value("online", yesNo(chip().isOnline()));
  c.value("failures", s.consecutiveFailures, named("failures in a row"));
  c.value("total_failed", s.totalFailures);
  c.value("total_ok", s.totalSuccess);
  c.value("last_ok_ms", s.lastOkMs, named("last good transfer at", 0, "ms"));
  c.value("last_error_ms", s.lastErrorMs, named("last failed transfer at", 0, "ms"));
  c.value("last_error", nameOf(ERRORS, s.lastError.code), named("last failure"));
  c.value("last_detail", s.lastError.detail);
  c.value("unproven_error", nameOf(ERRORS, s.hardwareStateUncertainError.code), named("why unproven"));
  c.value("unproven_detail", s.hardwareStateUncertainError.detail);
  return {};
}
/// What the driver remembers. Nobody asks the chip.
Result settings(Call& c) {
  const mcp::SettingsSnapshot s = chip().getSettings();
  s.cachedWiperKnown ? c.value("wiper", s.cachedWiper) : c.value("wiper", "unknown");
  s.cachedTconKnown ? c.hexValue("tcon", s.cachedTcon, 2) : c.value("tcon", "unknown");
  s.addressPointerKnown ? c.hexValue("pointer", s.addressPointer, 2) : c.value("pointer", "unknown");
  return {};
}
Result info(Call& c) {
  const mcp::DeviceInfo i = chip().getDeviceInfo();
  c.value("variant", nameOf(i.resolution));
  c.value("rab", nameOf(i.resistance));
  c.value("taps", i.maxWiperCode + 1);
  c.value("default", i.defaultWiperCode, named("wiper after power on"));
  c.value("step_mohm", static_cast<uint32_t>(i.nominalStepOhms * 1000 + 0.5F), named("one step, nominal", 3, "ohm"));
  c.value("max_ua", static_cast<uint32_t>(i.maxTerminalCurrentMilliAmps * 1000 + 0.5F), named("most current of a terminal", 3, "mA"));
  return {};
}

// ---------------------------------------------------------------- output
Result config(Call& c) {
  RegisterSnapshot r;
  const Result read = answer(chip().readSnapshot(r));
  c.value("wiper", read, r.wiper);
  showHex(c, read, "tcon", r.tcon);
  return read;
}
Result read(Call& c) {
  RegisterSnapshot r;
  const Result read = answer(chip().readSnapshot(r));
  showWiper(c, read, r.wiper);
  showTcon(c, read, r.tcon);
  return read;
}
Result wiper(Call& c) {
  uint8_t code = 0;
  const Result r = answer(chip().readWiper(code));
  showWiper(c, r, code);
  return r;
}
Result tcon(Call& c) {
  uint8_t value = 0;
  const Result r = answer(chip().readTcon(value));
  showTcon(c, r, value);
  return r;
}
Result moveWiper(Call& c, uint8_t code) {
  return changed(c, [=](RegisterSnapshot& r) { r.wiper = code; }, [=] { return chip().writeWiper(code); });
}
Result setWiper(Call& c) { return moveWiper(c, static_cast<uint8_t>(c.integer(0))); }
Result setPlace(Call& c) {
  const uint8_t places[] = {0, chip().getDeviceInfo().defaultWiperCode, maxCode()};
  return moveWiper(c, places[c.choice(0)]);
}
Result setFraction(Call& c) {
  const float fraction = static_cast<float>(c.integer(0)) / 10000;
  const uint8_t code = Driver::codeFromFraction(fraction, chip().getDeviceInfo().resolution);
  return changed(c, [=](RegisterSnapshot& r) { r.wiper = code; }, [=] { return chip().writeWiperFraction(fraction); });
}
Result increment(Call& c) {
  const uint8_t steps = static_cast<uint8_t>(c.integer(0));
  return changed(c, [=](RegisterSnapshot& r) { step(r, steps); }, [=] { return chip().incrementWiper(steps); });
}
Result decrement(Call& c) {
  const uint8_t steps = static_cast<uint8_t>(c.integer(0));
  return changed(c, [=](RegisterSnapshot& r) { step(r, -steps); }, [=] { return chip().decrementWiper(steps); });
}
Result setTcon(Call& c) {
  const uint8_t value = static_cast<uint8_t>(c.integer(0));
  return changed(c, [=](RegisterSnapshot& r) { r.tcon = value | cmd::TCON_RESERVED_MASK; }, [=] { return chip().writeTcon(value); });
}
void setBit(RegisterSnapshot& r, uint8_t bit, bool on) { r.tcon = static_cast<uint8_t>(on ? r.tcon | bit : r.tcon & ~bit); }
Result setTerminal(Call& c) {
  const size_t place = c.choice(0);
  const bool on = c.isOn(1);
  return changed(c, [=](RegisterSnapshot& r) { setBit(r, TERMINAL_BITS[place], on); }, [=] { return chip().setTerminalEnabled(TERMINALS[place], on); });
}
Result setShutdown(Call& c) {
  const bool on = c.isOn(0);
  return changed(c, [=](RegisterSnapshot& r) { setBit(r, cmd::TCON_R0HW, !on); }, [=] { return chip().setSoftwareShutdown(on); });
}
constexpr uint8_t MODE_TCONS[] = {cmd::TCON_POTENTIOMETER, cmd::TCON_RHEOSTAT_B_TO_W, cmd::TCON_RHEOSTAT_A_TO_W, cmd::TCON_WIPER_FLOATING, cmd::TCON_SHUTDOWN};
Result setMode(Call& c) {
  const size_t place = c.choice(0);
  return changed(c, [=](RegisterSnapshot& r) { r.tcon = MODE_TCONS[place]; }, [=] { return chip().setTerminalMode(MODE_VALUES[place]); });
}
Result defaults(Call& c) {
  const auto change = [](RegisterSnapshot& r) { r = {chip().getDeviceInfo().defaultWiperCode, cmd::TCON_DEFAULT}; };
  return changed(c, change, [] { return chip().restorePowerOnDefaults(); });
}
Result setBoth(Call& c) {
  const RegisterSnapshot to{static_cast<uint8_t>(c.integer(0)), static_cast<uint8_t>(c.integer(1) | cmd::TCON_RESERVED_MASK)};
  const Status s = moveTo(to);
  c.verified(s.ok());
  return answer(s);
}
/// Works in every state, because the runner uses it to end a load. It only opens: no old value is written again. Without a started
/// driver it goes to the chip of the last good init. If there was none, the device must first answer like this chip.
Result off(Call& c) {
  uint8_t found = 0;
  Status s;
  if (chip().isInitialized()) {
    s = chip().writeTcon(OPEN);
    if (s.ok()) s = chip().readTcon(found);
  } else {
    const uint8_t write[] = {cmd::makeCommand(cmd::REG_TCON0, cmd::Command::WriteData), OPEN};
    const uint8_t ask = cmd::makeCommand(cmd::REG_TCON0, cmd::Command::ReadData);
    const uint8_t address = app->started ? app->started : app->board.address;
    c.hexValue("addr", address, 2);
    const auto look = [&] {
      uint8_t rx[cmd::READ_RESPONSE_LEN] = {};
      s = mcp45hvx1_bus::answer(app->bus.transfer(address, &ask, 1, rx, sizeof rx, TRANSFER_MS));
      found = rx[cmd::READ_LSB_INDEX];
      if (s.ok() && (rx[cmd::READ_MSB_INDEX] || (found & cmd::TCON_RESERVED_MASK) != cmd::TCON_RESERVED_MASK)) s = wrong("This is no MCP45HVX1", found);
    };
    if (!app->started) look();
    if (s.ok()) s = mcp45hvx1_bus::answer(app->bus.write(address, write, sizeof write, TRANSFER_MS));
    if (s.ok()) look();
  }
  if (s.ok() && found != OPEN) s = wrong("The terminals are not open", found);
  c.verified(s.ok());
  return answer(s);
}

// ---------------------------------------------------------------- chip
Result init(Call&) {
  mcp::Config config;
  mcp45hvx1_bus::connect(config, app->bus);
  config.i2cTimeoutMs = TRANSFER_MS;
  config.nowMs = [](void*) { return app->board.port.now(); };
  config.i2cAddress = app->address;
  config.resolution = app->resolution;
  config.resistance = app->resistance;
  config.allowGeneralCall = true;  // the rows with "gc" ask before they use it
  const Status s = chip().begin(config);
  if (s.ok()) app->started = app->address;
  return answer(s);
}
Result startChip(Call& c) {
  const Status s = mcp45hvx1_bus::reset(&app->bus);
  return s.ok() ? init(c) : answer(s);
}
Result recover(Call&) { return answer(chip().recover()); }
Result invalidate(Call&) { return answer(chip().invalidateDeviceState()); }

Result showSelected(Call& c, const char* key, const char* selected, const char* used) {
  c.value(key, selected, named("for the next init"));
  c.value("used", chip().isInitialized() ? used : "none");
  return {};
}
Result showVariant(Call& c) { return showSelected(c, "variant", nameOf(app->resolution), nameOf(chip().getDeviceInfo().resolution)); }
Result selectVariant(Call& c) {
  app->resolution = c.choice(0) % 2 ? mcp::Resolution::Bits8 : mcp::Resolution::Bits7;
  return showVariant(c);
}
Result showResistance(Call& c) { return showSelected(c, "rab", nameOf(app->resistance), nameOf(chip().getDeviceInfo().resistance)); }
Result selectResistance(Call& c) {
  app->resistance = RESISTANCE_OPTIONS[c.choice(0)];
  return showResistance(c);
}

// ---------------------------------------------------------------- registers
Result showRegister(Call& c) {
  uint8_t value = 0;
  const Result r = answer(chip().readRegister(static_cast<uint8_t>(c.integer(0)), value));
  showHex(c, r, "value", value);
  return r;
}
Result showRepeated(Call& c) {
  uint8_t values[cmd::MAX_READS] = {};
  const size_t count = static_cast<size_t>(c.integer(1));
  const Result r = answer(chip().readContinuous(static_cast<uint8_t>(c.integer(0)), values, count));
  r.ok() ? c.bytes("values", values, count) : c.notRead("values", r);
  return r;
}
Result showLast(Call& c) {
  uint8_t value = 0;
  const Result r = answer(chip().readLastAddress(value));
  showHex(c, r, "value", value);
  return r;
}
Result writeRegister(Call& c) {
  const uint8_t reg = static_cast<uint8_t>(c.integer(0)), value = static_cast<uint8_t>(c.integer(1));
  const auto change = [=](RegisterSnapshot& r) { reg == cmd::REG_TCON0 ? r.tcon = value | cmd::TCON_RESERVED_MASK : r.wiper = value; };
  return changed(c, change, [=] { return chip().writeRegister(reg, value); });
}
/// The bytes are those of the data sheet: 00 and a value, 04, 08, 40 and a value.
Result send(Call& c) {
  uint8_t bytes[cmd::MAX_COMMAND_CHUNK];
  mcp::RegisterCommand commands[cmd::MAX_COMMAND_CHUNK];
  const size_t size = c.hex(0, bytes, sizeof bytes);
  size_t count = 0;
  for (size_t i = 0; i < size; ++i) {
    mcp::RegisterCommand& one = commands[count];
    one.command = static_cast<cmd::Command>(bytes[i] >> 2 & 3);
    one.reg = bytes[i] >> 4;
    const bool hasValue = one.command == cmd::Command::WriteData;
    if (bytes[i] & 3 || (hasValue && i + 1 == size)) return answer(Status::Error(Err::INVALID_PARAM, "No whole command at this byte", static_cast<int32_t>(i)));
    if (hasValue) one.value = bytes[++i];
    ++count;
  }
  const auto change = [&](RegisterSnapshot& r) {
    for (size_t i = 0; i < count; ++i) {
      const mcp::RegisterCommand& one = commands[i];
      if (one.command != cmd::Command::WriteData) step(r, one.command == cmd::Command::Increment ? 1 : -1);
      else if (one.reg == cmd::REG_TCON0) r.tcon = one.value | cmd::TCON_RESERVED_MASK;
      else r.wiper = one.value;
    }
  };
  return changed(c, change, [&] { return chip().sendCommands(commands, count); });
}

// ---------------------------------------------------------------- bus
Result scan(Call& c) {
  c.startJob(60000);
  Result first;
  uint32_t found = 0;
  for (uint8_t address = 0x08; address <= 0x77 && c.keepGoing(); ++address) {
    const I2cResult r = app->bus.probe(address, TRANSFER_MS);
    if (r.ok()) c.hexValue("addr", address, 2, plain()), ++found;
    else if (r.cause != I2cCause::Nack && first.ok()) first = answer(mcp45hvx1_bus::answer(r));
  }
  if (first.ok()) c.atEnd("found", found);
  return first;
}
/// Shows the variant that was selected, because the chip has no identity.
Result probe(Call& c) {
  const Result r = answer(chip().probe());
  if (!r.ok()) return r;
  const mcp::DeviceInfo i = chip().getDeviceInfo();
  c.hexValue("addr", i.i2cAddress, 2, named("answers at"));
  c.value("variant", nameOf(i.resolution), named("used as"));
  c.value("identity", "none");
  return r;
}
Result probeAddress(Call& c) {
  const uint8_t address = static_cast<uint8_t>(c.integer(0));
  const Result r = answer(mcp45hvx1_bus::answer(app->bus.probe(address, TRANSFER_MS)));
  if (r.ok()) c.hexValue("addr", address, 2, named("answers at"));
  return r;
}
Result showAddress(Call& c) {
  c.hexValue("addr", app->address, 2, named("for the next init"));
  if (chip().isInitialized()) c.hexValue("used", chip().getConfig().i2cAddress, 2);
  else c.value("used", "none");
  return {};
}
Result selectAddress(Call& c) {
  app->address = static_cast<uint8_t>(c.integer(0));
  return showAddress(c);
}
Result callWiper(Call& c) {
  const uint8_t code = static_cast<uint8_t>(c.integer(0));
  return changed(c, [=](RegisterSnapshot& r) { r.wiper = code; }, [=] { return chip().generalCallWriteWiper(code); });
}
Result callTcon(Call& c) {
  const uint8_t value = static_cast<uint8_t>(c.integer(0));
  return changed(c, [=](RegisterSnapshot& r) { r.tcon = value | cmd::TCON_RESERVED_MASK; }, [=] { return chip().generalCallWriteTcon(value); });
}
Result callIncrement(Call& c) {
  return changed(c, [](RegisterSnapshot& r) { step(r, 1); }, [] { return chip().generalCallIncrementWiper(); });
}
Result callDecrement(Call& c) {
  return changed(c, [](RegisterSnapshot& r) { step(r, -1); }, [] { return chip().generalCallDecrementWiper(); });
}
Result busRecover(Call& c) {
  const Status s = chip().isInitialized() ? chip().resetI2cState() : mcp45hvx1_bus::reset(&app->bus);
  c.effect(s.ok() ? Effect::Changed : Effect::Unknown);
  c.verified(s.ok());
  return answer(s);
}

// ---------------------------------------------------------------- tests

Status checkProbe(const RegisterSnapshot&) {
  const uint32_t before = chip().totalSuccess() + chip().totalFailures();
  const Status s = chip().probe();
  return s.ok() && chip().totalSuccess() + chip().totalFailures() != before ? wrong("probe() has changed the health counters") : s;
}
Status checkRepeated(const RegisterSnapshot& now) {
  for (const uint8_t reg : {cmd::REG_WIPER0, cmd::REG_TCON0}) {
    const uint8_t wanted = reg == cmd::REG_WIPER0 ? now.wiper : now.tcon;
    uint8_t values[5] = {};
    Status s = chip().readContinuous(reg, values, 4);
    if (s.ok()) s = chip().readLastAddress(values[4]);
    if (!s.ok()) return s;
    for (const uint8_t value : values) {
      if (value != wanted) return wrong("Two reads give two values", value);
    }
  }
  return Status::Ok();
}
Status checkDecoding(const RegisterSnapshot& now) {
  float fraction = 0;
  bool isShutdown = false, isOn = false;
  mcp::TerminalMode mode = mcp::TerminalMode::Custom;
  Status s = chip().readWiperFraction(fraction);
  if (s.ok() && Driver::codeFromFraction(fraction, chip().getDeviceInfo().resolution) != now.wiper) return wrong("Position and code do not belong together");
  if (s.ok()) s = chip().getSoftwareShutdown(isShutdown);
  if (s.ok() && isShutdown != !(now.tcon & cmd::TCON_R0HW)) return wrong("The shutdown bit is decoded wrong", now.tcon);
  if (s.ok()) s = chip().getTerminalMode(mode);
  if (s.ok() && mode != Driver::decodeTcon(now.tcon).mode) return wrong("The mode is decoded wrong", now.tcon);
  for (size_t i = 0; i < std::size(TERMINALS) && s.ok(); ++i) {
    s = chip().getTerminalEnabled(TERMINALS[i], isOn);
    if (s.ok() && isOn != static_cast<bool>(now.tcon & TERMINAL_BITS[i])) return wrong("A terminal is decoded wrong", now.tcon);
  }
  return s;
}
/// Every job of the driver ends here, so no other row finds the driver busy.
Status finish(Status s) {
  if (s.ok()) s = Status::InProgress();
  while (s.inProgress()) s = chip().pollJob(app->board.port.now(), 1);
  return s;
}
Status checkReadJobs(const RegisterSnapshot& now) {
  for (const auto start : {&Driver::startReadSnapshotJob, &Driver::startRecoverJob}) {
    Status s = finish((chip().*start)());
    if (s.ok()) s = compare(now, chip().getJobSnapshot().registers);
    if (!s.ok()) return s;
  }
  return chip().recover();
}

Status openAll(const RegisterSnapshot& now) { return leads(chip().writeTcon(OPEN), {now.wiper, OPEN}); }
// All but the last of these run with open terminals, and every write is read back before the next one.
Status checkPlaces(const RegisterSnapshot&) {
  Status s;
  for (const uint8_t code : {uint8_t{0}, uint8_t{0x55}, chip().getDeviceInfo().defaultWiperCode, maxCode()}) {
    if (s.ok()) s = leads(chip().writeWiper(code), {code, OPEN});
  }
  return s;
}
/// The wiper stands at its end. There the steps of an MCP45HV31 stop at 7Fh, an MCP45HV51 goes on.
Status checkSteps(const RegisterSnapshot&) {
  const uint8_t max = maxCode();
  Status s = leads(chip().incrementWiper(3), {max, OPEN});
  if (s.ok()) s = leads(chip().decrementWiper(66), {static_cast<uint8_t>(max - 66), OPEN});  // two transfers
  if (s.ok()) s = leads(chip().incrementWiper(1), {static_cast<uint8_t>(max - 65), OPEN});
  if (s.ok()) s = leads(chip().writeWiperFraction(0), {0, OPEN});
  return s.ok() ? leads(chip().decrementWiper(2), {0, OPEN}) : s;
}
Status checkCommands(const RegisterSnapshot&) {
  const mcp::RegisterCommand commands[] = {{cmd::Command::Increment, cmd::REG_WIPER0, 0},
                                           {cmd::Command::WriteData, cmd::REG_TCON0, OPEN},
                                           {cmd::Command::WriteData, cmd::REG_WIPER0, 0x2A},
                                           {cmd::Command::Decrement, cmd::REG_WIPER0, 0}};
  return leads(chip().sendCommands(commands, std::size(commands)), {0x29, OPEN});
}
Status checkWriteJobs(const RegisterSnapshot&) {
  Status s = leads(finish(chip().startSetWiperJob(0x31)), {0x31, OPEN});
  if (s.ok()) s = leads(finish(chip().startIncrementWiperJob(70)), {0x31 + 70, OPEN});
  if (s.ok()) s = leads(finish(chip().startDecrementWiperJob(3)), {0x31 + 67, OPEN});
  return s.ok() ? leads(finish(chip().startSetTerminalJob(mcp::Terminal::A, false)), {0x31 + 67, OPEN}) : s;
}
/// From here on terminals are connected, with the wiper at its old place.
Status checkTerminals(const RegisterSnapshot& old) {
  Status s = leads(chip().writeWiper(old.wiper), {old.wiper, OPEN});
  for (size_t i = 0; i < std::size(TERMINALS); ++i) {
    const uint8_t one = OPEN | TERMINAL_BITS[i];
    if (s.ok()) s = leads(chip().setTerminalEnabled(TERMINALS[i], true), {old.wiper, one});
    if (s.ok()) s = leads(finish(chip().startSetTerminalJob(TERMINALS[i], false)), {old.wiper, OPEN});
  }
  for (size_t i = 0; i < std::size(MODE_VALUES); ++i) {
    if (s.ok()) s = leads(chip().setTerminalMode(MODE_VALUES[i]), {old.wiper, MODE_TCONS[i]});
  }
  return s.ok() ? leads(chip().setSoftwareShutdown(false), {old.wiper, cmd::TCON_DEFAULT}) : s;
}

struct Check {
  const char* name;
  Status (*run)(const RegisterSnapshot& before);
};
constexpr Check READ_CHECKS[] = {{"probe", checkProbe}, {"repeated", checkRepeated}, {"decoding", checkDecoding}, {"jobs", checkReadJobs}};
constexpr Check WRITE_CHECKS[] = {{"places", checkPlaces}, {"steps", checkSteps}, {"commands", checkCommands}, {"write-jobs", checkWriteJobs},
                                  {"terminals", checkTerminals}};
/// Ends with the first error, so nothing more is written after it.
template <size_t N>
Status runChecks(Call& c, const Check (&checks)[N], const RegisterSnapshot& before) {
  for (const Check& check : checks) {
    if (!c.keepGoing()) break;
    const Status s = check.run(before);
    if (!s.ok()) {
      c.atEnd("at", check.name);
      return s;
    }
    c.value("passed", check.name, plain());
  }
  return Status::Ok();
}
Result selftest(Call& c) {
  c.startJob(10000);
  RegisterSnapshot before;
  const Status s = readOld(c, before);
  return answer(s.ok() ? runChecks(c, READ_CHECKS, before) : s);
}
void putBack(Call& c, const RegisterSnapshot& before) {
  const Status first = moveTo(before);
  Status s = first;
  for (int again = 0; again < 2 && !s.ok(); ++again) s = moveTo(before);
  c.cleanup(answer(first));
  c.restored(s.ok());
}
Result selftestOutput(Call& c) {
  c.startJob(20000);
  RegisterSnapshot before;
  Status s = readOld(c, before);
  if (!s.ok() || !c.keepGoing()) return answer(s);
  s = openAll(before);
  if (s.ok()) s = runChecks(c, WRITE_CHECKS, before);
  putBack(c, before);
  return answer(s);
}
/// Each sample must be equal to the first read, so a restart of the chip shows too.
Result stress(Call& c) {
  const uint32_t count = static_cast<uint32_t>(c.integer(0));
  c.startSamples(count * 2 * TRANSFER_MS + 1000);
  RegisterSnapshot first;
  const Status s = readOld(c, first);
  if (!s.ok()) return answer(s);
  Samples samples("wiper");
  for (uint32_t i = 0; i < count && c.keepGoing(); ++i) {
    c.sample(samples, answer(expect(first)), first.wiper);
    if (samples.count() == 100) c.row(samples);
  }
  c.row(samples);
  return {};
}
/// Each sample first looks for the values of the one before, so a restart of the chip shows at any time. The terminals stay open.
/// The first error is the last sample.
Result stressMix(Call& c) {
  const uint32_t count = static_cast<uint32_t>(c.integer(0));
  c.startSamples(count * 5 * TRANSFER_MS + 2000);
  RegisterSnapshot before;
  Status s = readOld(c, before);
  if (!s.ok() || !c.keepGoing()) return answer(s);
  s = openAll(before);
  RegisterSnapshot last{before.wiper, OPEN};
  Samples samples("wiper");
  for (uint32_t i = 0; i < count && s.ok() && c.keepGoing(); ++i) {
    const RegisterSnapshot next{static_cast<uint8_t>((last.wiper + 37) & maxCode()), OPEN};
    const mcp::RegisterCommand commands[] = {{cmd::Command::WriteData, cmd::REG_TCON0, next.tcon}, {cmd::Command::WriteData, cmd::REG_WIPER0, next.wiper}};
    s = expect(last);
    if (s.ok()) s = leads(chip().sendCommands(commands, std::size(commands)), next);
    c.sample(samples, answer(s), next.wiper);
    if (samples.count() == 100) c.row(samples);
    last = next;
  }
  c.row(samples);
  putBack(c, before);
  return answer(s);
}

// ---------------------------------------------------------------- table
constexpr const char* OUTPUT = "the output of the chip changes, and with it what is connected to A, W and B";
constexpr const char* EVERYONE = "every device that knows the general call takes it, and some MCP45HVX1 take other values too (errata DS80000649B)";

constexpr Row TABLE[] = {
    HELP, VERSION.alias("ver"), STATUS(showState), RESULT, CANCEL, COLOR,

    Row("read", "", Class::Read, "output", "Wiper with position and nominal ohms, terminals", read).alias("rregs,dump"),
    Row("wiper", "", Class::Read, "output", "Read the wiper", wiper).alias("readwiper"),
    Row("wiper", "<code:0..255>", Class::Load, "output", "Move the wiper, 0 is at B. MCP45HV31: 0..127", setWiper).change(OUTPUT).example("wiper 100 confirm"),
    Row("wiper", "<zero|mid|max>", Class::Load, "output", "Move the wiper to B, to the middle, to A", setPlace).change(OUTPUT).example("wiper mid confirm"),
    Row("frac", "<0.0000..1.0000>", Class::Load, "output", "Move the wiper, 0 is at B, 1 at A", setFraction).alias("pos").change(OUTPUT).example("frac 0.25 confirm"),
    Row("inc", "<steps:1..255>", Class::Load, "output", "Move the wiper towards A, it stops there", increment).change(OUTPUT).example("inc 4 confirm"),
    Row("dec", "<steps:1..255>", Class::Load, "output", "Move the wiper towards B, it stops there", decrement).change(OUTPUT).example("dec 4 confirm"),
    Row("tcon", "", Class::Read, "output", "Read what connects the terminals", tcon).alias("readtcon"),
    Row("tcon", "<value:0..255>", Class::Load, "output", "8: no shutdown, 4: A, 2: W, 1: B", setTcon).change(OUTPUT).example("tcon 0xFF confirm"),
    Row("term", "<a|w|b> <on|off>", Class::Load, "output", "Connect or open one terminal", setTerminal).alias("terminal").change(OUTPUT).example("term a off confirm"),
    Row("mode", "<pot|bw|aw|float|shutdown>", Class::Load, "output", "All on, only B-W, only A-W, W open, shutdown", setMode).change(OUTPUT).example("mode pot confirm"),
    Row("shutdown", "<on|off>", Class::Load, "output", "On: A open and W at B, by TCON", setShutdown).alias("software-shutdown").change(OUTPUT).example("shutdown off confirm"),
    Row("defaults", "", Class::Load, "output", "Wiper to the middle, then all terminals on", defaults).change(OUTPUT),
    Row("set", "<wiper:0..255> <tcon:0..255>", Class::Load, "output", "Open all, move the wiper, then TCON", setBoth).change(OUTPUT).example("set 127 0xFF confirm"),
    Row("off", "", Class::Setting, "output", "Open A, W and B, works in every state", off).off(),

    Row("init", "", Class::Setting, "chip", "Start the driver with addr, variant, rab. Only reads", init).alias("begin"),
    Row("config", "", Class::Read, "chip", "Read both registers", config).alias("cfg"),
    Row("settings", "", Class::Cached, "chip", "What the driver remembers, the chip may differ", settings).alias("detail"),
    Row("info", "", Class::Cached, "chip", "Places, resistance and limits of the part in use", info),
    Row("variant", "", Class::Cached, "chip", "Selected part and the one in use", showVariant).alias("res"),
    Row("variant", "<hv31|hv51|7|8>", Class::Cached, "chip", "Select the part for init", selectVariant).example("variant hv51"),
    Row("rab", "", Class::Cached, "chip", "Selected resistance and the one in use", showResistance),
    Row("rab", "<5k|10k|50k|100k>", Class::Cached, "chip", "Select the resistance for init", selectResistance).example("rab 10k"),
    Row("recover", "", Class::Read, "chip", "Read both registers, the driver trusts them again", recover),
    Row("invalidate", "", Class::Setting, "chip", "Tell the driver that the chip may have restarted", invalidate),
    Row("health", "", Class::Cached, "chip", "Counters and last errors of the driver", health).alias("drv,state"),

    Row("reg", "<reg:0..4>", Class::Read, "registers", "0: wiper, 4: TCON, no others", showRegister).alias("rreg").example("reg 4"),
    Row("reg", "<reg:0..4> <count:1..32>", Class::Read, "registers", "Many reads in one transfer", showRepeated).example("reg 0 8"),
    Row("last", "", Class::Read, "registers", "Read the register that was used last", showLast),
    Row("wreg", "<reg:0..4> <value:0..255>", Class::Load, "registers", "Write one register", writeRegister).alias("wregs").change(OUTPUT).example("wreg 0 100 confirm"),
    Row("send", "<commands:hex 1..64>", Class::Load, "registers", "Many commands in one transfer", send).change(OUTPUT).example("send 00640440ff confirm"),

    Row("scan", "", Class::Read, "bus", "Look for devices", scan),
    Row("probe", "", Class::Read, "bus", "Does the chip answer? It has no identity", probe),
    Row("probe", "<addr:0x08..0x77>", Class::Read, "bus", "Does a device answer at this address?", probeAddress).example("probe 0x3C"),
    Row("addr", "", Class::Cached, "bus", "Selected address and the one in use", showAddress),
    Row("addr", "<addr:0x3C..0x3F>", Class::Cached, "bus", "Select the address for init", selectAddress).example("addr 0x3C"),
    Row("gc wiper", "<code:0..255>", Class::Bus, "bus", "General call: move the wiper", callWiper).change(EVERYONE).example("gc wiper 100 confirm"),
    Row("gc tcon", "<value:0..255>", Class::Bus, "bus", "General call: write TCON", callTcon).change(EVERYONE).example("gc tcon 0xFF confirm"),
    Row("gc inc", "", Class::Bus, "bus", "General call: one step towards A", callIncrement).change(EVERYONE),
    Row("gc dec", "", Class::Bus, "bus", "General call: one step towards B", callDecrement).change(EVERYONE),
    Row("busrecover", "", Class::Bus, "bus", "Free a stuck bus", busRecover).alias("iface_reset").change("clocks go out that end the transfer of any device"),

    Row("stress", "<count:1..100000>", Class::Read, "tests", "Many reads, one row for 100", stress).example("stress 1000"),
    Row("stress mix", "<count:1..100000>", Class::Load, "tests", "Many writes of both registers, all terminals open", stressMix).alias("stress_mix").change(OUTPUT).example("stress mix 100 confirm"),
    Row("selftest", "", Class::Read, "tests", "All calls that read", selftest),
    Row("selftest", "output", Class::Load, "tests", "All calls that write, then the old values", selftestOutput).change(OUTPUT),
};
static_assert(firstBadRow(TABLE) == -1);

const char* cleanOf(std::string_view gitStatus) { return gitStatus == "clean" ? "yes" : gitStatus == "dirty" ? "no" : "unknown"; }

}  // namespace

// ---------------------------------------------------------------- the program around it
I2cResult Mcp45hvx1Console::ReportedBus::transfer(uint8_t address, const uint8_t* tx, size_t txSize, uint8_t* rx, size_t rxSize, uint32_t limitMs) {
  const I2cResult r = owner_.board.bus.transfer(address, tx, txSize, rx, rxSize, limitMs);
  owner_.console.effect(rxSize || r.noEffect() ? Effect::None : r.ok() ? Effect::Changed : Effect::Unknown);
  return r;
}

Mcp45hvx1Console::Mcp45hvx1Console(const Mcp45hvx1Board& mainBoard)
    : board(mainBoard),
      identity{"MCP45HVX1", mcp::VERSION, mainBoard.commit, cleanOf(mainBoard.gitStatus), "MCP45HVX1", "none"},
      console(mainBoard.port, identity, TABLE),
      bus(*this) {
  app = this;
}
void Mcp45hvx1Console::start() { console.start(startChip); }
const Row* Mcp45hvx1Console::table(size_t& rows) {
  rows = std::size(TABLE);
  return TABLE;
}
