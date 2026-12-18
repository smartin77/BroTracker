# Testing

BroTracker uses a small, dependency-free unit test setup for the platform-independent tracker core (`src/core`). The tests do not require Teensy hardware and run entirely on the host.

## Test Architecture

* `BroTrackerCore` — a static library containing the shared core logic (`logger`, `tune_loader`, `note_formatter`, `note_names`). It is linked by both the UI executable and the test executable so the core is only compiled once.
* `BroTrackerTests` — a separate executable (`tests/`) that links `BroTrackerCore` and runs all registered test cases.
* `tests/test_framework.h` — a minimal, self-contained test harness (no external dependency). It provides:
  * `TEST_CASE(name) { ... }` — declares and auto-registers a test.
  * `CHECK(expression)` — reports a failure if the expression is false.
  * `CHECK_EQ(actual, expected)` — reports a failure if the two values are not equal.

## Prerequisites

The project must be configured once with CMake (Ninja generator), matching the existing `CMake Build and Run` task:

```powershell
cmake -S . -B build -G Ninja
```

This only needs to be repeated if the build directory is deleted or the CMake toolchain changes.

## Running Tests in VS Code

### Option A — Task (recommended)

1. Open the Command Palette (`Ctrl+Shift+P`).
2. Run **Tasks: Run Test Task**.
3. VS Code runs the **"CMake Build and Test"** task, which builds the project and then runs `ctest`.

Test results (pass/fail summary) appear in the integrated terminal.

### Option B — Integrated terminal

From the workspace root:

```powershell
cmake --build build
ctest --test-dir build --output-on-failure
```

`--output-on-failure` prints the full test output only when a test fails, keeping successful runs concise.

### Option C — Run the test binary directly

For a detailed, per-test-case breakdown instead of the summarized `ctest` output:

```powershell
./build/BroTrackerTests.exe
```

This prints a `[RUN]` / `[ OK ]` / `[FAIL]` line for every `TEST_CASE`, followed by a final pass/fail count.

> Tests that load files (e.g. `assets/dummy_my_tune.json`) assume the working directory is the repository root. `ctest` is configured with `WORKING_DIRECTORY` set to the repo root, so running through `ctest` or the VS Code task always resolves relative asset paths correctly. Running `BroTrackerTests.exe` directly only works correctly if your terminal's current directory is the repository root.

## Adding New Tests

1. Add a new `tests/test_<area>.cpp` file, or add cases to an existing one.
2. Include `test_framework.h` and the core header(s) under test.
3. Write one or more `TEST_CASE(...)` blocks using `CHECK`/`CHECK_EQ`.
4. Register the new `.cpp` file in `CMakeLists.txt` under the `BroTrackerTests` executable's source list.
5. Reconfigure (`cmake -S . -B build -G Ninja`) so CMake picks up the new source file, then build and run tests as above.

## Contributor and Agent Artifact Workflow

Build outputs, raw logs, machine-local configuration and per-run diagnostic evidence
must remain untracked. Keep local evidence under the ignored `/diagnostics/`
directory or another appropriate local archive; documentation references to these
paths identify local evidence, not repository deliverables.

Report build/test outcomes in the response and relevant tracked documentation.
Reusable diagnostic tools may be deliberately maintained under `tools/`.
Do not add source-code comments merely to record individual test runs.

## MIDI foundation

See [MIDI foundation](MIDI_FOUNDATION.md) and its linked actual validation record.
`tools/midi/check_hardware.py --hardware` is an opt-in bounded Windows WinMM/CDC
check; it temporarily publishes a MIDI test tune, captures message content/order,
restores the original tune, stops and closes its owned handles. It requires
pyserial and an otherwise available Teensy MIDI input; it never closes another
application. Native tests also compile the actual isolated core MIDI extension
against mocked DMA operations, including full-ring refusal and final-OFF error/
completion-stall detection. USB capture is not an audible alignment test.

## INI option changes

When adding or changing a supported INI option, update
[config/config.ini.example](../config/config.ini.example) in the same change.
Inventory the shared parser and actual consumers: document accepted values, built-in
(default versus example) values, limitations and reload/restart behavior. Keep the
whole documented example within the parser's 4096-byte bound and exercise it in the
configuration tests. Refresh the ARM64 package copy with prepare-package.sh and
verify equality; never copy a template over user config.ini or add runtime fallback
to an example. Command-line flags/environment overrides are not INI keys.


## Working-session hardware checks

