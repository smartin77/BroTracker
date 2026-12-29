# TODO List

Working checklist. Checked items record the stated scope. Native tests, deployed Windows/Teensy checks and physical handheld qualification are tracked separately.

## Recent completed work

* [ ] Qualify the single named BTT backup on physical SD, including rename
  and write interruption. Pattern export and canonical session storage keep
  their existing policies.
  [D0066](ARCHITECTURE_DECISIONS.md#d0066---direct-named-tune-save-with-one-backup)

* [x] Deliver complete BTX Tune Save/Save As, selected Pattern export and shared
  Load/Save controls. Scoped Windows save/reload/reconnect/restart checks passed.
  Broader navigation, listening and fault acceptance remain open.
  [File workflow](FILE_FORMATS.md#approved-two-sessiondirect-save-implementation-2026-12-21)
  [Controls](BTX_CONTROLS.md#load--save)
* [x] Implement contextual checkpointing, same-boot RELEASE/CLAIM, and explicit
  saved-checkpoint recovery. Native tests and physical Windows/Teensy runs
  covered canceled targets, priority STOP, retry after a dropped CLAIM reply,
  and unchanged close/reopen without a second upload.
  [D0064](ARCHITECTURE_DECISIONS.md#d0064---session-persistence-and-explicit-recovery)
  [Continuity](RECONNECT_CONTINUITY.md)

* [x] Import `.btp`/legacy `.btdev` into the selected retained-Tune Pattern with
  checked slot/channel mapping and preservation of surrounding music/BPM (BTX-008).
  [Evidence](../_backyard/pattern-load-completion/REPORT.md)
* [x] Restore reliable post-STOP restart; owner accepted the production transport
  correction. [Evidence](../_backyard/post-stop-restart-fix/REPORT.md)
* [x] Standalone named-save record codec and checked record-slot adapter.
  Not wired into production COMMIT/startup/recovery; no reset-safe receipt claim.
  [Evidence](../_backyard/named-save-record-storage/REPORT.md)

## Current known bugs

Stable IDs and issue links are retained. The successful recent storage checks do
not close these distinct reproduction/qualification gaps. Exact receipts, bounded
failure and preservation of prior work remain required.

### BTX-001

* [ ] [GitHub #46](https://github.com/smartin77/BroTracker/issues/46): post-Tune-reload
  close/checkpoint timeout. Repeat the specific reload-immediate-close sequence,
  verify exact session ACK and restored complete bytes/context, and retain honest
  uncertainty on injected failure. Recent successful closes do not establish closure.
  [Original evidence](../_backyard/pattern-load-completion/REPORT.md)

### BTX-002

* [ ] [GitHub #47](https://github.com/smartin77/BroTracker/issues/47): compare direct
  Close while playing with Enter then Close over matched repeated runs. Record
  input, STOP/readiness/checkpoint ACK and process exit; agree a latency bound.
  Current overall close deadline is **5000 ms**, not the historical 6500 ms.
  [Current behavior](RECONNECT_CONTINUITY.md#current-two-sessiondirect-save-review-corrections-2026-12-21)

### BTX-003

* [ ] [GitHub #48](https://github.com/smartin77/BroTracker/issues/48): intermittent
  incomplete startup Pattern readback. Repeat fresh-start/reconnect restoration
  without manual Load; verify every cell/complete bytes and bounded missing-record
  failure/recovery. Successful ordinary restoration is narrower than issue closure.
  [Evidence](../_backyard/save-owner-qualification/REPORT.md)

### BTX-004

* [ ] [GitHub #49](https://github.com/smartin77/BroTracker/issues/49): retained-Tune
  Sample admission, replacement and cancellation. Audition and existing-Sample
  replacement have a supported retained-Tune path. Keep owner acceptance open
  and qualify rejection, restoration and reconnect ownership using the
  [Instrument scenarios](TEST_SCENARIOS.md#instrument-screen).

### BTX-005

* [ ] [GitHub #50](https://github.com/smartin77/BroTracker/issues/50): MIDI completion
  stall/cleanup (`fault 8`, `midi-transfer`) can block checkpoint admission. Capture a trigger,
  add its regression and qualify repeated playback/edit/STOP/checkpoint completion
  without reconnect; retain explicit safe failure under injection. Cause unconfirmed.
  [Evidence](../_backyard/save-owner-qualification/REPORT.md)

## Resolved incidents and feature gaps

Resolved IDs **BTX-006, BTX-007, BTX-008 and BTX-009** remain reserved; do not
renumber them. Remaining Undo/Redo, Sample mutation and arrangement gaps are below.

## Approved implementation roadmap

The production replacement will use one-byte message identifiers and a compact
binary envelope over the existing CDC, COBS and CRC32 mechanisms. Deliver it
through coordinated Teensy, Windows BTX and dArkOS BTX updates, with one final
production protocol and no legacy text compatibility. Keep version, capability
and validation fields needed for safe operation and future extension. Minimize
parsing, buffering and traffic while preserving realtime isolation, ownership
and recovery consistency. Detailed wire layouts remain design candidates until
the corresponding implementation task is approved.
[D0054, D0063 and D0064](ARCHITECTURE_DECISIONS.md)

The current PAT cell blocks provide a verified baseline. At 140 BPM, deployed
Windows BTX and Teensy accepted 256-cell targets in 101–157 ms. Existing native
tests and dArkOS build/package checks do not replace physical dArkOS qualification.

1. **Complete.** Windows BTX observes asynchronous CDC opening on the existing
   service tick and retains bounded rediscovery after failure. Native regressions
   passed. In three matched debug runs per build on Windows/Teensy, median
   configured-port recognition fell from 969 ms to 42 ms, and median editor
   readiness from 3,394 ms to 2,755 ms. Normal logging also passed same-boot
   adoption on monitor 2. [Measurements](../_backyard/windows-btx-startup-optimization/REPORT.md)
2. **Foundation complete in native fixtures.** The binary envelope, handshake,
   message IDs, request lifecycle and priority STOP admission are implemented.
   Production message migration and cutover follow in the steps below.
   [Binary USB wire contract](USB_APPLICATION_PROTOCOL.md)
3. Implement binary Pattern publication, preview, sparse edits, prepared
   targets, block readback, and state and receipt reconciliation in fixtures.
   Production CDC integration and timing qualification remain for cutover.
   [Binary USB wire contract](USB_APPLICATION_PROTOCOL.md#pattern-messages)
4. Migrate the remaining communication families while preserving SD and
   ownership gates.
   - **4A. Binary BTT transfer.** Shared pump and binary endpoints implemented
     in fixtures. Production cutover and hardware qualification remain.
   - **4B. Session and ownership.** Typed session, checkpoint, restart and
     recovery exchanges implemented for native fixtures. Coordinated CDC
     integration and physical verification remain.
   - **4C. Storage operations.** Binary storage exchanges and BTX
     reconciliation implemented in native fixtures, including named
     direct-write completion, failure and cancellation, and checked
     standalone Pattern import. D0066 named backups remain recovery files.
     Reset-safe receipts, production cutover and hardware qualification
     remain deferred.
   - **4D. Instrument communication.** Complete at the native fixture boundary.
     Covers collection and parameter readback, stopped mutations, retained-Tune
     visit ownership and rollback, Sample Browser audition, and cooperative
     waveform scheduling into the BTX cache. Production cutover, hardware
     qualification and deferred Instrument features remain open.
   - **4E. Transport and telemetry.** Complete at the native fixture boundary.
     Includes transport commands and confirmed controls, priority STOP,
     position, meters, performance, device and resource diagnostics, and
     startup SD/WAV preparation and inspection. The shared-link regression
     covers partial TX, congestion, lifecycle and operation-result delivery.
     Production dispatcher integration remains part of the coordinated cutover.
5. Optimize recovery and consolidate state requests. Measure same-boot adoption,
   recovery after a changed checkpoint and reboot recovery. Preserve D0064 STOP
   checkpoint priority, reuse unchanged checkpoints and require verified adoption.
   Keep persistent BTX caching and cache-based ownership adoption deferred until
   these simpler optimizations have been measured.
   - Before cutover, replace the 32-bit connection epoch in the frame header
     with a 64-bit Connection Session ID. Establish and verify it during the
     handshake. It identifies the USB connection independently of the saved
     Tune session and application ownership. Retain the full Boot ID for the
     handshake, reboot detection, recovery and ownership verification.
     Remove the repeated 16-byte Boot ID from ordinary application payloads.
     Fence frames from older connections and boots before admission. Preserve
     request correlation, integrity checking and the priority STOP slot.
     The header grows from 12 to 16 bytes, for a net reduction of 12 decoded
     bytes per ordinary frame with equivalent application data. The binary-only
     cutover needs no compatibility with earlier wire versions.
   - Evaluate the most payload the existing 576-byte RX and TX arrays can
     carry. A 16-byte header, four-byte CRC and 552 payload bytes make
     572 decoded bytes. The current COBS writer's worst case adds two
     full-run codes, the initial code and the delimiter, fitting exactly
     576 wire bytes. A 553-byte payload would require up to 577. Subtract
     the four-byte BTT offset for 548 data bytes. The waveform block's
     remaining 14-byte prefix leaves 538 bytes. Round down to a four-byte
     boundary for 536 PCM bytes and retain the existing sample/frame
     alignment rules. These numbers describe envelope capacity.
   - The existing four 512-byte BTT slots have 2,048 bytes of storage.
     Binary BTT currently grants four 492-byte blocks, or 1,968 bytes.
     Four 548-byte blocks would require 2,192 bytes, 144 more than the
     slots hold. The current pump copies one complete block per slot.
     The 512-byte SD read/write and direct-write comparison paths also cap
     individual operations. A 536-byte waveform block would require 550
     bytes of payload staging with its remaining prefix. The current block
     builder borrows 512-byte payload storage. Evaluate reuse and bounded
     splitting or packing within the same storage before raising the cap. Retain the 512-byte payload cap if the larger
     limit requires more Teensy RAM, permanent buffers, extra realtime
     processing, or more than eight ITCM banks. Preserve audio refill,
     playback timing, STOP priority, and the existing waveform playback
     limit of 64 PCM bytes per 25 ms.
   - Measure framed wire efficiency, CPU cost, stack and linked memory during
     step 5. Prioritize Teensy realtime playback integrity, then low Teensy
     resource consumption, then USB efficiency.
6. Complete the coordinated binary-only cutover. Remove obsolete text commands,
   parsers, serializers, queues where redundant, fallback and compatibility-only
   negotiation. Keep readable diagnostics in host tools.
7. Measure and optimize production Teensy resources. Compare ELF/map Flash, ITCM
   banks, DTCM and RAM2, plus stack, heap, queue peaks, foreground processing,
   USB throughput, audio/MIDI timing and sample-refill deadlines. Preserve the
   eight-bank ITCM budget and eight channels without PSRAM. Verify the RAM1
   initializer candidate in a linked build before claiming savings.
8. Simplify the playback engine and BTX navigation for fixed 32-row Patterns
   under D0063. Remove paging and page suffixes in stages, preserve four rows
   per quarter note and 384 PPQ, and retain mixed-length behavior until migration.
   LPB remains deferred. Remeasure linked memory and callback costs. Qualify
   wider channels and optional PSRAM separately.
9. Implement direct BTX MOD import into native BTT v2. Preserve source files,
   report unsupported or lossy conversions and validate converted output in
   native playback. Follow D0031, D0056 and D0063.
## Other development work

### MIDI Connect

* [ ] Integrate standalone MIDI Connect directly into BTX after the
  architecture and UI are designed. The Windows and dArkOS keepers currently
  read the shared BTX configuration. FM-1 is the primary test device, and
  H4MIDI remains supported and the default.

### Pattern paging: next implementation

Follow the [approved navigation/playback contract and mode table](UI_SCREEN_MAP.md#future-pattern-paging---owner-agreed-draft-not-implemented).
The full contract remains intended behavior. The same-Pattern foundation below is
implemented with automated coverage and owner-confirmed physical acceptance
of single-Pattern paging and editing.
See the [implementation report](../_backyard/pattern-paging/REPORT.md).

* [ ] In the fixed-32 architecture, make PgUp/PgDn navigate between Patterns
  during STOP as well as playback. Preserve D0054 Pause/Continue behavior.
* [ ] Qualify platform-specific held-edit release barriers and JOES04 listening
  separately. Multi-Pattern and Tune playback acceptance remain open.
* [ ] Investigate the owner's report that some expected JOES04 Samples are
  inaudible. Check MOD conversion, Sample bindings, SD loading and playback.
  The root cause is unconfirmed.
* [ ] Tune playback: PgUp/PgDn browses distinct POS entries, including duplicate
  Pattern references, changing display only. Keep the browsing view after release
  and internal page boundaries; restore now-playing POS/page at actual next-POS
  transition. Further browsing updates view without changing playback.
* [ ] Qualify physical R2 and both approved handheld direction mappings.
* [ ] Physically qualify legacy target entry pages during accelerated browsing.
* [ ] Qualify displayed POS separate from authoritative TUN playback context
  when TUN playback is implemented.

### Pattern workspace and screen map

* [ ] Add independent section focus and restore the grid cursor. Qualify
  navigation shortcuts, focus appearance and scrollbar geometry.
* [ ] Display the actual BTX working Tune order, including repeated POS entries,
  playback context and independent edit focus. Add secondary mouse viewport controls.
* [ ] Design detailed POS/PAT editor operations, validation and interactive
  mutation for Stopped only. Keep Repeat Start and configurable repeats deferred.
* [ ] Add Effect Event visualization and qualify final FX colors on hardware.
  Implement the selected-cell section and FX editing and execution in separate work.
* [ ] Implement the approved Info, Mixer, Export, Project Settings and System
  Settings routes and screens. Keep actionable errors in the main workflow.
* [ ] Design and implement validated BTX-local runtime overrides, including
  persistence, startup/restart rules and safe-config recovery.

### Playback modes and seamless transitions

* [x] Integrate prepared PAT targets, foreground edits, contextual readback
  and activation-bound editor ownership. Native regressions covered concurrent
  edits, stale targets, Pause/Continue and rollback. Deployed Windows/Teensy
  checks covered accelerated browsing, ribbon following and handoff.
  [Scheduler](SCHEDULER.md#prepared-pattern-transitions)
  [Navigation](ARCHITECTURE_DECISIONS.md#approved-navigation-and-playback-intent)
* [ ] Connect the displayed POS to Tune playback when TUN is implemented.
* [ ] Extend the Windows/Teensy PAT handoff qualification to sustained streaming,
  wider timing stress and physical dArkOS playback.
* [x] Reuse preview staging for frozen snapshot readback. Verify the shared
  lifetime in native tests and measure the linked RAM saving in `teensy41_dev`.
* [ ] Evaluate further production Pattern buffer reuse before increasing channel
  capacity, including the independent submitted and accepted-pending payloads.
* [x] Move the 10,509-byte working-session serialization scratch from DTCM to
  RAM2. Verify production ELF placement and run native storage regressions.
* [ ] Qualify the relocated scratch on physical Teensy hardware for SD
  storage behavior and timing.
* [ ] Measure edit reconstruction on physical Teensy hardware.
* [ ] Consider 9–16 channels on PSRAM-equipped hardware after resource and timing
  qualification. Preserve eight-channel operation without PSRAM.

* [ ] Implement approved Home/End and standalone Select release mode cycling,
  preserving Select chords, double Select+Start Exit and current transport bindings.
  A single left click anywhere on the mode indicator cycles forward under the
  same transition rules.
* [ ] Implement selected-POS Tune start, default continuous looping and POS 01
  wrap, and seamless PAT/TUN transitions at actual Pattern end using authoritative
  playback context. Preserve POS on PAT changes.
* [ ] Physically verify the uppercase PAT header on dArkOS. Windows live captures
  cover Playing, Browsing, Pause and STOP. [Header contract](BTX_CONTROLS.md#pattern)
* [ ] Obtain owner decisions on pending requests, Pause and overlapping transitions,
  and pending-mode indication. Keep configurable Stop At End and Live deferred.
  [D0056](ARCHITECTURE_DECISIONS.md#approved-playback-modes-and-transitions)

### Later Pattern proposals

* [ ] Assess a separate explicit Play Page action; do not conflate it with entry
  at the selected page during Pattern switching.
* [ ] Design/qualify deferred Live mode for seamless realtime Pattern selection/
  reordering in live arrangement. Ordinary Tune POS browsing is display-only.
* [ ] Keep 16-row UI work deferred and preserve existing 16-row format support.

### MOD import: remaining work

The partial offline four-channel `M.K.` converter already emits native BTT, WAVs
and `IMPORT.md`; native reader/preservation checks exist. This is not faithful
MOD playback. [Tool and limits](../tools/mod_import/README.md)
[Output evidence](../_backyard/mod-import/NAME_RESULTS.md)

* [ ] Verify converted Tune/sample output in actual BroTracker playback, including
  the order and playback flow of converted 32-row Patterns.
* [ ] Assess and agree native order-list sequencing and pattern transitions using
  the [sequencing work below](#sequencing-and-pattern-lengths); preserved orders
  and repetitions do not establish runtime song sequencing.
* [ ] Assess remaining tempo/speed changes, Sample loops, default volume,
  tuning/pitch approximation and unsupported effects against native timing and
  [Sample work](#instrument-and-sample). These are not approved effect/loop semantics.
* [ ] Prioritize naturally compatible native effects (volume, pan/balance, sample
  start offset as justified) in separate small tasks. Follow
  [native effect architecture](EFFECT_EVENT_ARCHITECTURE.md#mod-import-compatibility)
  and D0031/D0056; do not adopt legacy quirks or require full MOD compatibility.
* [ ] Continue explicit unsupported/lossy reporting and source/output preservation
  checks: patterns/orders/repeats, stable sample IDs, PCM, names and final paths;
  use new output directories and extend example conversions only as scoped.

External parsing/conversion stays on the host; Teensy owns realtime execution.
Project/Module packaging and XM remain deferred. Reuse existing
[import/flow decisions](ARCHITECTURE_DECISIONS.md), not a new compatibility specification.

### Sequencing and Pattern lengths

* [ ] Design native order sequencing, Pattern Break/Position Jump, transition
  ordering, sounding audio/MIDI and deferred OFF handling, optional Stop At End behavior and
  temporary playback ranges. Resolve FX conflict/invalid-target and undo rules.
  [D0056](ARCHITECTURE_DECISIONS.md) [Scheduler](SCHEDULER.md)
* [x] Complete the authorized physical SD cleanup and migrate the retained named
  Tunes and both canonical session payloads to BTT v2. Verify originals and the
  synchronized backup, and exercise current and rollback selection offline
  against the installed session bytes. [Migration guide](BTT_MIGRATION.md)
* [ ] Remove temporary v1 writing after the migration phase and retire legacy
  runtime decoding once the retained-session and project transition is complete.
* [x] Verify BTT v2 boot recovery and named Tune validation on the replacement
  FAT32 card. Exercise JOES04 looping, contextual edits, prepared target
  replacement and late-target handling through the production serial path.
* [x] Verify Windows BTX startup from the saved v2 session, Load/Save
  navigation, theme checkpoint and BTX reopen, and JOES04 transport,
  Pattern handoff and reversible edits in the deployed UI.
* [ ] Review Flash placement of other foreground-only protocol literals
  if a production link crosses another RAM1 vector-table alignment boundary.
* [ ] Reclaim the RAM1 vector alignment step introduced by explicit checkpoint
  recovery. The production link adds 244 bytes net read-only data and 780
  bytes net padding. Disassembly shows a 308-byte RAM1 initializer for the
  foreground recovery offer's local `CompleteSessionInfo`. Evaluate explicit
  zeroing or fieldwise initialization and verify the emitted code and map.
  Saving at least 47 net bytes before the vector table is estimated to
  restore 1,024 linked RAM1 bytes. The two recovery status literals account
  for 39 bytes of raw string payload and are secondary Flash candidates.
* [ ] Evaluate compact storage for the staged recovery lineage only if RAM2
  pressure warrants it. A binary 16-byte lineage in place of its 33-byte
  text representation could save 17 payload bytes before alignment. Keep
  validation and round-trip behavior and check linked savings. The offer
  and loader already reside in RAM2 and share the existing loader buffers.
* [ ] Review secondary automatic checkpoint triggers and storage frequency
  after STOP and normal-close qualification.
* [ ] Defer 16-row migration until suitable playback-flow FX exist.
* [x] Guard the interactive Windows BTX instance and preserve the last
  restorable monitor coordinates on close.
* [ ] Review dArkOS interactive instance handling if direct and Ports
  launches need a common host-wide guard.
* [ ] Design BTX whole-Pattern and single-channel Copy/Paste using the Tune's
  common length and checked Pattern edit ownership. Preserve instrument
  identities, realtime playback and user data. Resolve shortcuts, clipboard
  scope, cross-Tune compatibility, overwrite and undo before implementation.
  [Copy/Paste](UI_SCREEN_MAP.md#future-pattern-and-channel-copypaste)

### Controls and UI

* [ ] Consolidate Load/Save action, Name, browser navigation and confirmation UX;
  preserve accepted drafts, Quick Save target semantics and checked ownership.
* [ ] Integrate future Tune title and Instrument Name/Description editor callers
  with field-specific validation; keep title separate from filename.
* [ ] Align practical B/Escape behavior across contexts. Separately assess moving
  L1+D-pad actions to an ergonomic R1 layout, resolving existing beat/BPM collisions.
* [ ] Design configurable bindings, SDL device profiles and bad-mapping recovery;
  qualify device-specific OS hotkeys separately. [UI/UX](UI_UX_ARCHITECTURE.md)
* [ ] Add keyboard pitched-note/octave entry and mapped Undo/Redo; decide held-key
  transaction grouping. [Current controls](BTX_CONTROLS.md#pattern)
* [ ] Review cursor/edit/mute presentation and a dedicated disconnected-device UI.
* [ ] Define mixer controls and gain/headroom policy, keeping instrument/track gain,
  master volume and tracker mute distinct. [Audio architecture](TEENSY_AUDIO_ARCHITECTURE.md)
* [ ] Implement the [planned reusable UI suites](TESTING.md#planned-reusable-windows-ui-suites)
  using the [regression catalogue](TEST_SCENARIOS.md) and existing test infrastructure.
  Add individual-scenario and complete-suite runs, including nested-directory
  Tune reload and broader navigation and listening qualification.

## BTX ownership, storage and recovery

* [ ] Extend editing/arrangement and portable UI composition in BTX, with checked
  complete BTT/session snapshots on Teensy SD; broader UI and legacy conversion
  remain open. Finish protected replacement and actionable close-failure UX.
  Unsent/uncheckpointed work is unsaved; undo persistence is deferred.
  [Current storage](FILE_FORMATS.md#approved-two-sessiondirect-save-implementation-2026-12-21)
* [ ] Re-inventory Teensy pattern copies after the ownership/storage changes and
  remove only superseded editor/projection/session/scratch storage. Measure RAM
  reclaimed and prove audio/transfer/rollback lifetimes; do not treat the old
  14-structure audit as 14 BTT files or promise the whole coordinator reservation.
  [Prior audit](../build/btt-streaming-memory-review/REPORT.md)
* [ ] Review remaining provisional BTT profile/ID/presence rules, fixed16/sparse16
  and bounded seekable current/next buffering. Validate admission, dirty ownership,
  source-change enforcement, jump invalidation and separate FX runtime state.
  [Format proposal](FILE_FORMATS.md#btt-v1-proposal--awaiting-review)
  [Buffering](FILE_FORMATS.md#current-working-and-next-pattern-buffering)
* [ ] Resolve prefetch depth/deadlines, prepared-data exhaustion/disconnect safety
  and bounded instrument preparation. Transfer complete Patterns with all three FX
  lanes; preserve refill/audio/MIDI priority and avoid host-timed note delivery.
* [ ] Define remaining reconnect/reset reconciliation among BTX edits, bounded
  playback and SD-durable generations. Keep no automatic START/replay/cache overwrite;
  another terminal must not depend on previous-terminal files.
  [Continuity](RECONNECT_CONTINUITY.md)
* [ ] Deferred: reassess durable COMMIT intent/result records, QUERY/recovery,
  retirement and power-loss qualification against the current direct-Save path.
  Existing codec/adapter do not establish runtime durability; do not automatically
  expand persistent recovery. [Existing proposal](../_backyard/btt-named-commit/PERSISTENT-RECORD-PROPOSAL.md)
* [ ] Extend STOP/ACK entry coordination for other unconfirmed-stopped states;
  review the retained-work recovery route and guard every future file-operation
  entry/dispatch. Confirmed IDLE needs no extra STOP; Paused is not stopped.
  [Transport boundaries](FILE_FORMATS.md#transport-boundaries-requirements-and-current-guards)
* [ ] Reconcile D0030/screen-entry wording with stopped-only Tune/Project/Module
  operations and live Instrument exceptions. Seamless Tune loading analysis stays
  deferred until PSRAM, then needs memory/source/handoff/continuity assessment.
* [ ] Extend unavailable-reference display/relinking beyond current Sample support,
  preserving original paths/settings, unsupported values and distinct effective
  fallbacks. See [retained-Tune Sample qualification](#btx-004).
* [ ] Deferred: specify `.btproj` representation and Project Load/Save/lineage,
  sample collection, project-relative paths and separate rebuildable project cache;
  update the browser's `.btx` filter when Project UI is scoped. BTM packaging stays
  deferred. [Project scope](FILE_FORMATS.md#btproj--brotracker-project)
* [ ] Physically qualify interrupted writes/card failures, separately powered USB
  removal during playback, retained edits and reboot without observed disconnect;
  preserve honest uncertainty and last-good session recovery.
* [ ] Verify waveform-cache reuse/partial resumption after actual Teensy power loss
  and on-device ArkOS cache persistence. [Cache](INSTRUMENT_FOUNDATION.md#persistent-terminal-waveform-cache)
* [ ] Report serial ownership by another BTX distinctly from device absence;
  investigate recorded handheld port-disable/disconnect without assuming its cause.
  [Platform limits](MIDI_FOUNDATION.md#open-issues-and-platform-limits-2026-10-31-updated-2026-11-03)
* [ ] Physically qualify executable-relative config/safe-config, PT8211/h0,
  logging rotation/archive failure and differing ArkOS/dArkOS mappings/images.
  [Configuration](LOGGING.md#configuration-and-recovery)
* [ ] Verify handheld UTC synchronization, RTC power-loss retention and raw FAT
  timestamps with terminal offset. [Clock exchange](LOGGING.md#teensy-wall-clock-exchange)

## Instrument and Sample

* [ ] Review the [instrument-file foundation](INSTRUMENT_FILE_FOUNDATION.md):
  shared BTT/preset schema, engine-scoped parameters, resource context, preservation
  and acknowledged Load/Save. Layout/extension/IDs and Save-during-playback remain open.
* [ ] Add Instrument-screen A audition at acknowledged Sample default pitch;
  keep A on Load WAV opening its browser. [Controls](BTX_CONTROLS.md#instrument)
* [ ] Define embedded WAV Title versus user-edited Sample descriptions and support
  Instrument Name/Description, including MIDI synth settings and patch notes.
* [ ] Define Sample start/end and transpose independently of Root Note/Fine Tune;
  decide loop handling, loop-tempo matching and optional original-tempo/musical-length
  metadata. [Sample format](SAMPLE_FORMAT.md)
* [ ] Evaluate complete PCM acquisition for eligible short Sample waveforms and
  verify the JOES04 observation. Measure prepared PCM and transfer costs on Windows
  and dArkOS before setting thresholds. Retain progressive refinement for longer
  sources. [Waveform fidelity](INSTRUMENT_FOUNDATION.md#deferred-short-sample-waveform-fidelity)
* [ ] Add waveform zoom and precise visible source-frame editing; design persistent
  nondestructive slicing, Pattern slice selection and both playback modes. FIT and
  its display cache already work. [Waveform](INSTRUMENT_FOUNDATION.md#sample-waveform)
  [D0060](ARCHITECTURE_DECISIONS.md)
* [ ] Specify Instrument entry from headers, OFF timing fields and IDs outside 01-99.
  [Instrument screen](UI_SCREEN_MAP.md#3-instrument-foundation)
* [ ] Design separate Instrument Load/Save and editor undo histories. Extend Synth
  waveforms/oscillator/envelope/filter controls; Synth2 remains a separate future engine.
  [Synth](SYNTH_FOUNDATION.md)
* [ ] Keep guarded live Sample/instrument loading; future Sample Save is unavailable
  while Playing. Instrument-file Save during playback still needs processing,
  consistent-snapshot and SD I/O analysis; no blanket live-preset permission.

## Hardware and physical validation

* [ ] Qualify physical dArkOS controls and audible playback.
* [ ] Investigate original-card BTT validation/I/O corruption under interleaved
  named reads/private writes; source-only bytes passed, the recovery candidate did
  not repair it. New storage paths do not establish a filesystem/hardware diagnosis.
  [Evidence](../build/btt-original-card-io-fix/REPORT.md)
* [ ] Repeat physical CDC measurements on ArkOS with suitable USB connectivity;
  qualify production audio/MIDI scheduling, sample-refill deadlines and dirty acquisition
  separately from isolated Windows throughput/silent-audio success.
* [ ] Complete isolated BTT/SD diagnostic card/filesystem/off-card hash and collision/
  failure evidence. Qualify actual production stack/IRQ/heap peaks, namespace/media
  policy and SD deadlines; provisional reservations and stopped tests are insufficient.
  [Diagnostic](../tools/btt/DEVICE_DIAGNOSTIC.md)
* [ ] Qualify streaming on fragmented files/other cards, extreme aggregate pitch,
  long mixed loads and physical I/O failure; investigate SD initialization fault and
  separate CDC startup receive overflow. Dedicated-card success does not settle
  full-capacity authenticity, write throughput, listening or power-loss recovery.
  [Streaming](SD_SAMPLE_STREAMING.md#remaining-checks)
* [ ] Verify R36H `[audio] swap_channels` off/on with isolated signals. Physical
  reversal was reproduced; its cause and compensation acceptance remain open.
* [ ] Keep residual bridge crackle/latency tuning deferred; investigate analog hum
  and charging/power separately. [Bridge closeout](BRIDGE_POP_CLOSEOUT_20261021.md)
* [ ] Measure internal audio versus external MIDI onset/jitter/drift; qualify mute,
  NOTE OFF and transport on real equipment. Scope the approved selectable MIDI
  backends separately; USB-host investigation stays deferred.
  [MIDI direction and limits](MIDI_FOUNDATION.md)
* [ ] Measure Pause/Continue/restart, simultaneous triggers and deferred OFF;
  stress cross-channel edits, backpressure and stale recovery. Separate edit-to-applied
  latency from audible onset; measure callback/full-graph sustained headroom.
* [ ] Qualify handheld Root Note/Fine Tune, held/reversed value stepping, OFF timing,
  double-chord Exit/release order and stressed edit/reconnect. Check physical mute,
  master volume, clipping and Synth envelope/retrigger under mixed playback;
  Windows checks are not handheld acceptance. [Controls](BTX_CONTROLS.md)
* [ ] Validate Audio Shield output/input/control/codec processing and present/absent/
  conflicting-hardware detection across wiring, supply and cold starts before any
  automatic route choice; explicit selection remains authoritative.
* [ ] Evaluate DSP/audio-graph and 0/8/16 MiB PSRAM layouts for capacity, copy/CPU
  cost and DMA/cache contention. [Memory](TEENSY_MEMORY_ARCHITECTURE.md)
* [ ] Investigate Shield front-panel connector/jack/USB wiring and electrical/
  mechanical compatibility before choosing parts. [Front panel](AUDIO_SHIELD_AMPLIFIER.md#future-front-panel-sourcing-and-wiring-investigation)
* [ ] Move legacy AudioTestSource out of the production firmware tree while
  retaining its diagnostic build. [Testing](TESTING.md)
* [ ] Review documentation hierarchy. Keep ordinary user-facing documentation
  concise and accessible. Move detailed engineering, diagnostic and development
  material to lower-level documents or appropriate subdirectories. Preserve
  architecture decisions, references and technical evidence while removing
  duplication between documentation levels.
