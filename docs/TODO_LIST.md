# TODO List

Working checklist. Checked items record their stated outcome, not blanket physical
acceptance. Keep open bugs and deferred work visible; local evidence links do not
replace tracked design documentation.

## Recent completed work

* [x] Tune Save/Save As and selected Pattern export from the complete BTX RAM
  model; named files and session checkpoints are independent. Scoped Windows
  save/reload/reconnect/restart checks passed; listening and fault acceptance remain open.
  [Current workflow](FILE_FORMATS.md#approved-two-sessiondirect-save-implementation-2026-12-21)
  [Physical scope](../_backyard/session-storage-simplification/ACCEPTANCE_BLOCKERS_REPORT.md)
* [x] Import `.btp`/legacy `.btdev` into the selected retained-Tune Pattern with
  checked slot/channel mapping and preservation of surrounding music/BPM (BTX-008).
  [Evidence](../_backyard/pattern-load-completion/REPORT.md)
* [x] Restore reliable post-STOP restart; owner accepted the production transport
  correction. [Evidence](../_backyard/post-stop-restart-fix/REPORT.md)
* [x] Shared Load/Save browser, filters and independent General/Sample locations.
  Bounded physical browsing passed; broader navigation remains to qualify.
  [Controls](BTX_CONTROLS.md#load--save)
* [x] Shared Name draft editor and QWERTY/ABCD keyboard with explicit OK/Cancel
  and modal release barriers; owner accepted its visuals.
  [Text entry](UI_SCREEN_MAP.md#shared-text-entry-implemented-for-loadsave-name)
* [x] Standalone named-save record codec and checked record-slot adapter.
  Not wired into production COMMIT/startup/recovery; no reset-safe receipt claim.
  [Evidence](../_backyard/named-save-record-storage/REPORT.md)
* [x] Double Select+Start Exit: two activations within 400 ms, both buttons
  released between them; consumed button state/release barriers are tracked.
  Automated coverage passed; handheld physical acceptance remains open.
  [Controls](BTX_CONTROLS.md#handheld-exit-implemented)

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

## Next development steps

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

* [x] Add one fixed page for 32-row Patterns and two for existing 64-row Patterns,
  without row scrolling; playback-driven changes preserve cursor channel/field/screen row.
* [x] Stopped/Paused arrows reveal adjacent pages; Windows PgUp/PgDn selects pages
  explicitly within the current Pattern, preserving relative cursor coordinates.
* [ ] In the fixed-32 architecture, make PgUp/PgDn navigate between Patterns
  during STOP as well as playback. Preserve D0054 Pause/Continue behavior.
* [x] Remove Stopped/Paused ribbon; follow fresh, validated same-Pattern playback
  page boundaries and loop wrap. Capture musical edits at absolute coordinates.
* [x] Cancel held value repetition on page changes until physical release/fresh press.
* [x] Preserve D0054 and independent playback continuation; Continue returns to
  the reported playback page after same-Pattern paused browsing/editing.
* [x] Wrap Playing Up/Down within the displayed 32-row page. Previous Beat
  enters its header from the first visible row; Down or Next Beat returns to
  the current page. Beat steps remain page-local.
* [x] Return to the active PAT display on Pause and Continue, preserving the
  pending target during Pause. Cross-screen return remains a separate task.
* [x] Record owner-confirmed physical acceptance of single-Pattern paging and editing.
* [ ] Qualify platform-specific held-edit release barriers and JOES04 listening
  separately. Multi-Pattern and Tune playback acceptance remain open.
* [ ] Investigate the owner's report that some expected JOES04 Samples are
  inaudible. Check MOD conversion, Sample bindings, SD loading and playback.
  The root cause is unconfirmed.
* [x] Route fresh keyboard and mapped R2 presses through the continuous PAT
  page sequence and the contextual target and ownership workflow.
* [x] Implement held PAT listing, release and pending-target display
  behavior across rejection and Pause/Continue.
* [x] Publish contextual firmware POS and validate the incoming activation in
  BTX for post-handoff ribbon and page following.
* [x] Run native PAT navigation, Tune ownership, position telemetry and serial
  regressions. Build Windows and dArkOS BTX and the production
  `teensy41_dev` firmware.
* [ ] Tune playback: PgUp/PgDn browses distinct POS entries, including duplicate
  Pattern references, changing display only. Keep the browsing view after release
  and internal page boundaries; restore now-playing POS/page at actual next-POS
  transition. Further browsing updates view without changing playback.
* [x] Route Shift+PgUp/PgDn and mapped R2 Left/Right to the browsed target's
  entry page, or temporarily browse the active Pattern's pages when no target
  is pending. Restore playback page following on temporary browse release.
* [ ] Qualify physical R2 and both approved handheld direction mappings.
* [x] Qualify Windows fixed-32 accelerated browsing, list bounds, and continued
  playback and editor ownership under state-based handoff protection.
  [D0056](ARCHITECTURE_DECISIONS.md#approved-navigation-and-playback-intent)
* [ ] Physically qualify legacy target entry pages during accelerated browsing.
* [x] Reserve the displayed PAT field's numeric and lowercase page suffix
  space. PAT changes leave the existing POS field in place.
* [x] Display the one-based Tune Pattern list ordinal for sparse stable IDs.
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

* [x] Implement and exercise the internal prepared Pattern transition foundation
  at actual Pattern end, including page entry, Pause/Continue and render rollback.
* [x] Restore working and paused edits after prepared Pattern activation with
  no pending target, with native coverage of local looping and voice continuation.
* [x] Coordinate concurrent active edits and prepared targets in the internal
  player, including incompatible-target cancellation and coincident application.
* [x] Prepare production working edits and internal transition requests in the
  foreground. Verify bounded acceptance, stale rejection and context-tagged
  disposition in native tests and build `teensy41_dev`.
* [x] Expose capability-gated prepared targets and contextual edit/transition
  feedback over USB. Reuse production scratch and verify the protocol and
  controller paths in native tests and the `teensy41_dev` build.
* [x] Integrate prepared target delivery, contextual preview/readback and
  reconnect reconciliation in the BTX communication layer.
* [x] Bind the working Tune and editor to confirmed BTX activations and retain
  outgoing edits in the working Tune RAM.
* [x] Verify adopted single-Pattern Tune recovery after a same-board reboot and
  reconcile unambiguous newer revisions with one fresh contextual preview.
  Native recovery and transition regressions and both BTX builds passed.
* [x] Connect PAT navigation and the displayed PAT identity to the Tune
  activation interface. Preserve POS during PAT playback.
* [ ] Connect the displayed POS to Tune playback when TUN is implemented.
* [ ] Define a supported device persistence path for a working Tune after contextual
  transitions. Current firmware protects legacy writes in that state.
* [ ] Qualify the BTX/Teensy transition path, timing and streaming on hardware.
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
* [x] Display the rightmost PAT indicator in TUNE/BPM/PAT/POS order, with a
  directly drawn triangle and Playing inversion from device state.
* [x] Record owner visual confirmation of Playing inversion and Stopped/Paused
  presentation before label capitalization.
* [ ] Physically verify the uppercase PAT header on Windows and handheld.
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
  access to rows 33-64 through the upcoming Pattern pages.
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
* [x] Approve fixed 32-row native Patterns and the future PAT playback and
  header contract. [D0063](ARCHITECTURE_DECISIONS.md#d0063---fixed-32-row-native-patterns)
* [x] Implement fixed 32-row BTT v2 with implicit length and protected offline
  migration for named v1 Tunes. Preserve split identities and repeated Order List
  references. [Migration guide](BTT_MIGRATION.md)
* [x] Complete the authorized physical SD cleanup and migrate the retained named
  Tunes and both canonical session payloads to BTT v2. Verify originals and the
  synchronized backup, and exercise current and rollback selection offline
  against the installed session bytes.
* [ ] Remove temporary v1 writing after the migration phase and retire legacy
  runtime decoding once the retained-session and project transition is complete.
* [x] Verify BTT v2 boot recovery and named Tune validation on the replacement
  FAT32 card. Exercise JOES04 looping, contextual edits, prepared target
  replacement and late-target handling through the production serial path.
* [x] Verify Windows BTX startup from the saved v2 session, Load/Save
  navigation, theme checkpoint and BTX reopen, and JOES04 transport,
  Pattern handoff and reversible edits in the deployed UI.
* [x] Identify the protected live Tune when fresh BTX cannot verify ownership.
  Preserve the readiness and session-save guards.
* [x] Support same-boot fresh-process adoption after confirmed checkpoint
  and explicit ownership release. Windows and Teensy verified repeated
  normal close and reopen using the same checkpoint without upload.
* [x] Confirm a missing restart CLAIM reply with a bounded retry on the
  original framed connection. Keep the restart proof out of static RAM1.
* [ ] Review Flash placement of other foreground-only protocol literals
  if a production link crosses another RAM1 vector-table alignment boundary.
* [x] Approve explicit recovery from a verified checkpoint when ownership
  adoption is unavailable. Follow D0064 for STOP, normal close and unsaved work.
* [x] Qualify canceled-target checkpointing, explicit recovery and same-boot
  reopen on Windows with a Teensy. Verify STOP saves a changed active PAT
  and normal close reuses that checkpoint without uploading it again.
* [x] Accept fast normal shutdown even when no Closing message is visible.
  Keep closure gated by the actual shutdown workflow and set no minimum display duration.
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
* [x] Verify the Windows position ribbon across a PAT handoff and on pause.
* [x] Qualify Windows accelerated PAT browsing through target commit on JOES04.
  Keep an existing hold through verified handoff and service individual target
  writes faster. Confirm accepted replacement, late-target fallback and both
  fixed-32 list bounds.
* [x] Qualify the session-only contextual checkpoint on production hardware.
  Confirmed normal close, cold recovery of JOES04 PAT 02 and Windows BTX adoption.
  The approved contract is in RECONNECT_CONTINUITY.md.
* [ ] Qualify physical dArkOS controls and audible playback.
* [ ] Update the MOD importer separately and defer 16-row migration until
  suitable playback-flow FX exist.
* [x] Invert the PAT header item for the displayed, verified playing Pattern.
  Keep both highlights 20 logical pixels high and reserve the legacy suffix column.
* [x] Use equal header field gaps and match the PAT and mode highlight padding.
* [x] Guard the interactive Windows BTX instance and preserve the last
  restorable monitor coordinates on close.
* [ ] Review dArkOS interactive instance handling if direct and Ports
  launches need a common host-wide guard.
* [ ] Simplify the native player and BTX navigation in stages. Remove paging
  and page suffixes.
  Preserve four rows per quarter note, 384 PPQ, existing mixed-length
  behavior and regressions until migration. LPB remains deferred.
* [ ] Measure linked memory and callback costs after fixed-32 simplification.
  Preserve eight-channel operation without PSRAM and qualify wider channel
  counts and optional PSRAM separately.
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

## USB application protocol

* [x] Deliver bounded PAT target cell blocks on the existing framed link.
  Keep the CELL fallback, one publication staging buffer, and the verified
  target lifecycle. On deployed Windows BTX and Teensy, 256-cell targets
  reached acceptance in 101–157 ms at 140 BPM.

* [ ] Evaluate migrating all production USB application messages from ASCII
  framing to a compact binary protocol. Consider single-byte opcodes with room
  for expansion, binary numeric parameters and metadata, block-based Pattern
  transfer, and reuse of existing binary transfer mechanisms. Measure parsing,
  formatting and copying costs, USB traffic and throughput, and the actual
  impact on CPU, RAM1, RAM2 and Flash. Assess framing, versioning, integrity
  checks, recovery, compatibility and migration, including whether to retain
  human-readable diagnostic commands. Prioritize Teensy realtime performance,
  low resource use and efficient USB utilization. Keep suitable processing
  on BTX and account for future channel scaling and optional PSRAM.

## Hardware and physical validation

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
