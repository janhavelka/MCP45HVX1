"""Tests an MCP45HV31 or MCP45HV51 on a board over its console. Usage: python tools/run_mcp45hvx1_hil.py --help

The board runs examples/01_basic_bringup_cli or examples/esp_idf/basic. docs/MCP45HVX1_HARDWARE_VALIDATION.md says what to wire
and how to start. Only a case with --allow-load changes the output. A wiper moves only while A, W and B are open, and they are
connected only after the chip has shown that the wiper is at its old place.
"""
import sys

from testkit import BASE, main, row

OPEN = "0xf8"                                           # A, W and B open, no shutdown
ONE = dict(a="0xfc", w="0xfa", b="0xf9")                # one terminal connected
MODES = dict(pot="0xff", bw="0xfb", aw="0xfe", float="0xfd", shutdown="0xf7")      # Register 4-1


# ---------------------------------------------------------------- steps
def ask(command, code="OK", effect="none", more=None, **fields):
    return dict(command=command, expect=dict(code=code, effect=effect, fields=fields), **more or {})


def put(command, **after):
    """A command that changes the chip, and the settings that must then differ."""
    return dict(command=command, expect=dict(effect="changed"), after=after)


def refused(code, *commands):
    return [ask(command, code) for command in commands]


OFF = put("off", tcon=OPEN)
SAME = dict(wait_ms=0, after={})                        # all settings are as before
READY = ask("status", state="READY", unproven="no", job="none")


# ---------------------------------------------------------------- judges: None if good, else what is wrong
def wiper_fits(taps, ohm):
    """Code, position and the nominal resistances belong together (Equations 5-1 and 5-2)."""
    def judge(answer, saved):
        code, last = int(answer["wiper"]), taps - 1
        good = dict(frac=code * 10000 / last, bw_ohm=code * ohm / last, aw_ohm=(last - code) * ohm / last)
        wrong = [f"{name}={answer[name]}, {value:.1f} wanted" for name, value in good.items() if abs(int(answer[name]) - value) > 1]
        return ", ".join(wrong) or None if code <= last else f"wiper={code}, the chip has {taps} places"
    return judge


def terminals_fit(answer, saved):
    """Mode and terminals are what the bits of TCON say. Bit 3 at 0 is the shutdown, then the others do not count (4.3.1.2)."""
    tcon = int(answer["tcon"], 16)
    mode = {int(value, 16): name for name, value in MODES.items()}.get(tcon | (0 if tcon & 8 else 7), "open" if answer["tcon"] == OPEN else "custom")
    good = dict(mode=mode, **{name: "on" if tcon & bit else "off" for name, bit in dict(a=4, w=2, b=1).items()})
    wrong = [f"{name}={answer[name]}, {value} wanted for {answer['tcon']}" for name, value in good.items() if answer[name] != value]
    return ", ".join(wrong) or (None if tcon >= 0xF0 else "the upper bits of TCON are always 1")


def repeated(field, name="value", count=1):
    """Every byte is the present value of this register."""
    def judge(answer, saved):
        wanted = f"{int(saved['at'][field], 0):02x}" * count
        return None if answer[name].removeprefix("0x") == wanted else f"{name}={answer[name]}, {wanted} wanted"
    return judge


def put_back_at_once(answer, saved):
    """A test that puts the old values back only at its second try has lost a transfer."""
    return answer.get("cleanup")


