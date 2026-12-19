# TODO List

## Current task: BTX-managed working tune and bounded Teensy playback

* [x] Document the owner's approved 2026-11-29 ownership split: BTX working model,
  editing, order planning and musical/UI session composition; Teensy realtime
  playback and checked storage; BTT and exactly one current session on Teensy SD.
  Supersedes full Teensy editor/session-model ownership. Documentation only.
* [x] Implement the host-only shared BTX complete BTT working-model API: explicit
  validated export-candidate adoption into independent RAM, stable-ID read access,
  local note/assignment/OFF timing edits to multiple existing patterns and BPM,
  immutable validated complete snapshots and separate working/snapshot revisions.
  Preserve FX/opaque content; no live-editor/reconnect rerouting or durability claim.
  Focused preservation/failure/lifetime tests and host memory/platform evidence:
  `build/btx-working-tune/REPORT.md`.
* [ ] During BTX working-model integration, inventory the then-current pattern
  copies and remove superseded Teensy editor/session/snapshot storage. The previous
  audit found **14 pattern-bearing structures**, approximately **21.5 kB** payload
  (21,532 bytes), **not 14 complete BTT files**. Retain only justified bounded
  realtime/prefetch state and report measured RAM reclaimed. Do not assume all
  copies can be removed; no migration is implemented by the boot-identity task.
  Reuse `build/btt-streaming-memory-review/REPORT.md`.
* [x] Connect native Windows/ArkOS BTT LOAD controls to actual device LOAD, reviewed
  binary current download, full validation and transactional host RAM adoption.
  Stable selected-pattern/BPM edits update the complete model; failures preserve
  drafts and block stale publication on mismatch. No new disk transfer candidates
  or Teensy buffers. Evidence: `build/btx-btt-load/REPORT.md`.
* [x] Rehydrate complete current accepted BTT on fresh host/clean reconnect through
  validated binary download plus revision/selection/destination context. Preserve
  dirty host authority, session cursor/view/mute and STOP priority; bounded retries
  on revision change. No named-file reload, new Teensy tune buffers or Save/As.
  Automated/build/physical qualification: `build/btx-btt-context-restore/REPORT.md`.
* [x] Correct retained-BTT startup readiness discovery using explicit BTBTT1 STATUS,
  production-faithful native discovery replies, bounded pre-admission/exit waits
  and rejected initial readback recovery. Host-only; no new Teensy storage/RAM.
  Physical qualification of the correction remains pending a new launch approval;
  preserve the failed run in `build/btx-btt-context-restore/physical/`.
* [x] Add an unchanged session-derived audit BTT regression (4472 bytes, golden
  SHA-256 pinned in tests/fixtures) through explicit native GUI-controls LOAD,
  stopped-device admission, MAP, binary download, full host adoption and checkpoint.
  Compare all cells/sections, stable IDs, MIDI channels and Sample path/tuning.
  Invalid/source-I/O failures preserve prior host/document. Current native path
  exposed a physical post-download readback gap; host-only bounded fresh-ID
  retries and explicit exhaustion failure now cover that gap. Repaired-delivery
  GUI qualification on2026-12-04 exhausted both retries: end-to-end LOAD remains
  failed on that delivery. A later host-only receive-worker fix removes the forced
  sleep between queued batches; unchanged4KiB storage, deterministic byte-pressure
  regression and same-client raw hardware comparison pass. Headless complete audit
  adoption and approved GUI LOAD/controls/STOP/exit SAVE now pass (505ms,zero
  retries). Note reversal passed60->59->60 under configured PgUp direction;
  an ascending increment was not exercised. Post-exit bytes match golden.
  All failed physical runs are preserved; lower USB/driver discard site unobserved.
  Original-card exFAT validation/I/O discrepancy remains unresolved. Evidence:
  `build/btt-audit-load-fix/REPORT.md`.
* [ ] Original-card BTT device validation/I/O repair remains unresolved. Bounded
  traces localize corruption to interleaved named reads/private snapshot writes:
  source-only CRC matches golden, but source sector reads after writes repeat
  the first 512 bytes. The blocking-stop data-inhibit recovery candidate clears
  CDIHB on hardware but does not restore correct bytes; candidate and temporary
  tracing were removed. Normal firmware restored; no GUI qualification or
  filesystem/hardware-cause claim. Evidence: `build/btt-original-card-io-fix/REPORT.md`.
* [ ] Remaining integration: extend the BTX working-model ownership beyond selected-pattern edits
  and bounded Teensy playback/storage boundary, reusing the existing memory audit,
  validated codecs/export, SD transaction/recovery and audio engine.
  Do not further extend the Teensy editor model or implement the audit's proposed
  duplicate-overlay refactor as the next task.