`tools/session/check_hardware.py --hardware --phase exercise --output <new-directory>`
uses one discovered Teensy CDC port, modifies test RAM plus current.btsession and
tune.btdraft, and never provisions/replaces development files. It requires clients
closed, PT8211 available, and explicit authority for those file changes. Without
that authority, back up/restore the SD directory before/after testing. Follow with
a user power-cycle and `--phase verify-reboot` using the expected state in that
same directory. `--phase inspect` is read-only.

On Windows, `tools/session/check_windows.py --hardware --output <new-directory>`
launches its own packaged BTX, sends F3/F4/F5/edit/transport/window-close messages
only to that child, checks file results, and reads back the running Teensy after
exit. It preserves config and development files. Its logs/expected-reboot.json
support a subsequent physical power-cycle check with BTX left open. Neither tool
proves acoustic continuity or physical interrupted-write behavior; these remain
separate checks. Use a fresh output directory to preserve each run's evidence.

## Planned reusable Windows UI suites

**Planned, not implemented:** maintain four separate saved-script suites. Reuse
[Windows session ownership/config/log helpers](../tools/session/check_windows.py),
[startup checks](../tools/windows/check-startup-errors.py), and the captured
[transport input helper](../_backyard/transport-after-upload/ui.py) plus
[qualification evidence](../_backyard/pattern-load-completion/REPORT.md).
Adapt older window discovery to owned PID/handle checks; an arbitrary SDL window
is not sufficient. Reuse the existing production export diagnostic in `preserve`
mode for complete-byte comparison; default diagnostic modes can change settings.
Do not reinvent each run as an AI-directed sequence or substitute codec calls for
actual UI actions. No framework implementation is included here.

| Suite | Explicit checks and current expected failures |
| --- | --- |
| Transport and close | START/PAUSE/CONTINUE/Enter STOP/restart; matched direct Close while playing versus Enter - Close. Record input, STOP ACK, readiness, checkpoint ACK and process exit separately, with repeated-run elapsed results. Track [BTX-002](TODO_LIST.md#btx-002), and MIDI cleanup [BTX-005](TODO_LIST.md#btx-005) if triggered. Existing owner transport acceptance stands. |
| Tune Save/Load/session | Name OK versus Save, root/nested Save As, replacement, title/filename separation, complete snapshot integrity, unsaved edits versus named bytes, cursor/view/mute/destination and fresh-session continuation. Expected failures: post-reload close [BTX-001](TODO_LIST.md#btx-001), intermittent startup [BTX-003](TODO_LIST.md#btx-003), possible [BTX-005](TODO_LIST.md#btx-005). |
| Pattern export/import | Export - edit - import through confirmation, root/nested `.btp` and legacy `.btdev`, exact cells, destination BPM, stable slot mapping, unchanged surrounding Tune, invalid/undefined-slot rejection, cancellation, session continuation and unsaved named Tune. [BTX-008 is resolved](TODO_LIST.md#resolved-incidents-and-feature-gaps); do not expect the old policy rejection. Keep Tune persistence cases in their own suite. |
| Instrument/sample | Visit during playback, silent navigation, explicit P audition, two-step replacement confirmation, waveform/assignment/application and Escape/close cancellation; verify original resources/settings afterward. Current expected failure [BTX-004](TODO_LIST.md#btx-004); unavailable mutation is not a successful replacement. |

Each suite must have explicit assertions, bounded condition waits and an overall
run deadline; fixed sleeps alone cannot establish completion. Save timestamped
input/request/ACK logs, results per case (pass/fail/blocked/expected failure),
build/boot identity and before/after state in a fresh evidence directory. An
expected failure remains visible; unexpected success requires review against its
bug criterion. Never replay an uncertain mutation to manufacture success.
Restore complete music, destination, selection/cursor/view/mute, instruments and
config/effective audio/MIDI settings; distinguish unavoidable generation/lineage
changes. Close owned BTX instances and diagnostic handles and record restoration
and desktop release even after failure. Verify checkpoint ACK, not just process exit.

### Desktop coordination and presentation

Before any future UI run, explicitly coordinate desktop availability with the
owner. Enumerate actual monitors and place the owned BTX on monitor 2 within its
bounds (previous verified rectangle `(2200,150) to (2846,659)`, not a portable constant).
Verify foreground ownership before each input. On focus loss, stop input, release
held keys, record the interruption and close only owned BTX instances; reconcile
and restore state before another attempt. Prefer the successful single-process,
in-process capture approach documented in the Pattern report.

Presentation scenarios are separate from persistence qualification: exclude
Save/Load and all visible BroTracker branding, paths and filenames, including
browser/footer/log/desktop capture content. Preserve the existing blank window
title. Check the entire captured frame for this requirement before presenting;
use only suitable prearranged musical views. Desktop access and state-changing
runs require their own explicit coordination; this plan grants no desktop/device
authority.
