# MCP45HVX1 Release Checklist

This checklist covers software releases. Claims about production readiness,
analog accuracy, high-voltage safety, field deployment or General Call safety
require separate physical evidence under
[`MCP45HVX1_HARDWARE_VALIDATION.md`](MCP45HVX1_HARDWARE_VALIDATION.md).

Throughout, `X.Y.Z` is the version being released and `vX.Y.Z` its annotated
tag. Release type is a pre-production software package unless the hardware
gates at the end of this document have been satisfied and recorded.

## 1. Synchronize And Inspect Before Editing

Start on `main`. Check the branch and upstream before any fast-forward.

```bash
git status --short --branch
git branch -vv
git fetch --prune origin
git rev-list --left-right --count HEAD...origin/main
```

If behind, fast-forward with `git merge --ff-only origin/main` when safe.
Resolve divergence without force-pushing or disturbing unrelated work.
Record the synchronized starting commit as `START_SHA`. Confirm the release
tree is clean and the new tag is unused locally and on the remote.

```bash
git status --short --branch
git rev-parse HEAD origin/main
git tag --list vX.Y.Z
git ls-remote --tags origin refs/tags/vX.Y.Z
```

## 2. Finalize The Version And Changelog

Use the generator to synchronize `library.json`, `include/MCP45HVX1/Version.h`,
`idf_component.yml` and `Doxyfile`.

```bash
python scripts/generate_version.py set X.Y.Z
python scripts/generate_version.py check
```

Move the `Unreleased` entries into a dated `X.Y.Z` section grouped by change
type. Preserve explicit limits on hardware claims. Check hand-maintained
version references before validating the complete candidate.

## 3. Validate Locally

```bash
python tools/validate.py
```

Check the contract, artifact and version guards, tooling tests, the standalone
compile of core and console, the hardware test plan against a model of the chip, the
tests of driver and console and the Arduino ESP32-S3/S2 builds. Record skipped steps and resolve failures before tagging.

Run both Doxygen checks separately. Warnings are fatal.

```bash
doxygen Doxyfile.api
doxygen Doxyfile
```

If ESP-IDF is installed, run the following builds with the versions of CI in a
clean, temporary copy of the same candidate outside the packaging checkout.
PlatformIO exports `examples/**`, so generated ESP-IDF files there could enter
the archive.
Record local build logs or, if `idf.py` is unavailable, cite the ESP-IDF
matrix jobs from CI.

```bash
idf.py -C examples/esp_idf/basic set-target esp32s2 build
idf.py -C examples/esp_idf/basic set-target esp32s3 build
```

## 4. Inspect The Package

Replace `ARCHIVE` with a fresh absolute path ending in
`MCP45HVX1-X.Y.Z.tar.gz` outside the checkout. Use `.\scripts\pio.cmd` for
`pio` on Windows. List the PlatformIO archive members before extraction.

```bash
pio pkg pack --output "ARCHIVE"
tar -tf "ARCHIVE"
```

Compare every member with the export rules in `library.json`. Require all
public headers under `include/MCP45HVX1/`, `src/MCP45HVX1.cpp`,
`platformio.ini` and its pre/post hook `scripts/generate_version.py`.
Require the generator's inputs `library.json`, `idf_component.yml` and `Doxyfile`.
Reject unexpected scripts, PDFs, `test/`, `tools/`, `.github/`,
caches and build output, including inside examples.

After the member check passes, unpack that archive into a fresh empty
directory outside the checkout. Substitute its path for `UNPACKED` and
verify the packaged version files with the packaged generator.

```bash
tar -xf "ARCHIVE" -C "UNPACKED"
python "UNPACKED/scripts/generate_version.py" check
```

The ESP-IDF manifest `idf_component.yml` excludes all of `scripts/` and
reference PDFs. Record this as manifest review unless an ESP-IDF archive
was separately inspected.

Only after both PlatformIO checks pass, record the name, byte count and
SHA-256 of that same archive.

```bash
python -c "import hashlib, pathlib, sys; p = pathlib.Path(sys.argv[1]); print(p.name, p.stat().st_size, hashlib.sha256(p.read_bytes()).hexdigest())" "ARCHIVE"
python tools/check_generated_artifacts.py
git diff --check
```