# ---------------------------------------------------------------- the plan
def plan(bench):
    address, variant, others = bench["probe"]["addr"], bench["probe"]["variant"], [x["addr"] for x in bench["other_devices"]]
    everybody = sorted([address, *others])
    empty = next((a for a in ("0x3f", "0x3e", "0x3d", "0x3c") if a not in everybody), None)
    taps = 128 if variant == "hv31" else 256
    last, middle = taps - 1, taps // 2 - 1                                      # Table 4-1
    fits = wiper_fits(taps, 10000)

    LOOK = ask("config", more=dict(save="at"))          # what the judges of the next steps compare with
    PROBE = ask("probe", identity="none", **bench["probe"])
    READ = ask("read", more=dict(after={}, judge=lambda answer, saved: fits(answer, saved) or terminals_fit(answer, saved)))
    SCAN = dict(command="scan", job=True, limit_ms=60000, expect=dict(fields=dict(
        found=str(len(everybody)), **{f"addr.{i}" if others else "addr": a for i, a in enumerate(everybody)})))
    WIPER, TCON = ask("wiper", more=dict(after={}, judge=fits)), ask("tcon", more=dict(after={}, judge=terminals_fit))

    def move(command, code):
        return [put(command, wiper=str(code)), WIPER]

    def connect(command, tcon):
        return [put(command, tcon=tcon), TCON]

    def stress(count, **more):
        return dict(command=f"stress {count}", job=True, limit_ms=count * 100 + 20000, expect=dict(fields=dict(ok=str(count), failed="0")), **more)

    def stress_mix(count):
        return dict(command=f"stress mix {count} confirm", job=True, limit_ms=count * 250 + 20000,
                    expect=dict(effect="changed", fields=dict(ok=str(count), failed="0", restored="yes")), judge=put_back_at_once, after={})

    def passed(*names):
        return {f"passed.{i}": name for i, name in enumerate(names)}

    not_tested = [("color", "only changes the text for people"),
                  ("V+ and V-", "the chip answers without them, so the bus cannot show that they are missing. Measure them"),
                  ("voltage and resistance at A, W and B", "need a meter, the chip only shows its registers"),
                  ("SHDN and WLAT", "are not wired to the ESP32, and no register shows them"),
                  ("command defaults", "connects A, W and B with the wiper in the middle, the plan only connects them at the old place. test/test_console tests it"),
                  ("restart of the chip", "needs a switched supply. The soak case finds one that happens"),
                  ("traffic for other devices", "whether this chip takes it (errata DS80000649B) needs a second device and its commands"),
                  ("the other part and the other addresses", "a run tests the chip of the bench file")]
    not_restorable = ["The register that the command last reads, and the counters of the driver."]
    if not empty:
        not_tested.append(("start without a chip", "all four addresses are in use"))
    if others:
        not_restorable.append("A General Call also moves the wiper and sets the terminals of every other MCP45HVX1, and nobody puts them back.")
    return dict(
        library="MCP45HVX1", chip="MCP45HVX1", start_writes="none",
        commands=BASE + [
            row("read", "-", "read"),
            row("wiper", "-", "read"),
            row("wiper", "<code:0..255>", "load"),
            row("wiper", "<zero|mid|max>", "load"),
            row("frac", "<0.0000..1.0000>", "load"),
            row("inc", "<steps:1..255>", "load"),
            row("dec", "<steps:1..255>", "load"),
            row("tcon", "-", "read"),
            row("tcon", "<value:0..255>", "load"),
            row("term", "<a|w|b> <on|off>", "load"),
            row("mode", "<pot|bw|aw|float|shutdown>", "load"),
            row("shutdown", "<on|off>", "load"),
            row("set", "<wiper:0..255> <tcon:0..255>", "load"),
            row("off", "-", "setting"),
            row("init", "-", "setting"),
            row("config", "-", "read"),
            row("settings"),
            row("info"),
            row("variant"),
            row("variant", "<hv31|hv51|7|8>"),
            row("rab"),
            row("rab", "<5k|10k|50k|100k>"),
            row("recover", "-", "read"),
            row("invalidate", "-", "setting"),
            row("health"),
            row("reg", "<reg:0..4>", "read"),
            row("reg", "<reg:0..4> <count:1..32>", "read"),
            row("last", "-", "read"),
            row("wreg", "<reg:0..4> <value:0..255>", "load"),
            row("send", "<commands:hex 1..64>", "load"),
            row("scan", "-", "read"),
            row("probe", "<addr:0x08..0x77>", "read"),
            row("addr"),
            row("addr", "<addr:0x3C..0x3F>"),
            row("gc wiper", "<code:0..255>", "bus"),
            row("gc tcon", "<value:0..255>", "bus"),
            row("gc inc", "-", "bus"),
            row("gc dec", "-", "bus"),
            row("busrecover", "-", "bus"),
            row("stress", "<count:1..100000>", "read"),
            row("stress mix", "<count:1..100000>", "load"),
            row("selftest", "-", "read"),
            row("selftest", "output", "load"),
        ],
        config=dict(
            read=["config"],
            set=dict(addr="addr {addr}", rab="rab {rab}", used="init",      # only in cases with these states
                     wiper="set {wiper} {tcon} confirm", tcon="set {wiper} {tcon} confirm")),       # opens, moves, reads back, then connects
        cases=[
            # ------------------------------------------------ only looks
            dict(id="start", kind="check", steps=[
                ask("recover"), READY,                                          # also after an older fault, or if somebody typed invalidate
                ask(f"addr {address}", addr=address, used=address), ask("addr", addr=address, used=address),
                ask(f"variant {variant}", variant=variant, used=variant), ask("variant", variant=variant, used=variant), ask("rab 10k", rab="10k", used="10k"), ask("rab", rab="10k", used="10k"),
                ask("info", variant=variant, rab="10k", taps=str(taps), default=str(middle), step_mohm=str(round(10000000 / last)), max_ua="12500"),      # Table 5-3
                ask("health", online="yes", failures="0"),
                ask("settings", more=dict(save="old")), ask("config", more=dict(same="old", free=["pointer"])),      # what recover has read is still there
                dict(command="help mode", expect=dict(fields={"class": "load", "confirm": "yes"})),
                ask("cancel", stopped="none")]),
            dict(id="bus", kind="check", steps=[
                ask("health", more=dict(save="health")),
                SCAN, PROBE, ask(f"probe {address}", addr=address),
                *([ask(f"probe {empty}", "I2C_NACK_ADDR")] if empty else []),
                dict(command="health", same="health")]),                        # none of them counts
            dict(id="read", kind="check", steps=[
                LOOK, READ, WIPER, TCON,
                *(ask(command, more=dict(judge=repeated(field, *how))) for n, field in ((0, "wiper"), (4, "tcon"))
                  for command, *how in ((f"reg {n}",), ("last",), (f"reg {n} 1", "values"), (f"reg {n} 32", "values", 32), ("last",))),
                ask("recover"), READY, ask("selftest", **passed("probe", "repeated", "decoding", "jobs")), stress(100), ask("config", more=dict(same="at"))]),
            dict(id="cancel", kind="check", steps=[
                dict(command="stress 100000", job=True, limit_ms=10020000, cancel_ms=1000, expect=dict(code="CANCELLED", fields=dict(failed="0"))),
                ask("result", name="stress"), READY]),
            # ------------------------------------------------ what the driver knows, and the chip that it talks to
            dict(id="driver", kind="check", state=["addr"], own=["addr", "used"], steps=[       # a failed init stops the driver, the restore starts it again
                step for command in ("recover", "init") for step in (
                    LOOK, ask("invalidate"), ask("status", unproven="yes"), ask("settings", wiper="unknown", tcon="unknown", pointer="unknown"),
                    ask(command), READY, ask("settings", more=dict(same="at", free=["pointer"])))]),
            dict(id="resistance", kind="check", state=["rab"], own=["rab", "used"], steps=[
                ask("rab 50k", rab="50k", used="10k"), ask("info", rab="10k"), ask("init", more=dict(after=dict(rab="50k", used="50k"))), ask("info", rab="50k", max_ua="6500"),
                ask("wiper", more=dict(judge=wiper_fits(taps, 50000)))]),
            dict(id="off", kind="check", steps=[OFF, READ, put("off"), READ]),
            *([dict(id="absent", kind="check", state=["addr"], own=["addr", "used"], steps=[
                ask(f"probe {empty}", "I2C_NACK_ADDR"),                         # never starts with a chip that the bench file does not name
                ask(f"addr {empty}", addr=empty, used=address), ask("init", "I2C_ERROR"), ask("status", state="UNINIT"), ask("addr", addr=empty, used="none"),
                *refused("NOT_INITIALIZED", "config", "read", "recover"), ask("off", effect="changed", addr=address),      # goes to the chip of the last good init
                ask(f"addr {address}", addr=address), ask("init", more=dict(after=dict(tcon=OPEN))), READY])] if empty else []),
            # ------------------------------------------------ the wiper moves, A, W and B are open
            dict(id="wiper", kind="check", steps=[
                OFF, *move("wiper 0 confirm", 0), *move("wiper 85 confirm", 85), *move("wiper 42 confirm", 42), *(step for bit in range(7) for step in move(f"wiper {1 << bit} confirm", 1 << bit)),
                *move(f"wiper {last} confirm", last), *move("wiper zero confirm", 0), *move("wiper mid confirm", middle), *move("wiper max confirm", last),
                *move("frac 0 confirm", 0), *move("frac 0.25 confirm", round(last / 4)), *move("frac 1 confirm", last), *move("frac 0.3333 confirm", round(last / 3)), READ]),
            dict(id="steps", kind="check", steps=[
                OFF, *move("wiper 10 confirm", 10), *move("inc 1 confirm", 11), *move("inc 70 confirm", 81), *move("dec 2 confirm", 79), *move("dec 66 confirm", 13),
                *move("inc 255 confirm", last), *move("inc 3 confirm", last), *move("dec 255 confirm", last - 255 if last > 255 else 0), *move("dec 3 confirm", 0)]),
            dict(id="registers", kind="check", steps=[
                OFF, *move("wreg 0 0x2A confirm", 42), ask("reg 0", value="0x2a"), ask("settings", wiper="42", pointer="0x00"),
                *move("send 04005504080840f8 confirm", 84), ask("reg 4", value=OPEN), *move("send 0015 confirm", 21), ask("reg 0 2", values="1515"),
                put("set 99 0xF8 confirm", wiper="99"), LOOK, READ]),
            # ------------------------------------------------ A, W and B are connected, the wiper stays
            dict(id="terminals", kind="check", steps=[
                OFF, *(step for name, tcon in ONE.items() for step in (*connect(f"term {name} on confirm", tcon), *connect(f"term {name} off confirm", OPEN))),
                *(step for name, tcon in MODES.items() for step in connect(f"mode {name} confirm", tcon)),
                *connect("shutdown off confirm", "0xff"), *connect("shutdown on confirm", "0xf7"), OFF, TCON,
                *connect("tcon 0x0A confirm", "0xfa"), *connect("wreg 4 0xFC confirm", "0xfc"), ask("reg 4", value="0xfc"), *connect("tcon 0xF8 confirm", OPEN),
                *connect("set {wiper} 0xFB confirm", "0xfb")]),
            dict(id="selftest", kind="check", steps=[
                dict(command="selftest output confirm", job=True, limit_ms=30000, judge=put_back_at_once, after={},
                     expect=dict(effect="changed", fields=dict(restored="yes", **passed("places", "steps", "commands", "write-jobs", "terminals"))))]),
            dict(id="cancel_mix", kind="check", steps=[
                dict(command="stress mix 100000 confirm", job=True, limit_ms=25020000, cancel_ms=1000, expect=dict(code="CANCELLED", effect="changed", fields=dict(failed="0", restored="yes")), judge=put_back_at_once, after={}),
                READY]),
            # ------------------------------------------------ every device on the bus
            dict(id="general_call", kind="check", steps=[
                SCAN,                                                           # nobody gets it that the bench file does not name
                OFF, *connect("gc tcon 0xF9 confirm", "0xf9"), *connect("gc tcon 0xF8 confirm", OPEN),
                *move("gc wiper 42 confirm", 42), *move("gc inc confirm", 43), *move("gc dec confirm", 42), *move("gc dec confirm", 41), READY]),
            dict(id="busrecover", kind="check", steps=[put("busrecover confirm"), READ, READY]),
            # ------------------------------------------------ commands that must do nothing
            dict(id="refused", kind="check", steps=[
                *refused("BAD_ARGUMENT", "reg 5", "reg 0 0", "reg 0 33", "probe 0x07", "addr 0x3B", "addr 0x40", "variant 9", "rab 20k", "stress 0", "stress 100001"),
                *refused("INVALID_PARAM", "reg 1", "reg 2"), *refused("UNKNOWN_COMMAND", "mid", "gc arm", "READ", "reset", "wreg08 1")]),
            dict(id="refused_load", kind="check", steps=[
                *refused("CONFIRM_MISSING", "wiper 0", "wiper mid", "frac 0", "inc 1", "dec 1", "tcon 0xF8", "term a off", "mode float", "shutdown off", "set 0 0xF8", "wreg 0 0", "send 00", "stress mix 1",
                         "selftest output"),
                *refused("BAD_ARGUMENT", "wiper 256 confirm", "wiper -1 confirm", "wiper 1 2 confirm", "frac 1.1 confirm", "inc 0 confirm", "dec 256 confirm", "tcon 256 confirm", "term c off confirm",
                         "term a 2 confirm", "mode off confirm", "set 0 confirm", "wreg 5 0 confirm", "wreg 08 confirm", "wreg 0+5 confirm", "send 0 confirm", "stress mix 0 confirm"),
                *refused("INVALID_PARAM", "wreg 1 0 confirm", "send 00 confirm", "send 04000140 confirm", *([f"wiper {n} confirm" for n in (128, 255)] + ["set 128 0xF8 confirm"] if last == 127 else [])),
                SAME]),
            dict(id="refused_bus", kind="check", steps=[*refused("CONFIRM_MISSING", "gc wiper 0", "gc tcon 0xF8", "gc inc", "gc dec", "busrecover"), SAME]),
            # ------------------------------------------------ for a long time, with other values than after power on
            dict(id="long", kind="soak", cycles=10, cycle_ms=60000, fresh="the driver counts each good transfer, and each sample of stress mix looks for the values of the one before", cycle=[
                ask("health", more=dict(save="health")), OFF, *move("wiper 85 confirm", 85), stress(100, after={}), stress_mix(100), *move("inc 9 confirm", 94), *move("frac 0.9 confirm", round(last * 0.9)),
                stress(100, after={}), ask("recover"), READY, ask("health", total_failed=[0, 0], more=dict(minus="health", after={})), put("off")]),
            dict(id="end", kind="check", steps=[ask("config", more=dict(same="old", free=["pointer"])), ask("health", online="yes", failures="0")]),
        ],
        not_restorable=not_restorable, not_tested=not_tested,
    )


if __name__ == "__main__":
    sys.exit(main(dict(normal=plan), __file__))