* [x] Specify one proposed bidirectional complete-snapshot bulk transport:
  negotiated binary CDC framing, 512-byte payloads, four-frame windows, separate
  verification/commit/application and bounded RAM/recovery. Priority is realtime
  audio/MIDI/refill, then Teensy RAM/work reduction, then useful throughput.
  Existing 64-byte hex export remains compatibility-only. Design evidence:
  `build/btt-bulk-transfer-design/REPORT.md` and
  [protocol proposal](FILE_FORMATS.md#proposed-bidirectional-bulk-snapshot-transfer-2026-11-29).
* [x] Implement the isolated native framed codec/link/credit pump with fake
  transports/sources/sinks: 512-byte/four-frame bounds, partial/zero IO, independent
  STOP/CANCEL with partial TEXT, Busy isolation, delimiter recovery and rollover.
  Fixed buffer/state guards, no-pump-heap checks, focused Debug/optimized Release
  tests and Windows/ArkOS compilation: `build/btt-bulk-codec/REPORT.md`.
  This isolated slice did not provide production storage or physical qualification;
  later upload/inspection/scoped-commit milestones are recorded below. Durable
  receipts, session/editor integration and loaded realtime qualification remain open.
* [x] Add isolated generated-data CDC diagnostic firmware and Windows/ArkOS client
  with real link negotiation, bounded admission/host batching and focused adapter/
  legacy checks. No SD or production dispatch. Evidence and memory inventory:
  `build/btt-bulk-usb-diagnostic/REPORT.md`.
* [x] Physically verify isolated Windows CDC upload/download at 4 KiB, 64 KiB and
  1 MiB with exact integrity, stalls/full windows, priority controls and reconnect.
  Owner waived unsaved-state restoration; current normal firmware was prebuilt,
  restored and identity/IDLE verified with serial closed. Diagnostic entropy startup
  corrected without changing production identity or pump buffers. Measured host
  polling trial reverted for no consistent benefit. `build/btt-bulk-usb-diagnostic/REPORT.md`.
* [ ] Repeat physical CDC measurements on reachable ArkOS with a suitable USB path;
  separately qualify production audio/MIDI scheduling and sample-refill health.
  Isolated high-speed/silent-audio results do not close those gates.
* [x] Correct production boot-identity readiness with once-only TRNG initialization
  after blocking boot work and bounded low-priority foreground polling. Reuse the
  diagnostic source/policy without caches/buffers; verify stable reconnect and new
  identity on controlled restart, leaving normal firmware IDLE and serial closed.
  `build/production-boot-identity/REPORT.md`. This identity slice added no bulk integration.
* [x] Integrate link-only binary CDC ownership in normal firmware: guarded explicit
  negotiation with cached valid boot identity, framed existing-parser TEXT and real
  STOP, nonblocking single-writer output, unsupported OPEN without storage work,
  fresh reconnect without replay. Reuse 640-byte command workspace; measured target
  RAM1 +480 and RAM2 +3,200 bytes, unchanged ITCM bank allocation. Focused native
  and stopped Windows physical evidence: `build/production-bulk-link/REPORT.md`.
  Later production storage milestones are recorded below; session/editor integration,
  physical ArkOS and loaded audio/MIDI/refill qualification remain separate gates.
* [x] Add stopped-only binary current-retained-BTT download over the production CDC
  owner: separate object/selector discovery, existing immutable export lease,
  frozen generation/length/CRCs, bounded <=512-byte source steps and checked host
  validation. Preserve single-operation Busy, priority STOP/cancel and no replay;
  later VERIFIED-only upload and scoped named commit are recorded below; session
  and editor Save integration remain open. This download slice used RAM1 +32 bytes,
  RAM2 unchanged, fixed pump buffers/window unchanged. Windows physical bytes
  match legacy export and verified private fixture; SD read measured up to 138 us,
  so filled slots survive polling-budget yields. `build/production-bulk-download/REPORT.md`.
  Dirty acquisition timing, physical ArkOS and loaded realtime qualification remain
  separate gates. Retain the 14-pattern-structure migration follow-up above.
* [ ] Resolve prefetch depth/deadlines and safe prepared-data exhaustion/BTX
  disconnect behavior; do not select a policy implicitly. Complete prepared
  patterns include all three FX lanes; no host-timed individual-note delivery.
* [ ] Design reconnect reconciliation among BTX working state, bounded device
  playback and SD-durable generations; no automatic START/CONTINUE or cache
  overwrite. Another terminal needs no previous-terminal files.
* [ ] Design bounded instrument preparation and coordinate the completed snapshot
  upload/checked-commit backend with working-model ownership. Preserve playback
  priority, stopped Load/Save, settled-edit/readiness and successful session-save
  activation barriers; do not duplicate the existing transfer/storage implementation.
* [ ] Move full editing/arrangement and portable UI composition to BTX, with
  verified complete BTT/session snapshots on Teensy SD. Host RAM/cache and unsent
  or uncheckpointed edits are unsaved. BTT is music only; session adds portable UI;
  undo persistence remains deferred.
* [ ] Review removal/reduction candidates after replacement: Teensy full-document
  editor coordination, retained edit/projection copies, legacy session buffers
  and duplicated foreground scratch. Prove transfer/audio/rollback lifetimes;
  do not promise recovery of the whole 38,720-byte coordinator reservation.

### Save/Pattern qualification and agreed next sequence

* [x] Implement Tune Save/Save As, checked destination/session handoff and selected
  Pattern export. Actual root/replacement/nested saves, root Tune reload and
  session continuation passed within the [qualification scope](../_backyard/save-owner-qualification/REPORT.md).
  Listening, nested reload and unavailable Undo/Redo were not passed by substitution.
* [x] Complete retained-Tune Pattern import using read-only PREAD, checked slot
  mapping and complete snapshot adoption. Actual export - edit - import, session
  continuation and subsequent Tune Save/reload passed. This supersedes the earlier
  retained-policy Pattern Load rejection; the surrounding close failure remains
  [BTX-001](#btx-001). [Completion evidence](../_backyard/pattern-load-completion/REPORT.md)
* [x] Qualify post-STOP restart on installed production firmware; owner witnessed
  and accepted transport. Do not request a redundant owner transport check.
  [Fix and acceptance](../_backyard/post-stop-restart-fix/REPORT.md)
* [ ] Resolve the current issues below and plan the separate
  [reusable Windows suites](TESTING.md#planned-reusable-windows-ui-suites).
  Broad qualification and physical fault/power-loss checks remain open.

1. Owner merges current work into master.
2. Start the basic Amiga MOD importer in a separate Codex thread.
3. Address UI in batches alongside importer work.
4. Keep known bugs visible; link regressions and fixes to stable IDs below.

`.btproj` and `.btm` remain deferred. No merge or framework implementation is
part of this documentation task.

### Current known bugs (2026-12-18)

IDs are permanent: retain them when resolved and cite them in fixes/regressions.
Report closure means the reporting task ended, not that every observed defect is
fixed. Evidence under `_backyard` is local/ignored and must remain available for
review; it is not a tracked deliverable. Unknown causes below are not diagnoses.

#### BTX-001

[GitHub #46](https://github.com/smartin77/BroTracker/issues/46)

**Open, confirmed - close/checkpoint timeout after Tune reload.** Reproduce:
Save a test Tune, reload it through the UI, then close immediately. Close reaches
its overall deadline and reports not-saved/uncertain; later restoration does not
prove that checkpoint succeeded. Impact: no confirmed exit persistence receipt.
Cause unconfirmed. [Evidence](../_backyard/pattern-load-completion/REPORT.md#actual-ui-qualification).
Done when repeated saved-script reload - close runs receive the exact session
Save ACK within the existing overall bound and restored complete bytes/context
match; retain explicit uncertainty on injected failure.

#### BTX-002

[GitHub #47](https://github.com/smartin77/BroTracker/issues/47)

**Open observation - direct Close during playback is slower than Enter - Close.**
Reproduce both routes from the same playing Tune/state. Impact: visible exit delay;
no established timing distribution, cause or universal timeout claim. Track the
owner-reported comparison separately from BTX-001. Existing close design has one
6500 ms overall deadline ([design/fix evidence](../_backyard/startup-blockage-fix/REPORT.md#implemented-fix));
[successful transport/exit evidence](../_backyard/post-stop-restart-fix/REPORT.md)
does not measure this comparison. Done when the Transport suite records input ?
STOP ACK - checkpoint ACK - process-exit timings for both routes over repeated
matched runs, and direct Close has no unexplained additional wait and meets an
explicitly agreed latency bound. Preserve honest failure outcomes.

#### BTX-003

[GitHub #48](https://github.com/smartin77/BroTracker/issues/48)

**Open, confirmed intermittent - startup Pattern readback incomplete.** Reproduce:
fresh GUI restoration can exhaust three readback attempts; later ordinary Tune
Load recovers. Impact: startup cannot adopt a usable document. Missing legacy
snapshot cell records were captured; the discard/transport cause is unconfirmed.
[Initial failure](../_backyard/save-owner-qualification/REPORT.md#concrete-defects-and-limits),
[later missing-record evidence](../_backyard/pattern-load-completion/REPORT.md#failed-attempts-and-concrete-limits).
Windowed Pattern import passed but did not change legacy startup readback. Done
when repeated fresh-start/reconnect scripts validate every expected cell and
complete bytes without manual Load; missing-record injection must fail explicitly
and recover within bounded retries without partial adoption.

#### BTX-004

[GitHub #49](https://github.com/smartin77/BroTracker/issues/49)

**Open, confirmed - sample admission/cancellation conflicts with retained-Tune policy.**
Reproduce: during playback visit Instrument 6, select another WAV, press P, then
Enter twice to confirm replacement; Escape requests cancellation. PLAY/EDIT are
rejected with `retained-tune-or-load-busy`; host pending/rollback can outlast its
normal timeout, leaving Unknown/Waveform unavailable and blocking return/clean
checkpoint. Impact: no audition/replacement and delayed cancellation/uncertain
close. [Valid sample reproduction and preservation evidence](../_backyard/save-owner-qualification/REPORT.md#case-results),
[policy analysis](../_backyard/transport-after-upload/ANALYSIS.md#concrete-code-findings-and-confidence).
Done when UI availability matches supported policy and correlated rejection/
Cancel settle promptly within documented bounds, preserve original assignment and
release only safely completed ownership. Supported retained-Tune sample mutation
and browser OK/Cancel redesign remain separately scoped/deferred; do not bypass
ownership guards to obtain a pass.

#### BTX-005

[GitHub #50](https://github.com/smartin77/BroTracker/issues/50)

**Open, confirmed occurrence - MIDI completion stall blocks checkpoint admission.**
Reproduce context: playback with live edits in the Save qualification; fault 8,
cleanup pending and `midi-transfer` checkpoint rejection blocked immediate
Load/Save entry. Deterministic trigger/cause unconfirmed; Save is not established
as the cause. Impact: workflow blocked, completion/persistence unconfirmed until
recovery. [Evidence](../_backyard/save-owner-qualification/REPORT.md#concrete-defects-and-limits).
Later healthy telemetry/close does not close this occurrence. Done when a captured
trigger has a regression and repeated UI playback/edit/STOP/checkpoint runs settle
MIDI cleanup and exact checkpoint ACK within bounded waits, without reconnect;
fault injection must retain safe explicit failure.

### Resolved incidents and feature gaps

* **BTX-006 - resolved:** paused/startup automatic-checkpoint Busy flood and host
  service starvation. [Incident](../_backyard/btx-startup-2043/ANALYSIS.md),
  [readiness/STOP/close fix](../_backyard/startup-blockage-fix/REPORT.md), and
  [post-upload zero-flood evidence](../_backyard/transport-after-upload/ANALYSIS.md).
  Do not carry the old flood forward as current startup readback BTX-003.
* **BTX-007 - resolved, owner accepted:** deferred command loss after STOP and
  rejected STATUS remaining pending caused blocked restart/false connection loss.
  [Production fix and eight actual UI cycles](../_backyard/post-stop-restart-fix/REPORT.md).
  This does not close MIDI completion BTX-005 or sample BTX-004.
* **BTX-008 - resolved:** retained-Tune standalone Pattern Load policy rejection
  and delayed failure from the earlier Save qualification. Replaced with checked
  read/import/adoption; [actual UI completion](../_backyard/pattern-load-completion/REPORT.md).
  Undefined slots and differing channel counts deliberately reject atomically.
* **BTX-009 - resolved:** general priority STOP overtook an already queued START
  while retaining it, reversing the existing START-then-STOP contract. The
  `!start_queued_` guard preserves that order without a cancellation policy.
  Linux PTY regression verifies ordering, acknowledgement, no residual START,
  ordinary STOP and partial-write ownership. [Evidence](../_backyard/tune-save-ci-diagnosis-20261219/CI_TEST_FIX_RESULTS.md).
  This finding does not diagnose or close the Closing incidents BTX-001/002.
* **Feature gaps, not regressions:** Undo/Redo have no mapped UI actions
  ([controls](BTX_CONTROLS.md#pattern)); native API capability does not qualify a
  UI workflow. No second-Pattern editing route was found in the qualification.
  Broader arrangement, supported sample replacement and Project/Module operations
  remain unavailable/deferred, distinct from misleading admission in BTX-004.

### After basic saving: MOD import and initial effects

* [ ] Later UX batch: consolidate Load/Save action, Name and browser navigation
  and confirmation presentation. Preserve accepted Tune Save drafts, committed
  Quick Save target semantics and checked Save/Save As ownership; the focused
  host workflow is not a navigation-framework redesign.

* [ ] Analyze owner-supplied Amiga MOD examples, then implement the importer in BTX:
  convert naturally supported data into the native model and extract samples into a
  normal development folder alongside `.btt`. Report unsupported features rather
  than expanding the realtime engine for full legacy compatibility. BTX owns import,
  editing and composition; Teensy executes realtime playback.
* [ ] Use those examples to prioritize separately scoped nondestructive effects:
  volume, pan/balance, sample start offset and others as justified. Assess order
  sequencing, tempo changes and sample loops as dependencies, reusing the open
  sequencing/timing and Sample-loop tasks below. Final `.btproj` representation and
  operations and `.btm` packaging remain deferred; a normal development folder is
  sufficient initially.

### Current implementation record (older Teensy model)

* [x] Complete accepted-BTT export to a validated BTX-owned candidate. Preserve this
  independent transfer capability and its fault/cancellation reporting; it does
  not establish session persistence. Evidence: `build/btt-export/REPORT.md`.
* [x] Add BTSC v1 complete accepted-BTT payload to the existing SD session
  transaction and boot reader, preserving cursor/mute/lineage and legacy readers.
  Pin/stream/validate/compare complete bytes, retain prior recovery on failure,
  separate blocked runtime admission and preserve the original BTT Save destination.
  Debug/optimized Release tests, normal firmware memory and dedicated-card fresh
  boot/export/Save verification: `build/sd-session-complete-btt/REPORT.md`.
  This covers explicit stopped session SAVE, not automatic retained-document
  autosave, ordinary edit overlays or broad portable UI.
* [x] Retained BTT selected-pattern note, instrument-assignment and NOTE OFF timing
  edits within existing geometry, plus BPM, through shared BTX preview/publication.
  Keep accepted working intent, published playback and session/BTT durability
  separate. Merge through stable-ID mapping into verified streamed complete
  snapshots for stopped checkpoint/export/BTT Save; preserve FX, unrelated music,
  definitions/paths and optional unknown data. Evidence:
  `build/btt-pattern-edit-persistence/REPORT.md`.
These completed slices record the current implementation; they do not establish
the new BTX working-model boundary. Broader editing/arrangement must be designed
in BTX rather than by extending device overlays. Portable UI, autosave, protected
replacement, legacy conversion and exit failure UX still need integration with
complete checked SD checkpoints. Preserve prior recovery bytes, stopped boot,
confirmed-IDLE/acknowledged STOP, readiness and separate session/BTT durability.

Authoritative scope: [ownership and open design](FILE_FORMATS.md#teensy-sd-current-session-ownership-contract-2026-11-28).
Audit reused: `build/btt-streaming-memory-review/REPORT.md`. Undo persistence,
project directories, sample collection and cache packaging remain deferred.

## BTT Foundation implementation record and remaining work

* [x] BTT Foundation ownership documentation draft: define tune ownership, external
  references and lossless preservation of unavailable resources/settings; align
  BTP sample collection and project waveform cache boundaries. This is a draft,
  not implemented persistence. [File formats](FILE_FORMATS.md#btt--brotracker-tune)
  [D0032](ARCHITECTURE_DECISIONS.md#d0032---brotracker-file-and-container-formats)
  Historical project name BTP above; the current reserved designation is `.btproj`.
* [ ] BTT v1 format proposal — awaiting review: stable tune/pattern/instrument
  identity, order list, addressable binary envelope, lossless saved fields,
  reference bases, bounded loading and recoverable saves. Review proposed limits,
  sequencing choices and memory/backing ownership before implementation.
  [Proposal](FILE_FORMATS.md#btt-v1-proposal--awaiting-review)
* [x] Measure bounded pattern access in a native host-only experiment: fixed and
  independently decodable sparse layouts, 8/16-bit numeric FX IDs with three
  slots, repeated order IDs, FX-only/zero/unknown data, direct file access and
  malformed/capacity cases. No application, firmware or FX execution integration.
  [Measurements](FILE_FORMATS.md#host-only-pattern-measurements)
* [ ] Review fixed16 as the pattern baseline and optional smaller sparse16, ID
  namespace/presence rules, bounded seekable section interfaces and current/next
  buffering. Keep every profile limit provisional; validate device admission,
  refill-first scheduling, jump invalidation, dirty-pattern ownership, separate
  FX runtime state, prefetch deadlines and failure policy before integration.
  [Buffering design](FILE_FORMATS.md#proposed-currentnext-pattern-buffering-and-deferred-validation)
* [x] Implement the provisional host-only bounded envelope/TLV
  validator and rewriter: byte-identical no-edit roundtrip with explicit defaults,
  then a BPM edit retaining unknown optional data, unresolved references and
  explicit unsupported values. Separately verify insertion of absent Sample
  C-3/00 tuning defaults, corruption rejection and fake-store write failure.
  All proposed profile limits still await review. Keep UI Load/Save integration
  separate. Preserve all three FX slots and numeric unknown effects on rewrite;
  use bounded file-backed access without a whole-file allocation.
  Caller-owned candidates, owned immutable backing contracts, sequential block
  reads, direct stable-ID materialization, capacity/short-I/O failures and fake
  reopen/compare/promotion checks are covered. Fixed16 remains the baseline;
  decoded pattern storage uses naturally aligned arrays with a size-budget
  regression check: 7,684 bytes per buffer and 15,368 for two on the measured
  host ABI. Codec assignments and device admission remain provisional.
  [Validated host subset](FILE_FORMATS.md#host-only-envelopeschema-foundation)
* [x] Assess Teensy 4.1 without PSRAM using the production teensy41_dev build,
  target layout probes, identical-layout diagnostic map/stack build and isolated
  reservation link. Two compact patterns remain 15,368 bytes. A proposed 64 KiB
  RAM2 BTT arena has static capacity room; reliable runtime admission is still
  unproven. Preserve the existing sample/session/publication/rollback state.
  [Target assessment](FILE_FORMATS.md#teensy-41-without-psram-compilelink-memory-assessment)
* [x] Implement the isolated fixed-capacity FsFile immutable backing/arena
  prototype and actual four-call uint32_t/std::min portability fix. Three fixed
  slots, generation-file mutation exclusion, checked arena lifetimes, zero counted
  bounded-path ownership allocations, host fault tests and real ARM compile/link
  verification are complete. No production handler or playback integration.
  [Prototype](FILE_FORMATS.md#isolated-bounded-backingarena-prototype)
* [x] Isolate candidate resource admission: real singleton path refs, saved stable
  IDs/values and backing spans, initial-pattern-only source requirements, fallible
  ownership, rollback/cancellation and simulated stopped handoff. Host fault and
  real path/source regression tests plus target compile/layout evidence are saved.
  No second path pool or PCM caches, and no production integration.
  [Resource prototype](FILE_FORMATS.md#isolated-candidate-resource-admission)
* [x] Expose a narrow generation-checked candidate source pin API in the existing
  streaming producer, preserving the separate rollback mask and binding/voice
  protections. Real fake-SD tests cover reclaim/discard, failed/cancelled jobs,
  stale reuse, capacity, reset, exhaustion and repeated path/source ownership.
  [API and adapter boundary](SD_SAMPLE_STREAMING.md#candidate-source-pins-2026-11-27)
* [x] Implement the developer-only real SdSampleStreaming SourceService adapter:
  checked pins, asynchronous Pending/Ready admission, owned job tickets,
  refill-first service, scoped cancellation and checked close/quarantine retry.
  Real fake-SD/path tests and measured ARM adapter/lifecycle budgets are saved.
  [Adapter contract](SD_SAMPLE_STREAMING.md#developer-btt-sourceservice-adapter-2026-11-27)
* [x] Place selected cold BTT validation/rewrite/backing mutations in Teensy flash
  with a host-neutral abstraction. Identical-root/object/reservation comparisons
  reduce isolated ITCM by 8,288 bytes, return nine banks to eight and restore
  32,768 DTCM bytes; production hot paths and code/data sections are unchanged.
  Shared materialization/read helpers and asynchronous admission/adapter work
  remain in ITCM. Cache/SD timing and stack/heap peaks remain unqualified.
  [Placement evidence](FILE_FORMATS.md#cold-btt-code-placement-2026-11-27)
* [x] Prepare the opt-in stopped-only `teensy41_btt_diagnostic` image: explicit
  serial RUN, exclusive private files, native deterministic fixtures, real
  FsFile rewrite/reopen validation and cooperative candidate prepare/cancel
  cycles, checked cleanup and scoped duration/memory/ownership observations.
  Compile/host evidence is saved. The first physical run failed during rewrite;
  its logs and untouched on-card artifacts remain evidence.
  [Owner commands and limits](../tools/btt/DEVICE_DIAGNOSTIC.md)
* [x] Diagnose the first physical failure: real SdFat rejects beyond-EOF seek,
  unlike the original fake. Reproduce the rewrite failure, implement bounded
  EOF growth, and separate sticky I/O history from current cleanup resources.
  Preserve genuine quarantine and first-failure evidence. Host regressions pass;
  corrected stopped-only physical run passed both cases, 16 async cycles and
  final cleanup; normal firmware restored/identity checked. [Findings](../tools/btt/DEVICE_DIAGNOSTIC.md#first-physical-failure-and-software-correction)
* [x] Run corrected physical BTT/SD diagnostic once in fresh private directory
  `iofix-261127-b-8d351f`: both cases, 16 async cycles and final cleanup passed;
  complete serial/upload identity evidence saved under `build/btt-device-io-fix/`.
  Existing evidence retained; normal `teensy41_dev` restored and HELLO identity checked.
* [ ] Independently record card/filesystem and off-card output hashes; validate
  physical collision/failure evidence on private artifacts. Stopped-only success
  does not establish production stack/heap/IRQ admission, concurrent playback
  deadlines, media/source policy or FAT power-loss recovery.
* [x] Implement the first stopped-only production BTT load transaction behind
  `BTBTT1 LOAD <stable-pattern-ID> <SD-path>` in `teensy41_dev`: private sealed
  snapshot, Candidate/source admission, stable-ID projection, coherent existing
  audio handoff/ACK, legacy completion acknowledgement and full saved ownership.
  The initial projection refuses FX and unavailable required behavior. Legacy
  session writes/editing were blocked in this initial slice; BTSC now permits
  explicit stopped session SAVE while editing remains blocked. Real
  coordinator/producer fake-SD tests, target build/maps/lifecycle figures and
  read-only device status are under `build/btt-stopped-load/`.
  [Contract and limitations](FILE_FORMATS.md#stopped-only-developer-btt-load-2026-11-27)
* [x] Verify stopped-only production LOAD on an owner-authorized dedicated test
  card (2026-11-28): native sine/no-FX fixture staged/reopened/hash-verified on
  identified FAT32 K:, safe eject, then owner-confirmed Teensy installation.
  Real publication ACK/Complete-ok, pattern 503/BPM 137.50/notes/runtime-slot facts,
  stopped reconnect/ephemeral lineage and invalid-FX rejection with unchanged
  accepted tune passed. Final corrected normal firmware identity/IDLE/Empty was
  verified. Evidence: `build/btt-production-load-verification/card-20261128-b0c00c11a2/`.
  Reset and dedicated-card isolation replaced the original exact-state restoration
  prerequisite; the original card was untouched. Historical 2026-11-27 blocked
  preflight remains preserved in the parent directory. No listening, runtime
  stack/heap/IRQ admission or power-loss recovery claim; test SD evidence retained.
  Owner confirmed powered-off reinstallation of the original card after serial
  closure; no further device commands were issued.
* [x] Correct stopped-load member destruction order after fresh unoptimized host
  tests exposed Candidate leases calling an already-destroyed SdSourceService.
  Keep the service alive through candidate destruction; existing Debug and
  Release stopped-load tests pass. Dedicated-card protocol LOAD subsequently
  passed; original-state restoration was not tested.
* [x] Implement bounded FsFile-backed BTT Save storage transaction, without a
  serial command/UI or production integration: full saved-document/backing pin,
  Rewrite/Save exact comparison, exclusive candidate, checked sync/close/reopen,
  validated canonical/previous promotion, rollback and explicit recovery cleanup.
  Debug/Release actual-adapter fault/regression tests, repeated ownership and
  allocation counts, Teensy compile/link/layout/stack evidence are under
  `build/btt-save-backend/`. Isolated incremental reservation is 8,256 RAM2 bytes;
  normal production reserves nothing for this unintegrated backend.
  [Contract](FILE_FORMATS.md#bounded-fsfile-save-backend-2026-11-28)
* [x] Integrate ordinary BTT Save to the successful active LOAD's original path:
  `BTBTT1 SAVE/SAVEGET/RECOVER` v1, monotonic boot-lifetime request ledgers,
  full immutable saved data through FsSave, stopped/settled dispatch, explicit
  owned recovery and unchanged active playback/resources/ephemeral lineage.
  Reuse LOAD scratch; measured increments are 1,248 RAM2 / 1,024 RAM1 data /
  3,808 ITCM bytes, with eight banks unchanged. Debug/Release coordinator,
  backend and shared-policy regressions and actual-HEAD map builds are saved
  under `build/btt-stopped-save/`. No BTX UI, Save As or tune editing.
  [Protocol and lifetimes](FILE_FORMATS.md#stopped-only-production-ordinary-btt-save-2026-11-28)
* [x] Physically verify the new ordinary Save protocol/output on the dedicated
  FAT32 SanDisk after rejecting an initial nonmatching card without writes and
  the owner's powered-off card swap. CID-checked fresh fixture, production
  LOAD/Save/repeated Save/reload/readback, duplicate and Playing/Paused rejection,
  failed-LOAD destination and ephemeral reconnect passed. Independent read-only
  export exactly matches 7,714 native expected bytes and host CRC checks; no
  recovery siblings or legacy session files appeared. Same current normal image,
  initialized IDLE, empty loader and matching media verified; serial closed.
  This is separate-helper file export, not direct card-reader byte inspection.
  Evidence (including failed preflights): `build/btt-stopped-save/`. Later scoped
  Save As backend preserves tune identity/title; new-copy identity and product
  UI/edit lifecycle remain open. Runtime
  resource admission and interrupted-write/power-loss qualification remain open.
* [x] Fix production loader reuse of an existing backing directory after real
  SdFat rejected repeated mkdir. Validate/open/checked-close the namespace with
  persistent quarantine ownership; never overwrite a regular file. The corrected
  fake reproduces the old failure; 15 stopped-load cases and 14 affected CTest
  entries pass, including foreign-file preservation and directory-close faults.
  Corrected hardware LOAD/reconnect/invalid-FX cleanup passed. Successful snapshots
  remain test evidence; checked in-process retirement of the final active owner
  and post-run off-card inventory remain outside this verification.
* [x] Bound private disposable snapshot acquisition across retained filename
  collisions (2026-12-01). LOAD uses one positive occupancy probe/exclusive-create
  attempt per foreground turn, at most 256 names; boot/edit snapshots share the
  allocator. Unknown I/O remains fail-closed, distinct from name-window exhaustion,
  slot capacity and live writer ownership. Immutable pins, generations, checked cleanup/quarantine and previous
  tune/Save destination remain owned. See `build/btt-load-snapshot-collision/`
  for native reproduction, Debug/Release injection tests, normal target memory
  and separately qualified physical protocol/file evidence. Finite namespace
  windows, synchronous boot/edit work, media exclusivity and power-loss/loaded
  realtime/listening qualification remain limits.
* [x] Apply the owner's private SD retention policy: current working BTT plus at
  most one selected backup of the same document, with temporary transaction
  candidates counted. Retire superseded edit/LOAD owners after handoff and pins;
  after validated session selection/recovery, remove obsolete generated private
  files from prior boots with a bounded resumable sweep. Preserve named tunes,
  Samples, instruments, unrelated paths and the independent current session.
  Checked I/O failures remain explicitly pending; status/retry never hide
  quarantine. Evidence: `build/btt-private-file-retirement/`. This does not reclaim
  or close the separate TODO for superseded Teensy RAM pattern copies during
  BTX ownership migration. Power-loss and loaded realtime/listening remain open.
* [x] Add production complete BTX BTT snapshot upload through the existing bulk
  link to VERIFIED only: separate candidate capability, immutable host source,
  checked private backing/seal/raw CRC/full schema validation, explicit lease,
  guarded cancellation/disconnect cleanup and quarantine evidence. Reuse loader
  registry/scratch and frame buffers. Unbound COMMIT is Unsupported; no current music,
  destination, session, named-file or saved-revision changes in that slice; Save Tune
  stayed disabled then. Native adapter/fault tests and layout evidence: `_backyard/btt-upload`.
* [x] Physically qualify the production Windows upload-to-VERIFIED path: three
  complete uploads/releases and reuse, plus mid-transfer CANCEL and priority STOP.
  Current BTT bytes, accepted destination and available runtime/session facts matched
  before/after; no named Save or playback start. Transfers measured 250–276 ms;
  endpoint max step reached 19,940 us, including synchronous SD/schema work, not a
  hard realtime bound. Bounded integrity checks did not hash all samples or named
  files. Evidence, including failed attempts: `_backyard/btt-upload-physical/REPORT.md`.
* [x] Fix Windows asynchronous-write completion ordering exposed during physical
  upload. Production transport regression tests and the subsequent hardware uploads
  passed; preserve the failed attempt and scope of verification in
  `_backyard/btt-upload-physical/REPORT.md`.
* [x] Add independently capability-gated read-only named BTT target inspection:
  correlated absence/valid integrity/invalid/directory/Busy/I/O/path rejection,
  root/nested SD-relative FAT paths, existing validator/scratch and storage guards,
  checked close/quarantine. No reservation, receipt, commit or UI enablement.
  Native production adapter/fault tests, Windows/ArkOS builds and Teensy ARM
  compilation passed; no physical target-inspection qualification claimed.
  Evidence: `_backyard/btt-target-inspection`.
* [x] Add connection/boot-scoped named commit of a VERIFIED owned BTT candidate:
  independent capability, correlated explicit target/base binding, checked target
  rechecks, cooperative exact-byte FsSave copy/validation/comparison and existing
  promotion/rollback; explicit non-success recovery evidence, owned in-boot cleanup,
  no automatic commit replay or current/destination/session/UI adoption.
  Preserve uploaded tune identity/title. Native production-adapter/fault tests and
  Windows/ArkOS/Teensy ARM builds passed; no physical named-file mutation or owner
  acceptance claimed. Evidence: `_backyard/btt-named-commit/`. Not a durable/reset-safe
  receipt; Save Tune UI was disabled in that backend slice. VERIFIED alone is not saved.
* [x] Add explicit shared BTX Save Tune orchestration: observe the latest editor,
  freeze one complete snapshot, inspect the target, upload the same bytes to VERIFIED
  and bind/checked-commit using existing production APIs. Report Pending, Saved,
  Rejected, Failed or Unconfirmed with target and exact revision/integrity; never
  replay a mutation automatically. Pre-commit release and post-barrier recovery
  ownership remain distinct. Native production-adapter tests and Windows/ArkOS host
  builds: `_backyard/btt-save-workflow/REPORT.md`. No physical qualification claimed.
  This orchestration slice added no destination/current-backing, session or baseline
  handoff; the later separate host named-save baseline is recorded below.
  Persistent records remain unwired; that slice left Save Tune UI disabled. VERIFIED is
  not saved; Saved describes only the frozen named artifact, not later edits.
* [x] Track a document-scoped host named-save baseline, separate from adoption and
  reconciliation: target, exact frozen revision and length/raw/embedded CRC facts
  advance only on confirmed Saved or validated named Load. Later edits remain
  unsaved; VERIFIED, cancellation and non-success never advance it. New Tune and
  successful replacement establish a new lifetime; automatic session restoration
  alone leaves named-file state unknown. Read-only baseline/unsaved accessors only;
  no device destination/backing, session, header or Save Tune UI changes. Native
  tests and Windows/ArkOS builds: `_backyard/btt-named-baseline/REPORT.md`.
  That slice left basic Save Tune integration open; owner acceptance remains open.
* [x] Accept the frozen named Tune target in the existing BTX destination only on
  fully correlated same-document Saved completion, together with the named-save
  baseline. Failures/uncertainty/stale receipts preserve it; New Tune clears it.
  Root/nested destinations remain SD-relative. Device active backing/destination,
  adoption revision and automatic-session lineage/checkpoint consumers are unchanged.
  Host selection is not persisted into device session context or across fresh context
  restoration in that slice; the following integration now supplies the handoff/UI.
  Native regressions and Windows/ArkOS builds: `_backyard/btt-named-destination/REPORT.md`.
* [x] Import standalone `.btp`/legacy `.btdev` into the selected stable Pattern
  in BTX's retained Tune. Keep destination BPM, reject undefined current-slot
  references, compose with the existing lossless model/rewriter and consume the
  verified private upload through stopped publication/adoption/session checkpoint.
  Named Tune Save remains explicit. Root/nested path, preservation, rejection,
  cancellation, dirty-state and session regressions plus actual Windows/Teensy UI
  qualification: `_backyard/pattern-load-completion/REPORT.md`. Tune-wide channel
  mismatch is rejected; legacy unwindowed readback and one post-Tune-reload close
  deadline remain concrete qualification limitations recorded there.
* [x] Wire accepted Name/confirmed General directory to complete Save Tune / Save As
  and authoritative selected-Pattern export. Reuse production inspection/upload/
  checked commit and immutable integrity-bound stopped Load/ACK/checkpoint. Keep
  host document/history/view/selection, same-document lineage and mute; distinguish
  file saved, device applied and session persisted. Hold edits/competing mutations
  during Save, retain STOP, and never replay uncertain mutations. Complete retained
  BTT automatic checkpoints reuse the existing scheduler. Standalone BTDP keeps
  current slot references and external resources; FX/opaque PATT/unresolved-slot
  cases reject explicitly. Fix the binary-failure/TEXT-result ordering race with a
  delayed-report regression. Full native suite and Windows/ArkOS packages plus
  Teensy build/physical evidence: `_backyard/save-completion/REPORT.md`.
  Physical/listening/visual acceptance remains with the owner. Persistent record
  integration, reset reconciliation and power-loss qualification stay deferred.
* [x] Implement the pure 512-byte persistent named-save record codec: explicit
  little-endian fields, CRC/strict validation, caller-owned buffers and unchanged
  decode output on failure. Seven focused native tests and Teensy ARM compilation
  passed. No filesystem or runtime integration, physical verification or durability
  claim. Evidence: `_backyard/named-save-record-codec/REPORT.md`.
* [x] Implement the standalone record-slot storage adapter using checked
  canonical/candidate/previous metadata replacement, exact readback, same-transaction
  increasing sequence and explicit Absent/Valid/Corrupt/Conflict/I/O results. Preserve
  ambiguous evidence; no automatic repair or retirement. Three affected native test
  targets (23 cases) and Teensy ARM compilation passed; no device verification.
  No production namespace creation/reservation. Codec/storage are NOT wired into
  COMMIT, startup or recovery. Evidence: `_backyard/named-save-record-storage/REPORT.md`.
* [ ] Deferred/open: durable COMMIT intent/result integration, reset reconciliation
  and recovery/QUERY, record retirement and power-loss qualification. Preserve the
  existing proposal, codec, storage adapter and recovery evidence; do not schedule
  further persistent recovery expansion automatically. Design evidence:
  `_backyard/btt-named-commit/PERSISTENT-RECORD-PROPOSAL.md`. Basic destination/revision
  and UI integration follow the agreed sequence above, not a durability claim.
* [ ] Complete a production scheduler and lossless Tune Load/Save lifecycle,
  including dirty ownership/recovery and stronger source-change enforcement.
  Physical SD timing and production namespace/media policy remain separate. Validate
  actual stack/IRQ and heap peaks before device admission; 32 KiB stack and
  64 KiB heap remain provisional allowances. SD deadlines, FAT/power-loss recovery,
  playback prefetch, FX execution, UI and transport remain separate work.
* [ ] Extend LOAD/SAVE entry coordination to require STOP/acknowledgement from
  other states that are not confirmed stopped; failed or timed-out STOP keeps
  entry blocked. Confirmed device IDLE with no pending transport command already
  satisfies the stopped precondition and needs no fresh STOP exchange. Review
  the retained-work recovery route separately so its presentation never bypasses
  file-operation guards. Existing Playing/Paused/Done entry already waits for
  STOP and session Save. Add stopped-only guards to every
  future Tune/Project/Module Load/Save entry point, including device handlers;
  Paused and deferred working-session Save are not exceptions for those formats.
  [Transport review](FILE_FORMATS.md#transport-boundaries-requirements-and-current-guards)
* [ ] Reconcile D0030 and general screen-entry wording with the stopped-only
  Tune/Project/Module scope and existing live Instrument exception. Defer seamless
  Tune loading analysis until PSRAM is available, as a prerequisite; then assess
  candidate-state memory, source preparation, safe handoff and playback continuity.
* [ ] Keep guarded Sample/instrument loading available during playback. Make
  future Sample Save unavailable while Playing; leave instrument-file Save during
  playback open for processing, consistent-snapshot and SD I/O cost analysis.

## Instrument and Sample

* [ ] Review the [native instrument-file foundation](INSTRUMENT_FILE_FOUNDATION.md):
  shared BTT/preset schema, engine-scoped parameters, preservation, resource context
  and acknowledged Load/Save integration. Extension/layout/IDs and instrument
  Save-during-playback policy remain open; no codec or plugin loader added.

* [ ] Add Instrument-screen A audition of the acknowledged Sample at default pitch.
  Keep A on Load WAV opening the Sample Browser. [Controls](BTX_CONTROLS.md#instrument)
* [ ] Implement Instrument Name and Description editing and read embedded WAV Title
  for Sample descriptions. Define how metadata and user edits interact.
  [Descriptive fields](INSTRUMENT_FOUNDATION.md#midi-channel-and-descriptive-fields)
* [ ] Physically verify Sample Root Note and Fine Tune on handheld with updated
  BTX and Teensy firmware. Windows BTX and Teensy verified defaults and edits
  on the restored Sample 06, Cancel, and Keep across save and restart. Automated
  checks cover hold acceleration, clamping, source-rate pitch and live triggers.
  [Sample format](SAMPLE_FORMAT.md)
* [ ] Define Sample instrument gain separately from track and master gain.
* [ ] Define Sample start/end behavior and its interaction with slices.
* [ ] Resolve Sample transpose independently of Root Note and Fine Tune.
* [ ] Define Sample loop handling and loop-tempo matching.
* [ ] Define optional original-tempo and musical-length metadata.
* [ ] Add waveform zoom and precise source-frame editing with exact data in the
  visible range. Design loops and persistent non-destructive slicing, including
  Pattern slice selection and both playback modes. FIT visualization and its
  display-only cache already work. [Waveform](INSTRUMENT_FOUNDATION.md#sample-waveform)
  [Slicing decision](ARCHITECTURE_DECISIONS.md#d0060---non-destructive-sample-slicing)
* [ ] Specify Instrument entry from channel headers, NOTE OFF timing fields and
  references outside 01-99. [Screen map](UI_SCREEN_MAP.md#3-instrument-foundation)
* [ ] Design separate Instrument Load/Save and editor undo histories. Extend Synth
  to selectable waveforms and graphical oscillator/envelope/filter controls;
  keep modular Synth2 a separate future engine. [Screen map](UI_SCREEN_MAP.md)
  [Synth foundation](SYNTH_FOUNDATION.md)

## Controls and tracker workflow

* [x] Implement general Load/Save UI, the shared browser, Tune/Pattern filters and
  Show All Files, plus independent BTX General and Sample location ownership.
  Remember confirmed directories without cross-screen leakage; preserve errors and
  selection during filtering. Native controls/browser/input tests and Windows/ArkOS
  builds/packages passed. Bounded physical browser listing/filtering was verified;
  broader physical navigation acceptance is not implied. Evidence:
  `_backyard/load-save-ui/`, `_backyard/load-save-ui-followup/`, `_backyard/file-filters/`
  and `_backyard/browser-location/`. Project actions remain unsupported.
* [x] Implement the reusable BTX draft editor and QWERTY/ABCD on-screen keyboard
  on Windows/ArkOS; integrate Load/Save Name with activation-source presentation,
  explicit validated OK and whole-edit Cancel, independent caret/key focus,
  SDL text input, horizontal scrolling, mouse controls and modal release barriers.
  Existing Pattern filename limits remain; OK never saves. Explicit Pattern Save
  remains Ctrl+S / X with Name focused and editor closed. Tests cover draft rules,
  layouts/case, routing/leakage, raw controller mapping, session exit, placement,
  compact fallback and frame padding. Native/rendering checks and Windows/ArkOS
  builds/packages passed. Owner accepted the shared editor visuals, including the
  square orange key selector and OK/Cancel fill-only focus treatment; this does not
  establish named-save physical/listening acceptance. Evidence: `_backyard/text-entry`,
  `_backyard/text-entry-visual/` and `_backyard/text-entry-fills/`.
  [Shared text entry](UI_SCREEN_MAP.md#shared-text-entry-implemented-for-loadsave-name)
* [ ] Integrate future Tune title and instrument-name editor callers with
  field-specific limits/validation. Keep title distinct from filename. Save Tune /
  Save As and remaining Pattern workflow follow the agreed sequence above;
  Project/Module saving stays deferred. Acceptance of future callers remains open.
* [ ] Move handheld L1+D-pad actions to an ergonomic R1-based layout. Resolve
  collisions with R1+Up/Down beat navigation and R1+Left/Right BPM before changing
  bindings. [Pattern controls](BTX_CONTROLS.md#pattern)
* [ ] Make double activation of Select+Start the handheld exit gesture and align
  practical B/Escape behavior across contexts. Specify the gesture interval and
  test release, held-chord suppression and ordinary Start behavior.
  [Controls](BTX_CONTROLS.md)
* [ ] Design configurable input bindings, SDL device profiles and a recovery path
  that works with a bad mapping. Check device-specific OS hotkeys separately.
  [UI/UX architecture](UI_UX_ARCHITECTURE.md)
* [ ] Design keyboard pitched-note and octave entry, expose Pattern Undo/Redo, and
  decide held-key transaction grouping. [Pattern controls](BTX_CONTROLS.md#pattern)
* [ ] Decide Pattern viewport and 64-row navigation, including off-page playback
  indication; review cursor, edit and mute presentation. Design a dedicated
  disconnected-device presentation. [Screen map](UI_SCREEN_MAP.md)
* [ ] Define mixer controls and final gain/headroom policy. Keep gain, master
  volume and tracker mute distinct. [Audio architecture](TEENSY_AUDIO_ARCHITECTURE.md)
* [ ] Design order-list sequencing, Pattern Break and Position Jump. Specify
  transition ordering, sounding audio/MIDI, deferred NOTE OFF, standalone loops,
  and temporary playback ranges independently of stored pattern length and visible
  rows. [Scheduler](SCHEDULER.md) · [Effect events](EFFECT_EVENT_ARCHITECTURE.md)
* [ ] Specify creation and resize semantics for stored Pattern lengths and apply
  the configured default to new Patterns only. Keep existing 384 PPQ. LPB is a
  deferred project-design discussion. Define MOD effect timing when importer
  work is scoped. [Architecture decisions](ARCHITECTURE_DECISIONS.md)
  [MOD import compatibility](EFFECT_EVENT_ARCHITECTURE.md#mod-import-compatibility)

## Storage, recovery and terminal runtime

* [ ] Complete BTT Load/Save product integration using the existing working-model,
  Load and checked storage backends, following the basic-saving sequence above.
  Preserve tune-owned instrument parameters and unresolved references/settings;
  ordinary device Save must not be assumed to include every current BTX edit.
  [File formats](FILE_FORMATS.md#btt--brotracker-tune)
* [ ] Add unavailable-reference display and explicit relinking for missing/invalid
  samples and unavailable external instruments. Show original paths and saved
  values, failures/unsupported settings, and any effective fallback distinctly.
  [BTT preservation contract](FILE_FORMATS.md#btt--brotracker-tune)
* [ ] Deferred: `.btproj` Project sample collection, project-relative sample
  references and separate rebuildable project waveform caching. Design Project
  Load/Save and establish durable lineage at the project transition boundary.
  [Project format](FILE_FORMATS.md#btproj--brotracker-project)
  [Cache policy](INSTRUMENT_FOUNDATION.md#persistent-terminal-waveform-cache)
* [ ] Deferred: specify the precise `.btproj` Project representation without assuming a
  manifest, codec, directory suffix or packaging layout. Preserve the directory
  containing its BTT, collected samples and rebuildable waveform cache.
  [Project designation](FILE_FORMATS.md#btproj--brotracker-project)
* [ ] In later Project UI work, change the browser filter from `.btx` to reserved `.btproj`.
  Keep unsupported Project actions disabled; this documentation-only decision
  does not implement Project persistence. BTX remains the terminal/UI host name.
  [Current controls and follow-up](BTX_CONTROLS.md#load--save)
* [x] Add Pattern filename entry and explicit `.btp` Save, accepting legacy `.btdev`
  with the existing compatible payload/restrictions; reserve `.btproj` for Project.
  Native save/reload/fault and rendering tests passed; physical `.btp` Save/reload
  is not qualified. Later arbitrary-directory support is recorded below;
  that slice did not export selected patterns from retained BTT. The integration
  above now supplies that export with explicit BTDP limits. Evidence: `_backyard/file-filters/`, `_backyard/text-entry/`
  and `_backyard/docs-project-naming/`. [File formats](FILE_FORMATS.md)
* [x] Support existing standalone Pattern Load/Save at SD root and in nested
  confirmed browser directories, including supported spaces. Save uses accepted
  Name plus `.btp`; Load accepts `.btp`/`.btdev`. Explicit SD-relative APIs and
  capability-gated correlated path commands preserve legacy filename routing.
  Reuse checked atomic replacement; no directory creation or overwrite confirmation.
  Only confirmed success adopts a Pattern destination. Browser startup/fallback,
  remembered directory and mode-change policy are unchanged. Native tests and
  Windows/ArkOS/Teensy builds: `_backyard/pattern-directories/REPORT.md`.
  That slice claimed no physical verification and left retained-BTT export,
  Save Tune UI and sessions unchanged. Current integration/qualification is above;
  persistent recovery expansion remains deferred.
* [ ] Deferred physical fault qualification: session recovery with interrupted
  writes and card failures; do not automatically expand persistent recovery now.
  Test separately powered USB removal during playback for continuity and retained
  edits. Verify detection/recovery if the device reboots without an observed
  disconnect; boot facts and durable session lineage already exist.
  [Reconnect continuity](RECONNECT_CONTINUITY.md#reconnect-protection)
* [ ] Verify persistent waveform reuse and exact partial resumption after a
  confirmed Teensy power loss, plus on-device ArkOS cache path and persistence.
  The owner-assisted reconnect check covers a separate case.
  [Persistent waveform cache](INSTRUMENT_FOUNDATION.md#persistent-terminal-waveform-cache)
* [ ] Report another BTX instance owning the serial connection distinctly from an
  absent device. Investigate the recorded handheld port-disable/disconnect without
  assuming a power, cable or EMI cause.
  [MIDI and platform limits](MIDI_FOUNDATION.md#open-issues-and-platform-limits-2026-10-31-updated-2026-11-03)
* [ ] Physically check executable-relative config and safe-config recovery on
  handheld, including configured PT8211/h0, and exercise logging rotation and
  archival failure on installed builds. Qualify differing ArkOS/dArkOS images
  and device mappings separately where behavior differs.
  [Host configuration](LOGGING.md#configuration-and-recovery)
  [Platform deployment](PLATFORM_DEPLOYMENT.md)
* [ ] Verify Linux BTX UTC synchronization on physical handheld, RTC retention
  after power loss, and raw classic FAT timestamps with a terminal offset.
  [Wall-clock exchange](LOGGING.md#teensy-wall-clock-exchange) · [File formats](FILE_FORMATS.md)

## Audio, MIDI and hardware qualification

* [ ] Physically verify `[audio] swap_channels` on the R36H with updated BTX and
  Teensy firmware. Compare off and on with a channel-isolated signal on the same
  output. Direct `aplay` reproduced the reversal. The physical cause and the
  compensation test remain open.
  [Audio architecture](TEENSY_AUDIO_ARCHITECTURE.md#startup-and-reconnect-protocol)
* [ ] Keep residual bridge crackle analysis and optional latency tuning deferred.
  Investigate analog hum separately and measure the effect of charging/power
  connection. [Bridge closeout](BRIDGE_POP_CLOSEOUT_20261021.md)
  [Audio architecture](TEENSY_AUDIO_ARCHITECTURE.md#accepted-bridge-functionalitycompensation-milestone-2026-11-08)
* [ ] Measure internal audio versus external MIDI onset, jitter and drift;
  qualify external MIDI mute, NOTE OFF and transport edge cases on physical
  equipment. [MIDI measurement](MIDI_FOUNDATION.md#physical-measurement-still-required)
* [ ] Follow the approved shared MIDI scheduling and selectable-backend design
  when scoped. Keep USB-host investigation deferred.
  [MIDI backend direction](MIDI_FOUNDATION.md#approved-direction-shared-midi-scheduling-and-selectable-backends)
* [ ] Qualify streaming with fragmented files, other cards, extreme aggregate
  pitch, longer mixed loads and injected physical I/O failure. Investigate the
  recorded SD initialization fault and the separate CDC startup receive overflow.
  [Streaming checks](SD_SAMPLE_STREAMING.md#remaining-checks)
* [x] Run one isolated comparison on the dedicated owner-supplied SanDisk 32 GB
  FAT32 card (2026-11-28): native deterministic fixture preparation/reopened hashes,
  diagnostic baseline, 8 KiB-ring/4 KiB-read low_ram retriggers and full-file EOF,
  safe storage correctness probe, and original 4 KiB/ten-loop DrumLoop benchmark
  passed. Preserve the larger 22.563 ms observed read tail despite lower p99/duty;
  no stale discard was observed. Write throughput remains unmeasured. Normal
  firmware restored and IDLE verified. No production parameter or original-card
  change; full-capacity authenticity, listening and power-loss recovery remain open.
  [Comparison](REFERENCE_SD_CARD.md#dedicated-32-gb-card-comparison-2026-11-28)
  Evidence: `build/sd-card-comparison/sandisk-20261128-e42d943a6c/`.
* [ ] Measure physical transport and event timing, including Pause/Continue,
  restart at zero, simultaneous triggers and deferred NOTE OFF. Stress rapid
  cross-channel working edits, backpressure and stale recovery; distinguish
  edit-to-applied latency from audible onset. Measure callback and full-graph
  headroom under sustained load. [Playback bring-up](TEENSY_PATTERN_BRINGUP.md)
* [ ] Qualify remaining handheld input edge cases, particularly held/reversed
  numeric stepping, OFF timing, release ordering and stressed edit/reconnect.
  Check physical mute and master-volume transitions, clipping and Synth
  attack/decay and rapid retrigger under mixed playback.
  [Controls](BTX_CONTROLS.md) · [Audio architecture](TEENSY_AUDIO_ARCHITECTURE.md)
* [ ] Validate Audio Shield output/input/control and optional codec processing
  on hardware. Before automatic route selection, qualify detection of present,
  absent and conflicting hardware across wiring, supply and cold starts. Keep
  explicit route selection authoritative.
  [Audio Shield](AUDIO_SHIELD_OUTPUT.md) · [Audio architecture](TEENSY_AUDIO_ARCHITECTURE.md)
* [ ] Evaluate candidate audio-graph processing and optional 0/8/16 MiB PSRAM
  layouts for DSP/Sample capacity, copy and CPU cost, and DMA/cache contention.
  [Memory architecture](TEENSY_MEMORY_ARCHITECTURE.md)
* [ ] Investigate the Shield front-panel connector and jack/USB wiring; verify
  electrical and mechanical compatibility before selecting parts.
  [Front-panel investigation](AUDIO_SHIELD_AMPLIFIER.md#future-front-panel-sourcing-and-wiring-investigation)
* [ ] Move the legacy AudioTestSource hardware tool out of the production firmware
  tree while retaining its diagnostic build. [Testing](TESTING.md)
