# Retained branch review

Rechecked on 2026-12-27 against `main` at `93ec952d76d9`. The
[original report](https://github.com/janhavelka/MCP45HVX1/blob/0b365ded60337a49f675e9c6734a0f0d8472d27c/docs/MCP45HVX1_PRODUCTION_READINESS_EXPLORATION_REPORT.md)
evaluated `6985d66`. The first branch reconciliation used `d3eae4a01113`
on 2026-10-23.

**No additional open driver defects from the 18 historical findings.**
The two reproducible defects in the [functional audit](functional-audit-2026-12-25.md)
are tracked separately. H3 remains open as physical qualification under Q1.
M8 and L3 identify narrower documentation issues in the release checklist.
The rest are closed or superseded. The original severity labels below
identify findings in the old report and do not assign current priority.

**Follow-up.** The [release checklist](MCP45HVX1_RELEASE_CHECKLIST.md)
now covers the PlatformIO archive and the ESP-IDF manifest separately
in §4 (L3). Sections 1–3 and 5–7 align release preparation, commit CI and
unpublished tag recovery with `AGENTS.md` (M8). These documentation issues
are closed. The historical table records the earlier state. Q1 remains open.

The audit branch contains only a report beyond its common history with
`main`. Both code branches are ancestors of `main`. Preserve the report tip
before retiring that branch. All three retained branches were left intact.

## Exact branch inventory

Counts are main-only / branch-only commits at `93ec952d76d9`, after fetching
`origin`. A zero branch-only count means the tip is already in main's ancestry.

| Retained branch | Exact tip | Main-only / branch-only | Disposition |
| --- | --- | --- | --- |
| `audit/mcp45hvx1-production-readiness-exploration` | `0b365ded60337a49f675e9c6734a0f0d8472d27c` | 57 / 1 | Report only. Archive before retiring. |
| `feature/mcp45hvx1-idf-port` | `3cbbdcbd1f85805a806ef8c5bf919aa5cb1459fc` | 60 / 0 | Already merged. |
| `hardening/mcp45hvx1-industry-readiness` | `650e8d2ea3a6f316ed06d5b461aed82529c081e5` | 34 / 0 | Already merged. |

The only unique commit, `0b365ded`, adds
`docs/MCP45HVX1_PRODUCTION_READINESS_EXPLORATION_REPORT.md`. The `+` from
`git cherry` refers to that document patch.

## Reconciliation of every historical finding

Line references below use `93ec952d76d9`. Core and native test references are
to `src/MCP45HVX1.cpp` and `test/test_basic.cpp`. CLI references are to the
Arduino and ESP-IDF examples' respective `main.cpp` files.

### High-severity findings in the original report

| ID and original concern | Verdict | Evidence and limits |
| --- | --- | --- |
| H1. Failed writes leave stale known caches | Closed for the write path | Ambiguous failures invalidate affected caches and pointer knowledge. Local rejections and definite address NACKs need no such invalidation. See core 681–685, 720–776, 1171–1175, 1347–1398 and tests 1592–1751. Functional finding 1 concerns a later misidentified readback. |
| H2. Startup writes lose the recovery path | Closed | The driver binds after both baseline reads and before optional writes. Failure preserves a path to inspect the resulting state. Recovery reads both registers without rolling back earlier writes. See core 125–157, 349–380 and tests 764–876. |
| H3. Missing hardware validation | Retain once as Q1 | The [hardware ledger](MCP45HVX1_HARDWARE_VALIDATION.md) records three safe-only runs for older packages on one ESP32-S2/MCP45HV51 fixture at `0x3C`. Output changes and physical deployment claims still lack the required evidence. |
| H4. Errata isolation absent from release criteria | Procedure in place | The hardware and [release checklists](MCP45HVX1_RELEASE_CHECKLIST.md) require marking and bus review for hardware claims. DS80000649B Issue 1 applies when another client acknowledges its control byte on affected silicon, even outside General Call. Table B-1 identifies revisions without certifying a fix for each issue. Q1 covers the actual board. |
| H5. ESP-IDF command parity and build gaps | Specific gaps closed | ESP-IDF 278–310 checks numeric bounds, 388 and 552 use conditional color, 953 guards scanning, 970–1010 reports symbolic status and cache state, and 1285–1318 and 1397–1451 implement output testing with a checked restore attempt. `tests/test_idf_console.cpp:157` checks overflow. CI builds IDF v6.0.1 for S2 and S3. These checks cover selected behavior without establishing full on-board parity. |

### Medium-severity findings in the original report

| ID and original concern | Verdict | Evidence and limits |
| --- | --- | --- |
| M1. Successful reset promotes health to READY | Closed | Reset invalidates pointer knowledge and tracks only callback failures. A successful reset leaves degraded or offline health unchanged. See core 383–398, 1030–1039 and tests 1480–1573. |
| M2. Inconsistent uncertainty reporting | Specific omissions closed | Core 302–303 exposes uncertainty and its cause. Both CLIs include it in state output. Arduino passes the local restore flag to the stress summary as a separate `dirty` field. See Arduino 642–645, 2023, `examples/common/HealthView.h:111–143` and ESP-IDF 564–566, 997–1010, 1203–1204, 1247–1249. |
| M3. Presence checks discard transport detail | Narrowed and closed | At `6985d66` the mapping lost the error class but preserved numeric `st.detail`. Now only a definite address NACK becomes `DEVICE_NOT_FOUND`. See core 105, 111, 344, 1250–1255 and tests 537, 1782. The core cannot infer distinctions absent from the callback. |
| M4. Implicit driver copy and move | Closed | The old design allowed accidental duplication of live state. The report showed a risk without an observed failure. `MCP45HVX1.h:142–149` deletes all four operations and tests 28–35 assert the restriction. |
| M5. Narrow hardware checklist | Procedure in place | The hardware matrix now covers rail cycling, pins, analog measurements, faults, address straps and General Call. Execution belongs to Q1. |
| M6. Contradictory reset timing | Overstated and superseded | A missing separate `tPOR` value does not contradict a specified delay after reset exit. DS20005304B p. 5 gives `TBORD` as 10 µs typical and 20 µs maximum. [Reset guidance](DEVICE_REFERENCE.md) and the hardware checklist assign startup timing to the application. |
| M7. Thin public contracts | Closed for the listed topics | `Config.h:76–82`, `MCP45HVX1.h:132–169,496–499` and the [API contract](MCP45HVX1_API_CONTRACT.md) cover lifetime, serialization, ISR restrictions, startup effects, cache validity, uncertainty, recovery and readback limits. |
| M8. Version, changelog and tag policy | Original claim superseded, checklist needs clarification | Coexisting released and Unreleased sections are normal. Tags `v1.0.0` and `v1.1.0` exist. The README and changelog distinguish pre-production status and unreleased 2.0.0. Checklist §§5–7 put CI review before changelog finalization and prescribe a new version on tag failure. `AGENTS.md` requires CI on the exact final commit and moving a failed **unpublished** tag to the verified fix. |

### Low-severity findings in the original report

| ID and original concern | Verdict | Evidence and limits |
| --- | --- | --- |
| L1. Missing address cases | Coverage closed, alternate range rejected | Tests 420–443 exercise all 256 byte values. Only `0x3C..0x3F` pass. The proposed `0x5C..0x5F` option conflicts with DS20005304B §6.2.4, Table 6-2. Exclude it from both the CLI and the qualification matrix. |
| L2. Stale reports | Superseded | The two old CLI reports described an earlier snapshot. Both were removed. The [IDF port notes](IDF_PORT.md) describe the native example and color behavior. |
| L3. Uncontrolled package contents | Export policy in place, checklist overstates exclusions | The original repository size did not establish the size of a shipped package. Both manifests exclude reference PDFs. A local PlatformIO 6.1.19 archive contained no PDFs and included the required `scripts/generate_version.py` as specified in `library.json`. Release checklist §4 says all scripts are excluded. That is true of the IDF manifest only. |
| L4. Generic security and contribution language | Closed | The obsolete NVS reference and assumption of a tracked clang-format file were removed from `SECURITY.md` and `CONTRIBUTING.md`. |
| L5. Wiper fraction clamping | Documentation corrected | The old header promised clamping for the write. The implementation already rejected out-of-range values. `MCP45HVX1.h:363–384` distinguishes the clamping conversion from the rejecting write. See core 445–479 and tests 2188–2243 for both variants and invalid inputs. |

### Other claims and proposed checks

The original CLI, port and fault-injection sections repeat the gaps above.
The HIL runner and parser now exist in `tools/run_hil_mcp45hvx1.py` and
`tools/test_run_hil_mcp45hvx1_parser.py`. Parser tests supply no bench data.
The suggested automated checks for isolated headers and agreement between
prose and fraction behavior remain optional test improvements. Each of the
five public headers compiled as the sole include in a C++17 syntax check.
The current fraction behavior is tested directly.

## Open work and acceptance criteria

### Q1. Physical qualification before stronger deployment claims

**Required before making production, high-voltage, analog or General Call
safety claims.** This review checked the ledger entries only. It did not
independently verify the raw HIL bundles.

Use [the hardware procedure](MCP45HVX1_HARDWARE_VALIDATION.md) and
[release checklist](MCP45HVX1_RELEASE_CHECKLIST.md). Existing safe-only runs
cover one ESP32-S2/MCP45HV51 configuration on earlier revisions. Their
results apply only to the tested builds and fixture.

To close Q1 for the intended deployment, complete the following steps.

1. Record exact source commit/build, board, actual chip variant/RAB/marking,
   address straps, rails, load, SHDN/WLAT wiring, bus topology and instruments.
2. Establish the errata/isolation decision for that silicon and topology.
   General Call opt-in alone does not make Rev A1 shared-bus traffic safe.
3. Capture low-voltage Wiper/TCON changes, restore verification, analog
   measurements, SHDN/WLAT behavior, rail-cycle POR/BOR and safe injected
   fault/recovery behavior. Extend to the intended variants/frameworks.
4. Run General Call and high-voltage scenarios only with their documented
   setup and operator approval. Retain evidence and label unrun rows accurately.
5. Attach raw bundles to the release/validation record and update the
   maintained ledger with measured outcomes and the exact tested revision.

No hardware was operated by this branch review.

## Reproduction and retain/retire workflow

Run these read-only commands with the recorded baseline and branch tips.

```powershell
git status --short --branch
git for-each-ref --sort=-committerdate --format='%(refname:short) %(objectname)' refs/remotes/origin
git rev-list --left-right --count 93ec952d76d9...0b365ded6033
git rev-list --left-right --count 93ec952d76d9...3cbbdcbd1f85
git rev-list --left-right --count 93ec952d76d9...650e8d2ea3a6
git log --format='%H %s' 93ec952d76d9..0b365ded6033
git cherry 93ec952d76d9 0b365ded6033
git diff --stat 93ec952d76d9...0b365ded6033
git show 0b365ded60337a49f675e9c6734a0f0d8472d27c:docs/MCP45HVX1_PRODUCTION_READINESS_EXPLORATION_REPORT.md
git merge-base --is-ancestor 3cbbdcbd1f85 93ec952d76d9
git merge-base --is-ancestor 650e8d2ea3a6 93ec952d76d9
```

1. Keep this reconciliation and Q1 in the current branch. Do not cherry-pick
   the old report as an unresolved bug list or wholesale merge an old snapshot.
2. Preserve the unique audit tip through an agreed archival ref or verified
   Git bundle before deleting its last branch reference. A SHA printed here
   alone does not protect an otherwise unreachable commit from garbage collection.
3. Once this record and archive are accepted, retire the report branch.
   Leave cleanup of the merged port and hardening refs to the repository owners.
4. Track future software changes on the current code and physical evidence
   in the maintained ledger. Rerun relevant tests and exact-final-commit CI
   for substantive changes, as required by `AGENTS.md`.

## Historical validation on 2026-10-23

The October review recorded a complete `python tools/validate.py` pass,
including 88 native tests and both Arduino builds. Doxygen, whitespace
and local link checks also passed. That review did not repeat native
ESP-IDF builds, package export, hardware tests or remote CI. These results
apply only to the October review.
