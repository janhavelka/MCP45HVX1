# Implement the MCP45HVX1 audit corrections in one pass

Work in the current MCP45HVX1 checkout. Implement, test, independently review,
commit and push the changes in this prompt. Continue through verification in
one session. The user wants the corrections implemented, including regression
tests and documentation. Do not stop after producing a plan.

## Establish scope and delegate

1. Read `AGENTS.md` and any applicable nested instructions. Before editing, run
   `git status --short --branch`, `git branch -vv`, `git fetch --prune origin`
   and `git rev-list --left-right --count 'HEAD...@{upstream}'`. Fast-forward
   only if safe. Record the starting SHA and unrelated edits. Use the existing
   branch and worktree. Never stash, discard, stage or overwrite others' work.
2. Read [the functional audit](../functional-audit-2026-12-25.md) and
   [the retained review](../RETAINED_BRANCH_AUDIT.md) as of `a68b3f5`.
   Inspect the actual checkout for intervening fixes. Verify each claim before
   editing. Read `.github/workflows/ci.yml`, `tools/validate.py`, `platformio.ini`,
   the public headers, [API contract](../MCP45HVX1_API_CONTRACT.md) and
   [device reference](../DEVICE_REFERENCE.md). Check DS20005304B §7.5,
   Figures 7-4 and 7-5, note 3, for address retention across Stop and restart.
3. **Spawn subagents.** Give the first two disjoint assignments in parallel.
   After integration, spawn a fresh third agent for independent review.
   Give each the starting SHA, applicable repository rules and scope below.
   - **Regression agent** owns only `test/test_basic.cpp`. Extend the existing
     fake, write and register the tests below, and hand them to the lead for
     a run against the unchanged core. Report any conflicting expectations.
   - **Release documentation agent** owns only
     `docs/MCP45HVX1_RELEASE_CHECKLIST.md`. Resolve M8 and L3 against
     `AGENTS.md`, the workflow and both manifests.
   - **Independent reviewer** has read-only access. Review the complete diff
     against the starting SHA, including uncommitted changes. Try to disprove
     each fix and report specific counterexamples, locations and missing tests.
   - **You, the lead**, own the core, API documentation, integration, builds
     and all Git mutations. Keep builds that share `.pio` serial. Wait for
     the regression run before editing the core. If delegation is unavailable,
     report that limitation and perform all three checks yourself.

The four items below are the full software scope. Keep H3/Q1 open for physical
qualification. Do not operate hardware, change safety gates, issue General Call
on a bus, revive closed findings, retire branches, bump versions, create or
move tags, or publish a release. Tag handling below is documentation only.

## 1. Prevent misattribution after an addressed read fails

Trace `_readRegisterRaw`, `_readRegisterTracked`, `_readLastAddressTracked`,
`_syncRegister` and `_markRegisterReadbackVerified` in `src/MCP45HVX1.cpp`.
Check their callers in `probe()`, synchronous reads, recovery and poll jobs.
Fix the shared driver behavior. Preserve both CLI command sequences.

- A combined callback reports one result. A timeout may occur after the chip
  accepts the register command. If the previous selection and attempted target
  differ, discard the old pointer knowledge on transport failure **and** on
  a rejected response. This includes a nonzero MSB under strict checking,
  invalid TCON reserved bits and a Wiper above the configured limit.
- Publish a new known read target only after transport and validation succeed.
  A previously unknown selection stays unknown on failure. Invalidate on any
  transport fault that leaves selection uncertain. Rejecting a call locally
  before bus dispatch must leave prior pointer knowledge untouched.
- Preserve the existing same-register control. If TCON is already known and
  a completed read of TCON returns bad reserved bits, neither possible
  selection changes the target. The following last-address read must still
  validate TCON. Keep `test_tcon_readback_reserved_bits_must_be_high` passing
  with its original assertions. Never infer a new target from malformed data.
- With an unknown pointer, `readLastAddress()` uses zero TX bytes, checks
  framing including the configured MSB rule and returns the raw low byte on
  success. It must leave the pointer unknown, both caches and their known
  flags unchanged, and every pending write-verification requirement intact.
  With a known pointer retain register-specific validation and verification.
- Preserve `Status` codes, detail, output arguments on failure, health
  accounting and OFFLINE behavior. A tracked transfer counts once. Raw
  `probe()` stays health-neutral and cannot verify an outstanding write.
  A read failure alone does not set output uncertainty. Avoid extra I2C
  operations, retries, new public APIs, heap allocation or framework code.

### Required native regressions

Keep existing before-command failures. Add a bounded one-shot failure in
`fakeWriteRead` **after** successful `applyCommand` has changed `lastReg`
and **before** filling RX. Allow targeting the second read of a snapshot.
Use the real driver and observable snapshots. Register every new test with
`RUN_TEST`. Prove both bugs fail on the original code for the intended
reasons, then rerun the same assertions after the fixes.

