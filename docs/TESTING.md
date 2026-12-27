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

## Prepared Pattern transitions

Run `ctest --test-dir build -R "^BroTrackerTests$" --output-on-failure` for the
native player regressions, including prepared transitions and edits after activation in
`tests/test_variable_rate_pattern_player.cpp`. See the
[transition regression scenarios](TEST_SCENARIOS.md#prepared-pattern-transition-regression).
Use `pio run -e teensy41_dev` for the production compile and link check.
Hardware timing and sustained streaming require separate runs.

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

The four Windows UI suites below are planned as reusable saved scripts. The
[scenario catalogue](TEST_SCENARIOS.md) records current functionality, existing
test coverage and the remaining physical or UI checks. Use the same catalogue
on ArkOS where the relevant controls exist. Keep scenario definitions there and
execution, ownership and reporting requirements here.

| Suite | Qualification scope |
| --- | --- |
| Transport and close | START, PAUSE, CONTINUE, STOP, restart and matched direct Close versus Enter then Close while playing. Capture STOP, readiness, checkpoint and process exit separately. Keep [BTX-002](TODO_LIST.md#btx-002) and [BTX-005](TODO_LIST.md#btx-005) visible where applicable. |
| Tune Save/Load/session | Name confirmation, root and nested Save As, replacement, title and filename separation, exact snapshot integrity, named files versus session, view/mute/destination and fresh-session continuation. Retain the issue criteria for [BTX-001](TODO_LIST.md#btx-001) and [BTX-003](TODO_LIST.md#btx-003). |
| Pattern controls and file workflows | Run the [Pattern scenarios](TEST_SCENARIOS.md#pattern-screen). Confirm export/edit/import through BTX using root and nested `.btp` and legacy `.btdev` fixtures. Assert exact cells, destination BPM, slot mapping, surrounding Tune preservation, rejection, cancellation and session continuation. |
| Instrument/sample | Exercise the [Instrument scenarios](TEST_SCENARIOS.md#instrument-screen) with acknowledged identity, waveform and audition evidence, then verify replacement, rollback, persistence and reconnect ownership. |

### Autonomous execution contract

- Run without an AI agent, model call or AI credits. Each runner documents its
  setup, fixture inputs, invocation, evidence directory and result handling.
  Support selecting one stable scenario ID and running the entire declared
  suite. The suite publishes a result for each requested scenario.
- Reuse the repository's CTest targets, fake-device fixtures and existing
  diagnostics. For Windows UI reuse ownership, config and logging helpers
  from [the session check](../tools/session/check_windows.py) and
  [startup checks](../tools/windows/check-startup-errors.py) where applicable.
  Check the owned PID and window handle. Reuse the [production download
  diagnostic](../tools/bulk_usb/production_download.py) protocol helpers for
  complete-byte comparison, subject to the same preservation rules. A codec
  call cannot substitute for a UI action in a desktop test.
- Declare required platform, capabilities, input data, authority, initial
  state, success predicates and deadlines before execution. Use bounded
  predicate waits per operation and an overall monotonic deadline. Check
  correlated application or persistence acknowledgements when required.
  Fixed sleeps and process exit alone are insufficient evidence. Record any
  unresolved operation and leave its recovery protections in effect.
- Emit exactly one outcome per selected scenario and test layer. Keep a
  known-issue reference with the result, including unexpected passes. Manual
  listening results are separate from transport, rendering and protocol results.

| Outcome | Meaning |
| --- | --- |
| PASS | All required assertions and cleanup checks passed for the declared layer. |
| FAIL | An assertion failed, an asserted deadline expired after admission, or owned-state restoration or cleanup failed. |
| BLOCKED | A required prerequisite, permission or connection is unavailable, or an interruption prevents evaluating the assertions. Record the cause and any recovery needed. |
| SKIPPED | The declared run intentionally omits the layer or variant, or a documented applicability rule excludes it. Record the reason. |

- Record scenario ID, layer, case inputs, result and reason in a fresh evidence
  directory. Include BTX build identity, platform, fixture hashes and config
  profile. For device runs capture firmware build, board serial, boot identity
  and capabilities, or record unavailable fields. Keep timestamped action,
  request, ACK, relevant readback and before/after evidence as applicable.
- Use isolated fixtures or named test copies. Preserve original Tune files
  and user configuration. Before a state-changing run capture the restoration
  baseline, including music, destination, selection/cursor/view, mute,
  instrument bindings and effective audio/MIDI settings where affected.
  Restore and verify it after success, failure or interruption. Use bounded
  cleanup, release input and close owned processes and connections only.
  Record checkpoint acknowledgements, any unavoidable generation or lineage
  changes and any state requiring explicit recovery. Never replay an
  uncertain mutation to obtain a pass.

### Desktop coordination and presentation

Before any future UI run, explicitly coordinate desktop availability with the
owner. Enumerate actual monitors and place the owned BTX on monitor 2 within its
bounds (previous verified rectangle `(2200,150) to (2846,659)`, not a portable constant).
Verify foreground ownership before each input. On focus loss, stop input, release
held keys, record the interruption and close only owned BTX instances; reconcile
and restore state before another attempt. Prefer capture in the owned process.

Presentation scenarios are separate from persistence qualification: exclude
Save/Load and all visible BroTracker branding, paths and filenames, including
browser/footer/log/desktop capture content. Preserve the existing blank window
title. Check the entire captured frame for this requirement before presenting;
use only suitable prearranged musical views. Desktop access and state-changing
runs require their own explicit coordination; this plan grants no desktop/device
authority.

### Windows MIDI Connect

The focused Windows delivery build runs the `windows_midi_connect` CTest.
It exercises shared BTX destination configuration, default and invalid
settings, unrelated sections, missing and ambiguous endpoints,
changed numeric IDs, simulated WinMM connection and input failures, fixed
selection, repeated recovery, the named instance guard and owned-resource
cleanup. To repeat the suite in an existing build, run
`ctest --test-dir build/windows-midi-connect -R "^windows_midi_connect$" --output-on-failure`.
Use the [Windows physical procedure](../tools/windows/MIDI_CONNECT_VERIFICATION.md)
to qualify USB reconnect and audible delivery.
