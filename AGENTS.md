# MCP45HVX1 Repository Notes

## Standards and technical references

The owner authorizes agents to find, read and download standards and
specifications from the owner's accessible Google Drive, local files and
online sources without further approval. For internal project work, agents
may unpack, convert, OCR, annotate and compare copies and extract text,
tables, figures and technical facts. Preserve originals and follow source
terms. Keep restricted material and private links out of Git and uploads.

Verify the edition and amendments. Cite relevant clauses or tables in
original notes. Do not purchase material, bypass access controls or
redistribute restricted content. Record unavailable inputs and continue
independent work.

## CI and local verification

- Work with CI in mind from the start: inspect the relevant workflows and checks
  before implementation, reuse their commands, and keep changes compatible with
  their platforms, pinned dependencies, generated files and test registration.
- Run focused local checks for each change. Reserve remote CI dispatch and waiting
  for major changes: substantial behavior/API changes, cross-module integration,
  persistence/security changes, build/toolchain/dependency/workflow changes, and
  release or major integration milestones. Judge impact, not just diff size.
- Small documentation, comment, formatting and low-risk isolated edits need
  appropriate local verification, not a CI run after every commit or push. Batch
  related work before requesting CI; do not repeatedly dispatch unchanged suites.
- For major changes, use existing CI and verify the exact final commit through
  terminal results; dispatch it if needed. Fix confirmed failures without weakening
  checks. Report checks not run, blocked or failed honestly; never claim an older
  green run verifies a new commit. Honor required merge/release checks and existing
  hooks; do not change workflow triggers or bypass checks to avoid CI.
- Before tagging a release, check CI for every commit pushed for the release
  and for the exact commit to tag. Fix each failure at its cause without
  weakening checks, push the fix and tag only a commit whose complete CI run
  passed. After pushing the tag, confirm its own CI run passes. If a run fails
  before the release is published, fix it and move the unpublished tag to the
  fixed commit. Report each failed run with its cause and fixing commit.

## Git workflow

- Before editing, fetch and inspect the current branch and upstream; fast-forward
  only when safe.
- Keep the whole promptset on its existing branch. Do not create a branch or
  worktree per prompt or agent unless the user asks.
- Assume concurrent agents. Preserve unrelated changes; never stash, discard,
  overwrite, or commit them. A dirty worktree alone is not a blocker.
- After relevant checks pass, stage only your own files or hunks, then commit
  and push each meaningful completed chunk, including multiple times within
  one prompt and before finishing. No further permission is needed.
- When using subagents, the lead owns Git mutations for their shared work.
- Confirm upstream synchronization. Follow the CI and local verification policy
  above; report conflicts or sync failures and never force-push to resolve them.

## Project guidance

Working notes for anyone — human or agent — changing this repository.

## Build And Check

Run `python tools/validate.py` after changes. It compiles the core standalone,
builds both Arduino environments, runs the native tests, and runs every contract
guard. On Windows it selects the PlatformIO installation through
`.\scripts\pio.cmd`; elsewhere it uses `pio` from `PATH`.

## Layout Rules

- `include/` and `src/` are the library. They must stay framework-neutral: no
  Arduino, `Wire`, ESP-IDF, FreeRTOS, `Serial`, framework logging, framework
  delays, global bus ownership, pin ownership, or task ownership. All bus and
  timing behavior arrives through `Config` callbacks.
- `examples/common/` holds the console and the I2C callbacks of both examples.
  They compile on Arduino, on ESP-IDF and on a PC, and are not library API.
- `examples/common/testkit/`, `test/testkit/` and `tools/testkit/` are copies of
  shared files. Never edit them here, `tools/testkit/check_copy.py` finds it.
- `examples/esp_idf/basic/` must be a native ESP-IDF application: `app_main()`
  and no Arduino sources or compatibility facades (`Arduino.h`, `Wire.h`,
  `String`, `Serial`, `TwoWire`, `ArduinoCompat`).
- A command that can change the output has the class `load` and needs `confirm`,
  a General Call has the class `bus`. A new public call gets a command.
  `tools/check_cli_contract.py`, `tools/check_idf_example_contract.py` and
  `tools/check_driver_tables.py` check the examples.
- Every fallible public operation returns `Status`.

## Design Rules

- Prefer deleting code over adding it. Before writing something new, check
  whether an existing owner, module, or API can be extended instead.
- No placeholder types, speculative extension points, or abstractions without a
  concrete current caller or test.
- No unbounded waits, retries, loops, allocations, or buffers in steady paths.
  Every hardware operation that can block needs a timeout and an observable
  failure path.
- Recovery must be bounded, deterministic, and testable. Never hide a hardware
  failure behind a silent retry or a fake success.
- The application owns the I2C bus, locking, timeout policy, bus reset, pins,
  rails, and hardware lifecycle. The driver owns chip protocol only.
- Preserve the I2C error distinctions the `Err` enum makes: invalid config,
  invalid argument, not initialized, device not found, address NACK, data NACK,
  timeout, bus error, unsupported, and uncertain hardware state.

## Device Rules

- MCP45HV31 is 7-bit / 128 taps / POR `0x3F`. MCP45HV51 is 8-bit / 256 taps /
  POR `0x7F`. Respect the configured variant in every code-valued path.
- The 7-bit I2C address range is `0x3C..0x3F` (fixed bits `01111` plus A1:A0),
  per DS20005304B §6.2.4 and Table 6-2.
- SHDN and WLAT are hardware pins the core does not own. Register readback
  proves register contents, never physical output, when WLAT, SHDN, or external
  circuitry overrides the terminals.
- Wiper, TCON, and General Call operations drive a real high-voltage analog
  output. The start of the examples and the runner without options must be
  read-only; output-changing paths are explicit opt-in and must restore the old
  values or say that they could not.
- A test never connects A, W or B before the chip has shown that the wiper is at
  its old place, and sends no further value after its first failed step.
- Software cannot enforce analog rail voltage, terminal current, or thermal
  limits. Documentation must require external measurement.
- Do not claim hardware validation, analog accuracy, General Call safety, or
  production readiness without logged evidence.

## Commit and pull request attribution

Credit human contributors for their work. Omit AI co-author trailers, AI-generated
signatures or sign-offs, generated-by footers, session links, and other AI
attribution from commit messages and pull request titles and descriptions.
