# BroTracker File Formats

The [binary USB application wire contract](USB_APPLICATION_PROTOCOL.md) describes
the deployed binary-only CDC protocol, including BTT transfers. This document
describes native file encodings and storage ownership. Legacy CDC exchanges
below record earlier implementation stages.

The [native instrument-file foundation](INSTRUMENT_FILE_FOUNDATION.md) is a focused
draft for standalone presets and shared BTT definitions with engine-scoped
parameters. It introduces no implemented format or change to existing BTT tags.

The current naming decision is:

| Name / extension | Role and status |
| --- | --- |
| BTT / `.btt` | BroTracker Tune |
| BTP / `.btp` | Standalone BroTracker Pattern; current BTDP encoding |
| `.btdev` | Supported development/legacy Pattern file; same BTDP encoding |
| `.btproj` | Reserved BroTracker Project designation/extension; precise representation open |
| BTX | Terminal/UI host name |
| BTM | Future portable module/container |

`.btproj` replaces the former BTP project designation and the proposed `.btx`
Project extension. The current Project browser filter still uses `.btx`; changing
it to `.btproj` is a required code follow-up, not implemented by this documentation
update. Project actions remain unavailable.

The BTT, `.btproj` and BTM sections are a **BTT Foundation documentation draft** refining
[D0032](ARCHITECTURE_DECISIONS.md#d0032---brotracker-file-and-container-formats).
The corrected Teensy SD session ownership contract below is authoritative product scope.
Production uses BTT v2. The historical BTT v1 layout documents data that can
be validated and migrated offline.
The primary developer firmware has a narrow stopped-only load projection;
see [the production transaction](#stopped-only-developer-btt-load-2026-11-27).
Its layout and limits remain provisional; developer loading is experimental. The isolated
host validator/rewriter subset below is implemented; `.btproj`/ZIP BTM
details remain open. Existing working-session formats below retain their
separately documented behavior.

## Native BTT v2

BTT v2.0 implements the fixed 32-row format approved in D0063. The four-byte
family magic remains `BTT1`. The little-endian major at byte 4 is 2 and the
minor at byte 6 is 0. Directory layout, CRC coverage, section and TLV framing,
Tune metadata, stable IDs, instruments, Order List and cell codecs retain
their v1 layout. A v2 `PATT` requires TLVs 2 (cells) and 3 (codec) and reserves
the former row-count tag 1. Dense payloads contain exactly 32 × Tune channels
cells. Sparse indices address that same range.

Production Tune playback, editing and authoring require BTT v2. All
production runtime Patterns have 32 rows. Internal paging and buffer cleanup
remain later Step 8 work. The existing BTSC envelope is retained. A saved
BTT v1 payload stays recoverable as data with playback blocked. Boot and
reconnect never convert a BTT. The [offline MOD converter](../tools/mod_import/README.md)
writes v2 directly. It splits each 64-row MOD Pattern into two independent
Patterns and expands each Order List occurrence into the corresponding pair.
The shared host workflow prepares the validated BTT and WAV assets before
publishing them together in a local Tune directory. The generated BTT uses
the caller-supplied final SD-relative Sample directory.

See [offline BTT migration](BTT_MIGRATION.md) for conversion limits, backup
handling and usage. The v1 layout and earlier implementation notes follow.

## Approved two-session/direct-Save implementation (2026-12-21)

The owner's latest storage approval takes precedence over historical candidate,
working-BTT and session-before-named-Save descriptions below. In the primary
`BTT_RAM_SESSION` firmware/profile, BTX composes complete immutable native snapshots
from its RAM working model. Teensy owns realtime execution and checked stopped-only
storage (D0034/D0041/D0046); it does not gain a full-Tune RAM buffer.

Internal complete-session versions are only `/BroTracker/current.btsession` and
`/BroTracker/previous.btsession`. Retire oldest previous, move validated current
to previous, then stream/verify new current with the existing BTSC envelope.
An interrupted replacement preserves the last good source; uncertain I/O does not
authorize overwriting it. No working BTT, candidate, scratch payload or sidecar is
created. Startup/reconnect adoption does not write an equivalent representation.

Named Tune Save/Save As writes the frozen validated BTX snapshot directly to the
chosen `.btt`; Pattern export transfers only selected BTDP bytes directly to
`.btp`. Neither forces a session checkpoint or named-file playback handoff.
Named Tune overwrites validate the expected baseline and rename the valid
destination to its single `.previous` sibling (for example
`Tune.btt.previous`) before writing the new file. A failed rotation leaves
the current destination untouched. An interrupted write may leave an
incomplete destination alongside the previous valid Tune. A retry against
an incomplete destination fails baseline validation and leaves the backup
available for explicit recovery. A newly created Tune has no prior version
to back up. Pattern export writes directly without creating a backup.
Coalesced stopped checkpoints and normal-exit persistence remain independent.
Playback-time persistence is not implemented.

Save As changes the host's named destination first. A later independent session
checkpoint persists that destination and updates device `CONTEXT` from the
verified session, both at commit and checked reader rebind. A fresh BTX in the
same device boot adopts that complete session body and matching destination,
without loading the named file, replaying edits or writing another snapshot.
An unconfirmed write is not saved merely because its bytes were sent.

Broader portable UI, arrangement execution and legacy migration remain separate;
older dated implementation sections retain their historical scope. Current
close/reconnect handling is described in [reconnect continuity](RECONNECT_CONTINUITY.md)
and [logging](LOGGING.md#checkpoint-and-recovery-failure-follow-up).

### Current Tune Save / Save As workflow

Save Tune is implemented. In LOAD/SAVE, accept the separate Name draft, choose
the confirmed General browser directory, then use a fresh Enter/A on Name to
open the full-path Save/Save As confirmation. Cancel is initially selected;
only explicit OK starts storage. Name acceptance alone does not save. The target
appends `.btt`; changing name/directory performs Save As with the same Tune
identity/title. Quick Save uses the committed destination, or opens naming when
unnamed. Failed/cancelled saves retain the draft. Only correlated file success
updates the named baseline/destination and browser selection.

Both paths require a complete validated host Tune, stopped/settled admission,
idle storage/transport, synchronized controls and no unresolved recovery:

- The current local `BTT_RAM_SESSION` profile uses `BTBULK1 DIRECTCAP 1` and
  target-inspection capability. It checks and writes the frozen RAM snapshot
  directly, verifies reopened output and reports the checked result. Save does
  not apply a named-file playback handoff or request a session checkpoint.
- The scoped candidate path requires framed candidate upload, `TARGETCAP 1`,
  `COMMITCAP 1 scoped` and `HANDOFFCAP 1` for the complete UI workflow. It inspects
  the target, uploads the immutable snapshot to VERIFIED, binds the operation,
  integrity and expected target facts, then commits once. After correlated Saved,
  the integrity-bound same-document handoff waits for audio application and a
  checked complete-session checkpoint, retaining host history/view/selection/mute.

File saved, device applied and session checkpoint confirmed are separate results.
A later handoff/checkpoint failure does not undo a successful named-file write;
direct Save does not establish either of those later results. Timeout/disconnect
can leave completion unconfirmed; mutations are never replayed automatically.
See [controls](BTX_CONTROLS.md#load--save) and
[scoped completion protocol](../tools/btt/SAVE_COMPLETION.md).

## Teensy SD current-session ownership contract (2026-11-28)

The approved architecture of 2026-11-29 explicitly supersedes the earlier
requirement that Teensy own the full working editor/session model, including the
2026-11-28 application/session-authority wording. Durable location on Teensy SD
is retained; it does not imply ownership of the in-memory editor model.

- **BTX owns the complete in-memory working tune**, editing, order-list planning
  and session composition, including musical and portable UI content.
- **Teensy owns realtime playback**: timing, audio/MIDI, effect execution and
  sample streaming from its SD, plus checked SD storage operations.
- BTX sends complete prepared pattern data ahead of playback, including all three
  FX lanes. Individual notes must not be delivered on host timing. Teensy retains
  bounded playback state: current pattern, optionally the next prepared pattern,
  required instrument/runtime data and sample buffers. The complete editor model
  and arrangement need not reside in Teensy RAM.
- BTT files remain on Teensy SD. BTX loads their complete contents for editing and
  sends complete snapshots back for verified storage. Teensy stores and returns
  the one current session with checked completion; BTX composes its contents.
- Host RAM/cache is not durable session storage. Unsent or uncheckpointed edits
  are unsaved; playback acceptance is not a durable checkpoint.

This is approved target architecture, not a claim about current implementation.
The existing selected-pattern overlays, BTSC checkpoint/boot reader and legacy
readbacks below remain implementation records until deliberately replaced.

- Exactly **one current session belongs on the Teensy SD card**. It preserves the
  complete recoverable working tune plus UI continuation state, independently of
  explicit BTT Save, with the single previous session described above as recovery,
  not user-visible history. Undo persistence remains deferred.
- Windows BTX, ArkOS and other terminals must continue the same work from the same
  Teensy and SD card without files from the previous terminal. BTX may cache data;
  neither a host file nor a host session handoff is required for recovery.
- BTT is an explicitly saved tune on Teensy SD: tune settings, all instrument
  definitions/references/parameters, every pattern, order and all three FX lanes.
  It contains neither UI state nor undo history. Saving BTT does not replace
  session persistence. Corresponding saved musical generations must recover the
  same musical content, even if session and BTT have different encodings.
- Startup restores the current SD session, stopped. New Tune/New Project replaces
  that one session through protected replacement; no selectable session history.
  Reconnect discovers an already-running device's authoritative state and never
  replays a host cache or resumes playback automatically.
- Keep LOAD/SAVE's session-save trigger and activation barrier. Confirmed IDLE
  skips a redundant STOP; otherwise wait for acknowledged STOP, settled edits and
  readiness, then confirmed successful session SAVE before activating the screen.
  Deferred, failed or uncertain saves do not establish success.

### Musical and portable UI boundary

The musical snapshot must include identity/name, persisted tune settings including
BPM, stable IDs/next-ID state, every pattern's dimensions/cells/timing/three FX
lanes, complete order, the full instrument collection and original saved settings/
resource paths, including unused/unavailable/unsupported optional content. Preserve
accepted unknown optional sections/TLVs through the lossless BTT model. Selected
runtime pattern and representable instrument slots are projections, not the tune.
External PCM stays referenced; sample collection/copies are deferred.

Keep working intent separate from its applied/published generation. Capture only
coherent accepted state; host-only edits cannot survive terminal loss until sent,
acknowledged and checkpointed on SD. Uncommitted visit/draft intent needs explicit
representation if it is to be recoverable; do not implicitly Keep or Cancel it.
Classifying mute/gains and future mixer settings as tune-owned versus session-only
is still open. Mute is session context today. Listening volume and platform output
preferences are not implicitly tune settings.

Playback position, voice phase, active notes, MIDI cleanup, queue/request IDs and
connection tokens are transient execution, not persisted musical settings. Restore
must not send START/CONTINUE or promise phase continuity. Preserve current audio
ownership, rollback lifetimes, storage exclusivity and no persistence I/O while
Playing; RAM-only changes can be lost before a safe checkpoint.

Session UI must include screen/sub-screen, cursor, focus, selection (including
pattern/order/instrument identity), scroll/viewport, page/tab, return context and
waveform zoom/range where applicable. Use logical coordinates and stable identities,
not pixel layouts, OS handles or pending command confirmations. A terminal clamps
coordinates to valid content and its available layout, and falls back to a supported
screen when necessary. Unsupported/invalid optional presentation must not prevent
recovery of independently validated musical data; it cannot bypass failed musical
integrity checks. Preserve compatible opaque view extensions for another terminal
where possible; exact schema/version/size limits remain proposed. No host-specific
presentation setting becomes a musical prerequisite. Waveform zoom controls and
most of this persisted UI are not implemented today.

### Implemented SD session versus missing content

| Area | Implemented today | Required gap |
| --- | --- | --- |
| Musical pattern/BPM | BTSC v1 retains the complete BTT with accepted selected-pattern note/instrument/OFF edits and BPM, selected stable pattern ID and original destination | Resizing, other patterns' editing, arrangement and definitions editing remain separate |
| FX | BTSC retains all three lanes/values exactly; legacy BTSS has only note/instrument/OFF timing | Selected-pattern FX execution remains unsupported; boot retains music and blocks playback |
| Definitions | BTM retains current development table; BTSC retains complete BTT definitions/settings, optional unknown types/fields and stable IDs | Ordinary editor changes must eventually update the lossless model without losing saved intent |
| Resource paths | BTSC preserves accepted original paths/encodings/settings exactly, including unavailable resources; BTM retains supported path strings | Resource availability/playability remains separate; no sample collection or PCM embedding |
| UI | Row/channel/field/header only, clamped; autosaves retain last explicitly captured view | Screen, focus, other selections, scroll, return context, waveform zoom and portable capability fallback |
| Recovery | Shared canonical/candidate/previous promotion and selection; BTSC stopped boot recovery plus legacy BTM/BTWS/BTSS readers | Portable UI expansion, autosave integration, ordinary overlays and New Tune replacement remain separate |

`src/bringup/working_session.h` is the current codec/store. Its BTM writer stores
**working only**; RAM having both published and working is not evidence of two
persisted records. Older BTWS readers support separate published/working records
and tempos. BTM versions 3/4 add explicit MIDI channels and optional lineage;
5/6 add Sample tuning. No current BTM variant contains complete BTT bytes.

A retained BTT supports explicit stopped session SAVE and boot recovery using
BTSC v1 below. Its automatic legacy one-pattern autosave remains blocked. Narrow
selected-pattern/BPM editing is enabled as described next. Complete validated BTT
export remains independent; its host candidate is not a session.

### Retained selected-pattern and BPM edits (2026-11-29)

The existing shared BTX preview/publication workflow accepts notes, runtime
instrument assignments and NOTE OFF arrival/end timing within the selected
pattern's existing rows/channels, plus BPM. Parsed pattern transfers and tempo SET
are the only newly admitted commands. Before submission, dimensions and instrument
slots must match the accepted projection/mapping. Instrument-definition edits,
pattern resize/create/delete, arrangement, FX execution and broad UI remain blocked.
Existing mute/gain ownership and their retained-command policy are unchanged.

Frozen submitted data is not an accepted edit. Only successful ordinary preview
acceptance or matching publication completion captures the bounded RAM overlay;
rejection, queued intent, timeout and reconnect cannot capture a host draft.
Accepted preview intent can precede its playback application; published playback
is still separately owned. Tempo capture follows the audio owner's actual tempo,
including its existing pending/cancellation rules. HELLO never discards accepted
RAM edits. No persistence reads/writes occur per edit or while Playing.

At the existing confirmed-IDLE, settled save/export boundary the device validates
the owned source and its accepted CRC, materializes only the selected pattern in
reused scratch, and merges note/instrument/OFF timing. Runtime slots are translated
through the accepted mapping to stable IDs; empty assignment becomes stable ID 0.
All three FX lanes come from the retained pattern. Other patterns, order, IDs,
unknown optional sections/TLVs, original instrument settings and resource paths
remain in the complete document. The streamed rewriter emits the selected pattern
as dense codec 3, retaining its other TLVs. Existing Rewrite's absent Sample tuning
default insertion is unchanged; explicit values and original fields are retained.

A fresh exclusive registry backing is sealed, reopened, fully validated and
compared against a second bounded rewrite before replacing the previous complete
snapshot. Three registry slots cover original owners, prior edited snapshot and
new candidate. No second decoded bank/engine or whole-file buffer is added.
Failed snapshots retain RAM intent and the previous verified source; uncertain
close/cleanup retains its artifact and blocks further storage/mutation. Existing
BTT SAVE/SAVEGET/RECOVER exposes and explicitly cleans owned snapshot recovery;
no automatic cleanup retry follows uncertainty. A session candidate's independent
recovery latch remains governed by the existing session rules.

Session checkpoint, complete export and explicit BTT Save use that same verified
musical generation; none can label original stale bytes as edited music. Building
an immutable snapshot/export candidate does not establish durability. Separate
boot-lifetime musical/session/BTT generations advance on accepted changes and on
the respective verified successful transactions; backup-retained/failed/uncertain
outcomes do not advance durable generations. Accepting edits clears live session
durability. SD session and explicit BTT destination remain separate transactions.
Fresh boot restores the checkpointed complete edited document, stopped, without
requiring the old terminal or original input file. Automatic retained autosave,
broader UI, undo and crash reconciliation for tune replacement remain separate.
Evidence: `build/btt-pattern-edit-persistence/REPORT.md`.

### BTX complete RAM working tune API (2026-11-29)

Implemented in shared host code `src/ui/btt_working_tune.{h,cpp}` as
`BroTracker::BttWorkingTune`. The original API-only step is now connected to the
Windows/ArkOS LOAD flow described below. The model is compiled
in the shared Windows/ArkOS host library, not linked into Teensy firmware.

Explicitly call `AdoptCandidate(client.BttCandidate())` (or pass the existing
`BttCandidateReceiver::Candidate()` owner). Adoption copies the complete exported
bytes into independently owned immutable RAM and runs the existing BTT validator
before replacing the previous model. Invalid input, short reads or allocation
failure preserve the old tune, edits and revisions. Disconnect, receiver/client
destruction and temporary candidate cleanup cannot invalidate adopted RAM.

`Settings`, `InstrumentIds`/`ReadInstrument`, `Order`, `PatternIds`/`ReadPattern`
provide saved-data access using stable IDs. `OriginalSection` exposes original
section bytes, including resource paths and opaque settings/TLVs; it deliberately
does not compose local edits. Repeated order entries refer to one definition.
`EditCell` changes note, instrument assignment and NOTE OFF timing in an existing
pattern without changing its geometry or FX. New assignments require zero or an
existing stable instrument ID, never a runtime slot; an existing unresolved
assignment can be retained while editing note/timing. Missing resources and
unsupported optional instrument settings do not prevent local editing. Local BPM
edits use hundredths in the current 3200..30000 range. Other adopted unsupported
saved values remain preserved. All three FX lanes, other patterns/order, original
definitions/paths and unknown optional sections/TLVs survive complete snapshots.

Edits to multiple patterns accumulate by stable ID. `Snapshot` composes them via
one existing lossless rewrite per edited definition (one pass if none), validating
each complete intermediate before using it and exposing only a validated immutable
`BttWorkingSnapshot`. The rewriter's existing insertion of absent Sample tuning
defaults is retained; explicit original settings are not normalized away. Failure,
including a caller snapshot byte-budget refusal, preserves the model, prior output
and last successful snapshot revision. Snapshots remain valid after later edits
or replacement of the working tune. `Revision` advances on adoption and effective
local edits; `SnapshotRevision` records the last successful local snapshot and
resets on adoption. Repeated snapshots do not advance the working revision.
Neither revision is playback acceptance, SD-session durability or BTT Save success.

Retained Sample replacement uses the same native working model for imported
and native Tunes. The host prepares a resource edit against the current
instrument baseline and commits it after the realtime application reply.
The rewriter changes the SD-relative resource field of the existing stable
instrument ID. It preserves Sample tuning, name and opaque fields, the
runtime slot map, and other sections. Independently edited Pattern cells and
tempo remain part of the composed snapshot. Direct Tune Save and the stopped
session checkpoint share this composition and require the Instrument visit
to have completed. Escape restores the original binding and resource field.

Host RAM grows with complete input bytes, metadata and distinct edited patterns
(one compact decoded pattern per edited definition, with vector capacity overhead).
Snapshot composition additionally holds temporary complete RAM files and costs
one full-file rewrite/validation per edited pattern. Caller-retained immutable
snapshots each retain their own RAM backing. These are host costs, not Teensy RAM
or a durable host session. Measured capacities, focused fault/preservation tests,
Debug/optimized Release results and platform build evidence are recorded in
`build/btx-working-tune/REPORT.md`; the earlier memory audit is reused, not rerun.

Remaining integration: explicitly connect the live editor to this model, design
complete snapshot upload/checkpointing, portable session composition and reconnect
reconciliation, then prepared-pattern playback and bounded instrument preparation.
No automatic adoption/reconnect writes, new UI controls, durable host storage,
upload protocol, prefetch, device-overlay refactor, resize/create/delete, arrangement
or instrument-definition editing, FX execution or undo is added by this step.

### Startup, terminal switching and reconnect

The following live-state/readback rules describe the current implementation and
its safeguards. The approved BTX model requires reconnect reconciliation design;
device playback state alone cannot reconstruct uncheckpointed BTX editor content.
Preserve these guards during transition without treating the device as full editor
authority. A different terminal recovers checkpointed work from Teensy SD; unsent
or uncheckpointed edits cannot be promised to survive terminal loss.

Device boot owns SD discovery, validation, recovery selection and stopped restore.
A fresh terminal reads live music, saved portable view and capability facts; it must
not require the previous terminal's files. An already-powered Playing/Paused device
remains authoritative when a new terminal attaches. SD may contain an older safe
checkpoint than live RAM; attachment must not reload it over live work. IDLE alone
also does not authorize replacing independently edited device state.

A surviving terminal retains current UI and unsent work under the existing verified
baseline/working-readback hold. Matching state releases it without writes. Existing
narrow stopped preview recovery and explicit retained-host-work confirmation stay
scoped to their current checks; neither permits replaying a whole cached session.
A conflicting host draft requires reconciliation with device authority, never silent
overwrite. STOP remains available. Missing/corrupt/unsupported session, uncertain
readback and unavailable SD are distinct outcomes. Preserve quarantine/recovery
barriers before development fallback can save. No automatic playback resume.

### Save acknowledgements, failures and replacement

Track device-accepted/applied generation, SD-session-durable generation, explicit
BTT-durable generation and pending UI intent separately. Dirty/uncertain is not a
single flag. Sending/queueing or `deferred-playing` is not durable success. Lost ACK
requires readback/reconciliation before retrying mutation. Host cache completion
cannot establish session success.

Reuse the existing SD candidate/previous transaction and exclusive leases: bounded
write, checked sync/close, reopen validation, recoverable promotion, then success
acknowledgement. Failure/uncertainty retains the previous recoverable session and
reports pending intent; never silently delete ambiguous artifacts. FAT power-loss
atomicity is not implied. Keep the existing failure latch, not an unbounded retry.

LOAD/SAVE waits as specified above. Session autosave remains independent of BTT
Save. The earlier proposed session-then-BTT ordering is superseded by the approved
direct-Save implementation above: neither transaction forces the other, and each
has separate outcomes and dirtiness. A failed BTT save must not erase
a successful session checkpoint. Exit settles edits and waits for the SD save ACK;
current host code logs failure and closes, so keep-open/retry versus explicit
unsaved-exit UX remains a product decision. Never label that failure as saved.

New Tune/New Project and BTT Load must protect previous recoverable work, stage
and validate replacement, coordinate application ACK and SD commit, and retain
recovery evidence until the outcome is known. Exact crash reconciliation is still
proposed. Do not erase old work just because a blank tune or candidate was queued.

### In-place evolution and bounded reuse

The complete accepted-document slice below extends the existing SD transaction
and boot reader, retaining the current four view bytes. Broader portable UI and
BTX working-model integration remain open. Reuse `btt::Document`, owned
immutable readers, `Validate`, lossless streamed `Rewrite`/comparison and existing
SD recovery/lease code where suitable. A session need not be a standalone BTT file;
a durable reference must own recoverable bytes/lifetime, not just a volatile backing
token or disposable `.btt-load` path. Do not duplicate the engine or decoded tune.

Legacy BTM/BTWS/BTSS remain readable. Convert their actual one-pattern/table state
without inventing a lost arrangement or optional data; retain original recovery
bytes until a validated new checkpoint commits. Working-model ownership moves
to BTX; durable session storage stays on Teensy SD. Do not disable existing
autosave or boot precedence. Reconcile live RAM
with validated SD generations, never FAT timestamps alone. Cache identity follows
confirmed device durable lineage; caches remain derived and disposable.

Current codec limits are 256 entries, 32 patterns, 99 instruments, 1,024 orders and
512 cells/pattern. Backing registry bounds are three slots, 1 MiB/file, 512-byte
accesses; its default namespace differs from the production override
`/BroTracker/.btt-load` in `platformio.ini`. These are implementation limits, not
new product promises. The present fixed BTM byte buffer cannot hold a full BTT.
Stream through reusable bounded workspace; budget current/candidate/previous SD
space and pinned owners before mutation, preserve audio/sample/rollback RAM, and
report capacity failures without replacing recoverable work. Codec validation and
resource/runtime admission remain separate: unsupported FX or missing resources
must retain the saved document and report blocked/unavailable playback, not lose
music. Exact envelope, optional UI compatibility and blocked boot admission need
focused implementation design. No new storage framework, filesystem preference,
SD benchmark, project directory/sample copies or cache packaging is requested.

### Open design details and next implementation direction (2026-11-29)

Design must resolve prefetch depth and deadlines; safe behavior when prepared
pattern data runs out or BTX disconnects; reconnect reconciliation of BTX working,
device playback and SD-durable generations; bounded instrument preparation and
resource lifetimes. Complete snapshot upload now has the proposed bulk design
below; its verbs/limits are not implemented. No playback starvation/disconnect
policy or reconnect reconciliation winner is chosen here. Realtime service must
not block waiting for the host; indefinite arrangement progress after prepared
data is exhausted is not an established guarantee.

The host working-model API above now owns complete RAM bytes after native BTT LOAD.
Remaining arrangement/upload migration must preserve the bounded Teensy playback/storage
boundary, rather than extend Teensy editor models/overlays. The duplicate-overlay refactor proposed in
`build/btt-streaming-memory-review/REPORT.md` is superseded as the next task and is
not authorized by this documentation change.

Reuse that audit's evidence: validated BTT codecs, lossless rewrite/comparison,
complete export, checked SD transaction/recovery and immutable backing lifetimes,
resource admission/source pins, sample streaming and the audio engine remain
valuable. Full-document editor coordination in `StoppedLoad`, retained edit and
projection copies, legacy working-session payloads/codec buffers and duplicated
foreground editing/readback scratch become removal or reduction candidates as
the new boundary replaces their responsibilities. Frozen transfers, audio handoff
and resource rollback lifetimes still require proof before any removal.

The audited 38,720-byte `g_btt_load` reservation combines several responsibilities,
including reusable storage/recovery work. It is not a reclaimable-byte promise;
net savings require implementation and measurement. The audit is reused without
new sizing, builds or hardware work. Retain validated codec/export/SD recovery and
audio work; do not replace it wholesale.

## Proposed bidirectional bulk snapshot transfer (2026-11-29)

**Reviewed design; isolated codec/pump implemented and Windows generated-data CDC
physically measured (2026-11-30), not production storage enabled.** `src/bulk/bulk.{h,cpp}` provides transport-neutral native
COBS/CRC framing, explicit link gates, cumulative credits, one shared upload OR
download operation and independent STOP/CANCEL dispatch. Focused fake-transport
Debug/optimized Release tests exercise partial IO, stalls, identity/phase rejection,
TEXT abandonment, Busy isolation, reset and rollover. The caller supplies validated
legacy ENTER/READY facts and borrows the existing 640-byte TEXT workspace; no
production storage endpoint is wired. The normal firmware now has the link-only
owner described below. Isolated verification/commit callbacks are
simulated adapter outcomes, not SD durability. Host ABI sizes, fixed storage/stack
inventory and platform compile evidence: `build/btt-bulk-codec/REPORT.md`. The
remaining SD/session/qualification work below is still a proposal.

An opt-in `teensy41_bulk_usb_diagnostic` and shared Windows/ArkOS diagnostic client
now connect this pump to CDC using generated/checkable streams, real legacy
CAP/ENTER/READY/LINK negotiation and a boot identity. The diagnostic is separate from the normal firmware link-only capability. The diagnostic preserves the USB audio/MIDI/serial
profile and existing patches; its build-local serial admission helper never enters
core waiting writes. Windows binary batching is opt-in; legacy write prefixes stay
unchanged. All diagnostic Open/Verify/Commit outcomes are simulations: no SD,
validated BTT, session storage or playback application. Fixed pump caps remain;
additional diagnostic/core/stack storage is accounted separately. Host/firmware
build, PTY and physical Windows evidence: `build/btt-bulk-usb-diagnostic/REPORT.md`.
The six 4 KiB/64 KiB/1 MiB upload/download streams passed exact byte/CRC checks,
full-window stalls, priority STOP/correlated CANCEL and fresh reconnect. Device
reported high-speed USB and zero receive/transmit audio streaming alternates at
STATS checkpoints. Normal firmware was restored with matching build identity and
confirmed IDLE; serial closed. Production and diagnostic device identity now share
bounded, fail-closed, cache-free foreground startup servicing for up to one second;
production initialization follows blocking boot work and polling follows realtime/
refill services. Production reconnect/restart identity verification is separately
recorded in `build/production-boot-identity/REPORT.md`. The isolated diagnostic's
optional blocking Serial.begin remains removed; no production bulk was enabled. A host 1 ms read-poll
trial gave no consistent large-stream improvement and was reverted; no transfer
buffer or pump cap increased. STOP timings are host observation intervals, not
direct execution latency. Physical ArkOS remains pending reachability/USB access;
production audio/MIDI/sample-refill qualification remains separate.

Production link-only implementation (2026-11-30): normal `teensy41_dev` advertises
`BTBULK1 CAP 1 512 4` only with a valid cached boot identity. Explicit ENTER requires
stopped/settled control and drained legacy output; dirty unsaved state alone is
not an in-flight operation and is neither saved nor discarded by entry. READY
must drain before LINK_ACK. One owner routes existing production commands and all
active CDC writers through framed TEXT after entry. Dedicated STOP submits the
existing transport request; only its applied notification reports STOPPED.
Link CAP promises link support, not object/storage capability. The separate
current-tune download capability below now enables one read-only object selection;
upload and other object selections remain Unsupported (7). The
existing parser and its stopped-storage guards remain authoritative. Binary
commands without existing FIFO admission receive command-busy without execution.
Legacy fatal or oversized write completions move the owner to Lost and expose
zero accepted bytes to all output cursors; only an observed lifecycle/connection
reset permits recovery. Zero/partial writes retain unsent output.
Observed disconnect/lifecycle changes reset the link; fresh nonce negotiation is
required, with no automatic START/CONTINUE or mutation replay. Malformed/truncated
binary never selects legacy mode by content. The existing 640-byte command
workspace is shared; fixed pump buffers add 3,200 bytes RAM2 and normal target
RAM1 increases 480 bytes. Cold parser/codec functions execute from flash, keeping
the existing ITCM bank allocation. Focused native tests and physical stopped
Windows protocol evidence: `build/production-bulk-link/REPORT.md`. Bulk upload/session storage,
BTX routing, physical ArkOS and loaded realtime qualification remain pending.

Use negotiated binary framing on the existing CDC interface, with 512-byte DATA
payloads and four-frame cumulative credit windows. Keep the current ASCII/hex
export as a compatibility baseline,
not the throughput target. This selects a bulk transport/storage proposal, not
future pattern-prefetch, playback-exhaustion or working-model reconciliation policy.

Priorities, in order: (1) realtime audio/MIDI and sample-refill deadlines,
(2) minimum Teensy RAM/non-realtime work with suitable work in BTX, (3) useful
USB throughput within those constraints. No complete tune, decoded pattern bank
or additional full editor/index bank is introduced on Teensy.

### Inspected implementation and evidence boundary

Inspected installed `framework-arduinoteensy` 1.162.0, Teensy4 `usb_desc.{h,c}`,
`usb_serial.{h,c}`, `usb_dev.h`, `usb.c`, `usb_audio.cpp` and `usb_midi.c`.
`platformio.ini` selects `USB_MIDI_AUDIO_SERIAL`; project-local `usb_names.c`
changes the product string, not endpoints. The version-locked audio/MIDI/lifecycle
patches in `tools/teensy_usb_audio` remain required. Existing receipts/symbols are
historical build evidence, not a new build or confirmation of connected hardware.

| Source fact | Constraint |
| --- | --- |
| VID/PID 16c0:048a; interfaces 0/1 CDC, 2 MIDI, 3/4/5 Audio | Keep identity/discovery and class bindings unchanged initially. |
| EP0 control 64 bytes; EP2 IN CDC notification maximum 16 bytes | Notification is not another bulk channel; EP1 is unassigned in this profile. |
| EP3 OUT/IN CDC bulk, maximum packet 512 bytes at high speed, 64 at full speed | Application frames need not equal USB packets; arbitrary fragmentation is normal. |
| EP4 OUT/IN MIDI bulk, maximum 512/64 bytes | Shares host/controller/bus and bulk scheduling with CDC. |
| EP5 OUT/IN audio isochronous maximum 180 bytes; EP6 IN feedback | Preserve cadence, callback ownership and feedback service. |
| Stereo 16-bit PCM, 44,100 Hz, active/zero-bandwidth alternates; high-speed audio interval 4 (1 ms) | 176,400 PCM bytes/s per active direction is format arithmetic, not measured bus usage or proof of active endpoints. |
| CDC TX four 2,048-byte buffers; RX eight 512-byte buffers | Existing reservations are 8,192 + 4,096 bytes even at full speed. |
| CDC auto-flush timer 75 microseconds; core write timeout 120 ms | Do not submit a large potentially waiting write without admission. |

`availableForWrite()` sums free *non-head* 2,048-byte TX transfers; it does not
expose all remaining head space and can conservatively report zero. Use it as a
non-waiting admission check, never spin. Positive `Serial.write` means accepted
bytes, not host receipt/storage. `flush`/`send_now` is not a checked completion
primitive. CDC line coding and host 115200 settings are not link-rate controls
(`Serial.begin` ignores baud). Nominal 480/12 Mbit/s modes establish no useful
throughput claim; actual speed, topology and concurrent traffic remain unmeasured.

Windows `ui/windows/serial_transport.cpp` has one worker, 4,096-byte RX ring,
512-byte reads (up to four per iteration), synchronous WriteFile with a 100 ms
timeout and a 5 ms wait. The worker write prefix is only **96 bytes**
(`serial_write_limits.h` / `kPatternSnapshotLineCapacity`), despite the shared
640-byte command capacity. Retain partial-write ownership; propose a host-only
2,048-byte write prefix and priority control queue. Overlapped or independently
serviced worker reads/writes are required before claiming responsive control
during stalled WriteFile. No blocking OS calls on the SDL thread. A proposed
16 KiB host RX ring is host RAM, not Teensy RAM.

ArkOS `ui/arkos/serial_transport.cpp` uses raw ttyACM, O_NONBLOCK, DTR/RTS,
no software/hardware flow control, and handles EAGAIN/EINTR/partial IO. Preserve
raw bytes/polling. Both platforms retain `SerialTransport` semantics: zero means
no progress, positive bytes belong to the outstanding buffer, negative is fatal.
The host shared code currently consumes at most 2,048 bytes per Tick via a line
parser. Device serial service consumes at most 128 bytes/one line and emits at
most 64 bytes per flush. These are software limits to change in the negotiated
pump, not USB capabilities. The 6,376-byte command TX queue includes 6,144 payload
bytes and is text-only; binary must not go through strlen.

Reuse reports under `build/btx-working-tune`, `btt-export`,
`sd-session-complete-btt`, `btt-save-backend` and `btt-streaming-memory-review`.
Target symbol costs below use the edit-persistence report's recorded artifact;
its exact equivalence to this HEAD is not established. This narrow transport
inspection does not repeat the architecture/memory audit or qualify timing.

### Transport choice and transition

| Choice | Consequences | Recommendation |
| --- | --- | --- |
| Binary on existing CDC bulk | Reuse COM/ttyACM discovery, drivers and byte transports; change negotiated parser/mux and batching. Shared stream requires bounded head-of-line traffic and complete writer arbitration. No descriptor or new runtime library/package dependency. | Select this smallest change. |
| New vendor bulk interface/pair | New descriptor/core setup and buffers, interface discovery, Windows driver binding (e.g. WinUSB), Linux access/backend and packaging/install review. A second CDC also adds port selection/buffers. Still shares the controller/bus. | Defer unless measurements show a CDC-specific bottleneck worth those costs; it provides no realtime isolation. |

Old firmware/BTX continues ASCII negotiation and 64-byte export. New firmware
advertises proposed `BTBULK1 CAP 1 512 4` only when the complete framed link works;
object kinds have separate capabilities. `BTBULK1 CAP 1 512 4` therefore
advertises the framed link only, not BTT/session upload, download, verification or
commit support. Production now separately advertises the narrow current-tune
download and private VERIFIED-only upload capabilities below. Other upload
selectors and unimplemented objects return correlated ERROR Unsupported (value 7).
Unbound COMMIT remains Unsupported; separately gated scoped named binding/commit
is described below. Existing ASCII/hex EXPORTCAP remains
independent and alone does not enable binary OPEN. Without it, use legacy download export
and report upload unsupported. New capability discovery never adopts data or
mutates storage/playback. Old terminals ignore the capability and stay in text
mode. Eventual binaries need normal delivery validation; this design changes no
drivers, descriptors, identities, packages or deliveries. EP1 offers a possible
spare pair in this profile; deferral is about software/binding/qualification cost,
not a claim that the controller has no endpoint capacity.

### Implemented stopped current-BTT download (2026-12-01)

Normal firmware additionally advertises `BTBULK1 DOWNLOADCAP 1 1 current` with a
valid cached boot identity: capability version 1, object kind 1 (BTT), exact
logical selector `current`. This describes implemented support, not guaranteed
availability of a retained tune. The separate VERIFIED-only private BTT upload capability is described below; there
is no session upload or named-file commit capability.
Discovery is read-only and existing BTX editor routing stays unchanged.

After LINK_OK, OPEN has download direction (flags 0), a fresh nonzero operation
ID, object 1, options/reserved 0, revision/total/raw CRC/embedded CRC/base fields
all zero, path length 7 and exact ASCII bytes `current`. This field is a selection
of the same retained accepted tune as legacy `BTBTT1 EXPORT`, **never an SD path**;
there is no filesystem browsing or arbitrary path read. Unsupported selectors,
object kinds return ERROR Unsupported (7), without acquiring a lease. Upload
direction is dispatched only to the separate private-candidate receiver below. A well-formed competing/repeated OPEN receives correlated STATUS Busy
(9) first, preserving the active operation and its deadlines. Pending framed
output can also yield Busy. A host may explicitly submit a fresh-ID request after
that known rejection and draining output; after ACCEPT, uncertainty must not replay
OPEN. Admission failure (no retained source, unsettled state, recovery or failed
snapshot acquisition) returns ERROR Conflict (6); an uncertain snapshot artifact
remains with the coordinator's existing recovery owner.

Admission uses the existing stopped/settled core, MIDI, publication, preview,
audition and storage guards. It never automatically stops playback. The existing
export coordinator snapshots accepted edits if necessary, pins the same sealed
immutable backing and freezes backing identity, musical generation, length and
embedded BTT CRC. ACCEPT reuses the OPEN descriptor with actual generation as
revision, total length and embedded CRC, raw CRC zero and selector `current`;
value is zero. No raw-CRC prepass is performed. WINDOW/DATA/END/VERIFIED retain the
reviewed cumulative-credit contract. END carries the computed raw-file CRC and
length; VERIFIED must echo both and match link/operation/direction/phase. No COMMIT,
RESULT, SD Save or playback-application acknowledgement is involved.

While the binary lease is active (including an I/O-failure retained phase),
START/CONTINUE, edits, load/save/session/lineage changes and legacy export controls
are rejected. Safe status queries and independent STOP remain available. Once admitted, no
streaming source read occurs at zero credit; at most one source step of <=512 bytes per
foreground turn fills the existing pump slot. Positive short reads progress;
failed/zero/impossible immutable reads retain operation recovery ownership until
correlated CANCEL or observed disconnect. Success/cancel/disconnect drop only the
binary pin; the accepted tune and registry quarantine/recorded I/O state remain.
The lease cannot be invalidated by ordinary edits, a different OPEN or host lifetime.
Fresh link identities are required after disconnect, with no replay.

No new file/pattern/serialization/window bank is allocated. The fixed 3,200-byte
pump buffers and 424-byte target Pump remain unchanged. Measured normal-firmware
RAM1 delta is +32 bytes, RAM2 delta zero; existing ITCM allocation remains 262,144
bytes. The export source read can exceed the 100 us codec polling budget: the
physical fixture run measured 138 us maximum. A filled slot survives that yield
and is transmitted on a later turn without a zero-length reread. Snapshot
acquisition reuses existing synchronous edit serialization and can perform multiple
SD operations; clean-source acquisition measured 20 us here, **not** a bound for
dirty snapshots. No hard SD/service deadline is claimed.

`BTSTREAM1 GET` additionally returns `BTSTREAM1 BULKDOWNLOAD <read-steps>
<max-source-call-us> <max-acquisition-us>` (one physical line). Counters are
foreground diagnostics, not audio-load qualification. Developer receiver
`tools/bulk_usb/production_download.py` uses host RAM/files, exact metadata and
reference checks and the shared native BTT validator before promoting its result;
failure preserves the previous result. A local host result is not SD/session
storage success or BTX adoption. Evidence: `build/production-bulk-download/REPORT.md`.
Physical ArkOS, dirty-acquisition timing and loaded audio/MIDI/refill qualification
remain separate. No previous full-pattern-copy migration is implemented here.

### Implemented production BTT candidate upload to VERIFIED (2026-12-13)

Production advertises `BTBULK1 UPLOADCAP 1 1 candidate verified` only alongside the
framed link capability and valid boot identity. This is object 1, exact logical
selector `candidate`, and **VERIFIED-only**, not named Save or session capability.
Old firmware/link-only/download-only peers cannot enable the host upload API.
This dated section records the upload-only backend, which did not activate UI
Save. Current [Tune Save / Save As](#current-tune-save--save-as-workflow) composes
the additional capabilities; upload capability alone still cannot enable Save.

The shared BTX backend observes the current editor, creates a validated immutable
`BttWorkingSnapshot`, and freezes its host revision, length, raw-file CRC and
embedded BTT CRC. OPEN uses upload direction, nonzero revision, 32..1,048,576 bytes,
both CRCs, no base fields and exact `candidate` selector. It grants no pathname
or playback authority. Existing framing, 512-byte chunks, cumulative credits,
3,200-byte frame storage, partial-I/O ownership and priority STOP/CANCEL are reused.
One operation owns upload/download resources at a time.

Admission uses stopped/settled core, MIDI, publication, audition and storage
exclusion and refuses LOAD, export, private/session recovery/retirement or another
candidate. The receiver borrows the existing StoppedLoad registry, Output, sealed
pin, Document and Workspace; there is no second registry, Document bank or complete
RAM tune. Exclusive acquisition uses at most one existing CreateFreshStep per
sink turn, at most 256 positive-collision attempts; failed exclusive open is never
replayed or permission to remove another file. DATA writes are <=512 bytes.

After END, distinct verification turns seal via checked sync/close/reopen, reread
one <=512-byte raw-CRC block per turn, then run the shared complete BTT validator
and compare embedded CRC/length. Only then is VERIFIED returned. This verifies
schema/storage integrity, not playback/resource admission or durable named saving.
Seal (sync/close/reopen) and full schema validation remain synchronous bounded-file
operations in the existing facilities; the latter can perform multiple SD reads
in one callback. The 100us codec budget cannot preempt them. `max-step-us` below
measures endpoint work separately; no hardware latency bound is claimed.

VERIFIED retains its exclusive private backing and host frozen source until
release/cancellation/failure. It never replaces current music, destination,
playback resources, named files, session or a saved revision. Existing pump
15s inactivity/60s no-progress limits also apply to retained verification work;
timeout is failure, never Save. Unbound COMMIT is explicitly rejected as Unsupported
before entering the commit barrier, leaving CANCEL possible. SESSION and named
path uploads are unsupported. No durable intent/receipt or Save As policy is added.

CANCEL schedules guarded cleanup and confirms CANCELLED only after owned writer/
pin close and discard succeed. Disconnect marks cleanup without filesystem work
in the disconnect callback. The coordinator services cleanup while stopped;
close/remove/quarantine failures latch explicit ownership and block reuse, without
blind retries. Existing `BTBTT1 CLEANUP 1` explicitly retries only that owned cleanup.
`BTBTT1 STATUS` additionally returns `BTBTT1 UPLOADSTATE 1 <owned> <cleanup-pending>
<backing-code> <verified> <max-step-us>`. Code 5 is I/O; no successful Save is implied.
Safe status/STOP and framed CANCEL remain available while candidate ownership
excludes musical/storage mutations. A reset loses operation identity; existing
private-file retention/sweep policy applies, not a durable upload receipt.

Implementation: `tools/btt/bulk_upload.h`, StoppedLoad's upload lease and cleanup,
ProductionBulkLink, BttBulkTransport and BringUpSerial's explicit backend API.
Native tests exercise actual host/device adapters and faulted fake SD. Evidence,
measured firmware layout delta and remaining qualification are under
`_backyard/btt-upload`. The later scoped named commit is described below; durable
reset-safe recovery remains future work. Product Tune Save is implemented through
the [current workflow](#current-tune-save--save-as-workflow).

### Read-only named BTT target inspection (implemented)

`BTBTT1 TARGETCAP 1` independently gates the explicit BTX backend
`BringUpSerial::RequestBttTarget(path, now)`. This read-only capability alone does
not enable Save Tune; see the [current workflow](#current-tune-save--save-as-workflow).
The existing production command route (legacy lines or negotiated bulk TEXT) accepts:

```text
BTBTT1 TARGETGET 1 <nonzero-request-id> <@hex-sd-relative-target>
BTBTT1 TARGET 1 <request-id> <status> <exists> <length> <raw-crc32> <btt-crc32> <@hex-target>
```

Status: 2 absent, 3 valid BTT, 4 invalid/unsupported/capacity-exceeding file,
5 directory, 6 Busy, 7 I/O, 8 rejected path. Existence is 0 for absent, 1 for
valid/invalid/directory and 2 (unknown) otherwise. Integrity numbers are nonzero
only as applicable to a **valid** BTT (CRC32 itself may legitimately be zero);
all three numbers are zero for other statuses. The reply echoes the exact decoded
target and request ID; hosts ignore stale IDs, other targets and malformed facts.
Malformed protocol grammar has the existing generic command error, not an absence
result. Host timeout/disconnect is locally Unconfirmed; no reconnect replay occurs.
Disconnect invalidates cached host facts and retires an unfinished read-only
inspection through checked close; its response is discarded across connections.

Root `name.btt` and nested `directory/name.btt` use SD-relative paths without a
leading slash or `SD1:` display prefix. Existing conservative FAT path validation,
245-byte destination limit, BttFilename stem/extension limits and case-insensitive
private namespace protections apply. FAT/exFAT resolves case aliases through its
ordinary lookup; inspection does not rename files. Recovery siblings are untouched
and do not imply that a later save is permitted.

Admission requires the existing stopped/settled core, MIDI/publication/audition and
storage boundaries, no upload/export/load, private cleanup or session/save recovery,
and an available borrowed input handle/index/workspace. Busy is a correlated reply.
Accepted inspection excludes competing musical/storage operations until checked
close and reply. STOP and existing cancel remain available. No current document,
accepted destination, session or saved/adopted revision is updated.

Existence follows the production BTT-session reader's checked SD-error contract:
an unsuccessful lookup with card error is I/O, never absence; an existing target
that cannot open/read is I/O. Reads use the shared SD guard. Probe, each raw-CRC
block (at most 512 bytes), full schema validation and checked close use separate
foreground turns. The shared validator is **synchronous**, may make multiple reads
in one turn, and is not preempted by a pump budget. Path lookup, open, SD reads and
close can also stall synchronously. No hard realtime latency bound is claimed.
Close failure emits I/O and retains the read-only handle/quarantine, blocking reuse
until explicit `BTBTT1 CLEANUP 1` retries that close; inspection never deletes files.

The coordinator borrows the existing input handle, Document, Workspace and path.
There is no second validator, file writer, full-file buffer or immutable backing
allocation. Facts describe only the inspected target during that read-only window:
**inspection is not a reservation, overwrite authorization, commit or saved receipt**.
A future checked commit must recheck absence/fingerprint and recovery evidence.
Implementation/evidence: `src/bringup/btt_target_protocol.h`, StoppedLoad inspection,
production dispatcher and `_backyard/btt-target-inspection/`.

### Checked named BTT commit (connection/boot-scoped backend, implemented)

`BTBTT1 COMMITCAP 1 scoped` independently gates named commit. Upload capability
alone still means VERIFIED only. This backend commit alone updates no current
backing, accepted device destination, playback/session or host adopted revision.
The host backend is `BttBulkTransport::CommitUpload(id, path, expected, now)` (also
exposed by BringUpSerial). The capability-gated UI invokes it after explicit Save
confirmation in the scoped [complete workflow](#current-tune-save--save-as-workflow);
the newer direct-Save profile does not use this candidate backend.

```text
BTBTT1 BIND 1 <id> <bulk-operation-32hex> <source-length> <source-raw-crc> <source-btt-crc> <present-0-or-1> <base-length> <base-raw-crc> <base-btt-crc> <@hex-target>
BTBTT1 BOUND 1 <id> <operation> <source-length> <source-raw-crc> <source-btt-crc> <state> <FsSave-outcome> <artifact-mask> <@hex-target>
BTBTT1 COMMITTED 1 <id> <operation> <source-length> <source-raw-crc> <source-btt-crc> <state> <FsSave-outcome> <artifact-mask> <@hex-target>
```

BIND travels through existing production command routing/bulk TEXT. It requires
the matching VERIFIED owned upload and frozen integrity facts, valid SD-relative
BTT target and existing stopped/settled admission. Absent bases have all three
base facts zero; present bases require a valid BTT length and both CRCs. New binding
IDs are nonzero and strictly increasing within a connection. `ExportDisconnect()`
resets `named_last_`, allowing a fresh connection's fresh operation to restart
at a lower request ID. It does not clear pending transaction/artifact/recovery
ownership or authorize replay. New bindings still require the current owned
VERIFIED upload operation ID, length and both CRCs, plus stopped/settled admission
and safe storage ownership. The current identical binding is repeatable without
mutations; reusing an ID with a changed payload or using an older ID otherwise
rejects. Host completion also correlates request ID, operation, length, both CRCs,
target and transaction phase. No persistent receipt or reset-safe recovery is
provided; unrelated protocol counter scopes are unchanged. Rebinding a bound
candidate to another target is refused. Root/nested destinations, reserved
paths and FAT alias rules are the same as target inspection. No tune identity or
title rewrite occurs: named saving copies the complete frozen bytes exactly.

States: 2 Bound, 3 Pending, 4 Saved, 5 Rejected, 6 Failed, 7 Recovery-required.
Host-local Binding (1) and Unconfirmed (8) are not saved states. FsSave outcome
numbers retain the existing enum (Saved=1, BackupRetained=2, Invalid=3, Collision=5,
Failed=6, PromotionFailed=7, RollbackFailed=8, CleanupRequired=9). Artifact bits:
1 owned candidate, 2 owned previous, 4 open owned wrapper, 8 canonical promoted,
16 uncertain promoted canonical. Bit 8 is a fact, not deletion authority or success.

Only after matching BOUND does the host queue the existing **binary COMMIT** once.
The bulk pump's commit barrier is acceptance of that COMMIT, before filesystem
mutation. CANCEL before it retires the private candidate without named writes;
after it CANCEL cannot undo the transaction. It finishes or retains owned recovery
evidence. Disconnect marks the host Unconfirmed and never replays BIND/COMMIT;
the admitted device transaction continues cooperatively while stopped/settled,
including after disconnect. Priority STOP retains its existing route.

FsSave owns the same checked writer, temporary/previous paths, promotion and
rollback primitives as ordinary Save. Its cooperative exact-byte path checks
target absence or valid schema/length/raw/embedded CRC, checks for unresolved
siblings, exclusively creates its candidate, copies <=512 bytes per turn, checks
sync/close/reopen, fully validates and compares exact bytes in <=256-byte chunks,
rechecks the target and siblings, then uses checked promotion/rollback. The promoted
canonical is reopened, fully validated and exactly compared before owned previous
cleanup and success. Changed/invalid/directory targets and unowned siblings are
never overwritten or deleted. Failed exclusive creation grants no cleanup rights.

The host requires **both** the correlated COMMITTED Saved facts and a matching
successful binary RESULT. Backup-retained, cleanup/rollback failure, missing result
or promotion uncertainty are non-success. COMMITTED Saved without binary RESULT
is not sufficient. Binding/reply IDs, target and candidate integrity are checked;
the pump independently checks operation/revision/length/raw CRC in RESULT.

Owned recovery blocks conflicting reuse. The existing explicit `BTBTT1 CLEANUP 1`
may retry this boot's positively owned FsSave cleanup/rollback. After promotion it
first closes the uncertain wrapper and cooperatively revalidates/recompares the
canonical against its retained immutable source before removing previous data.
It never replays promotion or deletes an unowned sibling. No destructor retries
are used. Ordinary Save recovery IDs cannot commandeer a named transaction.

This is **not reset-safe**: no durable intent/result records, persistent operation
identity, or recovery/QUERY across reset exists yet. Lost results stay Unconfirmed;
there is no automatic commit replay or durable-saved claim. A reset loses RAM
ownership/correlation and leaves recovery siblings for a later explicit design.
Do not silently remove them to permit reuse.

Each cooperative service turn yields to existing refill/headroom scheduling.
Full BTT validation, individual FAT lookups/open/read/write/sync/close/delete calls,
and the existing short rename/rollback sequence remain synchronous. They cannot be
preempted by a pump budget; no hard realtime latency bound is claimed. Implementation
and native/build evidence: `_backyard/btt-named-commit/`.

### Link negotiation, framing and coexistence

Production command admission owns one bounded 640-byte NUL-terminated command
independently of codec scratch while reply capacity is unavailable. Deferred
commands dispatch exactly once; a full slot explicitly rejects the new unadmitted
request. Priority STOP cancels unexecuted deferred START/CONTINUE/PAUSE, with
`BTTEST1 REJECTED 1 <verb> cancelled-by-stop`; it does not replay mutations.
Read-only MIDI GET full-slot rejection uses existing `BTMIDIDELAY1 ERROR 1 <id> 3`
(Busy), preserving correlation and bounded GET-only retry. STATUS rejection is
`BTTEST1 STATUSREJECTED 1 <reason>`; neither response is a transport ACK, save
receipt or durable transaction record. These are connection-scoped outcomes.

Proposed entry exchange (not existing commands): host

`BTBULK1 ENTER 1 <fresh-128-bit-link-nonce-as-32-hex>`; device
`BTBULK1 READY 1 <same-nonce> <device-boot> 512 4`. Enter at confirmed IDLE,
settled edits/readiness, with no other file operation/export or partial protocol
transaction. Device drains the complete READY line before framed output. After
a complete matching READY, host sends zero delimiter and framed LINK_ACK; device
replies framed LINK_OK. No OPEN/DATA before LINK_OK; no optimistic binary to an
old line parser. Do not advertise mutation-capable bulk without boot identity.

Thereafter **all** bytes in each direction are COBS records terminated by zero,
including text/control, telemetry and logs. One TX mux owns the stream. Existing
text lines travel inside TEXT records and reassemble in their bounded line
parsers; a 640-byte line can span records. Never insert raw ASCII into a frame.
Coalesce/suppress nonessential telemetry/dumps during transfer. Host logs record
summaries, not payloads. Gate every Serial writer, including startup/debug paths,
before enabling capability. Unexpected raw output is a link error, not permission
to search for text inside arbitrary binary.

Decoded record, little endian, never a native C++ struct:

| Bytes | Field |
| --- | --- |
| 0..3 | version u8 (=1), kind u8, flags u16 (bit 0 upload direction; other bits zero in v1) |
| 4..19 | 128-bit link nonce |
| 20..35 | 128-bit operation/transfer ID; zero only for link, ordinary TEXT/control or read-only QUERY discovery |
| 36..39 | offset u32, kind-specific |
| 40..43 | value u32, kind-specific |
| 44..47 | payload length u16 (0..512), reserved u16 (=0) |
| 48.. | Payload, then CRC32 u32 covering complete header and payload |

Use existing reflected CRC32 0xEDB88320, initial/final XOR 0xFFFFFFFF. Maximum
decoded size is 48+512+4 = **564 bytes**; COBS plus delimiter needs at most
**568 wire bytes**, fitting a 576-byte aligned workspace. Bound encoded runs and
decoded length; never allocate from wire lengths. CRC is fault detection, not
authentication or malicious-collision protection.

Proposed kinds: 1 LINK_ACK, 2 LINK_OK, 3 TEXT, 4 OPEN, 5 ACCEPT, 6 DATA,
7 WINDOW, 8 END, 9 VERIFIED, 10 COMMIT, 11 RESULT, 12 QUERY, 13 STATUS,
14 CANCEL, 15 CANCELLED, 16 ERROR, 17 KEEPALIVE, 18 STOP. TEXT carries ordinary
commands; priority STOP uses kind 18, not TEXT. STOP has empty payload, zero
operation ID/flags/offset/value and the current link nonce. CANCEL remains kind
14 with its bound operation ID. STOP dispatch bypasses transfer/SD readiness and
command-FIFO room gates. Direction belongs to the operation's upload/download
choice and is retained in its frames, not inferred from endpoint. Reject unknown
versions, kinds, flags, nonce/ID, lengths, CRC or phase before storage/playback
side effects.

After complete frame/CRC/link validation (and CANCEL operation-ID validation),
dispatch STOP/CANCEL directly on the priority path, never through the normal
TEXT command assembler. Abandon any partially assembled normal command and put
that assembler in discard-through-next-TEXT-LF state. Only bytes of subsequent
validated TEXT records can satisfy that LF boundary; binary/control bytes cannot.
No discarded prefix or suffix executes. Priority dispatch neither appends bytes
to the partial command nor waits for its missing suffix or the discard boundary.
The sender finishes any already-started encoded frame, drops the unsent remainder
of the abandoned TEXT command, and sends a standalone TEXT LF before a new normal
command. If an old suffix arrives instead, discard it through its LF. All other
typed records remain independently dispatchable while TEXT is discarding. Legacy
unframed STOP is unchanged; in negotiated mode a completed STOP command in normal
TEXT is rejected rather than used as an ambiguous priority encoding. This rule
does not make STOP/CANCEL completion preempt a synchronous SD call or undo commit.

Recovery uses actual delimiters, not magic-word/plausible-length scanning. On
truncation/oversize/CRC failure discard that record through zero, abort the
affected operation and retain uncertain artifacts. Keep decoding known boundaries
for valid framed STOP/CANCEL/QUERY. Sender uncertainty permits an explicit zero
then framed STOP, never raw STOP inside an uncertain frame. No record executes
before CRC validation; apparent HELLO bytes never trigger a legacy-parser switch.

Disconnect, observed DTR loss or USB reset revokes link credits/IDs and aborts
transfer ownership without discarding live playback or recoverable SD files.
Re-entry requires observed reset to text mode and fresh nonce/READY/LINK exchange.
Host may lower DTR, discard its own queues and reopen; a delay alone cannot prove
device service observed DTR low. Only a fresh matching exchange proves sync. If
it fails, require confirmed USB reconfiguration/reconnect, never guess mode or
replay mutations. Preserve running realtime authority and held BTX working RAM
for reconciliation; no automatic cache overwrite or START/CONTINUE.

### Operations, limits and cumulative credits

V1 permits exactly **one full-file operation total: either upload or download**,
never one per direction. Both directions share the budgeted DATA slots, RX/TX
workspaces and operation state. While it owns those resources, any competing
well-formed OPEN (same or opposite direction, including a repeated OPEN) receives
STATUS Busy (value 9) correlated to the rejected OPEN's ID/direction. Do not
replace/rebind the active operation, allocate/create another candidate, release
its pins, or change its target, offsets, credits, buffers or progress deadlines.
The Busy reply is not cancellation/failure of the active operation. A new OPEN
requires that the existing operation and any retained recovery ownership have
been explicitly settled/released; QUERY handles uncertainty, not repeated OPEN.

DATA is sequential, 512 bytes except the final remainder. Reject gaps, overlaps,
duplicates or bytes past the declared end. USB retries are below this protocol; v1 has no speculative DATA retransmit
or resume after link loss. QUERY is the recovery path, not replaying OPEN/COMMIT.
Use a fresh random 128-bit operation ID per explicit operation and bind it to
direction, object, target and content. Link IDs reject stale queued frames.

OPEN payload: object kind u16, options u16, host snapshot revision u64, total u32,
raw-file CRC32 u32, embedded BTT CRC32 u32, base-present u32 (0/1), base length
u32, base CRC32 u32, path length u16, reserved u16, UTF-8 path bytes. Options and
reserved are zero in v1. Upload supplies known length/CRCs from an immutable host
snapshot. Download sends zero total/raw CRC to request metadata; ACCEPT supplies
pinned source length/embedded CRC; END supplies raw CRC accumulated while sending,
avoiding an extra prepass merely to populate OPEN. ACCEPT also fixes object kind,
payload/window limits; no peer may silently increase them. Object kinds are
1 BTT and 2 SESSION_V2. Upload ACCEPT includes the initial accept_limit in value;
download waits for the host's initial WINDOW before DATA. END follows all declared
bytes; receiver returns VERIFIED or ERROR after complete validation. Download
completion releases the pinned source, without COMMIT, storage or host-adoption
side effects. Other kind-specific offset/value fields are zero unless defined;
END payload contains final length u32 and raw CRC32 u32; VERIFIED echoes both.
DATA offset is its first object byte and value is zero. ACCEPT payload reuses
OPEN's descriptor with actual lengths and normalized checked target; value is
initial upload credit (zero on download). COMMIT/CANCEL/QUERY have empty payload,
zero offset/value and the bound operation ID; they cannot retarget it. RESULT/
STATUS/ERROR value identifies state/error. RESULT/STATUS/ERROR payload reports
accepted/staged/total u32, raw CRC32 u32, artifact flags u32, object kind u16,
path length u16, host snapshot revision u64, then at most 245 target bytes (277
bytes maximum). STATUS values: 0 discovery-end, 1 receiving, 2 verifying,
3 verified, 4 committing, 5 committed, 6 cancelled, 7 recovery-required,
8 unknown, 9 busy. ERROR values: 1 protocol, 2 bounds, 3 CRC, 4 IO, 5 capacity,
6 conflict, 7 unsupported, 8 timeout, 9 cancelled. Artifact bits: candidate 1,
previous 2, invalid 4, intent 8, result 16, uncertain 32; other bits zero. KEEPALIVE
uses offset for progress and value for phase. LINK and TEXT use zero offset/value;
TEXT fragments are ordered bytes, not independently executed partial commands.

BTT maximum is **1,048,576 bytes**. Proposed SESSION v2 maximum is **1,052,800
bytes** (128 header + 1 MiB BTT + 4 KiB metadata). Reject zero/over-limit/wrapping
lengths before creation/credit. BTT targets follow checked relative-path rules,
maximum 245 bytes for sibling suffix space, reserved namespace/session/recovery
exclusion and FAT alias checks. SESSION has no caller-selected path: exactly
`/BroTracker/current.btsession`. Reject unsafe/unresolvable aliases; string
inequality alone does not prove separate files. Base-present/length/CRC must
match the checked target, or explicit creation must find it absent. Mismatch is
a conflict, never overwrite permission. Fingerprints are storage facts, not host
revision IDs or FAT timestamps. Exclude target mutation through commit; uncertain
prior transactions block new mutations. The registry's 1 MiB limit remains for
embedded BTT; session envelopes use the session store's bounded outer-file handle
and BTT subreader, not an unexplained increase of every registry slot's capacity.

Receiver grants an absolute exclusive **accept_limit**, initially at most
min(total, 2,048), representing four 512-byte DATA slots. Sender batches four
frames without per-frame ACK but cannot cross that grant. WINDOW offset is next
CRC-checked accepted byte; value is accept_limit; payload is staged-to-file
offset u32 (retained-RAM offset on host downloads). Bounds are monotonic, at most
total; accepted-minus-staged is at most 2,048. Extend credit only on slot release,
not on USB write acceptance. Coalesce WINDOW after two releases or 2 ms when
progress is possible; force an update to release a stalled sender/finish a batch.
Duplicate/stale cumulative WINDOW never creates extra credit.

On upload all four slots can hold validated data during an SD stall, leaving
the separate decoder free for subsequent STOP/CANCEL/control. Do not backpressure
the whole parser just because SD or the text TX queue is full. Grant no fifth
DATA slot. Download uses the same four slots as producer storage, not another
bank; host credits reflect actual RAM retention. An SD stall grants no further
credit but still allows control service. No queue is sized to the whole file.
Zero-byte progress never implies completion; interpret according to the checked
transport/backend contract.

Both peers retain an encoded frame's unsent suffix through partial writes;
frame bytes cannot interleave. Pending control stops bulk creation before the
next frame. Bound OS write-ahead: four uncredited DATA frames (2,048 useful /
2,272 wire bytes) across queues, current frame counted once, one bounded host
transport request and a priority control queue. Bulk cannot fill the existing
8 KiB CDC TX ring with extra uncredited traffic. Control may still wait behind
submitted bytes, OS stalls or an SD call: shared CDC is not out-of-band STOP.
A separate endpoint alone would not fix CPU/SD stalls. While bulk is active allow
at most one nonessential TEXT frame ahead of priority control; coalesce the rest
at its source. Other editor/storage commands return Busy without SD work. STOP/
CANCEL use the reserved path rather than waiting behind the text FIFO backlog.

Proposed device quantum: at most 1,024 wire bytes or 100 microseconds of parser/
CRC/encode work, whichever comes first, then yield to audio/MIDI/refill/control.
At most one 512-byte SD operation per foreground turn after higher-priority
service. If RX bytes remain, use subsequent parser quanta before starting an SD
call, yielding to realtime work between quanta. No SD/encoding in audio/MIDI ISR,
no masking interrupts around bulk and
no busy-wait for Serial room. Submit only availableForWrite-admitted bytes and
retain suffixes; replacing the 64-byte flush cap must not reintroduce the core's
120 ms wait. Keep one writer across check/submission and prove that the core
wait/yield path is never entered; if admission cannot guarantee this, add a narrow
non-waiting try-write adapter before enabling bulk. Lower rate/quanta if health
worsens; increases need qualification.

Bounded bytes do not bound SD latency. Existing FsFile calls and validation/save
loops are synchronous: introduce cooperative step boundaries, but write/sync/
close can still stall. Dispatch STOP before starting another SD step; it cannot
preempt an in-progress synchronous call. Hard STOP latency remains unknown until
backend qualification or a bounded-latency primitive exists. The recorded sample
diagnostic includes a 22.563 ms seek/read maximum on one card, neither a write
bound nor justification for a 2 ms SD deadline.

### Receive, verify, commit, application and recovery

Upload states are distinct and queryable:

1. ACCEPT/RECEIVING: exclusive private candidate, identity/target/base checks,
   credit-controlled writes. Report accepted and staged offsets separately.
2. END/VERIFYING: exact length, frame/end raw CRC agreement, checked sync/close,
   reopen and complete raw CRC/length plus BTT schema/whole/section validation.
   BTT whole CRC excludes bytes 20..23; transport CRC covers **all** file bytes.
   Session also checks envelope/metadata. Host validation replaces none of this.
3. VERIFIED: immutable verified temporary file only; no canonical replacement,
   session durability, working-model adoption or audio application.
4. Explicit COMMIT with matching operation/target/base: persist intent, perform
   checked canonical/candidate/previous promotion/recovery, then checked receipt.
   RESULT COMMITTED_BTT or COMMITTED_SESSION advances only that durable object's
   acknowledged fingerprint/operation identity. Backup-retained, failed or uncertain
   close/promotion/receipt is a distinct non-success outcome.
5. Playback application remains a separate explicit operation with runtime/
   resource admission and audio-owner ACK. Never call it from END/COMMIT or use
   host revision as an audio publication identity.

BTX freezes `BttWorkingSnapshot::Document().backing` and `Revision()` for upload;
later edits keep their own revision. Upload completion cannot mark later edits
saved; BTT commit does not imply session checkpoint success. Download pins an
immutable source or excludes mutation of its checked SD path through correlated
completion/cancel;
an identity cannot merely name a mutable path. Host receives/validates complete
RAM bytes and exposes an explicit candidate to `BttWorkingTune::AdoptCandidate`.
Adoption remains a caller choice. Session handling needs a host session/UI codec;
the current tune API alone does not compose complete portable UI.

Reuse FsBackend exclusive create/read/write/sync/close, immutable backing pins,
shared BTT validation, SD exclusion, FsSave promotion/rollback and
PromoteWorkingSession/boot selection. Release pins before rename/close;
quarantine ambiguous handles. FsSave::Run currently rewrites an accepted registry
source; SdBttSession::Checkpoint writes its own BTSC v1 header and validates/
compares synchronously. Neither is a resumable uploaded-candidate transaction.
Add a narrow cooperative adopt-verified-candidate entry point using those checked
primitives, without rerunning host editing or building a Teensy tune. Reopen
validation/recomputed CRC binds received storage to advertised immutable content
under the existing CRC fault model, not a cryptographic/adversarial byte proof.

Lost completion needs durable operation identity; current boot-local export IDs
are insufficient. Propose one **512-byte checked SD intent record** and one
**512-byte last-result record**, not session history. Each records version,
operation ID, object, target/path, expected preimage, uploaded length/raw CRC/BTT
CRC, host snapshot revision, phase and record CRC; unused bytes zero. Place them
in a reserved `/BroTracker/.bulk` namespace excluded from user BTT targets. Apply
candidate/previous protection to these records too. Persist/check the initial
intent before granting upload DATA credit, then persist verified phase after
validation, and committing intent before canonical rename. Check result after
promotion. Do not persist each block's ACK: after reboot, inspect actual candidate
length/integrity rather than trusting an old offset. Sidecars never modify music-only
BTT bytes. Retain at most one pending and one last result; older IDs return
UNKNOWN when the result slot is deliberately replaced by another explicit
operation. These are recovery metadata, not a second session or database.

QUERY is read-only: RECEIVING, VERIFIED, COMMITTING, COMMITTED, CANCELLED,
RECOVERY_REQUIRED or UNKNOWN, plus observed offsets/fingerprints/artifact facts.
Duplicate COMMIT returns known state or requires QUERY/recovery; it never blindly
repeats renames. Reboot between rename and receipt gives RECOVERY_REQUIRED until
explicit stopped recovery validates canonical/candidate/previous and settles
intent. Timestamps, RAM state or an ID alone cannot establish success. No automatic
mutation retry on reconnect, no previous-terminal files needed for SD recovery.
QUERY with zero operation ID discovers the bounded pending/last-result IDs,
returning at most two STATUS records plus zero-ID STATUS/value 0 as terminator;
this never creates or resumes an operation. Another terminal can inspect recovery
without previous-host operation files. Orphan/incomplete artifacts without a valid
intent remain RECOVERY_REQUIRED, never inferred committed from their names.
While Playing, QUERY can return cached last-known state only; full SD validation
waits for stopped readiness. Cached receipts do not prove present media integrity.

Proposed timeouts: link entry 2 s; no protocol progress 15 s; KEEPALIVE every 1 s
during known SD/verification work; no-offset/no-phase-progress stall limit 60 s.
KEEPALIVE grants no credit, proves no durability and cannot extend that 60 s
limit. Use rollover-safe monotonic clocks. Timers cannot interrupt blocked SD;
after return latch uncertainty and retain artifacts. Timeout never replays
OPEN/COMMIT or claims rollback. Invalid lengths/CRC/schema, full SD, short IO or
sync/close errors preserve previous committed work. CANCEL revokes unsent work/
credits and waits for an active SD action; CANCELLED requires that no commit ran
and cleanup/ownership outcome is known. After promotion report committed/uncertain,
never promise undo. Recover retained files explicitly, without blind deletion.

Full-file reads/writes/verification/commit require confirmed IDLE and settled
readiness throughout, including recovery. Preserve Load/Save's session-save-before-
screen-activation barrier and acknowledged STOP when not already IDLE. Reject
Playing/Paused file operations; no playback transition while a storage operation
owns the gate. Bulk must not send STOP automatically to enter it. Priority STOP
remains available. Prevent legacy autosave/storage races, including a stale
Teensy editor checkpoint overwriting a newly committed BTX session: durable
lineage/autosave rebinding is an integration gate, not permission to disable
recovery. Complete prepared-pattern delivery while Playing is a future RAM-only
consumer requiring separate admission/deadline/prefetch design; it does not enable
full-file SD saves during playback.

### Proposed portable complete-session container

Keep independent music-only BTT and one current SD session. Propose BTSC
**version 2**, never reinterpret the implemented 320-byte v1 header/four-byte view.
V2: 128-byte header, exact complete BTT, at most 4,096 metadata/portable UI bytes.
Header offsets: magic BTSC at 0; major u16=2 at 4; header size u16=128 at 6;
BTT bytes u32 at 8; metadata bytes u32 at 12; BTT whole CRC u32 at 16;
metadata raw CRC u32 at 20; header CRC u32 at 24 (exclude its own four bytes);
flags u32=0 at 28; host snapshot revision u64 at 32; music offset u32=128 at 40;
metadata offset u32 at 44 (=128+BTT bytes); remaining bytes zero. Exact file
length must match spans. Transport raw CRC is independent of both embedded CRCs.

Metadata TLVs: tag u16, encoding u8, flags u8, length u32; at most 64 unique tags.
Reuse scratch for bounds/duplicates. Required tag 1 is session lineage (encoding
4, 16 bytes); required tag 2 is original BTT destination (encoding 5, checked
UTF-8, at most 245 bytes). Flag bit 0 denotes required, others zero; reject
unknown required metadata, preserve unknown optional metadata. Portable view
records use logical screen, stable pattern/order/instrument selection, cursor,
focus, scroll/return context and waveform range, never pixels/OS handles.
Preserve optional unknown records exactly. Their encodings/capability fallback
still require the versioned portable UI schema before SESSION v2 advertisement;
do not serialize a host struct. BTX interprets UI; Teensy checks framing, required
storage metadata and independent music integrity without a 4 KiB UI buffer.
Invalid/unsupported optional presentation falls back on host; independently
valid music remains recoverable. Integrity failure is reported, not excused as
an unsupported screen. No undo, voices or transport phase; restore stopped.

Keep BTSC v1/BTM/BTWS/BTSS readers and canonical/candidate/previous/invalid recovery.
V2/boot/import, portable UI composition and durable operation records are gaps.
Unsupported versions preserve recovery bytes; conversion invents no missing
music and requires no old host files. SESSION v2 capability stays absent until
these gaps close. BTT bulk can be enabled independently after qualification.
Migration from v1 is explicit stopped work, never an implicit rewrite during
download/reconnect. After v2 is stored, an older text terminal may use supported
readbacks/control, but legacy checkpoints that cannot preserve its complete
music/metadata must be rejected. Keep projection/readback compatibility separate
from permission to downgrade the durable session.

### Teensy RAM: known existing costs and proposed reservations

Existing costs below are not incremental savings or a new budget audit. Payloads
exclude alignment, other USB bookkeeping, AudioStream blocks and engine storage.
Recorded symbols come from `build/btt-pattern-edit-persistence/current-symbols.txt`;
installed core declarations corroborate sizes, not current linked totals.

| Existing reservation | Known bytes / placement |
| --- | --- |
| CDC payload | 8,192 TX + 4,096 RX = 12,288 RAM2. |
| CDC descriptors | (4+8)*32 = 384 RAM1; transfer_t has eight uint32 fields. |
| MIDI payload/descriptors | 2,048 TX + 3,072 RX = 5,120 RAM2; (4+6)*32 = 320 RAM1. Never bulk scratch. |
| Audio staging/feedback | 180 TX + 180 RX + 4 feedback = 364 RAM2; three 32-byte descriptors = 96 RAM1; separate 180-byte usb_audio_transmit_buffer in RAM1. Preserve graph blocks/patches too. |
| Controller heads / EP0 descriptors | 896 + 64 RAM1; endpoint section alignment adds uncounted layout cost. |
| Text FIFO | 6,376 RAM1 including 6,144 payload; retain for legacy text/framed TEXT sources. |
| Stopped validation scratch, from existing audit | Document 6,192; buffers_ union reserves 7,684, usable as comparison index instead of Pattern; work_ 1,136 includes 512 IO + 512 tags + spans/counters. Exclusive reuse, not additional allocations. |

USB payload subtotal above: **17,772 RAM2 bytes**. Descriptor/controller-head/
EP0/transmit-array subtotal: **1,940 RAM1 bytes**. These partial totals exclude
other globals, alignment and graph memory; they are not the total USB footprint.
The 38,720-byte coordinator includes reusable storage/recovery responsibilities;
none of it is promised reclaimable by this proposal.

Proposed additional fixed reservations, one direction at a time:

| Reservation | Proposed bytes | Placement / ownership |
| --- | ---: | --- |
| Four DATA slots | 2,048 | RAM2, aligned 32; upload SD queue or download producer, not both banks. |
| Incremental COBS/CRC RX workspace | 576 | RAM2; decoded only, no second encoded RX array. Check complete CRC before copying/dispatch. |
| Encoded TX workspace | 576 | RAM2; frozen through partial writes. Encode from source/slots without a second raw-frame array. |
| Parser/transfer state, IDs, offsets, pins/counters | 192 cap | RAM1, fixed-width fields and compile-time size guard; actual layout not measured. |
| Two priority-control result slots | 256 | RAM1; two 128-byte bounded message/state slots encoded through TX workspace. Preserve pending STOP/cleanup results. |

That is exactly **3,200 bytes of proposed RAM2 arrays/workspaces**, plus a proposed
**448-byte RAM1 state/control cap**, not measured linked deltas or proven ABI sizes.
USB-stack growth is **zero** for this recommendation. No new full Document/index
or decoded Pattern is budgeted. Reuse the coordinator's inactive comparison union
and work_ sequentially for validation, metadata, receipt IO and recovery inspection;
preserve active source pins. If busy, reject rather than borrow unsafely. Acquire
handles/registry slots from existing bounded owners; exhaustion is failure, not
eviction. Reuse existing transaction path arrays/handles instead of duplicating
them in the pump. Receipt IO borrows the 512-byte block; its two files cost SD
space, not two RAM copies. No dynamic allocation on device.

Unknown until implementation: FsFile-dependent adapter/state layout, any necessary
independent handle/control, padding/cache alignment, nested stack/IRQ peak, SD
latency and code/ITCM-bank delta. If exclusive reuse or the 192-byte cap cannot be
proved, report added layout and review it; do not hide another bank or release
publication/audio rollback owners. Cold encode/validate/storage helpers use the
established placement policy outside realtime hot paths; check the recorded
eight-bank margin at later firmware integration. Host RAM is accounted separately.
No new layout probe, allocation measurement or firmware build was performed here.

### Focused measurement plan and smallest implementation slice

No benchmark implementation, test sweep/build or hardware work accompanies this
design. Later measure both directions on Windows/ArkOS with identified USB mode,
negotiated speed, host/hub/cable, audio alternates, MIDI load and card. Use 4 KiB,
64 KiB and near-limit files, dense/sparse multi-pattern BTT and maximum metadata;
compare receiver bytes with the frozen host source. Compare compatibility hex
export on matching workloads; never infer speedup from bus rate or baud settings.

Record useful validated bytes/s and end-to-end *committed* bytes/s separately;
transport/verify/sync/commit durations; CPU cycles/service p50/p99/max; static RAM,
stack/heap evidence; window occupancy, partial IO, OS/CDC backpressure and SD stall
distributions. Measure STOP dispatch/ACK and cancel latency with full windows,
zero credit, stalled readers, fragments and blocked SD. Include non-preemptible
SD time, not just parser duration; separate read/write/sync/close failure tails.

Proposed qualification gates, not measurements: fixed caps above, no unbounded
allocation/wait, no added audio/MIDI/sample underrun/deadline/lifecycle faults
versus baseline, synthetic no-SD STOP dispatch within four foreground turns;
platform p99 control completion <=10 ms and maximum <=50 ms on the qualified
stopped-storage workload. SD stalls beyond that fail control qualification;
lowering a window alone cannot fix them. Target at least 4x compatibility-export
useful download throughput on matching non-stalled workloads without worsening
priority 1/2 gates. Upload has no legacy baseline: report its measured useful
rate and limiting stage independently. Throughput shortfalls never authorize
relaxing realtime or RAM/work priorities.

Qualify full-file IO only stopped/settled, including active USB audio bridge
carrying stopped output where configured. Label meaningful audio/MIDI metrics;
silence proves no sample-playing health. During Playing/Paused verify rejection
of file OPEN/COMMIT and responsive control with unchanged audio/MIDI/refill
health. Later RAM-only prepared-pattern traffic requires its own concurrent-
playing qualification. This plan enables no playing full-file SD IO. Include
timeout, corrupt length/CRC, short/full SD, reboot/unplug, lost END/COMMIT/result,
uncertain close and mixed-version recovery. Reuse existing fault tests before
future separately authorized physical qualification.

**One small next implementation task:** host-neutral framed codec, explicit
mode gate and cumulative-credit pump against fake byte transport and stalled
source/sink only. No SD promotion, session migration, endpoint/core changes,
live-editor routing or packaging in that slice. Acceptance:

- All split points/embedded zeros/newlines roundtrip; >568 encoded/>564 decoded,
  bad CRC/nonce/ID/offset produce no side effects.
- Four frames proceed without per-frame ACK; outstanding useful DATA <=2,048;
  zero credit/all occupied slots still allow framed STOP/CANCEL, with STOP
  dispatched within four no-SD foreground quanta after its bytes are queued.
- Assemble normal TEXT `BTTEST1 STA` without LF, then receive dedicated STOP or
  valid CANCEL while withholding `RT\n`. Priority dispatch must occur without
  waiting for that suffix, without concatenation and without executing START.
  Verify both a later `RT\n` suffix and a standalone TEXT LF are discarded as
  boundaries, then a fresh normal command assembles independently. Repeat with
  fragmented priority frames, full DATA slots and zero credit; no control bytes
  enter the TEXT assembler and no ordinary command executes from discarded data.
- With upload active, competing upload/download OPEN returns Busy and leaves
  all active state/resources/deadlines unchanged; repeat with download active.
  Include repeated OPEN with the active ID: it must not restart or retarget it.
- Recovery only through delimiter plus a valid correlated frame; partial writes
  retain one frozen suffix; reset requires fresh negotiation.
- Demonstrate 3,200-byte buffer and 448-byte state/control caps with host layout
  guards, explicitly not a Teensy ABI measurement. Focused Debug/optimized Release
  fake tests and Windows/ArkOS shared-code compilation.

Actual SD adoption, durable receipts, SESSION v2/UI schema, bounded storage service
and physical throughput/control-latency qualification are later gates.

## Complete accepted-BTT export to a BTX candidate (2026-11-28)

Implemented in `teensy41_dev` and the shared real BTX client. This is **candidate
export only**, not current-session persistence, import/restore, autosave, UI
persistence, migration, New Tune, BTT browsing or permission to edit a retained
BTT. The ownership contract above remains the target session lifecycle.

`BTBTT1 EXPORTCAP 1 64` negotiates version 1 with a fixed 64-byte payload credit.
All lines are ASCII with LF (the host also accepts one terminal CR before LF).
Numbers are unsigned decimal uint32 without signs/overflow; hex payload is exactly
two lowercase digits per byte. No pathname crosses this interface.

| Request | Reply / effect |
| --- | --- |
| `BTBTT1 EXPORT 1 R X` | `BTBTT1 EXPORTBEGIN 1 R G L C BOOT X` |
| `BTBTT1 EXPORTNEXT 1 R G O X` | `BTBTT1 EXPORTDATA 1 R G O N K HEX X` |
| `BTBTT1 EXPORTEND 1 R G L X` | `BTBTT1 EXPORTDONE 1 R G L C X` |
| `BTBTT1 EXPORTCANCEL 1 R G O X` | `BTBTT1 EXPORTCANCELLED 1 R G X` |
| Failure / timeout | `BTBTT1 EXPORTERROR 1 R reason X` |

R is a nonzero increasing request ID within a connection. Reused/older BEGIN
rejects; a fresh HELLO/disconnect resets this request namespace, not the accepted
tune identity. HELLO is blocked while exporting. G is a boot-lifetime musical
generation advanced by successful real Load application ACK, accepted working
pattern edits and observed applied BPM changes, never by a rejected LOAD/edit
attempt or snapshot/export completion. X is a fresh, nonzero 32-digit lowercase host random
challenge, required and echoed on every request/reply. It correlates even repeated
R/G values after a new connection. BOOT is the existing 32-digit boot nonce or
explicit `unavailable`, and must match BTX's discovered device facts. No boot UUID
is invented when those optional facts are unavailable. The pinned transfer and
X/R/G/L/C identify this export; they do not prove restart continuity for a future
session restore. L is the complete accepted backing length,
32..1,048,576 bytes. C is the verified immutable generation's whole-document CRC32. Source
identity includes X/BOOT/G/L/C, separate from runtime slots and input filename.

Each NEXT grants exactly one read/reply at the exact next offset O. N is 64 except
for the final remainder. K is standard reflected CRC32 (0xedb88320, initial/final
xor 0xffffffff) over these N bytes. C uses the BTT whole-file convention: omit
header bytes 20..23. Device rolling verification must match C before END succeeds.
BTX additionally checks strict reply framing, X/R/G/BOOT, offsets/counts/hex, chunk
CRC, exact final length and the complete `btt::Validate` result/acceptance CRC.
Conflicting duplicates, reordered, stale, short, malformed and substituted-source
data fail the candidate; they cannot be combined across transfers or reconnects.

The device pins the accepted `ReaderOwner` throughout export. It performs no SD
writes and never reads the original input filename. Initialized confirmed IDLE,
settled transport/MIDI/publication/preview/readback/audition/storage, no load/
cleanup and no Save recovery are required. Playing/Paused reject without STOP.
While pinned, Load/Save/recovery, HELLO/setup, transport other than explicit STOP,
and competing pattern/waveform transfers are blocked. Safe state/fact queries
and STOP remain available. STOP or any loss of readiness can fail export; it does
not resume automatically. Failed new LOAD attempts do not redirect export.

BTX keeps at most one credit outstanding. The command handler reserves a full TX slot
before touching export state or reading. Each foreground command reads at most
64 bytes and formats one <=227-byte line (including LF/NUL); the existing 6,144-byte/51-message TX
FIFO and partial-line drain/backpressure are unchanged. No heap file buffer,
decoded bank or callback filesystem access is added. Error/poll work is constant;
only one chunk is consumed per accepted NEXT. Timeout is 15,000 ms between
accepted credits, including waiting for END; a blocked TX queue can delay the
error reply until a slot exists. Disconnect releases the pin and clears queued
output through existing connection handling. No restart/replay is automatic.

Cancellation requires matching X/R/G; G=0 is permitted only for matching-R CANCEL
when BEGIN's reply was lost. O on CANCEL is diagnostic, since a lost DATA reply
can leave peers at different offsets. Other identity errors cannot cancel someone
else's pin. Failed/uncertain framing is reconciled by cancel/disconnect/timeout,
never by silently starting a new source. END acknowledgement distinguishes a
completed device transfer from host receipt alone.

BTX streams at most one 64-byte payload per valid credit to an exclusively created
host temporary file. Normal host-root conventions are used: Windows
`%LOCALAPPDATA%/BroTracker/btt-candidates-v1`, or absolute `$XDG_DATA_HOME` / default
`~/.local/share/BroTracker/btt-candidates-v1` on ArkOS. There is no new INI setting.
Each attempt owns a fresh exclusive nonce directory/file. A worker performs checked
flush/sync/close/reopen and full bounded BTT validation; the serial service only
polls completion. Validation uses a Document/Workspace and <=512-byte file reads,
not a whole-file RAM copy. The existing host Tick is still a fixed <=64 service
passes; each pass retains framing/backpressure and processes <=2,048 received
bytes. Filesystem latency has no asserted realtime bound; this is host-side work.

Only verified EXPORTDONE installs the independently owned candidate. Its immutable
file-backed reader remains valid after device disconnect. Previous valid candidate
ownership remains untouched on any failure, timeout, cancellation or disconnect.
Uncertain close/cleanup retains artifacts and reports their path/status; successful
temporary candidates are retired on last owner release with checked cleanup.
No session-durable flag/lineage or saved BTT is established by candidate success.
Older firmware without capability retains its previous behavior.

The shared `BringUpSerial::RequestBttExport`/candidate API is usable by both BTX
platforms. Delivered BTX also has an explicit automation entry:
`BroTrackerTerminal --export-btt <new-evidence-directory> <expected-board> <expected-boot>`.
It uses that same client and normal platform transport, records raw RX and timed
TX/RX hex events, exports a checked `exported.btt`, and closes serial on return.
It never LOADs, saves a session/BTT, starts or stops transport. It refuses a changed
board/boot; card identity and fixture Load are verified separately by the dedicated
physical test workflow. This is not a user-facing BTT browser or session command.

Focused evidence and delivery/physical results: `build/btt-export/REPORT.md`.
Tests exercise the actual production exporter with the actual BTX client, full
lossless bytes, pin/guard/failure boundaries and independent candidate lifetime.
The corrected session lifecycle and complete reverse transfer remain deferred.

## Stopped-only developer BTT load (2026-11-27)

`teensy41_dev` enables `BROTRACKER_BTT_STOPPED_LOAD`. The existing Windows/ArkOS
LOAD screen now uses this command against the provisional schema. Song sequencing,
prefetch and FX execution remain outside this slice. Ordinary stopped developer
BTT Save is described separately below.
Earlier isolated-foundation descriptions below describe
their original measurement scope; this section defines the added production use.

Send ASCII lines terminated by LF:

```text
BTBTT1 LOAD 303 Tunes/example.btt
BTBTT1 STATUS
BTBTT1 CANCEL
```

The nonzero decimal stable pattern ID is mandatory; the order list never chooses
it implicitly. Paths are SD-root-relative conservative ASCII FAT paths, at most
255 bytes, including internal spaces. No traversal, truncation or host paths.
The production output must already be configured and audio initialization
acknowledged. Confirmed IDLE alone does not bypass pending control/ACK, MIDI,
publication/readback, storage, live-visit or audition exclusion. Playing and Paused
reject without staging or changing transport. LOAD never sends STOP or START.
Other commands cannot mutate the baseline while staging or awaiting its ACK.

`BTBTT1 STATE 1 <phase> <reason> <selected-ID> <BPM-hundredths> <omitted> <retained>`
reports the latest attempt. Phases are 0 Empty, 1 Open, 2 Copy, 3 Seal, 4 Validate,
5 Scan, 6 Prepare, 7 Project, 8 Ready, 9 Submitted, 10 Cleanup, 11 Complete,
12 Failed. Only Complete/`ok` establishes a successful load. Cleanup may remain
pending under quarantine; it never implies that the new tune replaced the old.
`committed-old-backing-cleanup-pending` explicitly means the new tune is already
committed and only retirement of its predecessor remains. `retained=1` can also
describe the old successful tune after a later rejected attempt. CANCEL is
cooperative before submission; a submitted input stays frozen until the audio
ACK and cannot be cancelled. STATUS is available while work is pending.

The selected pattern supports the existing note, instrument-update and NOTE OFF
timing projection, 1..64 rows, 1..8 channels, and BPM 3200..30000. Every nonempty
FX slot in that pattern rejects as `initial-pattern-fx-unsupported`, including
FX-only cells and present zero operands. All three FX slots of all patterns stay
in saved backing. FX in an unselected pattern do not prevent this single-pattern
projection. The player still loops the selected pattern; the saved order is not
executed. First-pass and loop-continuation musical compatibility are preflighted
with the real command preparer before publication.

Supported definitions receive compact runtime slots through explicit stable-ID
maps, independently for active and staged owners. No stable ID is interpreted as
an array index. Sample root and fine defaults are independently 60/C-3 and 0/00
only when absent. Saved unsupported values/encodings, missing paths, unavailable
types and inappropriate parameters remain unchanged in Candidate saved metadata
and the original bytes. Unrepresentable unused definitions are omitted from the
runtime table and counted in STATE; required ones reject publication. Supported
unused Sample definitions remain present but NotPrepared, without PCM acquisition.
Runtime Sample level uses the existing 80 percent preparation convention.
MIDI channels and the existing sine Synth projection use current runtime support.

The full accepted BTT is retained byte-for-byte: tune settings/name/ID, definitions,
order, unselected patterns, all FX and unknown optional sections/TLVs. The active
Candidate pins this backing and required source generations. Saved intent is not
rewritten to match defaults or runtime availability. A rejected request leaves
the original input and the previous working state intact.

### SD snapshot and media policy

This developer command requires sole Teensy ownership of the mounted SD and a
stable card for the complete retained lifetime. No host mass-storage/MTP writer,
second controller, card removal/replacement or out-of-band mutation is supported.
Firmware does not write WAV sources. Prepared Sample generations pin producer
metadata/PCM prefixes, not the rest of a mutable physical WAV; external edits to
WAV files during the retained lifetime violate this explicit policy. No claim of
detecting same-size external edits or arbitrary card replacement is made.

An arbitrary input FsFile is **not** used as an immutable Reader. The coordinator
copies at most 1 MiB in <=512-byte chunks to a new `O_EXCL` registry file in the
reserved `/BroTracker/.btt-load/` namespace. It checks source size/read/write,
source close, snapshot sync/close/reopen and full BTT validation before admission.
The existing registry seals that write-once backing; all mutations in its namespace
must pass through it. No original file is removed, renamed or overwritten.
The namespace uses process-domain/slot/generation names. Leftovers after reset
are never permitted as arbitrary LOAD inputs, including FAT case aliases.
Private disposable acquisition skips
only positively observed occupied names, up to 256 attempts per acquisition.
LOAD performs at most one name probe/exclusive-create action per foreground turn;
copying still advances by <=512 bytes. Edit snapshots and boot recovery reuse
the same bounded allocator synchronously, with their existing timing limits.
The probe's false result is not proof of absence: SdFat also returns false on I/O.
Only successful `O_EXCL` creation grants ownership. Failed creates are never
retried as collisions. A race or ambiguous stat/open/create failure therefore
fails closed as `snapshot-create-io`; it cannot authorize deleting that pathname.
All 256 occupied attempts (or counter exhaustion) report
`snapshot-namespace-exhausted`, independently of `snapshot-resource-capacity`
(no free registry slot) and `snapshot-owner-busy` (an existing output writer).
The finite attempt window is not a declaration that the whole directory is full.
Collision skipping is only an acquisition safeguard; normal retirement follows
the accepted retention policy below.

#### Accepted private-file retention policy (2026-12-01)

Keep the current private working BTT and **at most one private backup of that
same document**. Count complete payloads, regardless of wrapper/role names.
Before edits, the accepted immutable backing is the sole current private file.
After a validated edit snapshot replaces it, that original backing is the selected
backup and the latest edited backing is current. Each later snapshot retires the
superseded edited backing. A new successful LOAD retires both prior roles after
the real ownership/publication handoff. No historical per-LOAD/per-edit archive
is retained. A candidate may temporarily add one payload; independent reader pins
or failed checked cleanup may delay retirement, but that is explicitly pending,
not successful cleanup or another selected backup. Pins release through the
ordinary export completion/cancel/disconnect and Candidate lifecycle; obsolete
registry identities are then serviced instead of held indefinitely by stale owners.

The single durable `current.btsession` is independent and remains. Named user BTTs,
Samples, instruments and unrelated files are never cleanup targets. On restart,
the existing validated session selection establishes current authority before any
private history is removed. Canonical wins over an uncommitted candidate; a valid
selected previous may replace canonical only when it was proven invalid or absent,
never when canonical I/O was ambiguous. Recover candidate/previous siblings with
checked close/remove/rename before sweeping private history. A latched session
close uncertainty requires restart/reselection; an explicit retry does not erase it.
If no complete current authority can be established, preserve recovery evidence.
Both coordinator and direct session checkpoints defer as Busy while selected
session recovery is pending, before snapshotting edits, changing lineage metadata
or touching files. They preserve the selected recovery state so sibling cleanup
can finish before a later checkpoint. Genuinely blocked/uncertain write recovery
continues to return RecoveryRequired; this guard does not clear or downgrade it.

Positive disposable identification requires a regular file directly in the
reserved production backing directory with the exact registry grammar
`hhhhhhhh-s-hhhhhhhh.btt` (case-insensitive hex, nonzero domain/generation,
slot 0..2). This namespace/grammar is exclusively BroTracker-owned, not a user
Save destination. Unknown names, suffixes, directories and other paths remain.
Live registry paths, including active/backup pins and quarantine, are excluded
from sweeping. No file is deleted merely because an exclusive open failed.

Cleanup runs only in stopped/settled foreground service after refill priority,
never in audio/MIDI interrupts or playback refill. It examines one raw 32-byte
FAT/exFAT directory record per turn, opens an identified file by index, and closes/
removes it on a later checked turn. This avoids an unbounded `openNext` scan of
deleted/LFN records. It borrows the existing input wrapper, one FREE registry
slot wrapper/path and the existing Workspace block for bounded names. There is
no directory index, additional file buffer, pattern copy or device heap bookkeeping.
Synchronous SdFat calls still have no hard time bound; session selection/validation
and existing boot/edit serialization keep their existing timing limits.

`BTBTT1 STATUS` additionally emits `BTBTT1 PRIVATE 1 <code> <pending> <kept>`:
code 0=Ok, 3=Busy/pinned/in progress, 5=I/O requiring explicit attention. Pending
must be zero **and** code zero before claiming cleanup complete. Kept is the
number of generated regular files protected by live registry ownership in the
last completed sweep, not a filesystem-wide count; it is authoritative for the
private retention limit only after completion. Successful LOAD application/ACK
can precede that cleanup completion. `BTBTT1 CLEANUP 1` explicitly requests/retries
bounded service under the same settled guard; it is rejected during export/load.
I/O stops the sweep and preserves its wrapper/path; retry restarts a checked pass.
Unresolved recovery/quarantine is not cleared or relabelled as success.

Focused host faults, physical inventories, actual allocation deltas and limits:
`build/btt-private-file-retirement/REPORT.md`. This SD lifecycle cleanup does not
remove the superseded Teensy RAM pattern copies required by future BTX ownership
migration and does not qualify power loss, loaded realtime operation or listening.

Cancelled/failed snapshots and superseded owned snapshots use checked close and
Discard only after all reader/voice/source owners release them. Failed closes or
removals retain ownership and block reuse until checked cleanup succeeds. An
active snapshot may remain on SD through reset until validated recovery and
bounded retirement; it is not a saved session or recovery record. An original file can be changed later only under the exclusive media
policy; its sealed snapshot remains the accepted saved input.

### Publication, sessions and verification boundaries

The real foreground coordinator uses the existing Candidate/SdSourceService and
singleton path pool/producer PCM storage. Refills run first. Source preparation
advances at most one owned job action per foreground turn; no blocking prepare
loop exists. Full envelope validation and initial materialization are bounded
stopped foreground operations, not a concurrent-playback timing guarantee.
Live preparation and audition acknowledge only their consumed/discarded legacy
completion. Neither BTT nor a foreign caller acknowledges unfinished work.

The existing pattern publication identity, frozen storage and audio request/ACK
FIFO now carry an optional frozen complete binding table. Transactional player
Configure applies pattern/BPM/bindings at one stopped audio boundary; failure
retains the prior configuration. Existing output gain/mute policy is restored.
Foreground definitions, availability, full-tune ownership and readback synchronize
at the matching ACK before further command/readback consumption. The old owner
stays pinned until that point and until the producer publishes detached voices.

While a BTT is retained, ordinary legacy storage/definition commands, editing
beyond selected cells/BPM and automatic one-pattern autosave remain blocked. Explicit stopped session SAVE,
readiness and lineage claims now use BTSC v1 below; BTT Save remains independent.
The production dispatcher uses a shared, fully parsed command policy;
protocol namespace prefixes are not permission to mutate state. Safe status/fact
queries (including DEVICE, TEMPO, MUTE, VOL, GAIN, MIDI, instrument facts, clock
and streaming diagnostics) remain available during staging and retention. Pattern
and waveform readback/credit operations are available once settled; they are
blocked while staging/submitted/cleanup because an independent transfer can
conflict with admission or frozen publication. Explicit transport commands remain
available after retention, and are blocked while a load is busy.

BTX reconnect also needs operations beyond read-only queries. Once settled,
HELLO performs its existing connection/discovery reset, audio SET confirms the
locked output route and applies the application channel-swap preference, MIDI
delay GET/SET uses the existing stopped/queue/cleanup guards, and clock GET/SET
synchronizes RTC/timezone metadata. These setup operations do not edit tune data
or authorize legacy persistence. HELLO and setup writes are blocked while busy.
A settled retained tune accepts a session-lineage CLAIM without writing SD;
checkpoint promotion makes it durable. BTT Save-recovery holds retain their
existing ephemeral-claim policy. Narrow pattern/BPM transfers are enabled by the
2026-11-29 overlay above. Volume/mute/gain SET, other tune/instrument/pattern
mutations and ordinary legacy BTSTORE storage writes remain blocked. The settled
retained Tune allows explicit Sample Browser audition under the existing
[Instrument audition guards](INSTRUMENT_FOUNDATION.md#manual-sample-browser-audition).
Reconnect never starts playback.

A successful BTT load clears the old saved lineage in RAM without touching SD
sessions. Until explicit stopped session SAVE succeeds, reboot restores the
preexisting session. After BTSC checkpoint success it restores the complete BTT.
Broader UI editing, overlays beyond selected cells/BPM and replacement remain future work.
Ordinary lossless BTT Save remains a distinct tune transaction; it does not itself
checkpoint the current session.

Target memory/map/lifecycle evidence, host fake-SD tests and read-only device
evidence belong to `build/btt-stopped-load/`. The coordinator is one static RAM2
object with two Candidate owners, one validation Document, one decoded Pattern,
one realtime projection and candidate definitions/bindings. It adds no player,
path pool, PCM cache or current/next pattern bank. All large persistent objects
remain off the CPU stack. Compiler stack frames and linker gaps are not measured
runtime heap/stack/IRQ peaks. The original-card preflight was blocked on private
staging and exact state restoration; the dedicated-card verification below
supersedes that blocker for the explicitly isolated test only.

The 2026-11-27 production-load preflight in
`build/btt-production-load-verification/` discovered Teensy serial 17681760 and
captured checksum-verified published/working readbacks (32 rows, 8 channels,
155.00 BPM), six instrument definitions and unchanged final IDLE/status facts.
This is a readback capture, not a restoration backup. No mounted SD workspace
was available. The inspected firmware/tools cannot export and round-trip the
complete current session plus byte-preserved session/recovery files before the
first upload. Existing preview/publication tools can change session autosave
intent; the legacy session Save stores the working pattern and does not preserve
an independently different published pattern. Historical restoration HEX/ELF
artifacts exist, but do not prove restoration of current RAM or unchanged SD.
The run therefore stopped before audio setup, upload, fixture staging or LOAD.
No standalone diagnostic was repeated and no physical production-load success
is claimed. A new staging image alone cannot close this pre-upload restoration
gap; establish the non-destructive state/file round-trip route first.

The same preflight's fresh unoptimized host regression exposed a coordinator
destruction-order defect: Candidate source leases outlived their SdSourceService.
Declaring the service before the candidates fixes reverse-order destruction.
The existing stopped-load suite now passes in Debug as well as Release; this
host lifetime correction does not establish physical load/restoration success.

### Dedicated-card production verification (2026-11-28)

The owner authorized reset and a dedicated new 32 GB card, replacing the exact
original-card volatile/session restoration prerequisite for this isolated run.
The original card was not accessed. After read-only volume/disk identification,
two native fixtures were exclusively staged in `K:\BTT-b0c00c11a2`, reopened,
production-validated and hash-matched to host references. The healthy FAT32 volume
has 31,263,490,048 bytes capacity; Windows exposes its USB reader identity, not a
verified SanDisk CID. Safe flush/lock/dismount/eject passed, then the owner
confirmed powered-off installation in Teensy serial 17681760.

The first real LOAD passed, but a subsequent invalid load exposed real SdFat's
existing-directory behavior: `mkdir` fails if its final component already exists.
The old fake incorrectly returned success. The focused fix creates a missing
namespace, checks that an existing path is a directory, and reuses the persistent
input handle so a failed namespace close remains owned for checked Cleanup.
No preexisting file is removed/overwritten. The stricter fake reproduces the
failure; regressions cover existing directories, foreign-file preservation,
regular-file rejection and close quarantine. All 15 stopped-load cases and 14
affected CTest entries pass; current ordinary `teensy41_dev` builds pass.

On the corrected production image, the retained earlier snapshot caused the
expected `snapshot-create-collision-or-io` refusal before validation (BPM 0).
That historical combined reason was insufficient to diagnose I/O versus collision;
the 2026-12-01 bounded acquisition correction below supersedes its retry policy.
The next explicit LOAD used a fresh generation and reached matching publication
ACK 1 plus Complete/`ok`. Pattern 503 (not order-first 17) read back as 8 rows,
8 channels, notes 60..67 and BPM 137.50. Saved sine IDs `[701,29]` correspond to
observed runtime slots `[0,1]` under the inspected mapping; direct stable-map
inspection is not exposed by the protocol. Both instrument slots report Ready
Synth, with no Sample dependency. Reconnect/audio setup and an explicit lineage
claim remained IDLE and returned `0 -`; published/working readback stayed exact.
The private FX fixture failed as `initial-pattern-fx-unsupported`; settled Failed
with retained=1 and unchanged six readbacks/instrument facts verifies rejection
and coordinator cleanup, not replacement of the accepted tune.

Reported streamed I/O/stale-read errors and allocation failures were zero; no
sample voices were active. Audio block usage was current 1/peak 3, not a runtime
heap/stack/IRQ watermark. The same corrected normal firmware was finally uploaded
and its build identity, board identity, IDLE and Empty loader verified. No START,
STOP, Save or automatic playback occurred. Test inputs and sealed successful
snapshots remain on the dedicated card as evidence; reset ends volatile ownership
but is not checked in-process retirement or a deletion proof. No uncertain
snapshot cleanup was attempted. Original-card restoration, audible playback,
full runtime memory admission and power-loss recovery are not established.
After serial closure, the owner confirmed powered-off reinstallation of the
original card; the tools issued no further device commands.
Full serial/image/test/cleanup evidence and limits are in
`build/btt-production-load-verification/card-20261128-b0c00c11a2/REPORT.md`.

Source-verified HEAD versus stopped-load mapped `teensy41_dev` (compile/link only):

| Metric | Reviewed baseline | Stopped load |
| --- | ---: | ---: |
| ITCM banks | 8 | 8 |
| RAM1 static | 157,888 | 158,944 |
| RAM1 local/stack linker gap | 104,256 | 103,200 |
| RAM2 static | 166,688 | 202,368 |
| RAM2 heap linker interval | 357,600 | 321,920 |

The complete coordinator is 35,672 bytes (35,680 after RAM2 alignment). Its
simultaneous state plus a 2,048-byte allowance is 37,720 bytes, below the 65,536
compile-time ceiling. With the earlier **unproven** 32 KiB stack/IRQ and 64 KiB
heap allowances, linker remainder is 70,432 and 256,384 bytes respectively.
No extra 64 KiB arena is allocated: the measured coordinator itself owns all its
fixed members. Compiler frames for Begin/Step/Cleanup are 48/160/32 bytes;
the existing Configure and foreground musical preparer still use bounded
temporary metadata. Full call chains/SD/library/IRQ peaks remain unmeasured.

## Project/data workspace and host paths

The **Teensy SD card is always BroTracker's project/data workspace**. Tune/project
and Sample references below belong to that storage domain. ArkOS/dArkOS and
Windows are UI hosts; their application directory and process working directory
are not the BroTracker project workspace.

Host runtime configuration is separate: `<executable-directory>/config/config.ini`,
resolved independently of the process working directory on both hosts. Windows
delivery is portable; its location is not a project-storage root. Future
[BTX-local runtime overrides](ARCHITECTURE_DECISIONS.md#approved-future-btx-local-runtime-overrides)
remain installation-local, outside Tune/project data and the Teensy SD session.
Existing host
logs and diagnostic evidence retain their documented paths; see
[host path/deployment boundaries](PLATFORM_DEPLOYMENT.md#application-location).

This workspace decision does not imply that the Teensy SD card is mounted as a
host drive or that file browsing and module/tune saving are implemented. Existing
SD WAV inspection/preparation and the [explicit working-session foundation](#working-session-separate-from-tunesprojects)
are separate bounded operations. BTT/Project/BTM descriptions below remain design
contracts, not proof of implemented tune/project persistence.

## BTT — BroTracker Tune

BTT is the tune-only file on the SD card inserted in Teensy, named
`<TuneName>.btt`. It contains neither UI state nor undo history. It owns:

- the tune name and BPM;
- all patterns, their order and all three FX slots;
- instrument definitions and their saved parameters, including Sample Root Note
  and Fine Tune;
- future tune-scoped settings.

Instrument settings belong to the tune even if the user never saves a separate
instrument preset. BroTracker and BTX application preferences remain outside BTT.

BTT stores references to external samples and, in future, external instruments
or modules without embedding their assets. A standalone BTT is portable within
the same system only while its original stored paths remain resolvable. Moving
the BTT alone does not collect its dependencies or guarantee portability to
another storage layout or system.

Stored paths and saved parameters are distinct from runtime resolution and
validation. For missing or invalid sample references and unavailable external
instruments, preserve and display the original path/reference and saved values.
Mark a missing sample as **not located**; make other resolution/validation
failures and unsupported settings visible. Any effective runtime fallback must
be distinguishable from the original saved value and must not overwrite it.

Loading, playback and ordinary saving must preserve unresolved references,
instrument definitions and saved settings, including invalid or unsupported
values. They must not silently clear, normalize or substitute saved intent.
The user must be able to relink an unavailable reference explicitly; runtime
resolution alone does not rewrite the stored reference.

### Private MOD import assets

Step 9C.3a stages files under
`/BroTracker/BTIMPORT/<32-lowercase-hex-import-ID>/`. The ID names a new
private directory per attempt. The manifest assigns entry 0 to
`<TuneName>.btt`, entries 1–31 to optional `sample<slot>.wav` files
and entry 32 to `IMPORT.md`. Zero length and zero CRC mark an absent
WAV. Each present entry declares its exact byte length and raw CRC-32.
The total limit is 6,161,686 bytes.

| Asset | Length in bytes | Verification |
|---|---:|---|
| BTT | 32–1,048,576 | Native BTT 2.0, fixed 32 rows, eight channels, existing structural limits and embedded CRC. Every instrument is a Sample for exactly one declared WAV slot. |
| WAV | 46–131,114 | Exact converter RIFF layout with one 16-byte PCM format chunk and one data chunk. Mono unsigned PCM8 at 8,363 Hz. The positive PCM extent is even and agrees with the RIFF and physical file lengths. |
| Report | 1–1,048,576 | Well-formed UTF-8 without NUL. The Teensy runtime treats the report as text. |

Sample references must match the exact bytes
`BroTracker/<TuneName>/sample<slot>.wav` with base 0. The validator uses
that intended final directory as a virtual mapping to the manifest. The
private directory is excluded from ordinary browse, native Load and
Sample paths. Failed files remain private. Ready records a verified
private set. Directory promotion, final reconciliation and native
activation are separate operations. See the [staging wire
contract](USB_APPLICATION_PROTOCOL.md#private-mod-import-staging).

### Legacy BTT v1 layout

Production playback and authoring use BTT v2. The BTT v1 layout below
remains available to offline validation and migration tools. BTP and BTDP
(.btdev) keep their existing encoding. Production application and import
require 32 rows. Unsupported session data remains available for recovery.

This is a proposed binary envelope and initial Teensy loading profile, not a
runtime implementation or an upgrade to `current.btsession`. All limits and
new field assignments below require review. No asset PCM, waveform cache,
application preferences, transport state or working/published history is stored.

#### Tune model, identity and order

A nonzero 16-byte opaque tune ID is independent of the UTF-8 name and filename.
Rename and ordinary Save retain it. Creation generates a new ID; Save As/copy
identity policy remains a product decision. The name is authoritative tune data;
filename sanitization and automatic rename behavior need UI policy.

Patterns and instruments have separate nonzero uint32 ID namespaces, scoped to
the tune. IDs survive reordering and ordinary saves; they are not array indices,
display numbers, runtime path-pool IDs or session lineage. Two persisted next-ID
counters allocate monotonically and must exceed every defined or referenced ID
in their namespace. Deletion never reuses an ID; exhaustion blocks allocation
rather than wrapping. Explicit replacement can retain an instrument ID.

The order list is a sequence of pattern IDs, with repetition permitted: patterns
17 and 42 plus order `[17, 42, 17]` play pattern 17 twice without duplicating it.
Store each pattern definition exactly once under its stable ID; order entries
contain references, not embedded copies. The pattern-count limit bounds distinct
definitions, independently of the longer order-list limit.
Each entry means one full pattern, first through last stored row. An empty order
means no song sequence; unused patterns remain stored. End-of-list is the stored
sequence boundary. Whether transport stops or loops, restart position, cross-
pattern voices/NOTE OFF, Pattern Break/Jump, ranges and per-order transforms are
open product choices; v1 introduces no hidden loop or jump opcodes. Existing
single-pattern looping is not evidence that song sequencing is implemented.

Instrument reference 0 in a cell means no instrument update. Other values name
stable instrument IDs. A reference to an absent instrument or pattern is retained
and reported as unresolved, never rebound by position. An unresolved order entry
blocks song playback until resolved; an unavailable instrument has no playable
binding. Defined but unsupported instrument types are retained similarly.

#### Envelope and addressable directory

Integers are unsigned little-endian unless stated otherwise; offsets are absolute
file byte offsets. No native struct dumps, compression or implicit alignment.
The 32-byte header is:

| Offset | Bytes | Proposed meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `BTT1`, distinct from `BTM1`, BTSS and BTDP |
| 4 | 2 | Major version, 1 |
| 6 | 2 | Minor version, 0 |
| 8 | 4 | Directory offset, exactly 32 in v1 |
| 12 | 2 | Directory entry count |
| 14 | 2 | Directory entry size, exactly 24 |
| 16 | 4 | Exact total file bytes, no trailing bytes |
| 20 | 4 | Whole-file CRC-32/ISO-HDLC, excluding bytes 20..23 |
| 24 | 4 | Required envelope feature bits, zero for v1.0 |
| 28 | 4 | Reserved zero |

Each 24-byte directory entry contains, in order: four ASCII section-type bytes,
uint32 object ID, uint32 offset, uint32 length, uint32 payload CRC, uint32 flags.
Flag bit 0 means required for interpretation; all other bits must be zero in
v1.0. Unknown flag bits are an unsupported capability, not permission to ignore
them. Payload CRC covers exactly that section's bytes. Both CRCs use reflected
polynomial `0xEDB88320`, initial/final XOR `0xFFFFFFFF`; they detect accidental
damage, not malicious changes. The directory is covered by the whole-file CRC.

Sections follow the directory, contiguous in ascending offset order, without
overlap, gaps or padding. Directory order matches physical order. Require unique
`(type, object ID)` pairs, exactly one `TUNE` and `ORDR` with ID 0, one or more
`PATT` sections and zero or more `INST` sections with nonzero IDs. These four types
are required sections. Writers place `TUNE`, `ORDR`, `INST`, then `PATT` before
optional descriptive/extension sections; readers address objects through the
directory rather than assuming their positions. Unknown optional sections have
opaque payloads; their type, ID, flags and bytes must survive ordinary saves.

Reject unsupported major versions. A later minor version is readable only if
the envelope structure is unchanged and all required features, sections and
fields are understood. Preserve its minor version on Save; never silently
downgrade. Future incompatible envelope structures require a major change.

#### Section fields and cell encoding

Known sections contain a sequence of TLVs: uint16 tag, uint8 encoding, uint8
flags, uint32 byte length, then exactly that many value bytes. TLV flag bit 0
means required; other bits are unsupported capability bits. Tags are unique
within a section; order is insignificant but preserved when possible. TLVs must
consume the section exactly. Encodings are 1=uint8, 2=uint16, 3=uint32,
4=16-byte ID, 5=UTF-8 without NUL, 6=opaque bytes. Numeric lengths must match
their encoding; text must be valid UTF-8. Unknown encodings remain opaque for
optional unknown tags. No terminators are stored. Required fields below must
occur exactly once with the stated encoding and required flag.

| Section | Required tags and values |
| --- | --- |
| `TUNE` | 1: ID (encoding 4); 2: name (5); 3: BPM hundredths (3); 4: channel count (1); 5: next instrument ID (3); 6: next pattern ID (3) |
| `ORDR` | 1: order (6), consecutive uint32 pattern IDs; length divisible by 4, each ID nonzero |
| `PATT` | 1: row count (2); 2: cell payload (6), sized by its codec; 3: pattern codec selector (2) |
| `INST` | 1: instrument type (2), 1 Sample / 2 MIDI / 3 Sine Synth |

The current BTT format stores the row count in each `PATT` section and
supports Tunes with mixed Pattern lengths. The unpublished native schema
may change for fixed 32 rows, including making the row count implicit after
evaluation. Legacy decoding remains available as needed for migration tools.
Migration splits every 64-row Pattern, keeps its ID for the first half, gives
the second half a fresh ID and expands every Order List occurrence. Protect
source files and retained sessions. Defer 16-row migration until appropriate
playback-flow FX exist. The current schema, validation and imports remain in
use until migration is implemented.
[D0063](ARCHITECTURE_DECISIONS.md#d0063---fixed-32-row-native-patterns)

Each logical row-major cell starts with uint8 note, uint8 NOTE OFF timing and
uint32 stable instrument ID, followed by **all three FX slots**. The earlier
six-byte-cell-only proposal is replaced by the layouts below. FX-only cells are
stored even when note is empty and instrument ID is zero. FX contain numeric
effect IDs and numeric values, never display mnemonic strings. Per the
[general FX draft](BT_GENERAL_EFFECT_DRAFT.md), keep the accepted three-character
mnemonic and two-hex-digit compact UI value. Command ID assignments, units and
execution semantics are not finalized by these storage experiments.

Notes reuse 24..127 pitched, 254 OFF, 255 empty. Timing is 0 arrival or 1 end of
position, retained even on non-OFF cells. Other note/timing codes are structurally
invalid for this cell encoding. BPM belongs only to `TUNE`, with supported
runtime range 3200..30000; it is not repeated in patterns. Nonzero BPM outside
that range is preserved as unsupported and blocks playback; zero is structurally
invalid. Channel and row counts must be nonzero; counts above the profile are
capacity failures.

#### Pattern layout alternatives and bounded access

Proposed fixed-width baseline: append three `(uint16 effect ID, uint8 value)`
pairs to the six-byte note/timing/instrument prefix: **15 bytes per cell** with
explicit little-endian encoding and no ABI padding. ID 0/value 0 denotes an empty
slot; any nonzero ID with value 0 is a present effect and must survive unchanged.
ID 0 with nonzero value is malformed under this proposed encoding. Nonzero
unknown IDs and their values remain saved data, reported as unsupported and
never executed. Slot order is preserved even if all three are populated.

The compared compact option uses `(uint8 ID, uint8 value)` pairs, giving 12-byte
cells. Reserving ID 0 for empty leaves 255 usable numeric IDs, versus 65,535 in
the 16-bit option. A separate presence mask could allow all 256 narrow IDs but
would make the narrow fixed cell 13 bytes and still leave a small ID space; that
variant is not measured here. Neither proposed ID width assigns commands to
numbers. Widening later needs a distinct required codec/schema, not truncation
or an escape that an old reader silently interprets as an ordinary command.
The 16-bit baseline spends 3 extra bytes per cell (1,536 per 64×8 pattern) to
leave ID space for future commands/import mappings. Values remain uint8 in both
experiments, matching compact `00..FF` representation without settling each
command's legal range. Wider/detail operands would require a separately designed
extension and preservation contract; the UI design does not force every future
internal operand to eight bits.

Compare one simple sparse alternative: a uint16 populated-cell count followed
by records `(uint16 linear cell index, fixed cell)`, in strictly increasing index
order. Index is row × tune channel count + channel. Omitted cells reconstruct as
note 255, timing 0, instrument 0 and three empty FX slots. Only exactly that
default cell is omitted; FX-only cells, present zero-valued effects, instrument-
only updates and retained nondefault OFF timing must all be included. Reject
duplicates, descending/out-of-range indices, default-valued records and length
mismatches. There are no inter-pattern dictionaries, delta chains, compression
history or dependencies on the preceding pattern. Both encodings decode into
the same bounded logical buffer and preserve numeric unknown FX.

The host experiment uses tentative codec selectors 1=fixed8, 2=sparse8,
3=fixed16, 4=sparse16. These are experimental labels awaiting format review,
not an approved registry. An unknown required codec prevents playable pattern
decoding; keep the opaque section recoverable without treating it as empty or
silently rewriting it as a supported codec. A full-tune loader must reject
unsupported required interpretation before replacing the current tune, per the
versioning rules. Known codec plus unknown FX IDs is instead preservable data,
not structural corruption.

For N cells, K nondefault cells and fixed stride S, fixed payload size is N×S;
sparse size is 2+K×(2+S). Both have 28 section bytes for required row-count,
payload-header and codec TLVs. A directory entry adds a separate 24 bytes per
pattern. Sparse wins below roughly 86% occupancy for 12-byte cells or 88% for
15-byte cells; dense sparse data costs more than fixed. Recommendation pending
review: use fixed16 as the correctness and capacity baseline and permit sparse16
per pattern when smaller. Encoding choice changes storage, not logical identity,
slot semantics or decoded-buffer capacity. Do not adopt narrow IDs solely from
size results before reviewing command-space requirements.

Propose a seekable, bounded reader with file size and `ReadAt(offset, buffer,
length)` operations, plus section-limited cursors. Directory lookup by `(type,
stable ID)` returns a checked span; tune fields, instrument sections/resource
references, order ranges and individual patterns each have independent readers.
Read one `PATT` by ID without decoding preceding patterns or retaining the BTT in
RAM. A small fixed directory can be indexed in RAM or rescanned with a bounded
entry buffer; neither approach needs pattern bodies resident. Order references
can be read in bounded ranges instead of retaining all 1,024 entries. Keep
metadata/opaque bytes in owned backing storage, not every descriptive TLV in RAM.

Initial stopped Load still scans the whole file for envelope integrity and all
required structural checks, through bounded scratch memory, before acceptance.
That scan need not materialize patterns or decode them in playback order.
Subsequent direct pattern access uses the retained validated index/backing and
revalidates its section CRC. Whole-file CRC must not be mistaken for a need to
allocate the whole file or decode preceding patterns on each access. Immutable
backing/source-change safeguards remain required.

Plan to load tune settings, instrument definitions and original resource
references ahead of playback, with a stable-ID-to-runtime-slot map. Loading a
definition does **not** prepare its source: resolving paths, validating WAVs,
reserving source capacity and preparing streaming buffers are distinct steps
with distinct failure/status reporting. Missing/unsupported instruments remain
defined. Sample PCM stays external and uses the existing streaming source model;
neither BTT patterns nor definition preload embeds or fully loads sample audio.

`INST` optional known tags are 2: resource reference (encoding 6), 3: Sample Root
Note (2), 4: Sample Fine Tune in positive cents (2), 5: MIDI channel (2), 6: name
(5), 7: description (5). Sample writers include tags 2, 3 and 4; MIDI writers
include tag 5. For a known Sample, absent Root Note resolves to 60 (C-3) and
absent Fine Tune resolves to 0 (00), independently. Normal Save writes those
resolved defaults into whichever tuning tags were missing, even if the resource
is unavailable. This is the explicit exception to preserving field absence;
it never replaces a present value. An absent MIDI channel has effective default
1; its absence remains saved absence. Explicit Root 0 is a saved unsupported
value, not an absent-field sentinel. Supported ranges are Root 24..127, Fine Tune
0..99 and MIDI channel 1..16. uint16 values outside those ranges survive unchanged;
they disable the affected binding with a visible unsupported-setting status.
Display the original saved value separately from runtime availability/status;
unsupported values are not treated as absent and are not defaulted on Save.
Settings inappropriate to the stored type are also retained and reported.
Unknown type codes preserve the whole instrument without constructing a binding.
Future settings use new TLVs; v1 defines no synth patch or external state schema.

Resource tag 2 is one uint8 base followed by the remaining UTF-8 path/reference
bytes, without NUL. Base 0 is SD-workspace-root-relative: e.g.
`Samples/Kick.wav` resolves from `/` on the Teensy SD workspace, independent of
the BTT's folder. Base 1 is project-relative: `Samples/Kick.wav` resolves from
the parent directory of the BTT inside its project directory. That directory is the
project root; nesting the BTT elsewhere is not inferred or searched upwards.
Thus base is stored per reference, not guessed from extension, host cwd or a
mounted host path. Standalone writers use base 0; project collection explicitly
copies samples and rewrites selected references to base 1. Moving a standalone
BTT does not rewrite base-0 references. Base-1 references require an explicit project
load context; opening them standalone reports an unavailable base.

Paths must resolve within their declared base. Runtime rejects leading slash,
traversal, invalid components, unsupported characters, excessive resolved length
or unknown base codes without changing saved bytes. A reference with no base byte
is malformed; a base with an empty path is retained as an invalid resource.
The current ASCII 255-byte path validator applies only when making a runtime
Sample binding. Valid UTF-8 that this backend cannot resolve remains saved and
visible. Future external instruments/modules may use additional base codes and
settings; their assets are not embedded by this proposal.

#### Bounded loading, preservation and failure behavior

Initial profile, all limits awaiting review: file at most 1,048,576 bytes; at most 256 directory
entries, 32 patterns, 99 instruments, 1,024 order entries, 8 channels and 64 rows
per pattern. Each section is at most 65,536 bytes and contains at most 256 TLVs;
name is 1..255 UTF-8 bytes. Resource payloads may exceed the runtime path limit
within the section bound and remain unbound. These are explicit initial support
limits, not claims about available firmware RAM or permanent product maxima.
Exceeding a profile/budget returns a capacity error without partial load.

Loading is stopped foreground work under the SD read guard. First check header,
checked offset/length arithmetic, counts, complete directory, section bounds,
TLV framing, required fields, unique IDs, ID counters and both levels of CRC.
Stream CRC checks through a proposed 512-byte scratch buffer, including unknown
sections; do not allocate from untrusted lengths. Only after complete validation
and reservation of candidate storage may a candidate become current. Missing
resources and unsupported settings do not make structurally valid data corrupt.
Bad CRC, truncation, overlapping ranges, duplicate fields/IDs, missing required
fields, malformed known encodings/lengths or malformed cells reject the load.
An understood but incorrect encoding for a known tag is a structural error;
the optional unknown-encoding exception below is preserved as unsupported.
Unknown required sections/TLVs/features reject as unsupported, separately from
corruption. Every rejection, I/O error or capacity failure retains the current
tune, edits and bindings. Loading never automatically starts playback.

Use a lossless saved-document layer separate from effective runtime definitions.
Retain unknown optional TLVs (including header and value), unknown optional
sections, unsupported values and unresolved references. Editing one understood
field replaces only that field; ordinary Save must not serialize just the
runtime projection. Insert only absent known Sample tuning defaults as specified
above. No clamping, default insertion over present saved values, path
normalization, ID renumbering or stripping extensions is permitted implicitly.
Known optional tags with an unknown encoding are retained as unsupported rather
than decoded; required tags cannot be interpreted that way and reject the load.

Large opaque data can be copied through bounded buffers from a retained immutable
backing snapshot, with CRC revalidation before promotion. A naked filename/offset
into a replaceable source is insufficient. Candidate load must establish owned
backing storage or an equivalent guaranteed immutable source before acceptance;
if that cannot be guaranteed within budgets, reject without replacing the tune.
Backing loss/change later blocks Save visibly, rather than dropping recoverable
bytes. Exact backing ownership (RAM versus SD snapshot) needs implementation
review; the preservation guarantee is required for either approach.

Save uses the existing exclusive-SD-lease and candidate/previous recovery model,
adapted to streamed BTT data: create an exclusive sibling candidate, check every
write/sync/close, reopen and fully validate/compare it, then retain the old valid
canonical as `.previous` before promoting the candidate. Promotion failure rolls
back where possible; rollback failure retains `.previous` and reports recovery
required. Never truncate the previous valid file, remove existing recovery
markers automatically or treat an uncommitted candidate as committed. Failure
must preserve the previous valid bytes, even if recovery must use `.previous`.
Retained backups are reported. FAT power-loss atomicity is not promised. No SD
load/save I/O runs while Playing or in an audio callback/ISR.

#### Bounded FsFile Save backend (2026-11-28)

`tools/btt/fs_save.{h,cpp}` implements the native, synchronous storage portion
of Save. It is compiled/linked for Teensy and tested through the actual adapter
against fake FsFile faults. The production integration below now calls this same
backend; there is no Save UI. `FsSave::Run` requires the complete accepted `Document`, its matching
live sealed `FsBackings` token, a destination and disposable caller-owned
`Document`/`Workspace` scratch. It pins the immutable source for the operation.
It never serializes the runtime pattern/instrument projection, changes tune
identity, or settles the open Save As/copy identity policy.

The adapter reuses `Save`/`Rewrite`, including source-fingerprint revalidation,
absent tuning-default insertion and exact intended-output comparison. It fully
validates an existing canonical first, exclusively creates `<destination>.candidate`,
checks positional writes, sync and close, then reopens, validates and compares.
The verified read handle must close successfully before canonical -> `.previous`
and candidate -> canonical promotion. A failed promotion attempts rollback;
failed rollback retains exact old bytes in `.previous` and verified new bytes
in `.candidate` for explicit recovery. Successful promotion removes only its own
backup; failed removal reports `BackupRetained`. Existing candidate/previous
paths block without deletion. Outcomes distinguish `Saved`, `BackupRetained`,
`PromotionFailed`, `RollbackFailed`, `CleanupRequired`, collision, busy and other
failure; `detail()` retains the foundation result. `promoted()` and artifact
flags distinguish committed data from failed work, independently of cleanup.

`Cleanup` retries checked close/removal or rollback of owned artifacts; it never
deletes the sole previous valid file. Pending resources block reuse. The owner
must retain this state and registry until `CanDestroy()` succeeds. Scratch pins
are released before an admitted Run returns; they are not a new active document.
There is no destructor-driven filesystem cleanup: the caller must meet that
lifetime rule before FsFile's own library destructor can run. Failed exclusive
open grants no deletion rights over an existing file. Ordinary failed close and
SdFat's wrapper-open/inner-closed failure shape are both exercised.

Destination paths use the conservative FAT policy from `ValidSamplePath` and
are limited to 245 bytes so both sibling suffixes remain within 255. Traversal,
leading slash, repeated separators, trailing space/dot and short-name `~` aliases
are rejected. Case-insensitive component-prefix checks exclude `.btt-prototype`,
`.btt-load` and the configured backing namespace. Because the only admitted
sources belong to that registry, destination/source aliasing is excluded without
another pathname pool. The sibling names share the same validated parent.

The caller must establish and maintain confirmed stopped/settled transport,
no pending publication, audition or competing storage/path mutations throughout
Run and Cleanup. The readiness boolean attests to this precondition; it does
not implement transport checks. Each SD action uses existing `SdAccess`
exclusion, including source reads; an outer write lease must not enclose Run.
No SD operations are allowed in audio callbacks or interrupts. FAT power-loss
atomicity and runtime stack/heap/IRQ admission are not established here.

Evidence: `build/btt-save-backend/REPORT.md`, Debug/Release logs, exact fault
outcomes, actual ARM compile/link maps/layouts, stack frames and allocation audit.
The original backend-only ARM measurement was 912 bytes; a separate comparison Document (6,192) and Workspace
(1,136) bring isolated aligned RAM2 reservation to 8,256 bytes. Existing source
Document/registry/pins are reused; no decoded pattern, path pool, PCM cache,
player or whole-file buffer is added. That backend-only stage added no normal
production reservation; current integration costs are below. Its explicitly rooted diagnostic code added 976 ITCM bytes
without changing the eight-bank allocation. Repeated saves count zero adapter
C++ allocations; fake STL allocations are recorded separately. These static
figures are not observed hardware stack high-water or timing measurements.

The stopped-only integration below supersedes the backend-only integration gap.
Preserve saved tune identity until product identity policy is decided.

#### Stopped-only production ordinary BTT Save (2026-11-28)

`teensy41_dev` advertises `BTBTT1 SAVECAP 1`. The developer protocol saves only
the currently accepted full BTT to its confirmed original input path. It cannot
save a legacy session, select a destination, perform Save As or create a copy.
The path is copied into active ownership only on a successful publication ACK;
failed/cancelled subsequent LOADs cannot redirect Save. Paths longer than the
backend's 245-byte limit are rejected before I/O. Tune editing remains blocked;
this operation does not save runtime changes the retained model cannot represent.

| Request | Meaning |
| --- | --- |
| `BTBTT1 SAVE 1 <request>` | Ordinary Save, nonzero increasing uint32 request ID |
| `BTBTT1 SAVEGET 1 <save-request>` | Query the latest executed transaction or latest request without I/O |
| `BTBTT1 RECOVER 1 <request> <save-request>` | Explicit checked cleanup of that transaction's owned artifacts only |
| `BTBTT1 MEDIA 1` | Stopped read-only CID, sector count, FAT type and cluster-size facts for physical identity checks |

Save/status replies are:

```text
BTBTT1 SAVED 1 <save-request> <status> <outcome> <cause> <detail> <committed> <pending> <reason>
```

Status is `saved`, `backup-retained`, `rejected`, `failed` or `recovery-required`.
`committed=1` explicitly distinguishes a promoted canonical, including retained
backup, from failed work. `pending` is the current global owned Save-recovery
state, independent of the queried request. The original result never changes
after recovery; a resolved failure keeps its original status with pending 0.
Outcome/cause use FsSave codes 0 Idle, 1 Saved, 2 BackupRetained, 3 Invalid,
4 Busy, 5 Collision, 6 Failed, 7 PromotionFailed, 8 RollbackFailed,
9 CleanupRequired. Cause retains the result before cleanup can mask a promotion
failure. Detail uses foundation Result (0 Ok, 1 Invalid, 2 Unsupported,
3 Capacity, 4 Io, 5 Backing); `source-validation` identifies failure before the
backend runs. Reasons also distinguish missing retained tune, unsettled work,
load busy, save recovery, path capacity, stale/unknown request and backend rejection.

Recovery replies are `BTBTT1 RECOVERED 1 <request> <save-request>
<cleaned|rejected|recovery-required> <reason>`, followed by the original Save report.
Cleanup closes tracked wrappers, restores a sole previous canonical before
removing a candidate, or removes a committed backup. It has no arbitrary path
parameter. Collision markers were not created by this transaction: recovery
rejects `unowned-artifacts` and never removes them. No background service retries
Save, promotion or Save recovery.

Each mutating verb has a boot-lifetime monotonic uint32 high-water mark and one
cached reply. The latest identical request replays without executing, including
a rejected request; older IDs reject without I/O. Recovery additionally checks
the target ID. A separate last-executed Save report survives later rejected
requests so its original failure and committed flag remain queryable. HELLO,
reconnect and LOAD do not reset these ledgers. ID exhaustion requires a new boot;
bookkeeping is not a persistent journal across reset. After an uncertain reply,
query status/inspect evidence; do not automatically resend with a new ID or retry
promotion. TX capacity is reserved before execution; a full queue causes no Save.

Dispatch uses the existing BttIdle/storage guard: initialized audio/core,
confirmed Stopped (IDLE), no queued transport/ACK/tempo/mute/publication/preview,
MIDI transfers/cleanup, audition or legacy storage/readback/browser work. Paused,
Playing and pending work reject before source reads or filesystem mutation.
The coordinator also rejects no retained tune, LOAD/admission/retirement cleanup
and owned Save recovery. It neither issues STOP nor defers Save. While Save owns
recovery handles/artifacts, shared policy blocks LOAD, transport, editing and
conflicting readback/storage, while preserving safe queries and settled HELLO/
setup/ephemeral-lineage exchange. Legacy autosave remains blocked for a retained
BTT, including Save/recovery. Explicit BTT Save does not establish session
durability; the independent stopped BTSC checkpoint now does. Retained settled
lineage claims are accepted outside a BTT Save-recovery hold.

Save first folds accepted selected-pattern/BPM edits into a verified immutable
snapshot as described above, then rebuilds its complete validated index and
checks it against the fingerprint retained with that owner,
then calls FsSave with BPM override 0. It preserves tune identity, every pattern,
order/FX slot, opaque optional data and explicit unsupported settings, inserting
only documented absent tuning defaults. The immutable active snapshot remains
unchanged after success, so repeated Save regenerates the same intended bytes.
No reload, audio Configure, resource-pin change or definition replacement occurs.
The disposable document index and Workspace are reused from LOAD; a tagged union
reuses its inactive decoded Pattern space for the comparison Document. Scratch
pins and borrowed backend pointers are released before returning. The member
FsSave and its owned handles/artifacts outlive explicit recovery.

Actual-HEAD baseline/current Teensy map comparison: 1,248 additional RAM2 bytes
(StoppedLoad 35,672 -> 36,928, with alignment padding absorbed), 1,024 RAM1 data bytes, and 3,808 ITCM bytes, still
eight banks. Stack gap is 102,176 bytes; RAM2 heap interval is 320,672 bytes.
The earlier 8,256-byte backend diagnostic reservation is not added to production.
No new tune buffer, path pool, PCM cache or player is reserved. These are static
compile/link measurements, not runtime heap/IRQ/stack admission or power-loss
qualification. Debug/Release actual-coordinator and shared-policy regressions,
maps, compiler stack frames and serial evidence are under `build/btt-stopped-save/`.

Initial physical preflight: USB Teensy 17681760 matched, but the inserted card
reported CID `56534441505053440000000a6400b900`, exFAT, rather than the recorded
dedicated FAT32 SanDisk. The fixed-path helper refused identity before any STAGE,
LOAD or SAVE write; current normal firmware was restored, IDLE checked and serial
closed. After the owner's powered-off dedicated-card swap, raw CID
`6f0303534441424310aa001504018b00`, 61,076,480 sectors, FAT32 and 64-sector clusters
matched before any fixture write. A fresh private `BTT-save-0810fb4641/ordinary.btt`
was exclusively staged and reopened/exported exactly. Production LOAD -> SAVE ->
repeated Save -> reload/readback, duplicate replay, rejected Playing/Paused Save,
failed-LOAD destination retention and stopped reconnect/ephemeral lineage passed.
Two positively inventoried old snapshot collisions were reported and preserved;
no uncertain LOAD or Save was retried.

Independent read-only helper export matched the native expected 7,714 bytes
(7,694-byte input plus two absent u16 tuning defaults), SHA-256
`277cdbdd7a44cd1bf2006f3f12afbe9f7be391df4a589badd9c798b60bc2f479`.
Host checks independently verified the envelope and every section CRC. Candidate
and previous siblings were absent; legacy session/draft paths remained absent.
This is byte verification through a separate device file-export helper and host
checks, not a direct card-reader/off-card filesystem mount. The final same tested
normal image was restored; build identity, initialized IDLE, empty loader and
matching media were verified and serial closed. Dedicated-card protocol LOAD
and Save passed; original-state restoration was not tested.
No SD benchmark or historical on-card fixture was repeated/overwritten. The report
separately records an inherited CTest-path exception: initial regression runs
regenerated shared host outputs before subsequent runs were isolated with
`BROTRACKER_BTT_TEST_ARTIFACT_ROOT`. At that historical stage, product Save UI/edit
lifecycle was still pending. The [current workflow](#current-tune-save--save-as-workflow)
implements Save/Save As retaining Tune identity/title; general copy policy remains
separate. Runtime resource
admission and FAT interrupted-write/power-loss qualification remain open.

#### Transport boundaries: requirements and current guards

Confirmed device IDLE with no pending transport command satisfies the stopped
precondition for LOAD/SAVE screen entry; no fresh STOP exchange is required.
From Playing, Paused or any other state that is not confirmed stopped, entry
requires STOP and the device's STOP acknowledgement before proceeding to storage
readiness and any required session save, then screen activation. Sending STOP
alone does not confirm stopped transport. Failed or timed-out STOP must leave
entry blocked. Loading or saving a Tune, Project or Module
requires confirmed stopped playback at every entry point, including commands,
shortcuts, import/package routes and future APIs outside that screen. Paused is
not stopped. Recheck transport and pending-operation guards at dispatch and on
the device; a screen-entry check alone cannot guard a later operation.

| Operation | Playback boundary |
| --- | --- |
| Tune / Project / Module Load or Save | Stopped only; future requirement for BTT/Project/ZIP BTM, not implemented support |
| Sample loading / instrument loading | May continue playback only through supported live operations and their existing guards; no blanket permission for preset formats not yet implemented |
| Sample saving | Unavailable while Playing; future requirement, no standalone Sample Save operation implemented |
| Instrument saving | During-playback permission remains open pending processing, snapshot consistency and SD I/O cost analysis; no standalone preset Save implemented |

Current code review (static inspection, not a runtime test):

- `BringUpControls::Request` / `Tick` in `src/ui/bringup_controls.cpp` send STOP
  on Pattern LOAD/SAVE entry from Playing, Paused or Done, wait for `Stopped()`
  and `MidiRecoveryStopped()` (acknowledged IDLE, no pending transport), then wait
  for successful session Save before showing the screen. Already confirmed IDLE
  proceeds directly to session Save without a new STOP exchange, satisfying the
  stopped precondition. Other unconfirmed states currently block entry rather
  than initiating STOP; extending that entry coordination remains future work. The
  retained-work recovery review route also opens without this entry handshake;
  it is a recovery presentation, not authorization for file operations. Review
  that route separately to ensure its presentation never bypasses operation-level
  guards; confirmed IDLE itself requires no additional STOP handshake.
- `BringUpSerial::RequestPatternLoad`, `RequestFile(PatternSave)` and pattern
  listing require confirmed IDLE/no pending transport independently of screen
  entry. Firmware `StorageBlock` / `StorageControlBlock` guard load readiness;
  `SavePattern` additionally rejects transport other than Stopped. These protect
  existing `.btdev` Pattern operations, not future full-tune persistence.
- Working-session Save is different: current firmware returns `deferred-playing`
  and retains RAM intent while Playing in the legacy path, which can persist on
  settled Pause/Stop. Complete retained BTT checkpoints require stopped, settled
  admission and checked successful completion; STOP alone proves no persistence.
  This temporary-session policy does not authorize Tune/Project/Module Save while
  Playing or Paused. Shared `SdAccess` read/write leases enforce exclusivity,
  not transport state; future handlers need their own stopped-state guards.
- Live Instrument entry preserves transport; WAV browser/preparation and existing
  instrument updates use supported live visits, pending-operation/recovery,
  source-capacity and refill/headroom guards. Failure retains the old binding.
  Keep updates session intent; it is not a standalone instrument-file Save.

[BTX Controls](BTX_CONTROLS.md#load--save) describes the existing Pattern
screen and [live Instrument controls](BTX_CONTROLS.md#instrument) describe the
playback exception. Neither promises BTT/Project/ZIP BTM loading. The general
screen-entry wording in [UI screen map](UI_SCREEN_MAP.md) must be read with its
live Instrument exception and the shortcuts above. D0030 in
[Architecture Decisions](ARCHITECTURE_DECISIONS.md#d0030---loading-a-new-tune-during-playback)
still calls for immediate playback when opening a new tune during playback.
That historical direction conflicts with this stopped-only scope and requires
later reconciliation; it is not authorization to implement live tune loading.

Defer analysis of seamless Tune loading during playback until PSRAM is available.
PSRAM is a prerequisite for considering that feature, not proof it is feasible
or permission to enable it. Later analysis must address candidate-state memory
alongside the active tune, source preparation and SD scheduling, safe handoff of
definitions/patterns/voices, and playback continuity including internal audio and
external MIDI. No live Tune loading implementation is part of BTT v1 foundation.

#### Reuse, gaps and memory consequences

The proposal is grounded in these current representations:

- `src/core/tune.h` already has title, BPM hundredths, channel count and a vector
  of patterns. `pattern.h` has a uint16 display number, uint8 length and vectors
  of channels; neither supplies stable IDs, order or tune-owned instruments.
  `tune_loader.cpp` is a whole-file development JSON reader that skips unknown
  keys; it is not a bounded or lossless BTT reader.
- `core/event.h`, `note.h`, `tempo.h` and `playback/row_events.h` supply note,
  tempo and NOTE OFF semantics and the 64×8 `RealtimePattern`. Conversion can
  reuse them, translating stable instrument IDs through a checked ID-to-runtime-
  slot map; Event's uint8 instrument cannot hold an on-disk uint32 ID directly.
- `bringup/instrument_definition.h` supplies Sample/MIDI/Synth definitions and
  availability separately. Its 99 slots use array-position identities;
  Append/Replace validate resources and resolve tuning defaults. It cannot own
  raw unsupported BTT fields. `sample_tuning.h` can supply effective defaults
  and range checks, not lossless storage of original values.
- `bringup/working_session.h` writes temporary `BTM1` v3..v6 with one working
  Pattern/BPM, definitions, view/mute and optional lineage. Restore initializes
  working and published from that one pattern. Legacy BTWS has two revisions,
  not two song patterns. None stores tune identity/name, a pattern collection,
  order, stable IDs or opaque extensions. Its full-buffer decoder and strict
  instrument validation cannot be used as the BTT document model.
- `bringup/pattern_file.h` supplies explicit LE encoding and CRC semantics, and
  `pattern_file_store.h` / `working_session.h` supply recovery logic. The current
  CRC helper skips bytes 20..23, so section CRC needs a separate generic path.
  `firmware/teensy/BroTracker/sd_pattern_storage.h` supplies guarded FsFile I/O,
  exclusive creation, sync/close and reopen comparison; its whole-buffer API
  needs bounded seek/read/copy operations. `runtime/storage.cpp` is only an
  initialization stub. `resource_path.h` owns validated runtime paths, not raw
  saved references (8,192 string bytes and 256 entries are shared with live and
  rollback owners).

Current `Event`, `RealtimePattern` and temporary session records have no three-FX
payload or independent FX presence representation. They cannot roundtrip this
proposed data. A lossless saved-pattern representation and eventual runtime
projection are new work; none is connected to application or firmware here.

#### Host-only envelope/schema foundation

`tools/btt/foundation.h` and `.cpp` implement an isolated native C++17 saved
document validator, direct pattern materializer and lossless streamed rewriter.
Only isolated BTT host tests and compile/link diagnostics link these sources. This does not enable
application/firmware storage, UI, transport, playback prefetch or FX execution.
The format, codec numbers, profile limits and device admission remain provisional.
Fixed16 is the baseline; the existing experimental Fixed8/Sparse8/Sparse16
layouts also have structural coverage. No compression or encoding selection is
performed, and rewrites retain each pattern's original encoding.

Implemented acceptance checks cover the header, exact contiguous directory,
both CRC levels, IDs/counters, required sections/fields, all TLV framing and
duplicate tags (including unknown tags), known encoding lengths, UTF-8 without
NUL, order references, note/timing/FX structure and sparse-record rules.
Every pattern definition is scanned sequentially through reusable scratch;
acceptance retains no decoded pattern bank or complete tune/file buffer.
Definitions occur once, while repeated order entries stay stable-ID references.
Unresolved nonzero references below their namespace's next-ID counter are valid
saved data. Zero order IDs and references at/above the counter are invalid;
instrument ID zero remains no update. Unknown required data rejects acceptance
as `Unsupported`; malformed structure, capacity and I/O failures have separate
results. A later minor version survives unchanged when required schema is known.

`Status` separately reports unsupported saved interpretation, unresolved pattern
and instrument IDs, and unchecked resources. No resource is resolved through the
host filesystem, and unchecked does not mean located or playable. Missing Sample
bindings, SD/project context, resource validation and effective runtime defaults need
a future resource layer. Unknown FX numbers are retained in all three slots,
including FX-only cells and explicit zero operands; no FX command registry or
execution meaning is assigned here. Unsupported BPM/tuning/type values and
inappropriate parameters remain saved data. Known optional tags with an unknown
encoding remain opaque and present, so saving does not overwrite them with a
default. Valid UTF-8 paths, including invalid runtime paths/bases, remain raw.

The `Reader` contract requires owned, immutable, seekable backing for its entire
lifetime. `Document` retains a `ReaderOwner` pin (fixed prototype control or compatibility
host shared pointer), never a naked filename or borrowed byte array. Implementations must guarantee immutability;
`const` alone cannot freeze external storage. Registry-owned FsFile backing and
the stopped loader are described below; the separate Save adapter above remains
unintegrated. The host test reader owns its file handle and denies write
sharing on Windows; its POSIX test fallback assumes exclusive test ownership.
Adapters must give all wrappers of the same backing the same identity, and the
rewriter rejects a writer with the source identity before writing. It checks the
source whole CRC against its saved acceptance fingerprint again (including
saved size), so substituting another valid file also blocks saving. Recoverable bytes are
never dropped. Source and candidate storage must remain distinct through save.

`Validate`, `Materialize` and `Save` take caller-owned candidate state. On failure
the candidate may be partially filled and must be discarded; acceptance/ready
flags stay false. Callers must never pass active state as a candidate. `Rewrite`
may leave partial temporary bytes, which are disposable. `Save` requires an
abstract store to finish/sync/close, reopen with owned immutable backing, fully
validate, compare exact intended rewritten bytes, then promote. The original
document/backing remains available. The store's promotion contract retains the
previous valid destination on failure. The original fake-store tests establish
abstract failure ordering. The bounded FsFile Save backend above now supplies
exclusive creation, SD leases and checked `.previous`/rollback with actual-adapter
fault tests and target links. Physical FAT/power-loss recovery remains unvalidated.

No-edit rewrites are byte-identical when Sample tuning fields are explicit,
including explicit defaults and unsupported values. A BPM edit changes only
that field and dependent CRCs. Each absent Sample Root Note/Fine Tune field is
independently appended as uint16 60 (C-3)/0 (00); present fields are never
substituted. Default insertion can change section lengths/offsets and bytes and
is rejected if it exceeds section/file/TLV capacity. Unknown optional sections
and complete TLVs are copied through a 512-byte buffer from the stable source.

Measured GNU 16.1.0 Release Windows x64 ABI: `Document` is 6,208 bytes (fixed
256-entry index plus backing owner/state), `Workspace` 1,136 bytes (512-byte block,
512-byte duplicate-tag array, eight known spans and counters), and one decoded
`Pattern` **7,684 bytes**, or **15,368 bytes for two buffers**. Naturally aligned
structure-of-arrays storage holds 7,680 logical cell bytes plus four bytes for
rows, channels and readiness. The temporary `Cell` remains 20 bytes; its padding
is never retained per cell. Compile-time size and alignment checks guard the
compact buffer budget, and tests cover all fields/defaults and reused sparse
candidates. No packed structs, unaligned accesses or on-disk changes are used.
These are fixed capacities, independent of file size within the provisional limits. Validation
and rewriting need 7,344 bytes of named caller state and no decoded pattern;
materialization adds one pattern for 15,028 bytes. Save adds a second candidate
index/state and a 512-byte comparison array: 14,064 bytes of named buffers/state.
Those totals exclude scalar locals, compiler call frames, backing control blocks
and CRT FILE state, and are not process RSS or stack high-water measurements.
No recursion or variable-size stack arrays are used. The saved GCC
`foundation-audit.su` reports per-function stack frames, including optimized
clones; it is not a complete call-chain/virtual-backend stack bound.

The 2/32-pattern by 8/65,536-byte optional-section matrix spans files from 15,781
to 313,269 bytes without changing resident types. Each 64x8 Fixed16 direct access
uses **36 backing reads** with **515 logical cursor/TLV accesses**, independent
of unrelated pattern/optional payload counts. Reads are capped at 512 bytes and
the test confines direct access to the selected pattern span. Logical access
counts mean TLV-header scans plus cursor requests (cells, sparse indices and
UTF-8 bytes); scalar/random reads are counted as backing calls, not cursor calls.
Whole validation uses 138..1,956 backing calls; rewriting uses 158..2,560 in this
matrix. Increased bytes cost I/O and CRC work, not proportional resident data.
Validate/materialize/rewrite have **zero counted C++ new/new[] allocations**.
File setup, fixture generation, reports and shared ownership creation are outside
those scopes. Successful fake Save includes one backend allocation for its
reopened File/control block; its injected wrong-document generator is measured
separately and does allocate fixture vectors. Fixture generation intentionally
uses full envelope vectors; `fixture-memory.csv` records their live capacities
and conservative reallocation-overlap bounds, separate from operation memory.
None of these host numbers establishes Teensy RAM admission or SD deadlines.

Reproduce only the host tests (no delivery/firmware build):

```powershell
cmake -S . -B build/btt-foundation/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DBROTRACKER_BUILD_WINDOWS_TERMINAL=OFF -DBROTRACKER_BUILD_ARKOS_UI=OFF -DBROTRACKER_BUILD_FONT_PREVIEW=OFF
cmake --build build/btt-foundation/cmake --target BroTrackerBttFoundationTests BroTrackerBttPatternLayoutTests
ctest --test-dir build/btt-foundation/cmake -R '^BroTrackerBtt(Foundation|PatternLayout)Tests$' --output-on-failure
```

`build/btt-foundation/` contains generated valid/malformed fixtures, the actual
complete patch, test/build logs, memory/read-call CSVs and stack audit. Coverage
includes non-sequential IDs 17/9001 with repeated order, missing Sample references,
unsupported tuning and optional data; exact rewrites/BPM edits/default insertion;
large opaque sections/TLVs; malformed envelopes/schema/sparse data and capacity
boundaries; every small-fixture backing read/write failure, including failures
during pattern materialization; and fake finish/reopen/validation/comparison/
promotion failures retaining the prior document. Remaining work includes format
review, real immutable storage adapters, device memory/source admission,
resource availability, SD transaction/recovery, runtime projection, prefetch,
FX execution and separately guarded UI/transport integration.

#### Host-only pattern measurements

Native C++17 experiment: `tests/btt_pattern_layout.h` and
`tests/test_btt_pattern_layout.cpp`, using the existing test framework in an
isolated `BroTrackerBttPatternLayoutTests` CMake/CTest target. Measurements below
are from a Release GNU 16.1.0 Windows x64 build. Reproduce without building host
deliveries or firmware:

```powershell
cmake -S . -B build/btt-pattern-layout/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DBROTRACKER_BUILD_WINDOWS_TERMINAL=OFF -DBROTRACKER_BUILD_ARKOS_UI=OFF -DBROTRACKER_BUILD_FONT_PREVIEW=OFF
cmake --build build/btt-pattern-layout/cmake --target BroTrackerBttPatternLayoutTests
ctest --test-dir build/btt-pattern-layout/cmake -R '^BroTrackerBttPatternLayoutTests$' --output-on-failure
```

Measured **complete PATT section bytes**, including its 28-byte TLV overhead
but excluding its separate directory entry:

| Rows × channels | Fixture | Fixed8 | Sparse8 | Fixed16 | Sparse16 |
| --- | --- | ---: | ---: | ---: | ---: |
| 32 × 8 | Empty | 3,100 | 30 | 3,868 | 30 |
| 32 × 8 | Sparse: 8 populated cells | 3,100 | 142 | 3,868 | 166 |
| 32 × 8 | All 256 cells populated | 3,100 | 3,614 | 3,868 | 4,382 |
| 64 × 8 | Empty | 6,172 | 30 | 7,708 | 30 |
| 64 × 8 | Sparse: 16 populated cells | 6,172 | 254 | 7,708 | 302 |
| 64 × 8 | All 512 cells populated | 6,172 | 7,198 | 7,708 | 8,734 |

Sparse/dense fixtures include three populated FX slots, an explicit zero operand
and numeric unknown IDs. Sparse fixtures include an FX-only cell. Additional
wide-ID tests preserve IDs 1,024 and 65,535, empty slots and present zero values;
narrow encoding refuses those wider IDs instead of truncating. Generated BTT
envelopes use non-sequential pattern IDs 17 and 9,001, instrument ID 7,001, order
`[17, 9001, 17]`, and 60,000 bytes of unrelated optional data before the second
pattern. Direct access is tested in both directions with reads confined to the
selected pattern span. Truncation, malformed TLVs/cells, CRC damage, duplicate
IDs, overlapping sections, bad sparse counts/indices, unsupported codecs and
directory/decoded-cell capacity limits are exercised.

Host measurements: a decoded 64×8 structure-of-arrays pattern reserves 7,680
cell bytes plus rows/channels and ABI padding, **7,684 bytes** total, even for a
32-row or sparse pattern. Two such buffers cost **15,368 bytes**. A packed active
32×8 cell payload is 3,840 bytes, but the experiment deliberately reserves the
maximum capacity. Explicit decoder workspace is **529 bytes** (512-byte CRC block
plus 17-byte record buffer); a temporary logical Cell is 20 bytes on this ABI.
Scalar locals, call frames and C runtime FILE state are additional; this is not
a measured stack high-water mark. The reader object itself is 48 bytes. There
are zero counted C++ heap allocations during index loading and pattern decode;
fixture generation/reporting use dynamic storage outside the measured access.
No access operation allocates a file-sized buffer. File-backed reads are capped
at 512 bytes, and a target-only read window rejects preceding-pattern access.

Account separately for indexing and non-pattern state: the maximal 256-entry
wire directory is 6,144 bytes; the measured fixed Index is 6,148 including count.
Only 144 wire bytes are needed by the six-entry fixture, but the experiment
reserves the full index. A resident 1,024-entry uint32 order costs 4,096 bytes;
range-reading it avoids that full residency. Thirty-two maximum fixed16 patterns
would consume 245,760 cell bytes (246,656 with section TLVs) if all retained;
current/next buffering avoids requiring that bank in RAM. TUNE/INST TLVs and
large metadata remain separately bounded in backing storage. Loaded definitions,
ID maps, runtime path ownership, prepared sources and rollback copies need
additional admission budgets. For context only, this host ABI measures the
current `InstrumentDefinition` at 32 bytes, 99-slot `InstrumentDefinitions` at
3,376, shared `ResourcePathPool` at 10,240, old `RealtimePattern` at 1,538 and
`WorkingSession` at 6,504. These runtime types neither budget nor preserve the
complete proposed BTT model, and host pointer sizes are not Teensy pointer sizes.

Local generated fixtures, `measurements.csv`, `memory.txt` and test/build logs
live under ignored `build/btt-pattern-layout/`. The CSV records bytes/read calls,
allocation counts and 100-iteration mean host decode times per case. The decoder
uses an intentionally simple CRC pass plus validation and decode passes with
many small seek/read calls. Timings include those host file operations, are
affected by filesystem caching and are **not Teensy SD throughput, latency or
prefetch deadline evidence**. This experiment validates layout and bounded
access, not the full BTT schema, lossless rewriter, source preparation or player.

#### Teensy 4.1 without PSRAM: compile/link memory assessment

Production baseline: `feature/dev` at `2fd2c413a8207d0f711463086431483590d6d8ce`,
`pio run -e teensy41_dev`, Teensy platform 5.2.0, Teensyduino 1.62,
ARM GCC 15.2.1, Cortex-M7 hard-float, GNU C++17, `-O2`, no exceptions/RTTI.
This records the initial target-memory feasibility assessment, not BTT runtime
integration or final admission. The later backing prototype below supersedes its
owner costs and resolves the four-call compile blocker; production is unchanged.
Reproduction tools live in `tools/teensy_diagnostics/btt_admission/`; maps, ELF
section/symbol reports, compiler probes, stack frames, lifecycle CSV and report
are saved under `build/btt-teensy-admission/`.

| Production linker evidence | Bytes / placement |
| --- | --- |
| RAM1 static `.data` + `.bss` | 79,552 + 78,272 = **157,824**, ending `0x20026880` |
| ITCM code/exidx reported by size tool | **238,940**, eight 32 KiB banks = 262,144 |
| ITCM padding reported | **23,204**; another bank costs DTCM 32,768 |
| DTCM stack top / link-time gap | `0x20040000` / **104,320** bytes above static data |
| RAM2 `.bss.dma` | **166,688**, `0x20200000..0x20228b20` |
| RAM2 heap interval | `0x20228b20..0x20280000`: **357,600** bytes before runtime allocations |
| External RAM section | **0** bytes; no PSRAM budget used |
| Actual flash image / remaining | **331,776 / 7,794,688** bytes from linker symbols |

The installed linker places normal code in ITCM, normal globals and even normal
read-only tables in DTCM, `FLASHMEM` code in flash and `DMAMEM` in RAM2. RAM1 is
shared ITCM/DTCM, not a separate 512 KiB data budget. The size tool omits a
four-byte orphan `.fini` from its code arithmetic: physical ITCM end is 238,944
and padding 23,200; its flash free count is correspondingly four bytes larger
than the linker-symbol result above. The 32 KiB bank assignment is unchanged.
The diagnostic map/stack build has identical ELF section sizes and addresses to
the production baseline. All gaps are linker capacity, not observed free stack
or heap after initialization/playback.

Existing Sample storage is retained: nine 8,192-byte rings (eight channels plus
audition), sixteen 4,096-byte source prefixes and one 4,096-byte staging buffer
total **143,360 RAM2 bytes**. AudioMemory(8) reserves another 2,080 bytes; other
DMA/USB/audio objects/alignment account for the remaining 21,248. Do not borrow
these buffers or change refill priority. RAM1 already includes the 12,160-byte
selected control/player, 4,704-byte streaming metadata with sixteen `FsFile`s,
2,184-byte active instrument definitions, 5,308-byte WorkingSession (including
its own definitions and two legacy patterns), 5,168-byte live-visit rollback
snapshot, 10,509-byte session serialization store, 10,240-byte shared path pool,
3,088-byte preview readback and other publication/active/storage/snapshot copies.
These have different publication, undo, recovery and session lifetimes. This
assessment removes none of them or their static/boot binding tables.

Target compiler layout (not host ABI): `Document` **6,188**, `Workspace` **1,136**,
`Pattern` **7,684**, two patterns **15,368**, temporary `Cell` 20 bytes. Compact,
naturally aligned storage still preserves three FX slots. `shared_ptr` is eight
bytes; `FsFile` 80; existing SDClass/SdFs 1,236/1,228 are already in the baseline.
A hypothetical virtual FsFile backing owner is 92 bytes, its toolchain-specific
`allocate_shared`-style combined control/object 104, and writer owner 88. These
shapes have no adapter implementation. Standalone validator state is 7,324 bytes,
one-pattern materialization state 15,008, and Save's two documents/workspace plus
512-byte comparison array 14,024, before backend/scalar/call-stack costs.

Proposed ownership plan: at most **64 KiB of additional RAM2** for explicit
lifecycle arenas, **128 bytes RAM1** for owner/handoff state. Keep active document,
two clean current/next patterns and a bounded stable-ID map resident; reuse one
workspace for sequential validation/prefetch/rewrite under foreground ownership.
Retain unknown bytes in owned immutable SD backing, not RAM. Keep cold schema/SD
operations candidates for flash placement; do not move audio hot paths. DMA
staging needs 32-byte alignment and reviewed cache maintenance. Initialize
DMAMEM NOLOAD storage explicitly and construct/destruct owners safely.

The separate link-only reservation probe roots the minimally ABI-adapted
foundation against production objects, with that arena and owner reservation.
ITCM grows **8,256 bytes**, retains eight banks and has 14,948 reported padding
(14,944 physical). RAM1 static becomes **157,952**, leaving **104,192** stack gap;
RAM2 static becomes **232,224**, leaving **292,064** heap interval. No BTT adapter
or runtime calls are added; additional adapter/allocator code remains unmeasured.

Lifecycle increments below are above the complete production baseline, not
phases to sum together. They conservatively cover replacing an already loaded
BTT document; the first load without an old BTT owner may need less. Each includes
a separate proposed 2,048-byte arena guard:

| Phase | Increment before guard | With guard | Key concurrent ownership |
| --- | ---: | ---: | --- |
| Stopped validation | 30,968 | **33,016** | Old document/current/next/map/backing; candidate document/backing; workspace and bounded I/O |
| Stopped initial-load projection | 56,182 | **58,230** | Validation owners plus one candidate BTT pattern, one legacy runtime projection, definitions/bindings, candidate path arena/map |
| Playback current/next | 24,676 | **26,724** | One document, two patterns, ID map, backing, workspace and I/O/scheduler allowance |
| Stopped rewrite/reopen verification | 31,056 | **33,104** | Keep active owners; one candidate index, workspace, output/reopened backing; no candidate definitions or decoded bank |

Thus the proposed 64 KiB arena has **7,306 bytes** beyond its largest guarded
phase. Only one workspace is concurrent; validation and materialization reuse
it. Stopped load conservatively retains both old buffers and allocates a third
candidate; it does not assume the old next pattern is clean/evictable. Save scans
candidate definitions without materializing a pattern. Its 512-byte comparison
array remains within the stack reserve, not counted again as arena storage.
Existing session serialization and BTT work cannot run simultaneously if a later
implementation overlays scratch, but this budget credits no existing scratch
reclamation, including `g_storage_pattern` or the legacy session byte store.

Candidate projection reserves target-sized definitions 2,184, bindings 2,776,
path-pool shape 10,240 and two 99-entry eight-byte ID maps (active/candidate).
The 1,024-byte I/O staging, 64-byte store/scheduler and 2,048-byte guard are
proposed allowances, not measured adapter requirements. Known type sizes are
measured; instance counts/placement/lifetime reuse are a derived design scenario.
Today's singleton path pool has only 8,192 string bytes/256 entries, shared by
active, session, rollback and streaming owners. Copies retain paths; they do not
duplicate strings. A second pool cannot be used by current two-byte path refs
without an explicit context/commit design. Even 99 distinct 255-byte paths exceed
one pool; preserve raw saved paths in backing and reject binding admission rather
than truncate. The sixteen source prefixes/handles are a separate resource
limit: old pinned sources cannot be recycled for a new candidate before commit.
Use free admitted slots or report capacity/unavailability; do not silently add
a duplicate Sample cache or discard rollback resources.

Interface blockers and stack evidence:

- At the initial assessment, four `std::min` calls failed on this ARM ABI because
  unsigned int and uint32_t (unsigned long) differ. These calls are now fixed in
  the actual foundation; the admission tool compiles it directly, without its
  former generated replacement shim. Historical adapted-copy evidence remains
  in the original assessment artifacts.
- `shared_ptr` construction/control blocks allocate even though operation tests
  allocate none after backing setup. With exceptions disabled, ordinary allocator
  exhaustion is not a recoverable candidate-capacity path. Prefer a bounded
  foreground backing-slot owner or explicitly fallible fixed control-block pool;
  count readers, writers, verification and rollback ownership before publishing.
  Virtual I/O itself adds a four-byte vptr per object, not a hidden file buffer;
  it can stay foreground-only. No FILE/test dependencies need reach firmware.
- `FsFile` ownership alone does not freeze SD contents. Use isolated immutable
  snapshots/generation identities and prevent writers from targeting a live
  backing, with per-operation SD leases that do not pin out existing session
  writes. Rewrite source and destination must remain distinct until owners release
  the old backing. Resource paths remain Teensy SD-domain references.
- The target frame probe reports Validate 176, Materialize 40, Rewrite 688, Save
  88 and comparison write 536 bytes. Existing linked RenderBlock is **10,032**,
  initialization 7,224, ReplaceBinding 5,672, StorageCommand 3,800, session decode
  2,696 and ServiceSerial 1,552. Some can nest or be interrupted; these are not
  stack high-water bounds. Prebuilt libc/allocator frames, IRQ nesting and FPU
  exception stacking remain unknown. Do not put documents/patterns on the stack.

Reserve **32 KiB DTCM stack** and **64 KiB RAM2 runtime heap** as unproven policy
allowances. The reservation link then leaves **71,424 RAM1 bytes** and **226,528
RAM2 bytes** unassigned. Allowing one further ITCM bank still leaves **38,656
RAM1 bytes** after that stack allowance. Those are explicit conditional margins,
not measured live headroom. Runtime heap peak/fragmentation, full stack/IRQ bound,
real backing owner and path/source coexistence remain admission blockers. Dirty
pattern retention and future FX runtime state also require separate bounds.

Conclusion: compact BTT storage has substantial static capacity room without
PSRAM, but **reliable device admission is not yet established**. The isolated fixed-capacity FsFile immutable backing/arena prototype described
below implements that assessment's next step. Resource/candidate lifetimes still
need admission review before device integration; later authorized on-target stack/heap high-water diagnostics
are still required to validate the provisional reserves. Compile/link evidence
proves no SD latency/prefetch deadline, FAT/power-loss recovery or physical behavior.

#### Isolated bounded backing/arena prototype

`tools/btt/arena.h`, `backing.h` and `fs_backend.h` implement developer-only
ownership/I/O, with the same registry/arena logic exercised by a fake host disk.
No production Load/Save, session handler, UI or player uses it. The real
foundation now has the four explicit uint32_t `std::min` template arguments and
compiles directly with production Teensy flags, no exceptions/RTTI. The admission
tool no longer generates a replacement source copy.

Concrete policy: exclusive-create **write-once generation files** under
`/BroTracker/.btt-prototype/`, then check sync/close and reopen read-only before
sealing. The generic registry allows no arbitrary path imports or renames.
The production coordinator now performs the narrowly identified, guarded private
retirement described above, after session recovery establishes authority. The
caller must initialize SD and provision the private directory; FsBackend defaults
to unavailable. Strict single-attempt `Create` remains fallible on collision.
`CreateFreshStep` skips one positively occupied name without touching its bytes;
`CreateFresh` applies the same rules for at most 256 attempts. Both use the same
domain/slot/generation sequence and fixed slot path storage. Negative existence
probes confer no ownership: successful exclusive creation is mandatory, and a
failed create remains I/O rather than a collision retry. Namespace exhaustion,
slot capacity and live writer ownership have distinct outcomes. Existing pins,
generation validation, checked cleanup and quarantine remain authoritative.

The stopped LOAD collision regression and corrected physical protocol/file checks
are recorded in `build/btt-load-snapshot-collision/REPORT.md` (2026-12-01).
The earlier retained physical failure identifies the create stage, not its exact
SdFat errno/path. Native occupied-name reproduction establishes the naming defect;
host injected failures remain separate from physical protocol/file preservation.
This does not qualify power loss, loaded realtime operation or listening.

Three fixed in-place slots cover active backing, candidate input/output and a
spare for verification or failed-close cleanup. Creation is explicitly fallible;
there is no fallback/control-block heap allocation or exhaustion abort.
`ReaderOwner` copies pin an existing control, including Document copies and failed
candidates. Slot identity includes registry domain and generation, not pathname;
both counters stop before reuse on wrap. Old tokens cannot access a reused slot,
even after reconstructing a pool at the same address. Writers are move-only;
sealed files refuse write opens through any prototype wrapper. Rewrite also
rejects alternate wrappers reporting the source identity before writing.

All prototype mutations/deletion go through the registry; raw FsFile backend
methods are private to it. A pinned reader or live writer blocks deletion/reuse.
Last release checks close; failure quarantines the slot and is exposed through
`Inspect`. Explicit `Discard` retries checked close/removal; failure retains the
registered bytes. Slot/arena exhaustion and failed acquisitions leave current
owners and previous valid bytes intact. The caller must discard failed document
candidates explicitly; holding their pins is intentional ownership, not a leak.

FsFile handles remain idle between operations. Every open, bounded seek/read/
write, resize, sync, close and deletion uses the existing SD arbitration, with no
permanent global lock. Transfers are at most 512 bytes; sizes are checked against
1 MiB and reopened size must match tracked size. There are no FILE/test dependencies
in the ARM adapter. **Immutability enforcement covers prototype entry points**;
future production integration must exclude all other writers/deleters/renames
from that private namespace and handle card/media replacement. An open FsFile
alone cannot guarantee immutability. Fake I/O and compile/link checks do not prove
physical SD behavior, latency, cache coherency or durable saves.

The arena has sixteen fixed object/destructor records and 32-byte-aligned,
caller-owned storage. Checked byte/record capacity and alignment precede noexcept
placement construction. Destruction invalidates handles; explicit Reset reclaims
the bump region, without compacting holes. Reset preflights destruction guards
and refuses a pinned/open/quarantined pool before changing any objects. Destroy
documents/pins and writers, resolve uncertain closes, then destroy/reset the pool.
Arena metadata must outlive Object handles; the arena destructor does not silently
invalidate live objects. The diagnostic initializer places metadata in the first
aligned part of RAM2, with documents/workspace/patterns in the remaining bytes.
Only small handles/scalars are on its CPU stack. All lifecycle/refcount operations
are foreground-only; there is no concurrent ISR owner API.

ARM GCC 15.2.1 target sizes: fixed three-slot FsFile pool **672 bytes**, arena
metadata **272**, token **12**, movable output **20**, ReaderOwner **12** and
Document **6,192**. Workspace stays **1,136**, Pattern **7,684**, two patterns
**15,368**. All three FX slots remain naturally aligned; no packed structs or
wire-format changes. The empty compatibility shared-pointer field costs eight
target bytes inside ReaderOwner but never allocates on the bounded path; legacy
host fixtures may still explicitly create shared controls. Target standalone
validation state is 7,328 bytes, one-pattern materialization state 15,012, Save's
two documents/workspace/comparison array 14,032, before pool/arena/scalar frames.
Host sizes are separately recorded (ReaderOwner 24, Document 6,208, arena 544,
fake-backed pool 496); these are not target admission numbers.

Fresh isolated reservation link roots the actual foundation, real FsFile adapter
and arena initializer against production baseline objects, with the same 64 KiB
RAM2 and 128-byte RAM1 reservations. ITCM code/exidx is **255,132** bytes (eight
banks), leaving **7,012** reported padding / **7,008** physical padding. RAM1 static
is **157,952**, stack interval **104,192**; RAM2 static **232,224**, heap interval
**292,064**. External RAM remains zero. No diagnostic function is called by
production. Actual adapter/control code is included, replacing hypothetical owner
shapes; additional resource projection code is still unmeasured.

Updated lifecycle increments keep the entire existing production state resident:

| Phase | With 2,048-byte arena guard |
| --- | ---: |
| Stopped validation with old document/current/next retained | 33,761 |
| Stopped initial-load projection (third candidate pattern, definitions/bindings/path/map reservations) | **58,975** |
| Playback current/next plus bounded foreground workspace/I/O | 27,569 |
| Stopped rewrite/reopen verification | 33,781 |

Pool/arena/backend metadata are included inside the 64 KiB RAM2 reservation;
fixed controls replace per-backing heap control blocks. Largest guarded phase
leaves **6,561 bytes** in that arena. These are distinct phases, not additive;
no baseline Sample/session/publication/rollback storage is reclaimed. Candidate
path-pool and sample-source coexistence are still proposed, not implemented by
this prototype. The unproven 32 KiB stack and 64 KiB runtime-heap allowances leave
71,424 RAM1 / 226,528 RAM2 bytes unassigned; one more ITCM bank reduces RAM1 to
38,656. Current target frames include Validate 176, Materialize 48, Rewrite 688,
Save 96 and comparison write 536 bytes, plus adapter/library calls. This is not
a full stack/IRQ bound or runtime heap measurement. Reliable admission remains open.

Host verification covers arena bytes/record/alignment exhaustion, copy/move/release,
stale generations, source aliases, SD arbitration conflicts, failed closes and
1,186 individual seek/read/write/resize/sync/close/open positions through bounded
Save. Allocation accounting includes arena/control/owner creation and lifecycle,
plus Validate/Materialize/Rewrite/Save: **zero counted C++ heap allocations** on
the bounded path. Fixture generation, fake disk storage, reporting and framework
registration are excluded. Existing BTT layout/schema tests still cover unknown
optional data, all FX slots and independent tuning defaults; bounded-owner tests
also verify byte-identity, BPM edits and tuning values. Fake promotion failures
retain previous valid bytes; this is not FAT/power-loss recovery validation.

Reproduce using `tools/btt/README.md`. Generated tests, allocation CSV, ARM logs,
real-source stack reports, reservation map, lifecycle budget, complete actual
diff and whitespace result are under `build/btt-backing-prototype/`. Remaining
integration blockers: namespace/media policy in production, candidate path-pool/
sample-source coexistence, physical stack/heap peaks, and separately designed
prefetch, FX execution and FAT/power-loss recovery. The candidate resource
contract below completes the next isolated step; production adoption is separate.

#### Isolated candidate resource admission

`tools/btt/resource_admission.{h,cpp}` implements a bounded developer-only
preparation/rollback boundary. It uses the **real singleton ResourcePathPool and
ResourcePathRef**; a second pool cannot transparently replace the context-free
two-byte IDs. Active, rollback, session, voice/source and candidate owners share
the existing 8,192 string bytes and 256 records. Only additional references to
required runtime paths are acquired; saved paths remain spans in immutable BTT
backing. No production paths, streaming buffers, bindings or publication APIs
are changed, and there is no second ring/prefix cache.

`InspectInstrument` exposes a 32-byte saved view after section CRC/schema checks,
using reusable Workspace scratch. It retains stable uint32 instrument ID, section
and resource spans, original uint16 Root/Fine/MIDI values and separate presence/
understood flags. Opaque encodings, names/descriptions and unknown TLVs remain
recoverable from the complete section in the retained backing. Candidate owns a
backing pin independently of the original Document. Cancelling/failed runtime
admission retains saved metadata and original bytes; Discard releases that saved
owner. Revalidating its backing recreates a Document for lossless rewriting.

All definitions are scanned sequentially without acquiring paths or sources.
Preparation is limited to one explicitly named initial pattern: all its nonzero
instrument updates, plus explicit per-channel incoming instruments. A pitched
note with no known instrument, or a reference to an absent ID, blocks readiness
without positional rebinding. Later patterns and prefetch remain separate.
Even a valid initial pattern can exceed the producer's available source slots;
that returns capacity rather than loading a bank or evicting old resources.

Absent Sample tuning defaults independently to Root 60/C-3 and Fine 0/00.
Present unsupported values remain saved and visible (including 0 and uint16
values beyond runtime range); they disable affected required bindings. MIDI has
effective default channel 1 only when absent. Unknown types, inappropriate
parameters and unknown optional encodings are distinct unsupported settings.
An unknown-encoding field must be displayed from its opaque saved bytes, not as
the uninitialized numeric interpretation. Unsupported unused definitions remain
stored and do not trigger eager Sample preparation.

Path status distinguishes absent reference, invalid runtime syntax, excessive
runtime length, unavailable base/context, unsupported encoding and temporary
pool capacity. Only base-0 SD-root references are admitted; base 1 awaits an
explicit project context. No host filesystem lookup, normalization, path
truncation or saved-value substitution occurs. A well-formed UTF-8 saved path
can remain unsupported by the runtime ASCII path validator. Missing Sample,
temporary source capacity, path capacity, unsupported source format and I/O have
separate source statuses. Saved structural validity is independent of these.

Each Step acquires at most one path or one source lease, permitting cancellation
after every acquisition. Any preparation failure releases only that candidate's
runtime acquisitions. Sharing compatible resources increments real ownership;
no active/rollback/voice source or path is evicted. The external SourceService
contract pins an immutable asset/format generation and owns its cache-key path.
Root/Fine Tune remain per-definition parameters, so identical PCM paths with
different tuning share one source. A changed asset/format cannot reuse a still-
pinned incompatible slot. The host fake implements this contract with metadata
only; it neither opens physical WAVs nor allocates PCM storage. One Acquire call
does not establish a physical SD scheduling quantum.

`StoppedExchange` simulates explicit old/current/candidate ownership: Commit
requires the caller's simulated stopped assertion and resource-ready candidate;
Rollback swaps current/previous; ReleasePrevious drops only that previous owner.
SourceLease clones represent sounding voices and survive old-owner release.
Linked states refuse Cancel/Begin and arena destruction until released/detached.
Owners/backend contexts must outlive their pins and exchange. No actual audio
handoff, STOP acknowledgement, MIDI action or production publication occurs.
Resource-ready is **not playback admission**: saved unsupported FX/order data,
runtime interpretation, transport and audio resource readiness remain separate.

Production `SdSampleStreaming` now has an independent generation-checked
candidate-pin API alongside its unchanged rollback mask, bindings and published
pattern/audition voice protection. `PreparedGeneration(path)` snapshots identity;
`AcquireCandidatePin`, `RetainCandidatePin`, `ReleaseCandidatePin` and
`AccessCandidatePin` check source generation and ownership. `PreparationCapacity`
reports full/exhausted new-source capacity without eviction. Reset refuses live
pins and retains the nonwrapping source sequence across reinitialization.
See [the exact API and reclaim/reset contract](SD_SAMPLE_STREAMING.md#candidate-source-pins-2026-11-27).
Real fake-SD tests cover all reclaim/discard paths, failed/cancelled preparation,
multiple owners, stale reuse, reference/source capacity and ownership cycles;
diff, results and actual firmware RAM delta are in `build/btt-source-pins/`.
The developer-only `tools/btt/sd_source_service.{h,cpp}` now maps SourceLease to
these pins and integrates Pending/Ready admission with a checked owned job.
Candidate Step polls without advancing I/O or losing earlier leases/paths;
adapter Service is the sole job driver after active refills. Job tickets prevent
foreign/stale step/cancel/result consumption, and completion acquires a pin before
returning to reclamation callers. Cancel returns Busy until checked cleanup, Io
for quarantine, and Ok after acknowledgement; CanDestroy refuses outstanding
cleanup. Foreign legacy results require explicit `AcknowledgePreparation()` by
their caller before an owned job can start. Production handlers are unchanged.
See [the complete adapter lifecycle](SD_SAMPLE_STREAMING.md#developer-btt-sourceservice-adapter-2026-11-27).
Pins preserve prepared identity/format/path/PCM state, not immutable physical SD
contents or playback admission. Root/Fine Tune remain per-instrument parameters.

Measured ARM GCC 15.2.1 sizes: saved view **32 bytes**, Definition **60**,
Candidate **5,976**, two candidates **11,952**, SourceLease **12**, SourceToken
**8**, StoppedExchange **8**, path scratch **256**. A candidate includes all 99
saved views, effective parameters, path refs and source leases; no additional
definitions/bindings/ID map or second path arena is needed for this prototype.
Large documents/candidates/pattern scratch are arena-owned, off the CPU stack.
The actual ARM adapter is **28 bytes**, replacing the old unknown allowance.
Target Begin/Step frames are 88/40 bytes before callees; frame sizes are not a
complete stack/IRQ bound. The path singleton's 10,240 bytes already belong to
the production baseline and are not added again as candidate storage.

The revised lifecycle model retains the full existing production state, two
current/next patterns and old/candidate owners during stopped preparation:

| Phase | Additional RAM2 state including 2,048-byte guard |
| --- | ---: |
| Stopped saved validation with active resource owner | 38,973 |
| Stopped initial candidate preparation/projection | **54,427** |
| Current/next playback with retained resource owner | 32,781 |
| Stopped rewrite/verification with active resource owner | 38,993 |

The largest phase leaves **11,109 bytes** within the proposed 64 KiB arena.
These are alternative phases, not additive. Measured Candidate structures replace
the prior hypothetical duplicate path pool/definitions/bindings/maps. The model
still reserves 1,538 bytes for a future legacy runtime projection; the former
1,024-byte facade allowance is replaced by the measured 28-byte adapter.
Producer job metadata is already in the production baseline, not counted twice.
The earlier synchronous fake-source experiment measured 296 bytes of host source
metadata with no PCM. Its historical simultaneous arena use was **36,340 bytes**,
including two Documents, two
Candidates, one pattern scratch, Workspace, path scratch and fixed fake-backed
owner pool; the 544-byte host arena metadata and source context are outside that
region. The complete host harness context is another 992 bytes (arena metadata,
fake source metadata, handles/tokens), for 37,332 bytes of named simultaneous
live state plus caller frames; the backing arena reserves 65,536 bytes regardless
of occupancy. That historical host Candidate was 7,176 bytes / two 14,352.
Current host Candidate is 7,184 bytes and the real adapter is 40 bytes; these are
not target sizes. The measured fake-source harness remains a separate experiment
from the real-producer fixture and its shared PCM storage.

Actual source and lifecycle probe compile with production Cortex-M7 hard-float
GNU C++17 flags, exceptions/RTTI disabled, outside production targets. Before the
cold placement below, the initial adapter reservation link used **nine ITCM banks** with
30,628 reported padding bytes (30,624 physical). This additional bank costs
32,768 DTCM bytes. Isolated RAM1 static/gap are 158,016/71,360; RAM2 static/heap
interval 232,224/292,064. Production stays at eight banks: RAM1 static/gap
157,888/104,256, a +32-byte static delta from the fresh pre-adapter build;
RAM2 static remains 166,688. Producer sizeof is 4,760 (+24 bytes before alignment).
Existing Sample storage remains 143,360 bytes. The prior unproven stack/heap
allowances leave 38,592 RAM1 and 226,528 RAM2; one further code bank leaves 5,824
RAM1 after the 32 KiB stack allowance. No reliable physical admission is claimed.

Host checks cover shared/distinct paths and scan lifetime, real path record/byte
exhaustion and fragmentation/reuse, pinned old source capacity, missing/invalid
references, explicit unsupported tuning, independent defaults, compatible-source
sharing across tuning and incompatible generations, failure/cancellation after
each acquisition, simulated commit/rollback and old/voice release, 100 repeated
cycles, saved-backing recovery and lossless save after runtime failure. A 99-
definition fixture prepares only the explicit initial requirement. Measured
setup, acquisitions and destructor teardown have **zero counted C++ heap
allocations**; fixture generation, fake disk bytes, reports and framework setup
are excluded. Existing BTT and real-path/streaming regression suites also run.

See `tools/btt/RESOURCE_ADMISSION.md` for contracts/commands. Complete diff,
tests, allocation/memory evidence, target compile/frame/link logs, map and report
from the synchronous fake-source experiment are under `build/btt-resource-admission/`.
Real producer adapter tests, counted allocation scopes (zero C++ allocations,
excluding fake-SD container/string work), ARM compile/frame/link and updated
lifecycle evidence are under `build/btt-source-adapter/`. Tests cover Pending
retention, tuning/source sharing, foreign jobs, cancelled/stale completions,
quarantine retry, capacity, refill priority and repeated ownership cycles.
Physical stack/heap peaks, namespace/media enforcement, production scheduler/
publication and Tune Load/Save integration, prefetch, FX execution and
FAT/power-loss recovery remain separate integration blockers.

#### Cold BTT code placement (2026-11-27)

`tools/btt/code_placement.h` supplies `BTT_FLASHMEM(name)`: on Teensy 4 it uses
the core's `.flashmem*` XIP-flash convention with `noinline`, and on hosts it
expands to nothing. Stable per-operation section names keep template COMDAT
and concrete functions in compatible sections. Ordinary firmware does not link
developer BTT code merely to measure it.

The selected infrequent foreground operations are Validate, InspectInstrument,
Rewrite and Save; rewrite-only Sink/Copy/Emit/Wire/CompareWriter::write helpers;
and Backings Create/Discard/Write/Resize/Seal with its FsBackend Resize helper.
The final map places their emitted bodies, including the FsBackend Resize
`.isra.0` clone, in flash at `0x6000...`. `noinline` also removes duplicated
mutation/rewrite bodies from ITCM wrappers without removing any retained function.
Output write/resize/Finish wrappers remain in ITCM and call the flash bodies.

Shared Read/Scalar/Utf8/Fields/Crc/Cells helpers, Find and Materialize stay in
ITCM for foreground pattern access. This intentionally leaves part of the
validation call graph in ITCM; moving an entry point does not move its callees.
Candidate admission, source leases, the asynchronous SdSourceService and its
producer preparation/refill work also retain their placement: they may run while
playing. No audio callback, renderer, refill priority or producer code is changed.
New BTT cross-region veneers occupy 32 ITCM bytes and 64 flash bytes, already
included in the measured totals.

Before/after isolated links retain the same **74 unique roots** (77 root flags
including duplicates), identical production objects/libraries and flags, the
128-byte RAM1 owner and 65,536-byte RAM2 arena. Every retained root is present in
both final ELFs. Layouts and lifecycle phase sizes are unchanged.

| Isolated full-BTT metric | Before | After cold placement |
| --- | ---: | ---: |
| ITCM text plus exception index | 264,284 | 255,996 |
| ITCM banks | 9 | **8** |
| Flash `.text.code` | 3,336 | 10,680 |
| RAM1 static | 158,016 | 158,016 |
| RAM1 local/stack link gap | 71,360 | **104,128** |
| RAM2 static including arena | 232,224 | 232,224 |
| RAM2 heap interval | 292,064 | 292,064 |

Net ITCM reduction is **8,288 bytes**, restoring **32,768 DTCM bytes** by returning
one bank. The eight-bank link has 6,148 reported padding bytes (6,144 physical).
After the still-unproven 32 KiB stack and 64 KiB heap allowances, conditional
margins are 71,360 RAM1 and 226,528 RAM2 bytes; another ITCM bank would reduce that
RAM1 margin to 38,592. Peak proposed arena phase remains 54,427 bytes including
its guard, leaving 11,109 of the 65,536-byte arena. EXTMEM remains zero.

Production `teensy41_dev` remains separate: eight banks, RAM1 static 157,888,
local/stack link gap 104,256, RAM2 static 166,688 and heap interval 357,600.
Its linked code/data section bytes and hot-function placement are unchanged.
Seven focused BTT/streaming/control suites pass; host placement expands to
nothing. Complete diff, tests, before/after maps, disassembly, section/symbol
comparisons, shared-input hashes and memory reports are under
`build/btt-code-placement/`.

Flash placement does not establish playback timing or final device admission.
Physical instruction-cache/SD effects, complete stack/IRQ and heap peaks,
source-change enforcement and production publication/Tune Load/Save integration
remain unmeasured or separate work. Future runtime pattern prefetch must review
the shared call graph and cache costs before extending these annotations.

#### Opt-in physical BTT diagnostic (first failure corrected; stopped-only verification passed)

The separate opt-in [physical BTT/SD diagnostic](../tools/btt/DEVICE_DIAGNOSTIC.md)
is prepared as `teensy41_btt_diagnostic`. The first physical run on 2026-11-27
passed SD init, WAV write/reopen/compare, source BTT validation and stable pattern
access, then failed no-edit rewrite/reopen validation (code 4). Explicit cleanup
later failed at the old sticky-error check (309), with zero path/backing refs.
Those aggregate codes do not identify the failed I/O call or prove a handle leak.
Logs are `device-monitor-261127-212130.log` and `device-monitor-261127-212741.log`
under `logs/`, uploaded source SHA
`8707d1b2e1ce7fb2b9b82ad1a2d7b7269bcfd3a2dfe96a067ac6d940adc238e6`.
**The corrected physical run passed both cases, 16 async cycles and final suite
cleanup on 2026-11-27, using fresh run ID `iofix-261127-b-8d351f`. Normal
firmware was restored and its serial build identity verified.**
It waits for `BTTDIAG RUN` before SD initialization/tests/writes and exclusively
creates retained private artifacts. Native-C++ fixtures cover two stable pattern
IDs, repeated order references, three FX slots, unknown optional data, explicit
unsupported tuning and independent absent defaults. The actual foundation,
FsFile Backings/arena and producer/source adapter perform rewrite, checked
sync/close/reopen/validation/byte comparison and asynchronous prepare/cancel/
share/release cycles. No tune publication, FX execution or audible playback is
included. Host fixture and full entry-point fake-SD regressions are separate
from the physical failure and successful corrected stopped-only run. Original preparation logs,
firmware identity, maps and
memory comparison are saved under `build/btt-device-diagnostic/`.

The diagnostic is a standalone USB-serial image with the same 64 KiB arena and
producer PCM Storage, not the full production application's concurrent state.
It reports operation durations, actual arena occupancy, known ownership counts
and current allocator/MSP boundary observations. Neither snapshots nor linker
gaps are peak runtime headroom. Live stack is never painted. Production Tune
Load/Save remains unchanged; the owner guide covers collisions, evidence capture,
cleanup failures and restoration of `teensy41_dev`.

The corrected FsBackend fills gaps and growth by bounded writes at logical EOF:
both installed SdFat FAT/exFAT seek implementations reject beyond-EOF seeks,
including the first Rewrite directory write at offset 32 on an empty output.
The corrected fake reproduces the old code-4 failure. Cleanup now inspects
current refs/writer/wrapper/quarantine independently of sticky Inspect() history;
genuine quarantine still blocks destruction, and first failure/per-slot history
survives cleanup. A fresh `BTT_DIAG_RUN_ID` selects a private child namespace for
each later build, without deleting, overwriting or renaming old evidence.
See `build/btt-device-io-fix/` for findings and verification. This is a demonstrated
software contract defect, not an observed identification of the physical I/O call.

Compile/link comparison: the corrected standalone image uses four ITCM banks, 24,960
RAM1 static bytes and 221,312 RAM2 static bytes, including the 65,536-byte arena
and 143,360-byte PCM Storage. Normal `teensy41_dev` remains at eight banks,
157,888 RAM1 static bytes and 166,688 RAM2 static bytes. Its ITCM bytes match the
pre-change image. The physical run observed arena peak 37,372 bytes and zero
post-cleanup owners; allocator/MSP snapshots do not measure runtime peaks. The
diagnostic's larger linker DTCM gap is not a measured stack reserve or evidence
that all production and candidate state fits together at runtime.

#### Current, working and next Pattern buffering

The earlier device-file prefetch proposal is superseded by the approved
2026-11-29 ownership boundary: BTX plans orders and sends complete prepared
patterns, including three FX lanes, ahead of playback. Teensy keeps the current
pattern and optionally a next pattern; prefetch depth/deadlines remain open.
Validation and preparation stay outside the realtime callback/ISR, and sample
refill/audio service has priority over pattern transfer/preparation. No host-timed
individual-note delivery. Tune/Project/Module Load/Save remain stopped-only;
confirmed device IDLE/no pending transport remains sufficient for the stopped
precondition, with Sample/instrument exceptions as documented.

The [realtime Pattern player](SCHEDULER.md#prepared-pattern-transitions) owns
three fixed DTCM metadata slots for active playback, a staged working edit
and a prepared transition target. The internal production interface prepares
either candidate against a versioned snapshot while the other is pending.
Acceptance uses the audio-owner queue. A valid edit keeps a compatible
target and cancels an incompatible one. When edit application and activation
coincide, the edit belongs to the outgoing Pattern and the target inherits the
actual playback state. The submitter retains the accepted edit payload for
future Tune integration and consumes the internal disposition in its original
Pattern context. These runtime slots leave the stored Pattern format and the
ownership of PCM and streaming resources unchanged. Contextual USB targets
reuse the publication transfer and file scratch without a stored-format change.
BTX delivery, FX lanes
and prefetch policy remain integration work.

A transition requires a complete validated target and prepared playable sources;
preloading an instrument definition alone does not meet that condition. Unknown
FX are retained without execution. Future jumps can invalidate sequential
prefetch and require target lookup/cancellation. BTX owns dirty edited patterns
and consistent complete snapshot composition; do not add a full edited-pattern
store to Teensy to fulfill this requirement. FX runtime state (effect memory,
slides, delayed events, loops and channel/voice state) may outlive a buffer and
must remain separate from saved cell storage. Do not clear it merely on reuse.

Physical qualification of active/candidate coexistence, on-device memory
admission, prefetch deadlines, storage contention and failure/late-transition
behavior remain open.
Whether to block Start, stop at a safe boundary or report another explicit
failure requires design and device evidence; do not silently use stale data,
skip a pattern or promise gapless playback. No firmware pattern streaming or FX
execution is implemented by the experiment. Seamless **whole-tune** loading
during playback stays deferred until PSRAM is available as a prerequisite;
pattern buffering is a distinct design question. Tune ID and session cache
lineage still require an explicit lifecycle mapping rather than aliasing.

#### Open decisions and first validation step

Review the proposed profile limits, ID/copy lifecycle, editable name/path policy,
sequence transport/transition semantics, future effects and pattern lengths,
external-state schemas, project cache lifecycle and RAM/backing strategy before
approving v1. Changing the profile must not silently discard unsupported data.

The host-only envelope/schema validator and lossless rewriter are complete for
the provisional subset above, including explicit-default identity roundtrips,
BPM edits, independent absent-default insertion, unknown/unresolved preservation,
corruption/capacity rejection and fake-store failures. This is not real SD save
recovery. Codec/ID-width choices and profile limits still await review. The bounded backing/arena prototype below completes the assessed next step.
Before production integration, resolve candidate path/source coexistence and
measure physical stack/heap peaks; UI, playback and recovery remain separate.

## BTP — BroTracker Pattern

`.btp` names a standalone BroTracker Pattern. The current Pattern writer appends
`.btp` to the entered stem; `.btdev` remains accepted as the development/legacy
Pattern extension. Both use the same BTDP bytes and validators, with the current
directory restrictions and atomic-write behavior unchanged. See the
[implemented suffix handling](#pattern-suffixes-and-general-browser-filters-2026-12-13).

## .btproj — BroTracker Project

`.btproj` is reserved as the BroTracker Project designation/extension. The precise
representation remains to be specified. The reservation defines no manifest,
codec, project-directory suffix or packaging layout.

A project remains a directory containing its BTT, collected copies of all samples
used by the project, and a separate rebuildable project waveform cache.

The existing illustration below is conceptual, not a specified layout or a
requirement to suffix the directory with `.btproj`:

```text
MyTune/
    MyTune.btt
    Samples/
        Kick.wav
        Snare.wav
        Bass.wav
    WaveformCache/   # rebuildable derived data; illustrative directory name
```

The project directory is associated with the tune/project name.

When the tune/project is renamed, the associated project directory should be renamed accordingly automatically.

All samples used by the project are copied into the project directory. The
project's BTT uses project-relative references such as `Samples/Kick.wav` for
those copies. This makes sample storage self-contained and removes dependencies
on the samples' original locations. Unavailable samples must remain visible as
unresolved references; collection must not silently drop them or claim a
complete project. References to external instruments or modules do not imply
that their assets or required hardware have been collected.

Under the approved future [Session lifecycle policy](ARCHITECTURE_DECISIONS.md#d0069---session-validity-and-lifecycle),
opening a Project activates a separate Session. Saved Project and Tune content
excludes workspace mute, editing cursor, and playback or browsing position and
selection. Close Project and Close Tune remain deferred.

The project waveform cache is rebuildable derived data, separate from the BTT
and source samples. Its absence or invalidation must not lose tune or instrument
settings; visualization can be rebuilt from available samples. Cache layout and
generation are future work. The implemented
[terminal waveform cache](INSTRUMENT_FOUNDATION.md#persistent-terminal-waveform-cache)
is host-local and keyed by durable working-session lineage; it is not yet this
project cache. Its application preferences remain outside BTT.

### Addressable File Structure

The project's BTT shall support addressable tune data. The following is a conceptual
loading goal, not a separate Project file layout or a binary schema.

The tune data should be organized so that the information required for normal operation can be loaded first.

Runtime-relevant information should therefore appear before optional descriptive information.

Conceptually:

```text
[essential project data]
[runtime-relevant data]
[instrument/sample references]
[additional project data]
[optional metadata]
[tune description]
[instrument descriptions]
```

The exact binary representation is not yet defined.

The purpose of this organization is to avoid loading unnecessary information into device memory.

Optional information may be read independently from the TF card when required.

### Descriptive Metadata

The project's BTT may contain descriptive metadata such as:

- tune description;
- instrument description;
- MIDI instrument information;
- external hardware information;
- bank/program information;
- short notes describing external instrument configuration.

Instrument descriptions are particularly useful for MIDI instruments because the sound itself may exist entirely outside BroTracker.

For example, a creator may document which external synthesizer was used, which MIDI channel it uses, and which bank/program or other relevant settings are required.

Descriptions should not be unnecessarily constrained by the memory requirements of the realtime portion of the project.

### Future External Instrument State

BroTracker plans to allow a Tune or instrument to preserve the state required by an external hardware instrument.

The stored External Instrument State should not be tied to one specific MIDI technology. Different devices may use different mechanisms to capture and restore their state.

Examples include:

- manufacturer-specific SysEx patch or state dumps
- MIDI-CI Property Exchange Device State
- other future state mechanisms supported by the device

For example, a Novation Bass Station II instrument could use a manufacturer-specific SysEx patch dump. A compatible modern MIDI device could instead provide its state through MIDI-CI Property Exchange.

When the Tune is loaded again with compatible hardware connected, BroTracker could restore the stored instrument state before playback begins. Normal playback would then continue using notes, CC and other realtime MIDI messages.

The amount of state that can be captured and restored depends on the capabilities of each device. BroTracker therefore cannot guarantee complete state restoration for every external MIDI instrument.

The External Instrument State storage format has not yet been designed.

The format should remain flexible enough to support different state mechanisms without requiring the BroTracker Tune format to be redesigned for each new MIDI technology.

## BTM — BroTracker Module

Future BTM is a single-file container for a complete project.

BTM uses ZIP as its container format.

Conceptually:

```text
MyTune.btm
    |
    +-- ZIP
         |
         +-- MyTune/
              |
              +-- MyTune.btt
              |
              +-- Samples/
              |    +-- Kick.wav
              |    +-- Snare.wav
              |    +-- Bass.wav
              |
              +-- WaveformCache/ (rebuildable; packaging policy open)
```

A BTM therefore contains a complete project.

Whether derived waveform caches are included in the future package remains
open; they are not required to recover the tune and its collected samples.

BTM does not introduce a separate playback representation. It is a portable container used for:

- transfer;
- backup;
- sharing;
- distribution;
- archiving.

A BTM should be extractable into a normal project directory without changing the project's musical or runtime data.

## Format Relationship

The roles serve different purposes:

```text
BTT
<TuneName>.btt: tune name, BPM, patterns, instruments and saved parameters
External asset references; assets are not embedded


BTP / .btp
Standalone Pattern; .btdev remains supported for development/legacy Patterns


.btproj (reserved)
Project directory: BTT + collected samples + rebuildable waveform cache
Precise representation remains to be specified


BTM
Future portable module container
ZIP containing complete .btproj project; derived-cache packaging policy open
```

The BroTracker realtime core does not depend on any of these external container formats directly. File loading and conversion are responsible for producing the internal data representation required by the core.

## Future Specification

The legacy BTT v1 layout above supports offline validation and migration.
`.btproj` representation and future ZIP BTM packaging details
and runtime implementation remain open. The temporary session layouts below do
not specify these future formats.

These details shall be specified separately once the internal data model and storage requirements have stabilized.

## Working session: separate from tunes/projects

The approved future [Session lifecycle policy](ARCHITECTURE_DECISIONS.md#d0069---session-validity-and-lifecycle)
defines which working state can be restored and when a Session becomes invalid.
This decision leaves the existing file formats and codecs in effect.

The following describes the current bounded SD implementation. The
[Teensy SD ownership contract](#teensy-sd-current-session-ownership-contract-2026-11-28)
requires complete recoverable music and portable UI independently of BTT Save;
the current payload does not yet meet that requirement. Teensy owns
`/BroTracker/current.btsession`; normal host launch reads its RAM and does not seed
numbered files. Extend this path and its recovery safeguards in place, preserving
existing boot precedence and reconnect barriers.

### Complete accepted-BTT SD session: BTSC version 1

Implemented in `teensy41_dev`; source is `tools/btt/sd_session.*`, integrated through
`StoppedLoad::Checkpoint/RestoreSession` and the existing firmware storage/boot path.
It uses `/BroTracker/current.btsession` and the same candidate/previous/invalid
recovery namespace as BTM. It is one current session, not another named tune.
Legacy BTM/BTWS/BTSS reading remains unchanged.

All fields are little-endian; no native struct dump. Maximum length is 1,048,896
bytes (320-byte metadata header plus at most 1 MiB of exact accepted BTT bytes).

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `BTSC` |
| 4 | 2 | Version 1 |
| 6 | 2 | Header length 320 |
| 8 | 4 | Complete BTT payload byte count |
| 12 | 4 | Accepted BTT whole CRC, using the BTT codec's CRC-field exclusion rule |
| 16 | 4 | Accepted selected stable pattern ID, independent of later failed LOAD attempts |
| 20 | 4 | CRC-32/ISO-HDLC of the 320-byte header, omitting bytes 20..23 |
| 24 | 4 | Existing row/channel/field/header view bytes |
| 28 | 1 | Acknowledged channel mute mask |
| 29 | 3 | Reserved zero |
| 32 | 32 | Valid lowercase hexadecimal session lineage, no NUL on disk |
| 64 | 256 | Original SD-relative BTT Save destination, NUL-terminated and zero-padded |
| 320 | variable | Exact accepted immutable BTT, including every pattern/order/FX lane/ID, original settings/paths and accepted optional unknown data |

Destination uses the existing supported path grammar. Session/recovery and private
backing aliases are forbidden Save destinations. Existing BTT Save path-capacity
limits remain explicit; the session never substitutes its canonical/private path.
A terminal lineage claim still writes no SD. If none exists, checkpoint derives a
32-hex fallback from accepted CRC/length/selected ID/generation; this is a cache
lineage, not a boot UUID or cryptographic identity. Saved lineage survives reboot.

Only stopped, settled explicit `BTSTORE1 SAVE 1` or snapshot `SAVE 2 ...` checkpoints
a retained BTT. The existing READY, confirmed-IDLE/acknowledged STOP and edit/readiness
barriers stay intact. Pin the accepted source, rebuild/validate its index against
the accepted CRC, write a separate session candidate in bounded chunks, check
write/sync/close, reopen and validate both header and full BTT, compare metadata
and every payload byte, close, then use the shared session previous/promotion/
rollback routine. Only `ok` establishes successful SAVE for UI entry. Backup-retained
and recovery-required are explicit, block unsafe replacement and do not unlock UI.
Known successful rollback reports I/O failure without inventing an uncertain commit.

Failures after candidate creation retain recovery evidence rather than silently
retrying/deleting uncertain bytes; existing siblings block another checkpoint.
Canonical is preferred only after validation; otherwise validated previous can be
used with a warning. Candidate is never assumed committed. Invalid quarantine and
legacy recovery rules continue to apply. FAT/card power-loss atomicity is not claimed.

Boot copies a validated committed payload into ordinary owned immutable backing,
revalidates its accepted fingerprint and preserves the original Save destination.
Registry boot allocation skips at most 256 positively identified old-file collisions,
never deletes them and never retries an unknown I/O failure. Exhaustion preserves
SD work and reports recovery/storage failure. No prior-terminal data is required.

Lossless document recovery precedes runtime admission. Runtime admission is bounded
to 8,192 foreground turns at boot, before audio callbacks; unsupported selected FX,
geometry, settings, missing/unsupported resources or incomplete admission retain
full music, report a blocked/unavailable reason in `BTBTT1 STATE`, and reject START/
CONTINUE. Blank stopped runtime state is not a substituted saved development tune.
Supported playback geometry/definitions/bindings install through boot validation,
with saved BPM/mute and current view. No automatic playback or reconnect reload.

No whole-file RAM buffer, second engine or decoded bank was added. The existing
Document/Pattern comparison union, 512-byte workspace and shared SD leases are
reused. Normal BTT export and explicit BTT Save use the same accepted owned bytes;
the latter still uses lossless Rewrite and its original destination. UI is still
only four bytes. Selected-pattern/BPM overlays now extend this slice as described
above; automatic retained-document checkpoints, broad portable UI, other editing,
New Tune/crash replacement and undo remain follow-ups.
Evidence and exact limitations: `build/sd-session-complete-btt/REPORT.md`.

### Temporary BTM session version 1

This bounded development format is **not** the future ZIP BTM described above.
The existing filename is retained to reuse recovery markers and installed workflows.
All integers are little-endian. The maximum file length is 8027 bytes.

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `BTM1` (temporary format discriminator) |
| 4 | 2 | Version 1 |
| 6 | 2 | Header length 24 |
| 8 | 4 | Embedded Pattern record length |
| 12 | 4 | Definition count N, 0..99 |
| 16 | 4 | Reserved zero |
| 20 | 4 | CRC-32/ISO-HDLC, omitting bytes 20..23 |
| 24 | variable | One BTSS-layout Pattern record: notes, timing, raw slots and the single session BPM |
| after Pattern | N × 65 | Consecutive definitions: Type byte (1 Sample, 2 MIDI, 3 Sine Synth), 64-byte zero-padded resource |
| after definitions | 8 | Row, channel, field, header, mute mask, three reserved zeros |

The embedded record's tempo is the sole BTM BPM, not a standalone Pattern BPM.
Save captures current working intent. Restore initializes both published baseline
and working state from this one Pattern and BPM; previous publication history is
not persisted. All definitions, including unused ones, retain their array position
(raw 0..N-1/display 01..N). Type and SD-relative WAV reference are all the current
development definition model carries; MIDI/Synth have no resource payload. Sample
paths are 1..63 ASCII letters/digits/slash/dot/underscore/hyphen, with no leading
slash or `..`; non-Sample resource fields must be empty. No WAV PCM is embedded.
Future parameters require a format version change.

Exact length, version, reserved bytes, CRC, Pattern and every definition validate
before destination mutation. Malformed definitions invalidate the whole session.
Missing/unprepared WAVs do not invalidate definitions: retain slots, references and
notes, omit unavailable playback bindings, and never substitute another instrument.
Sample assets are prepared by their saved SD-relative WAV path rather than saved
slot, using the shared streamed-source owner. The flat picker uses the SD root
`/Samples` directory and stores SD-relative paths such as `Samples/kick.wav`. Missing,
unsupported or source-capacity-exhausted WAVs retain definitions but no playable
binding. No BTM layout/version change is needed.
The one trailing undefined slot remains selectable and can remain referenced in a
session; persistence does not create a definition for it or clear its reference.

Legacy single BTSS and BTWS v1/v2 remain readable. They have no definitions and
therefore use the original five development definitions. BTWS retains its old two
records/tempos on legacy decode; the next successful save migrates to temporary BTM
using working intent and its BPM. Legacy files cannot recover previously RAM-only
appended definitions. Candidate/previous safeguards below apply unchanged, including
fallback to a validated previous file and never promoting an uncommitted candidate.
Cursor and acknowledged mute state are retained; restore is stopped. No host config,
voice phase, playback position, gain or external instrument state is persisted.
The legacy tooling-only `RESTORE` command remains single-BTSS-only; normal UI restore
is boot plus authoritative readback, not that retired command.

### Standalone Pattern contract (retained-Tune import, 2026-12-18)

A standalone Pattern carries notes, timing and instrument slot numbers. BPM and
definitions belong to the destination Tune. Import resolves each stored slot through
the acknowledged current instrument map to a stable BTT ID. Undefined slots reject
the complete import explicitly, including the trailing undefined slot; no reference
is cleared or substituted. This supersedes the earlier proposed undefined-slot
clearing rule. Byte 255 remains no assignment/inherit. The destination Tune's BPM
is retained; the BTDP tempo is validated but never applied to a retained Tune.

After the existing replacement confirmation, BTX reads `.btp` or `.btdev` from
the selected SD-relative root/nested browser path. `PIMPORTCAP 1` gates this route.
`BTBTT1 PREAD 1 <id> <path-token>` uses the existing checked reader/BTDP decoder
and snapshot sender, without applying music on Teensy. Correlated
`PREADERROR 1 <id> <reason>` settles read rejection immediately.
The sender grants 16 cells at a time; BTX acknowledges the exact consumed cursor
with `BTBTT1 PREADNEXT 1 <id> <cells-received>`. No later batch is emitted before
that acknowledgment. This bounds the read-only text burst while reusing the
snapshot codec; it adds no device Tune model. `PREADCANCEL 1 <id>` releases only
that matching windowed sender and finishes any already-partial output line.

BTX replaces the selected stable Pattern definition in a private working snapshot
using the existing lossless rewriter. Rows may change within 1..64; the channel
count must match the Tune-wide channel count. All imported cells replace the old
cells (including clearing their FX); Pattern TLVs absent from BTDP remain preserved.
Other patterns, order, stable IDs, Tune settings/title and instrument/resource
definitions survive the ordinary rewrite, including its existing absent Sample
tuning-default insertion. Resource preparation may reject an unavailable required
sample; that preserves the previous Tune, rather than altering its assignment.

The existing verified complete-snapshot upload feeds
`BTBTT1 PADOPT 1 <id> <generation> <pattern> <length> <raw-crc> <btt-crc> <view> <mute>`.
The stopped loader consumes that sealed registry owner, validates/prepares it and
uses the existing publication/audio-ACK and same-document session checkpoint.
It checks the accepted generation, selected identity, exact artifact and unchanged
instrument map. `PADOPTED` has the existing `HANDED` receipt fields/outcomes:
1 rejected before application, 2 applied/checkpoint failed, 3 applied/persisted.
No named file is written, destination/lineage remain unchanged and explicit Tune
Save is still required. Cancellation before adoption preserves current work;
after submission BTX waits for the checked outcome, never attempts a speculative
rollback. Timeout/disconnect after submission requires reconciliation.

The earlier device-only development `.btdev` operation retains its temporary
behavior outside a retained Tune; its retained-Tune guard remains in force.

### Legacy working-session envelope

All integers are unsigned little-endian; no native struct dumps. Historical BTWS maximum 3152 bytes (v2); v1 maximum 3144 bytes.
New writes use temporary BTM above; the following describes legacy decoding.

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `BTWS` |
| 4 | 2 | Version 2; readers also accept 1 |
| 6 | 2 | Header length 24 |
| 8 | 4 | Published BTSS record length |
| 12 | 4 | Working BTSS record length |
| 16 | 4 | Reserved zero |
| 20 | 4 | CRC-32/ISO-HDLC of envelope header/payload, omitting bytes 20..23 |
| 24 | variable | Published BTSS record, then working BTSS record |
| after records | 8 (v2 only) | Row, channel, field, header, mute mask, three reserved zeros |

For legacy BTWS, both records and the complete envelope validate before destination mutation. Each
record is bounded to 1560 bytes. Unsupported versions, reserved fields, excessive
length, truncation, trailing bytes, bad CRC, notes, timings, dimensions or tempo
are rejected. Old single-record BTSS sessions remain readable as identical
published/working state; they contain no separate unpublished edits to recover.

### Temporary pattern records and files

`/BroTracker/tune.btdraft` is a retired temporary tune workflow. Existing files
are left untouched; BTX has no Load/Save/Publish/Restore shortcuts for it, and
firmware rejects DRAFTSAVE/DRAFTLOAD. BTSS remains documented for legacy readers.
Pattern Load/Save accepts `.btp` and development/legacy `.btdev` files; the
general Save Pattern action appends `.btp` to the entered stem.

Both draft BTSS and development BTDP records have this version-1 layout (temporary
BTM embeds this layout and uses its tempo as the single session BPM):

| Offset | Bytes | Meaning |
| --- | --- | --- |
| 0 | 4 | ASCII `BTSS` (draft/legacy session) or `BTDP` (development) |
| 4 | 2 | Version 1 |
| 6 | 2 | Header length 24 |
| 8 | 1 | Active rows 1..64 |
| 9 | 1 | Active channels 1..8 |
| 10 | 2 | Reserved zero |
| 12 | 4 | Tempo in hundredths of BPM, 3200..30000 |
| 16 | 4 | Payload length: rows × channels × 3 |
| 20 | 4 | CRC-32/ISO-HDLC, omitting bytes 20..23 |
| 24 | variable | Row-major raw note/instrument/OFF-timing triples |

CRC uses reflected polynomial 0xEDB88320, initial/final XOR 0xFFFFFFFF. Notes are
24..127, 254 OFF, 255 empty; all raw instrument bytes are preserved (255 means no
update). OFF timing is 0 arrival / 1 end-of-position, including non-OFF cells.
Exact file length is required. Inactive cells return to empty defaults. Binding
validation on application can still reject a structurally valid file without
changing live work.

### Replacement, recovery and realtime limits

Each writer acquires the existing exclusive SD lease, serializes bounded data,
writes an O_EXCL `.candidate`, checks write/sync/close and byte-for-byte reopen
verification, renames the canonical file to `.previous`, then promotes the candidate.
Failure preserves or rolls back the previous committed copy where the API permits.
A retained backup or rollback failure is reported explicitly. Existing candidate/
previous files block writes instead of being silently deleted. Boot prefers a
validated canonical session, otherwise a validated previous copy with a warning;
it never assumes a candidate was committed. Manual recovery must archive all
three files before choosing a valid copy. FAT/card power-loss atomicity is not
promised; actual failure injection remains a physical validation item. Failed or
ambiguous boot recovery blocks automatic/explicit session writes until files are
archived and repaired, so a fallback fixture cannot erase recoverable work.

This paragraph describes legacy working-session persistence, not complete retained
BTT checkpoints (see [reconnect continuity](RECONNECT_CONTINUITY.md)). No persistence
SD I/O runs while Playing. Fixed device RAM retains working state;
legacy Pause/Stop saves after control/preview/MIDI queues settle. A playing explicit Save
freezes one bounded tune snapshot and reports pending until Pause/Stop completes
the write. Session exit while Playing reports deferred persistence and preserves
playback. Sudden power loss can lose changes not yet safely saved.

### Pattern Load screen listing

BTX lists the existing `/BroTracker/development/` directory, not a new storage
layout. A listed filename has a 1..24 ASCII alphanumeric/underscore/hyphen stem
and a case-insensitive `.btp` or `.btdev` extension. Each regular file must pass the existing BTDP
version-1 length/dimensions/tempo/note/OFF-timing/CRC validator. This includes the
four existing fixtures and arbitrary compatible filenames. Directories, malformed
records, other extensions and temporary replacement files are omitted. Instrument
binding compatibility is still checked by the existing application validator.

Firmware advertises `BTSTORE1 LISTCAP 1`. While stopped and storage/control queues
are ready, `BTSTORE1 LIST 1 request offset` returns up to eight
`BTSTORE1 FILE 1 request filename` lines followed by
`BTSTORE1 LISTEND 1 request next_offset done` (done is 0/1), or
`BTSTORE1 LISTERROR 1 request reason`. Request IDs are nonzero uint32; offsets are
opaque aligned directory byte positions, initially zero. A page scans at most 64
entries under the existing read lease and can be empty with more entries remaining.
The host accepts only the matching request, commits a page only on its complete
end marker, and times out without replaying commands. Left refreshes the first
page; directory edits during browsing require a refresh. Listing never creates or
writes files and is rejected during playback.

Selected files use the existing `BTSTORE1 READY 1` / `BTSTORE1 LOAD 1 filename`
path, independent of startup fallback settings. Validation precedes application;
the host waits for the application acknowledgement and authoritative baseline /
working readback before returning with a reset editor cursor. Known rejected
loads preserve the current work. Uncertain application/readback keeps the existing
recovery barrier instead of claiming that the device did not change. No pattern
Save, session format change, cursor persistence or startup migration is added.

### Development selection and protocol

`[development] startup_pattern` is the startup fallback only when the session is
confirmed missing/invalid, and never a reconnect replay. Names accept 1..24 ASCII
alphanumeric/underscore/hyphen characters, optionally case-insensitive `.btp` or `.btdev`. Unsuffixed legacy selectors
continue to resolve to `.btdev`. No paths,
quotes, whitespace, traversal, truncation or other extensions. Exact unquoted
`none` or empty uses the configured blank-pattern length at 12500; `none.btdev`
names a real file. Invalid config names warn and use the configured blank length.
A valid session always wins. Named file contents determine dimensions and tempo.
Restart BTX to read changed config; syntax and installed settings are preserved.

Firmware advertises `BTSTORE1 CAP 1`, `READYCAP 1` and `SESSIONCAP 2`. Hosts require
the last capability for working-session actions; older SAVE behavior
must not be mistaken for saving unpublished edits.

| Command | Effect |
| --- | --- |
| `BTSTORE1 SAVE 1` | Save working session, or explicitly defer while Playing |
| `BTSTORE1 LOAD 1 filename` | Explicit development-file load through the same validation/barrier |
| `BTSTORE1 READY 1` | Bounded stopped-storage readiness negotiation |
| `BTSTORE1 RESTORE 1` | Legacy single-BTSS session tooling only; not normal startup or a UI shortcut |
| `BTSTORE1 SEED 1 N` | Explicit create-if-absent development provisioning, N=1..4 |
| `BTSTORE1 MIGRATE 1 N` | Explicit verified migration of legacy theme/drums/midi/midi_hold names |
| `BTSTORE1 REPLACE 1 3` | Explicit narrow patern3 CH5 development migration |

Existing patern1..4 files remain unchanged by normal launch/reconnect. Provisioning
and migration never run automatically. No uncertain LOAD or SAVE is replayed.

## Future MIDI routing and file-data boundary

The [approved MIDI backend direction](MIDI_FOUNDATION.md#approved-direction-shared-midi-scheduling-and-selectable-backends)
keeps tracker data independent of backend and destination selection. Planned host
settings request Teensy-validated, acknowledged routing; destination/port/virtual
cable is separate from MIDI channel, and protocol/UMP capabilities are separate
from transport. No new config keys, persisted routing fields or session/file-format
changes are implemented by this plan. Existing session instrument references do
not establish endpoint availability or restore external synth state.

## Explicit boot SD availability (host warning)

SD-capable development firmware advertises `BTSTORE1 SDCAP 1` and sends one
`BTSTORE1 SD 1 available` or `BTSTORE1 SD 1 unavailable` line in HELLO discovery.
The source is exclusively the retained result of the single boot-time
`SD.begin(BUILTIN_SDCARD)` call (`g_storage_backend.ready`), before session
loading. This reports initialization success, not physical card-presence sensing.
The discovery FIFO reserves two additional lines.

Hosts accept this status only following the capability on the current connection,
clear it to unknown on disconnect, and latch unavailable until reconnection.
There is no hot mounting, repair or automatic card recovery. Legacy/unsupported,
pending or absent status remains unknown. Session recovery errors, missing or
invalid sessions, missing samples/patterns, READY timeouts and file-operation
errors never establish unavailable SD. Session formats are unchanged. Updated
firmware must be uploaded separately to provide this authoritative status.

### Pattern Save to its source file

`BTSTORE1 PATTERNSAVECAP 1` advertises the stopped-only command
`BTSTORE1 PATTERNSAVE 1 filename.btp` (or legacy `filename.btdev`). Filename
validation and directory rules match Pattern Load. The result label includes the
exact requested filename and suffix, for example `pattern-save-filename.btp`, in the
existing `BTSTORE1 RESULT 1 label result revision` envelope (revision 0).
Version 1 filenames retain their `/BroTracker/development` resolution. Separately,
`BTSTORE1 PATTERNPATHCAP 1` advertises explicit `BTSTORE1 LOAD 2 request @hexpath`
and `BTSTORE1 PATTERNSAVE 2 request @hexpath`. Request is a nonzero host-monotonic
32-bit ID; encoded paths are SD-relative `.btp`/`.btdev`, at most 244 bytes, with
existing FAT/path and private-namespace protections. SD1 is display-only. Results
use `path-load-request` / `path-save-request` labels in the existing result envelope;
LOAD uses the same label for SUBMITTED and reports success after audio application;
the host accepts its destination after readback. The host freezes the requested path
and matches the request ID.
No automatic mutation replay. Root/nested parents must exist; named Pattern saves,
including legacy calls, do not create directories. UI new saves always use `.btp`.
The host associates a source only after browser Load application and baseline /
working readback synchronization, and sends Save only after working edits and
tempo synchronize. Firmware saves its working pattern, not the published baseline,
using the unchanged BTDP development encoder. It never submits a pattern or
changes transport. Save uses exclusive `.candidate`, checked write/sync/close and
reopen verification, then canonical-to-`.previous` / candidate-to-canonical rename,
rollback on failed promotion, and previous cleanup. Existing candidate or previous
files require explicit recovery. `backup-retained` is not reported as clean success.
This does not change BTDP, BTWS or any session-persistence behavior.

### Startup precedence and automatic working-session scheduling

This subsection records implemented device-session behavior. The SD ownership
contract above retains SD durability and recovery safeguards while moving the
complete working editor model and session composition to BTX.

Production Teensy keeps the RTC in UTC. The SD callback adds the active
terminal's current local UTC offset once when packing classic FAT calendar
fields. Before an offset arrives, and after a reboot until the next update,
the callback uses a UTC calendar. FAT stores no timezone or DST identity
and its modification timestamp has two-second granularity. exFAT uses a UTC
calendar on this path. The SdFat callback does not write exFAT UTC-offset
metadata, so the packed fields alone cannot establish an absolute instant in
another reader. Existing directory entries are never rewritten by clock
synchronization. The session payload carries no wall-clock time.
See [clock exchange and quality](LOGGING.md#teensy-wall-clock-exchange).

A valid restored session wins over host startup configuration. On confirmed missing /
invalid / unsupported session, BTX applies `[development] startup_pattern` once;
`none` selects a fixed 32-row blank Pattern. `BTSTORE1 NEWCAP 1` advertises
`BTSTORE1 NEW 1 32`, a blank eight-channel 125.00-BPM pattern applied
through the same acknowledged application/readback flow as Load, result label `new`.
No automatic START or reconnect replay. Valid sessions saved since boot are advertised
as valid to later host instances, so config does not replace them.
Invalid canonical session bytes are preserved at `current.btsession.invalid` before
fallback persistence. Existing quarantine/interrupted-write markers block further
automatic overwrites. No session or pattern format changes.
Working/tempo changes schedule a session write independent of UI. Storage/transport
barriers leave it pending. Failed writes retain pending intent with a failure latch;
another mutation/request rearms it. No busy-loop I/O retry. The firmware no longer
accepts DRAFTSAVE/DRAFTLOAD; old tune.btdraft files are left untouched. Internal
publication/readback recovery remains available via explicit retained-work review.

## Instrument foundation session snapshot (2026-11-09)

`current.btsession` previously held BTWS v1: two BTSS records, published baseline
and working intent, each with cells, NOTE_OFF metadata, dimensions and tempo.
It did not store channel mutes or the host edit frame. BTWS v2 retains those
records and appends eight CRC-covered bytes: row, channel, field (0 Note / 1
Instrument), header flag, authoritative mute mask and three reserved zero bytes.
BTWS v1 and legacy single BTSS files load with default cursor and unmuted channels.
Coordinates are validated/clamped against existing dimensions, never resized.

`BTSESSION1 CAP 1` enables `BTSTORE1 SAVE 2 row channel field header` through the
same readiness/synchronization and atomic candidate/previous session writer.
`BTSESSION1 VIEW 1 row channel field header` advertises saved host view on HELLO;
a surviving host retains its current context. Geometry is main-owned opaque session
metadata and never goes to the realtime player. Explicit save/exit captures the
host view; automatic musical saves retain the last captured view.

Mute is captured from acknowledged audio-owner state after host mute coordination
settles. At boot, the restored mask uses the existing SubmitMute slot and audio
block application/STATE acknowledgment, with no START. HELLO/reconnect never applies
a saved mute or overwrites the running device; existing uncertain mute readback and
retained working-draft recovery remain authoritative. Browsing instruments neither
saves nor changes mutes or musical data. Physical validation remains pending.

## Sample WAV picker protocol

`BTINS1 WAVCAP 1` advertises stopped-only Sample Load and path preparation.
Legacy `BTSTORE1 WAVLIST 1 request offset` pages the fixed `/Samples/` SD
directory, returning up to eight `BTSTORE1 WAVFILE 1 request filename` lines and
`BTSTORE1 WAVEND 1 request next_offset done`, or `BTSTORE1 WAVERROR 1 request reason`.
The existing read lease, 64-entry scan limit, aligned opaque directory offsets,
matching request IDs, complete-page acceptance and timeouts apply. Listing filters
bounded regular-file names, not WAV contents; content validation and prefix read
occur at confirmed definition commit so a failed selection can report its error.
No directories/files are created by listing or preparation.

The path stays in the host Instrument draft until normal `BTINS1 DEFINE` is
confirmed. New Sample definitions require a supported, prepared WAV. The stopped
foreground uses the existing RIFF validator and streaming engine; only the bounded
binding/definition append runs with audio excluded. Temporary BTM persists the
same path and re-prepares it at boot. Valid saved definitions survive missing or
unsupported WAVs without renumbering or fallback playback. The current bounded
source cache has 16 entries including the three reserved development sources.
Successful stopped replacements release unused dynamic entries, retaining any
source referenced by another binding or a retained voice snapshot. Live source
addresses never move. Candidates require a spare entry until installation succeeds;
a cache whose entries are all retained can still report capacity exhaustion.
Read/format/capacity failures never delete saved definitions or the old binding.

### Existing Sample path relinking

The Instrument UI can now relink a saved Sample path using a stopped Teensy
transaction advertised by `BTINS1 RELINKCAP 1`. An explicit old/new-path prompt
precedes staging a different resource. `BTINS1 RELINK 1 request slot 1 resource`
prepares the candidate before replacing the existing Sample definition and binding;
`BTINS1 RELINKED 1 request result count` confirms the outcome without changing count.
Failed candidates preserve the old saved path and playable binding/unavailable
state. Pattern slot references never change as part of relinking. Successful
changes schedule the existing temporary BTM writer. The BTM layout and version
are unchanged: only the resource bytes in that same definition record differ.


### Hierarchical Sample WAV browser (temporary protocol v2)

`BTINS1 WAVBROWSECAP 1` adds `BTSTORE1 WAVOPEN 2 request offset fallback directory`.
The directory is an absolute SD path (root `/`), at most 63 bytes, using existing
resource path characters. Requests have a nonzero monotonically increasing identity
and a FAT cursor aligned to 32 bytes. Only the initial offset zero may request
fallback. Teensy tests the requested directory and readable parents through root;
manual navigation never silently falls back. Browsing creates no files/directories.

A successful page returns `BTSTORE1 WAVDIR 2 request confirmed_directory`,
`BTSTORE1 WAVINFO 2 request fallback_reason` (0 none, 1 preferred directory missing,
2 preferred directory unreadable), up to eight `BTSTORE1 WAVITEM 2 request D name`
or `... F name`, and `BTSTORE1 WAVEND 2 request next_offset done scanned_entries`.
Each page inspects at most 64 physical entries under the existing SD read guard.
Directories and eligible regular WAV filenames are included. The host accumulates
all correlated pages before replacing the visible confirmed directory/list; it
adds `..` below root. Failed navigation preserves that prior list and selection.

`BTSTORE1 WAVERROR 2 request result` distinguishes missing (1), SD read error (2),
not a directory (3), busy (4), and invalid path (5). An empty successful directory
has zero scanned entries; a nonempty directory without eligible WAV files has a
separate UI message. Filename eligibility does not imply supported WAV contents.
Selection joins the confirmed directory and filename into a full SD-relative
resource, enforcing the existing 63-byte limit before staging. Content validation,
replacement confirmation and transactional definition installation are unchanged.
Legacy WAVLIST v1 remains available to old hosts; new hosts require WAVBROWSECAP
for directory navigation. BTM storage and saved path semantics are unchanged.


### Sample Browser metadata listing (temporary protocol v3)

`BTINS1 WAVBROWSECAP 2` advertises `BTSTORE1 WAVOPEN 3` with the same directory,
request identity, FAT cursor and fallback rules as v2. Replies use version 3.
Current BTX keeps Sample Browser startup policy on the host: exact listings of
`/Samples`, then `/BroTracker`, then `/`, advancing only on missing (result 1).
It sends `fallback=0`, accepts empty successful pages, and publishes the initial
successful page directly. Other errors are surfaced; explicit navigation never
uses this startup chain. The legacy firmware parent-fallback flag remains available
for older clients.
Each WAV `WAVITEM` is followed by `BTSTORE1 WAVMETA 3 request page_index status
format channels bits sample_rate`. `status` is the existing `WavBufferStatus`
ordinal from the playback validator; other fields are the actual metadata read
before success/rejection. The host requires one matching metadata record per WAV
before accepting the page. Unsupported and invalid WAVs stay in the list. All
case variants of `.wav` are listed; unrelated files are omitted. Directory entries
and WAV names can contain up to 255 filename bytes. Selecting a supported WAV
still enforces the existing filename and 63-byte resource-path validation.

Current variable-rate firmware fills batches of at most eight entries, scanning
at most 64 directory entries per batch. Directory access and WAV inspection are
cooperative: each foreground turn performs at most one operation/bounded read.
The legacy synchronous adapter still stops after one WAV. BTX publishes each
correlated batch immediately in scan order, without a full-list sort; later batches
append while preserving the cursor and scroll. The footer counts only this
directory's WAV entries (`NN samples read`), including unsupported WAVs, alongside
metadata/errors. Leaving or changing folders invalidates older request replies.
It uses the existing bounded header/chunk validator under the shared SD read lease,
never reading PCM for browser metadata. Highlight changes use the listing's cached
metadata and perform no SD I/O. Missing/read-failed WAVs receive a rejected result;
folder failures retain the previous confirmed directory/list. Only validated
success can stage a selection; definition commit still prepares again. The same
single footer line shows metadata, the approved rejection reason, or an empty/
navigation status. Legacy v1/v2 requests and replies remain supported by firmware;
new metadata-aware hosts require WAVBROWSECAP 2. BTM storage is unchanged.


## Bounded sample paths and BTM version 2

Current path limits, shared resource ownership and the negotiated protocol are
specified in [SAMPLE_PATH_STORAGE.md](SAMPLE_PATH_STORAGE.md). BTPATH1 CAP 1
advertises the 255-byte path limit and 8192-byte string arena. WAVOPEN/WAVDIR and
metadata/listing replies use version 4; GET/STATE facts use version 3;
DEFINE/RELINK/REPLACE/EDIT and audition PLAY use version 2 for encoded path tokens.
Legacy versions retain their original 63-byte, whitespace-free tokens.

The session magic remains `BTM1`; byte 4 is **2** for this legacy version. Header size remains 24,
with embedded Pattern byte count at offset 8, definition count at offset 12,
unique path count at offset 16 and the existing whole-file CRC at offset 20.
The embedded BTSS record follows the header. Each definition uses three bytes:
Type and a little-endian uint16 path-table index (zero for non-Sample, otherwise
one-based). The unique path table follows: little-endian uint16 byte length,
full ASCII SD-relative path bytes, then NUL. Identical paths are written once.
The same eight view/mute/reserved bytes terminate the file. No host resource ID,
address, streaming handle or request identity is persisted. The bounded serializer
capacity is 10279 bytes; the path strings themselves cannot exceed the 8192-byte
arena budget. Restore validates the complete record before changing live state.
Resource pressure returns `resource-capacity` and preserves the current state.

BTM version 1 (fixed 65-byte definition records), BTWS v1/v2 and single BTSS reads
remain supported. Candidate/previous atomic save and recovery rules are unchanged.
There is no separate implemented instrument-file browser/format to migrate; saved
instrument definitions in existing sessions retain their slot numbers and paths.

## BTM version 3 MIDI channels

BTM1 version 3 retains the version 2 header, three-byte definition records,
path table, trailer and checksum. For MIDI records (Type 2), the uint16
previously reserved for a zero path index contains the channel, 1–16.
Sample and Synth records retain their existing interpretation.

BTM1 v1/v2 records contained Type and a path or path index. BTWS/BTSS held
only Pattern/session state and reconstructed development definitions. None
encoded the MIDI output channel, which came from a separate terminal setting.
All of these legacy MIDI definitions migrate to channel 12, the prior built-in
default. Saved custom terminal channels cannot be recovered from those files.
The next normal save writes v3. Future Tune and Project formats must preserve
the same per-instrument channel.

## BTM version 4 working-session lineage

BTM1 v4 keeps the v3 layout and appends a CRC-covered 32-character lowercase
hex lineage after the eight-byte view/mute trailer. Other session versions
remain readable. An empty legacy lineage is established once in RAM, using
the boot entropy when available. A capable BTX can send
`BTSESSION1 CLAIM 1 <lineage>` if the board advertises an empty identity.
Teensy accepts only the first valid proposal for the current working session.
Claims do not trigger SD writes. The normal session writer marks the identity
persisted after promoting the verified candidate to canonical storage.

`BTSESSION1 LINEAGE 1 <persisted> <lineage|->` follows transport STATUS and
HELLO and replies to CLAIM. The flag is 0 until canonical promotion or when
no ID is available. Validated boot recovery restores the saved identity.
Autosave, explicit SAVE and ordinary Pattern Load preserve it. Missing or
rejected session content starts without a saved lineage. No project/tune
lifecycle is implemented. The terminal uses the persisted flag to select
its waveform namespace (see [Instrument Foundation](INSTRUMENT_FOUNDATION.md#persistent-terminal-waveform-cache)).

## BTM versions 5 and 6 Sample tuning

A session containing a Sample instrument uses v5 without lineage or v6 with
lineage. Definition records grow from three to five bytes. The two appended
bytes are the Sample Root Note (raw 24–127) and Fine Tune (0–99 cents). Non-Sample
records have zero in both bytes. The existing path table, trailer, MIDI channel
and CRC rules apply. Versions 1–4 and legacy BTWS/BTSS restore Sample tuning to
C-3 and 00 because those formats lack tuning fields. A zero Root Note byte
in a tuning record resolves to C-3 and retains the stored Fine Tune.

### Native BTX BTT LOAD integration (2026-12-01)

The existing Pattern Load/Save screen keeps STOP acknowledgement and the durable
session checkpoint on entry. `BTBTT1 LOADCAP 1` plus binary current-download
capability enables `.btt`/`.BTT` names in the existing development directory through
`BTSTORE1 LIST 2 <request> <offset>`; version 1 behavior remains unchanged. Names
retain the existing 24-character stem limit; pages scan at most 64 directory
records. Listing does not imply BTT validity or resource admission.

`BTBTT1 LOAD 0 <path>` selects the first supported PATT in directory-table order
(geometry supported, no selected-pattern FX), probing one candidate per foreground
turn with existing storage. Resource admission may still reject that pattern;
there is no automatic resource search. Positive stable IDs keep their existing
explicit-selection behavior. The host waits for actual Complete/ok, then negotiates
the reviewed binary link. `BTBTT1 MAP 1 <offset>` returns generation, selected
stable pattern ID, offset and up to eight stable instrument IDs (zero terminates),
using framed TEXT. All later existing commands/replies use that sole framed owner.
There is no ASCII fallback after failed negotiation and no mutation replay.

The current endpoint downloads sequential bounded chunks into at most 1 MiB host
RAM. Boot/operation identity, generation, length, raw CRC, embedded CRC and full BTT
validation must pass. Selected-pattern readback must also match geometry, BPM and
stable instrument mapping before transactional `BttWorkingTune` adoption. All
patterns/order, three FX lanes, instrument settings/paths and opaque sections stay
in that complete model. Existing selected-pattern note/assignment/OFF edits and BPM
update it before acknowledged device publication. Rejected playback edits remain
unsaved in RAM; BPM differences are explicit. Original SD destination is retained
separately. This dated adoption-only stage did not include native named Save;
the [current Tune Save / Save As workflow](#current-tune-save--save-as-workflow)
now saves the complete frozen host document. Session checkpoints and named-file
success remain separate.

The transient received candidate is released after adoption/failure/cancellation.
There are no new disk candidates, cache paths or temporary files on Windows or
ArkOS, so transfer storage is independent of working directory or installed-folder
writability. Existing unrelated log/waveform caches are unchanged. Corruption,
allocation failure, cancellation and disconnect preserve the previous model/draft.
After a submitted LOAD, uncertain host failure exposes device/host mismatch and
blocks old-draft publication. Explicit confirmed LOAD can reconcile it; reconnect
never automatically replaces a retained dirty model. Legacy capability behavior
continues without automatic binary entry.

No device pattern bank or buffer was added. Existing accepted edit/session and
realtime copies still have active users; this integration reclaims zero Teensy
RAM. Their removal during the remaining BTX ownership migration is still required.
Evidence and physical qualification limits: `build/btx-btt-load/REPORT.md`.

### Retained current-BTT context (2026-12-02)

`BTBTT1 CONTEXTCAP 1` adds the exact read-only query `BTBTT1 CONTEXT 1`.
Reply: `BTBTT1 CONTEXT 1 <generation> <selected-pattern-id> <destination-token>`.
Both integers are positive uint32. Destination is the existing @hex encoded path
(maximum 255 decoded bytes), or `-` for unknown. Unretained/busy state rejects with
`BTBTT1 ERROR context-not-settled`. It neither snapshots nor mutates the document.
It remains an allowed query under the existing retained/export safety policy.

The host pairs this context with generation-checked MAP, validated binary current
bytes and selected working readback, then checks the exact context again before
adoption. A final revision/selection/destination change permits at most two retries;
other ambiguity fails closed. See [reconnect contract](RECONNECT_CONTINUITY.md#complete-retained-btt-context-recovery-2026-12-02).

### Shared general browser (2026-12-07)

`BTSTORE1 BROWSECAP 1` advertises `BTSTORE1 WAVOPEN 9`. Version 9 reuses the
existing encoded directory token, correlated request identity, FAT cursor, missing/
error rules and bounded progressive listing job. It lists directories and regular
file names without WAV filtering or inspection. Replies retain the versioned
WAVDIR/WAVINFO/WAVITEM/WAVEND/WAVERROR envelopes; version 9 sends no WAVMETA.
One existing page buffer and cooperative SD job serve both callers; audio timing,
refill priority and path bounds are unchanged. Older hosts retain versions 2–8.
Older firmware leaves the general browser unavailable rather than substituting a
second flat browser. Sample audition and metadata validation remain Sample-only.

The general Load / Save screen uses existing BTT load and development Pattern
load/save semantics. BTT load now accepts the browser's validated SD-relative path,
not only a filename below `/BroTracker/development`. Browser callers explicitly
identify SD-relative paths: root `song.btt` stays at root. Legacy bare-filename
callers still resolve `song.btt` below `/BroTracker/development`. Named `.btp`/`.btdev` saves still use
that development directory and the existing 24-character stem and atomic writer.
Save As retains the acknowledged source until successful confirmation. No project
format, New Tune lifecycle or BTT upload/save operation is introduced. See
[controls and current limitations](BTX_CONTROLS.md#load--save).

### Shared browser admission and New Tune (2026-12-12)

The retained-BTT serial policy now parses WAVOPEN versions 2–9 using the same
strict grammar as the storage dispatcher. Browsing reaches the existing shared
cooperative job while a settled tune is retained. Busy, recovery and export
rejections return correlated `BTSTORE1 WAVERROR <version> <request> 4`, rather
than an uncorrelated BTT error that leaves BTX waiting for a directory envelope.
Read-only browsing can pause the cooperative private-backing sweep after a
checkpoint, rather than racing that cleanup and failing the first browser page.
Actual musical transactions, exports and recovery still reject with Busy.
Read/metadata work still yields to refill priority; no polling or fabricated
entries were introduced. SD1 is the built-in Teensy 4.1 SDIO slot. SD2 identifies
the Audio Shield SPI slot only; its backend/mounting/routing is a separate change.
Display identities never appear in the existing single-card filesystem protocol.
References: [Teensy 4.1](https://www.pjrc.com/store/teensy41.html),
[Audio Shield](https://www.pjrc.com/store/teensy3_audio.html),
[SdFat SDIO/SPI discussion](https://github.com/greiman/SdFat/issues/265).

`BTBTT1 NEWCAP 1` advertises `BTBTT1 NEW 1 <rows> <32-lowercase-hex-identity>`.
Rows are fixed at 32. BTX uses a fresh
nonzero tune identity. This is a whole-tune replacement, separate from legacy
`BTSTORE1 NEW` (a blank runtime pattern). It never loads a placeholder filename.
The BTT codec emits a complete unnamed document: required TUNE fields, no INST
sections, one sparse empty PATT with stable ID 1, an ORDR entry for that pattern,
next instrument ID 1 and next pattern ID 2. Tempo uses the authoritative default.
The existing required UTF-8 name field can have zero bytes for an unnamed tune;
missing name fields remain invalid. Session destinations may likewise be empty
for an unsaved tune. No alternate tune/session encoding was added.

Firmware first checkpoints the complete previous authority. The ordinary immutable
backing, validation, admission and stopped audio-owner ACK path applies the new
tune. Only afterward does the existing BTSC canonical/candidate/previous transaction
persist it, with an empty destination, reset view and new lineage. The ordinary
BTT completion response is withheld until this checkpoint succeeds. Pre-ACK staging
failure retains the old runtime tune and durable session. A post-ACK checkpoint
failure explicitly reports `new-tune-session-save-failed`: RAM may contain the new
tune while the prior durable authority/recovery evidence remains; BTX retains its
old draft and blocks stale publication until explicit reconciliation. New Tune
is never replayed automatically. Saved source BTT files are not changed.

New Tune is now implemented; broader arrangement editing, instrument-definition
editing in retained BTTs, arbitrary-directory legacy Pattern import and the existing
Project/Save As work remain outside this change. Physical/listening acceptance
remains with the owner; software and device evidence are reported separately.


### Pattern suffixes and general-browser filters (2026-12-13)

`.btp` is the normal extension for newly named Pattern saves; `.btdev` remains
accepted for development and legacy loads/saves. Both suffixes match ASCII
case-insensitively and use the exact same version-1 BTDP bytes and validators.
This adds no format, migration, directory or conversion. Explicit filenames keep
their original suffix/case through path construction and protocol result labels;
BTX correlates the exact requested name before acknowledging success. Unsuffixed
legacy startup selectors still append `.btdev`; numbered provisioning fixtures
keep their existing paths. Save Pattern accepts a stem and appends `.btp`.

Both suffixes remain restricted to `/BroTracker/development`, with the existing
24-character stem rules and exclusive candidate/previous atomic replacement.
Only acknowledged successful saves change the accepted destination. Failure,
rollback, candidate recovery and backup-retained semantics are unchanged. Existing
files are not renamed. A same-stem `.btp` and `.btdev` are separate destinations.

General browsing uses the existing progressive all-file protocol. BTX filters
its existing retained entries by caller configuration: Tune `.btt`, Pattern
`.btp`/`.btdev`, future Project `.btx`; directories and parent always remain.
Show all files is an unchecked-by-default UI option, not a validation override.
Toggling only republishes the visible names; it neither restarts enumeration nor
adds firmware-side persistent browser buffers. Instrument browsing is unchanged.


Naming decision follow-up: `.btproj` is now the reserved Project designation and
extension, replacing the former BTP project designation and proposed `.btx`
Project extension. The `.btx` filter recorded above is still the current
implementation; it must be changed to `.btproj` in a separate code task. Project
actions remain disabled. This documentation update changes no browser code.