| Scenario | Required observations |
| --- | --- |
| Wiper `0x42`, TCON `0xFF`, threshold 5, successful Wiper read, late TCON timeout | Fake selects `0x04`. Driver returns the injected timeout and detail, leaves caller value unchanged, becomes DEGRADED and reports pointer unknown. Last read returns `OK` and `0xFF` on both resolutions. Cached Wiper stays `0x42`. Verify both caches, known flags and call counts. |
| Same timeout before selection | Repeat the Wiper-to-TCON case with the same timeout and detail before the command takes effect. The fake still selects Wiper. The driver cannot distinguish the two timeout phases, so its pointer must be unknown in both. The last read now returns `0x42` without identifying the register. |
| Malformed responses | Inject a bad MSB, bad TCON and out-of-range 7-bit Wiper separately after selecting a different register. Restore valid fake data before the next receive-only read. Check `REGISTER_MISMATCH` on the bad frames, no stale attribution and successful reselection by a validated addressed read. |
| Reverse direction through `probe()` | Start with TCON known, fail after selecting Wiper. The raw read leaves health and caches unchanged. Last read returns `0x42` without falsely validating it as TCON. |
| Outstanding uncertainty | Apply Wiper `0x43` then report write timeout. Successfully `probe()`, fail after selecting TCON, then read last address. Wiper stays unknown and the original uncertainty cause remains. Verify TCON alone cannot clear it. A verified Wiper read returns `0x43` and clears that sole pending requirement. |
| Guards | With threshold 1 a tracked timeout blocks the last read with `OFFLINE` and no callback. A locally rejected reserved address preserves a known pointer. |
| Snapshot and poll job | Fail the second read after selection. `readSnapshot()` must leave the caller's snapshot untouched. Separately, use `startReadSnapshotJob()` and two polls with budget one. After the failed second poll assert the original timeout, `active == false`, `registersValid == false`, `instructionsCompleted == 1` and `lastPollInstructions == 1`. Both paths must leave the pointer unknown. |

Trace Arduino `dumpRegisters()` and ESP-IDF `readRegisters(true)` for `dump`
and bare `raw`. Confirm that `read` and `rregs` omit that extra read. A CLI
workaround alone would leave other library callers exposed.

## 2. Make reinitialization safe when the input aliases the driver

In `begin(const Config&)`, take a by-value local copy of the input **before**
clearing any member. For example, name the definition's parameter `input`
and make `const Config config = input;` the first statement. Use that copy
throughout validation and assignment. Keep the public signature and the
`const Config&` return of `getConfig()`. Preserve non-owning callback contexts,
threshold normalization, startup ordering, failure cleanup and recoverability
after an optional startup write fails.

Initialize a 7-bit fake at `0x3F` with a legal Wiper, non-default timeout,
valid callbacks and startup writes disabled. From a valid instance each time,
test `dev.begin(dev.getConfig())`, a saved `const auto&` and a caller-owned
value copy. All must return `OK`, leave the driver READY with matching
settings, callbacks and contexts, and add exactly two reads in Wiper/TCON
order at `0x3F` with zero writes. Confirm invalid external config still
returns `INVALID_CONFIG` before I2C and leaves the instance UNINIT.

## 3. Correct release sequencing in the checklist (M8)

Put synchronization before edits. Finalize version metadata and changelog
before validating and committing a release candidate. Document how to match
CI runs to each pushed release commit and the exact final tag target by SHA.
Require successful complete CI before tagging and successful tag CI before
publishing. For failures, record failed run, cause and fixing commit, correct
the cause and verify the replacement commit. For a failed **unpublished**
tag, follow `AGENTS.md` to move it to the verified fix and check the new tag
run. Never rewrite a published tag or force-push a branch. Preserve the
separate physical evidence gates. Do not execute release steps in this task.

## 4. Correct package inspection in the checklist (L3)

Compare `library.json`, `platformio.ini` and `idf_component.yml`. PlatformIO
includes `scripts/generate_version.py` for its build hooks. ESP-IDF excludes
`scripts/`. Both exclude reference PDFs. Replace the blanket script exclusion
and add an actual archive-member check before recording size and SHA-256.
Build a local PlatformIO package with `pio pkg pack --output <temporary-path>`
outside the checkout. List its members with `tar -tf` or Python `tarfile`.
Verify the generator, headers and source are present and PDFs, tests, tools
and build outputs absent. Distinguish manifest review from actual package
inspection. Leave export rules unchanged unless evidence contradicts the audit.

## Integrate, audit your own work and finish

1. Update affected public comments in `include/MCP45HVX1/MCP45HVX1.h`, the
   API contract and `CHANGELOG.md` under Unreleased. Clarify reference lifetime,
   safe reinitialization, pointer validity and receive-only behavior. Add brief
   resolution notes to both audit documents with regression names or checklist
   sections. Preserve dated observations. Update `docs/README.md` so fixed
   findings are no longer called open. Keep hardware evidence unchanged.
2. **Perform your own review** independently of the reviewer. Compare the
   full diff with the baseline and trace each path from callback through
   selection, output, cache updates, uncertainty and health. Verify test
   discovery and the negative controls. Check that the changes preserve
   the 7-bit and 8-bit limits, error mapping, reset, recovery and job rules.
   Reconcile every reviewer finding against evidence. Fix confirmed issues,
   rerun affected tests and have the reviewer recheck material corrections.
3. Run focused `pio test -e native` before and after the fixes. On Windows
   substitute `.\scripts\pio.cmd` for `pio`. Run `python tools/validate.py`,
   `doxygen Doxyfile.api`, `doxygen Doxyfile`, package inspection and
   `git diff --check`. Check the staged diff too. Use the workflow's pinned
   tools. Report skips and environment failures accurately. Never weaken a
   test, hook or workflow to obtain a pass.
4. After relevant checks pass, stage only owned changes and commit and push
   each meaningful completed chunk per `AGENTS.md`. Keep related work together.
   For the integrated behavior change, verify CI on the **exact final SHA**.
   Use `gh run list --workflow CI --commit <sha>` and
   `gh run view <run-id> --json headSha,status,conclusion,jobs,url`. Wait
   for terminal results. Dispatch only if needed. Fix confirmed failures
   and verify the replacement SHA. Fetch and confirm upstream synchronization.
5. Return a concise table for findings 1, 2, M8 and L3 with evidence, changes,
   regression results and any remaining limits. Include reviewers' conclusions,
   local checks, commit IDs, exact CI link and upstream status. State that Q1
   remains open and no physical validation or release was performed.