## 5. Commit, Push And Check Every Release SHA

Stage only the validated release changes, review `git diff --cached` and
run `git diff --cached --check`. Commit and push each release commit separately
so each receives CI. Fetch and check that `git rev-parse HEAD origin/main`
prints the same full SHA twice. Confirm a clean tree. Use
`git rev-list --reverse START_SHA..HEAD` to reconcile the release commits
with the CI record.

Check **each** release commit, including the final tag target, while it is
still the tip of `main`. Substitute the full commit ID for `SHA` and the
matching workflow run ID for `RUN_ID`. If no run appears, dispatch
`gh workflow run CI --ref main` and repeat the lookup.

```bash
gh run list --workflow CI --branch main --commit SHA
gh run watch RUN_ID --exit-status
gh run view RUN_ID --json headBranch,headSha,status,conclusion,jobs,url
```

Require `headBranch` to be `main` and `headSha` to match the full SHA. Wait for
`completed` and inspect all job conclusions. Resolve failures under step 7.
Block tagging until every release commit has a complete CI result and every
failure has a verified fix. Tag only the final SHA with a complete successful
run, including Arduino and ESP-IDF builds on both targets, native tests,
package validation and documentation. If the candidate changes, repeat
validation and CI.

Before tagging, repeat step 4 from the clean tree at the verified final SHA.
Use that archive's name, size and SHA-256 in the final record.

## 6. Verify The Tag Run Before Publication

Create the annotated tag explicitly on the verified SHA. Confirm the remote
tag peels to that commit, then locate the new tag push run.

```bash
git tag -a vX.Y.Z SHA -m "MCP45HVX1 vX.Y.Z"
git push origin refs/tags/vX.Y.Z
git ls-remote origin 'refs/tags/vX.Y.Z^{}'
gh run list --workflow CI --event push --commit SHA --json databaseId,headBranch,headSha,createdAt,url
gh run watch TAG_RUN_ID --exit-status
gh run view TAG_RUN_ID --json event,headBranch,headSha,status,conclusion,jobs,url
```

Require the new `push` run for `vX.Y.Z`, the verified `headSha` and success
of every job. The main run at the same SHA cannot satisfy this gate.
Reconfirm the remote tag target before publishing. Replace `NOTES` with
the release notes file drawn from the finalized changelog, including its
hardware limitations.

```bash
gh release create vX.Y.Z --verify-tag --title "MCP45HVX1 vX.Y.Z" --notes-file "NOTES" --latest
```

## 7. Resolve Failures Before Publication

Stop publication on any failure. Inspect `gh run view RUN_ID --log-failed`,
fix the cause without weakening checks, and repeat steps 3–5 for the fix.
Record each failed run URL, cause, fixing commit and replacement run.

If the tag was already pushed, confirm the release is still **unpublished**
and that the remote tag still points to the failed candidate. Move only that
unpublished annotated tag to the verified fixing commit under `AGENTS.md`.
Repeat the remote target check and require a fresh successful tag push run
under step 6 before publishing. Never move or recreate a published tag or
force-push a branch.

## Hardware And Documentation Gates

Before making any stronger hardware claim, separately record:

- package marking and date code, and errata applicability (DS80000649B)
- the A1:A0 address matrix for the populated board
- POR/BOR rail cycling and `TBORD` margin
- address NACK, data NACK, timeout, bus error, and unplug/replug behavior
- safe-load output-changing Wiper/TCON tests with verified restoration
- low-voltage analog measurements and terminal current
- SHDN/WLAT physical override behavior
- isolated-bus General Call evidence
- high-voltage measurements, if a high-voltage claim is intended

Runs without `--allow-load`, the console as a program on a PC and software tests
cannot satisfy these gates.

## Final Record

Record in the release notes or release issue:

| Field | Value |
|---|---|
| Release commit | clean `main` tip selected for `vX.Y.Z` |
| Main CI | Each release SHA and run URL, including the final target |
| Tag CI | Tag name, verified commit and successful tag run URL |
| Failed runs | Each run URL, cause, fixing commit and replacement run |
| Package name / size / SHA-256 | record from the final clean tree |
| Hardware run and fixture | verdict, `run_id`, board, and options of the runner |
| Remaining risk acceptance | list every gate still open |
| Reviewer / date | record at publication |
