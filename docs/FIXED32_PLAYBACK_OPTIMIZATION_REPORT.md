# Step 8 fixed32 playback and resource qualification

**Owner review baseline:** `feature/dev` at `0efa870` (Step 8E.3).
Step 8 qualification is complete for the reviewed scope. The production
image, linked budget, callback runs, device timing and Windows playback
ribbon are verified. Deferred scenarios are listed below.

[Roadmap](TODO_LIST.md#approved-implementation-roadmap) ·
[D0063](ARCHITECTURE_DECISIONS.md#d0063---fixed-32-row-native-patterns) ·
[D0054](ARCHITECTURE_DECISIONS.md#d0054---paused-pattern-row-replay) ·
[Step 7 resource report](TEENSY_RESOURCE_OPTIMIZATION_REPORT.md)

## Architecture and implementation

Step 8 simplifies production playback around native BTT v2 Patterns with
32 rows, four rows per quarter note and 384 PPQ. Each row spans 96 ticks
and each Pattern spans 3,072 ticks. Eight-channel operation without PSRAM
remains the production target. Legacy geometry and BTT v1 codec support
remain available to offline migration and recovery tools. Production
admission rejects unsupported files and preserves unsupported sessions
for recovery. Config files containing the retired `new_pattern_length`
key require removing the key before strict validation can succeed.

| Stage | Outcome |
| --- | --- |
| 8A | Enforced native BTT v2 admission, 32 rows and zero entry for complete transfers. Covered legacy rejection and recovery preservation in native tests. |
| 8B | Replaced variable production cycle mapping with fixed32 mapping and removed stored production entry offsets. Retained position semantics, realtime edits, and repeat and handoff ownership. |
| 8C | Reduced production Pattern buffer geometry to 32 rows. Retained all three playback slots for current, prepared and handoff ownership. |
| 8D | Removed BTX paging, page state and a/b suffixes. PAT identifies the native Pattern. |
| 8E | Added confirmed Stopped activation, connected the BTX PAT controls, and fixed the Windows event-loop gate. Playing navigation uses the existing replaceable prepared target at the next Pattern boundary. Paused navigation has no PAT action. |

The stopped-mode target validates an existing stable Pattern ID and a
complete draft in the working Tune. Teensy activates at row zero while
transport remains Stopped. BTX adopts the editor context after the commit
notice and verified readback. The USB 2.1 handshake is unchanged. Mode zero
keeps the existing target behavior. Step 8E.1 recorded an older firmware
rejecting the new mode while retaining its prior Pattern. In Playing,
an accepted compatible target commits on the boundary. The current Pattern
continues looping when no compatible target is ready. The Tune and Order
List POS are separate from Pattern selection. Continue replays the
paused absolute row from its beginning with the same loop index.

## Linked resource budget

`teensy_size` on the retained `teensy41_dev/firmware.elf` reproduced the
Step 8E.1 readings. Flash sums 321,452 code bytes, 29,692 data bytes and
8,276 header bytes. ITCM code plus 17,732 bytes of padding occupies
262,144 bytes, or eight 32 KiB banks. The HEX SHA-256 matches the Step 8E.1
record at `864f045e455f3f21eb69b3f4b0e4be7c47175a900d99f9d6953b333e3dd8170a`.
The two later commits touched BTX frontend/UI, host tests, documentation
and dArkOS delivery files. The production PlatformIO inputs under firmware,
libraries, core/bringup and the Teensy preparation scripts were unchanged.
COM3 board 17681760 reported USB 2.1 and the same boot ID as the last Step
8E.3 run. The boot ID identifies the running boot. The hash identifies the
local production artifact. Step 8F reused the existing artifact for these checks. Step 8F.1
reuploaded the identical production HEX for independent workload boots.

| Metric | Step 7A | Final Step 7 | Final Step 8 | Δ vs Step 7A | Δ vs final Step 7 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Flash incl. headers | 377,852 B | 363,516 B | 359,420 B | −18,432 B (−4.88%) | −4,096 B (−1.13%) |
| ITCM code | 244,604 B | 244,220 B | 244,412 B | −192 B (−0.08%) | +192 B (+0.08%) |
| ITCM banks | 8 | 8 | 8 | 0 (0.00%) | 0 (0.00%) |
| Static RAM1 / DTCM | 117,088 B | 99,648 B | 89,408 B | −27,680 B (−23.64%) | −10,240 B (−10.28%) |
| Static RAM2 | 223,744 B | 223,744 B | 219,968 B | −3,776 B (−1.69%) | −3,776 B (−1.69%) |

![Linked byte savings by baseline](fixed32-linked-byte-savings.svg)

Step 8B reduced ITCM by 192 B from final Step 7. Step 8C reduced ITCM by
another 192 B and delivered the static RAM reductions. Step 8E.1 added
576 B of ITCM for its receiver, controller and active-copy path. The bank
count and static RAM stayed at Step 8C levels. The linked RAM1 gap is
**172,736 B** and the linked RAM2 heap capacity is **304,320 B**. These
are theoretical capacities from the linker and Teensy size tool. Step 7
stack/heap diagnostics describe their own historical workload and build.
Step 8F has no new runtime stack high-water or allocator measurements.

## Audio callback cost

The existing production PERF path uses DWT at 600 MHz, with a 128-frame
block at the Teensy Audio graph rate and a reported budget of 1,741,496
cycles (2,902.49 µs). The interval covers the production source callback,
including audio allocation, render, MIDI collection and transmission of
the source blocks. The end timestamp precedes counter publication and budget
calculation. Existing instrumentation adds DWT reads and post-window
accounting. Their individual cycle costs were not isolated.

PERF exports steady sample count, cumulative boot maximum and cumulative
over-budget count. It provides no interval peak, cycle sum or percentile
distribution. The retained boot's maximum was 83,183 cycles (138.64 µs,
4.78% of budget) throughout. That maximum can have occurred before any
Step 8F capture. Host times mark diagnostic windows and receive times,
with serial buffering affecting alignment.

| Production window | Host duration | PERF reports / count span | Fault evidence |
| --- | ---: | ---: | --- |
| Connected Stopped, USB Bridge, 0 ms | 4.032 s | 5 / 1,378 callbacks | Zero allocation failures, Sample underruns and over-budget increments |
| Connected Stopped before silent PAT test | 4.016 s | 5 / 1,377 callbacks | Zero allocation failures, Sample underruns and over-budget increments |
| Silent 32×8 Playing after activation, edit and Continue, 140 BPM | 6.031 s | 8 / 2,411 callbacks | Zero allocation failures, Sample underruns and over-budget increments |

The earlier count spans use the first and last steady tally received
inside each host window. Serial buffering can affect their alignment.

### Step 8F.1 production playback

Initial 8F Inspect Tune replies for the dense and mixed fixtures were
Busy (`0606`). Following the successful Joes04 recovery sequence, 8F.1
started a fresh production boot, selected USB Bridge while Stopped and
then inspected the fixture. Dense and mixed were already present and
matched their expected byte lengths and both CRCs. The eight-Sample
fixture was absent. The normal CDC upload committed it at
`/BroTracker/STEP8F-SAMPLE.btt`, and readback inspection matched its
length and CRCs. The same verified production HEX was used for every
boot. No diagnostic firmware or production instrumentation was added.

The new boots had fresh IDs, uninitialized audio at preflight, and
`contextual_only=0` before inspection. The named-storage guard can
report Busy for a protected context or other unsettled operations.
This sequence establishes successful admission after restart and audio
initialization. The specific condition behind the earlier Busy responses
remains unconfirmed.

Each workload used the original Step 7C fixed32, eight-channel fixture
at 300 BPM, Bridge delay 0 ms, and one fresh boot. The stopped baseline
includes post-initialization callbacks through the PERF sample after
load. START was followed by continuous CDC draining for seven seconds
and an audio-confirmed STOP. An initial capture pass exposed buffering
in the harness. The table uses the follow-up captures with continuous
draining. Counts are steady callbacks between the stopped baseline and
last Playing PERF report. The Playing maximum exceeded its prior
cumulative value on every boot. It therefore includes a new peak from
the measured playback, within the start-to-last-report interval.

| Workload | Stopped baseline callbacks | Stopped max cycles / µs / budget | Playing callbacks | Playing max cycles / µs / budget | SD reads / MIDI transfers |
| --- | ---: | ---: | ---: | ---: | ---: |
| Eight streaming Sample voices | 342 | 7,826 / 13.04 / 0.45% | 2,412 | 188,528 / 314.21 / 10.83% | 144 / 0 |
| Eight MIDI channels, dense row boundaries | 342 | 7,793 / 12.99 / 0.45% | 2,412 | 128,012 / 213.35 / 7.35% | 0 / 103 |
| Four Sample voices and four MIDI channels | 343 | 7,876 / 13.13 / 0.45% | 2,411 | 155,480 / 259.13 / 8.93% | 72 / 86 |

All three runs reported zero over-budget callbacks, allocation failures,
Sample underruns, SD I/O errors, MIDI busy/late/overflow or MIDI transport
failure, and no transport fault. Sample diagnostics observed all eight
streaming voices in the Sample run and four in the mixed run. The dense
fixture exercises eight deferred OFFs coinciding with eight incoming
commands. PERF cannot identify the particular row or callback phase
responsible for a peak. Separate activation/edit callback costs, cycle
mean, p95 and p99 remain unavailable with this instrumentation.

Step 7C used the same production callback boundary in its stock Sample
observations, with a different Sample passage and tempo. Its matching
dense/mixed fixture runs used temporary profiling firmware, whose graph
peak and MIDI-stage timing describe different scopes. These records
provide historical workload evidence. A paired Step 7/8 callback delta
requires equivalent measurement scope and conditions.

## Qualification

| Scenario | Evidence and status |
| --- | --- |
| Native fixed32 admission and invalid geometry | Historical physical pass in 8A. Physical 16/64-row and nonzero-entry rejection left prior readback intact. |
| Stopped PAT activation and readback | Historical physical pass in 8E.1/8E.3. Step 8F also confirmed stable ID 13, activation 5, entry and origin zero. |
| START on selected PAT | Step 8F COM3 START reply showed activation 5, Playing, first reported consumed tick 2, row 0, loop 0. The snapshot reports the last tick consumed in the audio block. |
| Exact Playing boundary | Step 8F commit event reported stable ID 1, activation 6, absolute tick 3,072, entry row 0. |
| Pause and Continue | Step 8F reported paused tick 4,829 at row 18, loop 0. Continue reported tick 4,802, row 18, loop 0. The replay row starts at 3,072 + 18 × 96 = 4,800. A dedicated second run confirmed nonzero-loop replay at loop 1, row 1. Pause reported tick 3,177 and Continue reported tick 3,170 against row start 3,168. |
| Tune preservation | The named Tune context reply was byte-identical across Stopped and Playing CDC handoffs. It retained the Joes04 path and generation. |
| Displayed POS | The POS header pixels match across the paired 8E.3 Stopped and Playing captures while PAT pixels change. The native PAT header renders POS 01 as a fixed value. Actual Tune-order position telemetry is a separate future feature. |
| Independent ribbon advancement | Step 8F.2 passed on Windows monitor 2 with the verified BTX executable and production Teensy. After confirmed Stopped selection of Joes04 stable PAT 13, the ribbon appeared at 23 distinct rows spanning rows 0 through 26. The edit cursor stayed at row 5 in all 24 Playing captures and the Stopped reference, zero-based. START entered Playing, Teensy confirmed STOP in 63 ms, BTX confirmed the checkpoint and released restart ownership, and the process exited with code 0. |
| Unsaved draft, realtime edit, checkpoint/reconnect, STOP and released restart ownership | Historical physical passes in 8A–8E.3. Step 8F also applied and reversed a sparse edit and received audio-confirmed STOP. |
| Joes04 | Historical physical Windows/COM3 pass for the verified native BTT v2 Tune at 140 BPM, with 24 Patterns and 17 instruments. Step 8F used silent RAM drafts for timing. |
| Windows BTX | 8E.3 Release build and physical frontend routing verified for `build/windows-current/BroTrackerTerminal.exe`, SHA-256 `947e84ae061a4565e7df2cde315ba143fa63eed64850294aef052b2dadf00486`. The differing local `deploy/windows/BroTrackerTerminal.exe` is ignored by Git and absent from the tracked delivery files. |
| dArkOS | Historical ARM64 build, ABI and packaging verification. Delivered executable SHA-256 matches `SHA256SUMS`. Physical handheld qualification remains open. |
| Legacy physical admission and saved-session preservation | 8A native tests passed. Physical BTT v1 rejection and unsupported-session preservation remain open. Production CDC validates writes and direct physical SD access was unavailable. Raw canonical/previous wrapper inventory remains deferred. |

### Step 8F.2 Windows close-path evidence

The first two launch attempts exposed a harness startup race. Waiting for
the owned window resolved it. Playback and STOP then passed on the Step 7C
Sample fixture, but close reported `Checked Tune context changed before the
session checkpoint`, including after boot recovery. Selecting a confirmed
PAT on that fixture reached the contextual path and reported `Contextual
checkpoint changed or transfer refused`. The successful Joes04 run used
confirmed PAT selection and issued close with no checkpoint in progress.

### Step 8F.4 checkpoint during close

The Sample traces record audio-confirmed STOP and a pending session save
before the window-close event. `BeginExit` preserved that pending save but
cleared `binary_checkpoint_state_current_`. The checked Tune path then
failed `BinaryCheckpointReady()` on the TuneContext reply. The contextual
path failed the same check on the WaitReady reply, before transfer admission.
The Teensy was stopped and BTX had already confirmed its transport state
when it started the checkpoint. The close event invalidated the host flag.
The production binary USB cutover (`668877fe`) introduced the invalidation
before Step 8. The Joes04 trace shows that close started a fresh checkpoint,
which took a fresh transport reading.

BTX now retains the checked transport state while it finishes a session
checkpoint already in progress. A new close checkpoint still refreshes
the transport state. Existing state updates, checkpoint validation and
restart release checks continue to apply.

The binary BTX regression delivers close after the peer receives the final
validation query and before the host reads the reply. The checked Tune and
contextual cases reproduce the two refusals against the original code.
Both pass with the correction and commit exactly once. The contextual case
also confirms one restart ownership release. `BroTrackerBtxProductionTests`
and `BroTrackerBttSessionRamTests` passed.

Windows Release BTX was rebuilt locally. The dArkOS ARM64 BTX executable,
checksum and source provenance were refreshed, with offline ABI and package
checks passing. The ALSA bridge executable retained its hash. The change is
host-only, and the final Step 8 production ELF and HEX hashes still match
the baseline. No firmware build, flash or resource measurement was needed.

On Windows monitor 2 with Teensy on COM3, the named Sample fixture loaded
with stable PAT 1 and 300 BPM. BTX started playback, received audio-confirmed
STOP in 72 ms, closed while the STOP checkpoint was pending, and confirmed
the save before clean exit. A separate close after confirmed Stopped PAT 2
navigation also overlapped the STOP checkpoint. Teensy confirmed STOP in
64 ms, BTX confirmed the checkpoint and released restart ownership, and the
process exited with code 0. The device reported stable PAT 2 and a checkpoint
with the same 8,049 bytes, raw CRC and native BTT CRC as the fixture.
A new BTX process restored the Sample Tune on the same Teensy boot, reused
the unchanged checkpoint and confirmed ownership release before clean exit.
The Tune path, generation, active PAT 2, checkpoint sequence and both CRCs
matched the device readings before reconnect.

The [Step 8F.4 evidence](../_backyard/fixed32-final-qualification/checkpoint-fix/EVIDENCE.md)
indexes the test output, physical traces and focused diff against `0efa870`.

## Reproduction and evidence

Run from the repository root. Read the production ELF with the installed
Teensy `teensy_size` tool. Compare SHA-256 for the ELF and HEX against the
evidence inventory, and inspect `git diff --name-only 3c93dec 0efa870`
for firmware inputs. A size comparison alone establishes linked resources.

With approved playback and sole ownership of COM3, use the PlatformIO
Python interpreter with pyserial. Run `capture-production.py timing <new-name>`
under the evidence directory via its repository-relative path. This mode
expects the verified stopped Joes04 context and uses silent RAM drafts for
stable IDs 13 and 1. Run `loop <new-name>` directly afterward to test
nonzero-loop replay on the remaining silent RAM draft. The harness
records binary CDC frames, checks the activation
receipts, and sends priority STOP in cleanup. Use `idle <new-name>` for a
Stopped window and `summarize.py` to print the original observations and regenerate the chart. For each 8F.1 workload, start a fresh verified production boot and run `measure-workloads.py <sample|dense|mixed> <new-name>`. The runner initializes Bridge, verifies the fixture, collects the stopped baseline and drains PERF while playing. All writes use the production upload path under `/BroTracker/`. `/Samples/` stays read-only.

- [Step 8F evidence and scripts](../_backyard/fixed32-final-qualification/)
- [Step 8F.2 Windows host log](../_backyard/fixed32-final-qualification/ribbon-host.log), [automation log](../_backyard/fixed32-final-qualification/8f2-desktop-joes04.log), [ribbon and cursor pixel checks](../_backyard/fixed32-final-qualification/ribbon-pixels.csv), [Sample fixture close failures](../_backyard/fixed32-final-qualification/8f2-checkpoint-context-failed-after-reboot.log) and [contextual retry](../_backyard/fixed32-final-qualification/8f2-checkpoint-contextual-refused.log)
- [8A runtime admission](../_backyard/fixed32-runtime-admission/REPORT.md), [8B fixed playback](../_backyard/fixed32-playback-simplification/REPORT.md), [8C buffers](../_backyard/fixed32-pattern-buffers/REPORT.md), [8D paging](../_backyard/fixed32-btx-paging-removal/REPORT.md)
- [8E.1 protocol and size](../_backyard/fixed32-pat-navigation/REPORT-step8e1.md), [8E.2 host build and package](../_backyard/fixed32-pat-navigation/REPORT-step8e2.md), [8E.3 Windows and Joes04](../_backyard/fixed32-pat-navigation/REPORT.md)
- [Step 7C workload definitions](../_backyard/teensy-midi-runtime-profiling/WORKLOADS.md) and [stack/heap evidence](../_backyard/teensy-stack-heap-profiling/REPORT.md)

Step 8F.4 passed the Windows Sample checkpoint and same-boot reconnect
workflow. Physical dArkOS and legacy admission remain tracked separately.
