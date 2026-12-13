# BroTracker UI screen map and implementation direction

## Status and sources

This is a documentation-only proposal, not authorization to implement screens or
change runtime behavior. Screen responsibilities below are proposed unless
explicitly identified as implemented behavior or an established decision. A named
screen, field or action is not evidence that its backend exists.

Read together with [UI/UX Architecture](UI_UX_ARCHITECTURE.md),
[Architecture Decisions](ARCHITECTURE_DECISIONS.md), [TODO List](TODO_LIST.md),
[File Formats](FILE_FORMATS.md), [MIDI Support](MIDI_SUPPORT.md),
[Core Architecture](CORE_ARCHITECTURE.md), [Sample Format](SAMPLE_FORMAT.md) and
[Effect Event Architecture](EFFECT_EVENT_ARCHITECTURE.md). The TODO records
implementation and validation separately; this map does not upgrade either.

Implemented [live tempo control](LIVE_TEMPO_CONTROL.md) uses the existing PAT
header and transport: integer hundredths, one-decimal applied display, bounded
keypad/R1 input and internal published/working pattern-plus-tempo synchronization.
User-facing Publish/Restore shortcuts are retired; Pattern Load/Save is the current
manual file workflow. STOP/START and reconnect retain applied tempo. This
adds no settings/project screen or persistence UI; proposed screens below remain
proposals.

Implemented foundations include the shared bitmap pattern renderer, note/instrument
editing, independent edit and reported playback positions, transport coordination,
volatile working-pattern preview and separate published-pattern readback. Bounded
storage/transfer supports 64 rows; the current fixture defaults to 32 active rows
and the display shows 32. Gain primitives, player integration and capability-gated
gain coordination exist; this does not establish a finished Mixer screen or
hardware validation. Sample loading/playback exists for a constrained subset,
not a general sample browser, instrument authoring system or project persistence UI.

Established decisions retained here include eight initial channels; four rows per
quarter note (D0029/D0056); channel mute as pattern-event suppression (D0036);
Sample/MIDI/Synth instrument boundaries (D0042); independent sample rate,
reference pitch and loop tempo (D0055); paused current-row replay (D0054); and
configuration, logging and sparse-preview semantics (D0057–D0059).

Instrument selector cancellation: Windows **Escape** / handheld **unmodified B**
returns to Pattern without assignment and restores the captured source cursor.
Cancellation remains available while disconnected or held for reconnect recovery;
retained musical work is preserved. Then enter recovery explicitly from Pattern
(Ctrl+Left / Select+Left), review and confirm or cancel using the existing recovery
menu. Cancellation never recovers work automatically or starts playback.
Ctrl+Down / Select+Down confirms assignment and remains blocked when unsafe.
Modified B keeps its existing STOP combinations; Enter remains STOP.
Closing BTX does not confirm assignment.


## Shared interaction and navigation

- PAT remains the primary workspace. The agreed planned directions are Left to
  one Load screen for opening a module, project or tune; Up directly to one Instrument; and Right to Project Settings.
  Down to Master Mix is the current proposal, but that assignment remains open.
  Left currently implements Pattern Load/Save for compatible .btdev files, not
  general module/project/tune loading. Up implements the Instrument foundation via
  Ctrl+Up / Select+D-pad Up; Right/Down remain future routes.
- Retain Pattern's contextual right-side panel. Remove only its planned INS/MIX/OPT
  quick-access menu; reuse the space freed within the panel for future content,
  with both that content and its layout undecided.
- Other screens may be contextual sub-screens or reached through menus. Their exact
  placement, input bindings and user guide remain for later design.
- Drill down from the selected object: PAT event to Event Detail; instrument
  field to INS/Instrument Editor; sample resource to Browser/Editor. Back restores
  the caller's cursor, selection, page and scroll context. Editors support abstract
  Previous Item / Next Item actions within the relevant collection.
- Use abstract Navigate, Select, Edit, Confirm, Back, Preview and Import actions.
  Current Left/Right and implemented Up bindings are distinguished in
  [BTX Controls](BTX_CONTROLS.md#instrument). Other bindings remain
  undecided. LOAD/SAVE entry reuses automatic STOP/acknowledged IDLE and successful
  session persistence. Current live Instrument entry uses a RAM visit without STOP
  or entry-time save; future MIX allows playback to continue. Return preserves
  view context without automatic resume.
- Keep view/navigation state separate from musical/project state. Merely opening
  a page, selecting a tab or browsing a directory must not change musical data.
  Explicit instrument selection and cell assignment must remain distinguishable.
- Propose consistent compact project name/dirty status, transport state, BPM,
  connection/capability status and contextual action hints across screens. Show
  authoritative state, including unavailable/stale/disconnected information;
  never simulate device playback timing on the UI host.
- Retain the same 640x480 logical framebuffer on handheld and desktop, bitmap
  typography, pixel-aligned geometry and integer scaling. No oscilloscope is
  required for basic playback or editing. Four rows per quarter note stay fixed;
  no configurable LPB is introduced.
- Hide unavailable operations or disable them with a concise reason. A visible
  value may be informational without being editable. Controls require supported
  commands, validation and acknowledged results before becoming actionable.

### Shared text entry (proposal)

Use one text-entry design for Tune Name, the Save As filename and future
instrument names. This is documentation only; implementing text entry is a
separate task and does not block the host-only BTT validator.

Choose the initial presentation from the input that activates the field:
physical-keyboard activation starts normal text editing; controller activation
opens an on-screen keyboard overlay. Support normal physical-keyboard text input
on both desktop and handheld hosts, including while the overlay is open. Do not
infer input mode solely from the host platform or from an earlier unrelated input.

Edit a draft text value while retaining the original value. The overlay uses the
existing orange focus frame to identify the selected character key or action.
Character-key focus is separate from the text's insertion position: moving the
frame must not move the insertion position or change the draft. Character
activation and physical typing insert at that position; Backspace removes the
preceding character. Exact insertion-position navigation remains to be designed.

The accepted initial on-screen keyboard has no diacritics. Provide A–Z and a–z through an
`ABC/abc` toggle, digits `0–9`, a `Space` key, and these symbols:

```text
- _ . ( ) ! & + = @ # $ %
```

Provide explicit `Backspace`, `OK` and `Cancel` actions alongside the character
keys. The accepted controller bindings are:

| Input | Accepted action |
| --- | --- |
| D-pad | Move the orange focus frame between keys/actions |
| A | Activate the selected character key, case toggle or action |
| Y | Quick Backspace |
| B | Cancel the entire edit and leave the original value unchanged |

Only explicit `OK` commits the draft after field-specific validation. `Cancel`
has the same whole-edit rollback behavior as B; it does not merely close the
keyboard while retaining changes. Physical typing remains available without
requiring a switch away from the overlay. Invalid input keeps the draft editable
and reports the reason. Committing a field edit is distinct from durably saving
the tune or file.

Keep the tune title separate from the filesystem filename. Save As may derive
an editable filename from the title, but editing or validating that filename
does not silently rename the tune. Validate the filename explicitly against
storage rules before saving, with automatic `.btt` extension handling that
avoids duplicate extensions. A title valid as tune text need not be a valid
filename; do not silently sanitize it into an unreviewed save destination.

The initial on-screen character repertoire and controller bindings above are
accepted design. Physical-keyboard character acceptance, per-field length limits,
exact overlay layout, insertion-position controls and filename/suffix edge cases
remain open design details. This design does not expand the current backend's
filename or path support; text entry is not yet implemented.

## Screen responsibilities

### 1. PAT — Pattern

Primary workspace: eight visible channels with note/instrument columns, beat
highlighting, distinct edit cursor and playback position. Preserve editing during
playback, existing Start/Stop/Pause/Continue semantics and automatic volatile
preview versus explicit publication. Navigation must not retarget queued edits.
The contextual right-side panel remains part of the planned Pattern layout;
removing the INS/MIX/OPT menu does not remove that panel. Its freed menu space is
reserved for future content without deciding what it contains or how it is laid out.

Paging must distinguish stored length, visible page and playback position.
The existing proposal is two 32-row pages for 64 rows, controlled by the edit
cursor, with off-page playback position visible rather than automatic playback
page flips. Paging controls/policy remain pending, not implemented by this map.
Highlight each quarter-note start every four rows regardless of row-number mode.
The shared renderer now extends this foreground treatment across all eight channels:
white beat notes, dimmer ordinary notes, purple instrument levels and independently
dimmed empty fields. Existing selection/playback/edit priorities remain intact;
no new background bands. See [palette and priorities](UI_UX_ARCHITECTURE.md).
Implemented 2026-10-22; actual Windows BTX changes visually approved by the user.
Handheld visual approval remains pending.

### 2. Event Detail

Use the existing contextual right-side panel concept for common selected-event
edits: note, instrument and supported volume, pan and event parameters. Plan three
FX layers with descriptive effect names, values, valid ranges and contextual help,
including absolute/relative meaning, scope and engine support. Three slots are an
established design direction, not three implemented effect engines or a finalized
event encoding. Preserve Layer 1 import-mapping conventions without restricting
native Layer 1 to volume.

Complex parameters may open expanded editors; ordinary cell edits must not require
full-screen navigation. While editing during playback, retain explicit selected
event context rather than silently editing the advancing playhead's event. Any
optional playback-follow inspection needs a clearly identified target and a
resolved focus policy; see the contradictions below.

### 3. Instrument foundation

Pattern opens the Instrument editor directly. The editor uses the full 640?480
canvas, with edge-to-edge one-pixel frames, the selected slot and its existing
change marker, editable Type, and Save availability in the top group.
Keep retains live changes and confirms assignment as appropriate; Cancel restores
the visit baseline. Sample Name shows the acknowledged WAV filename. Description
is blank because BTX has no embedded WAV title metadata. For Sample, a full-width resource section shows the assigned
WAV path, any staged path, and Load WAV to open Sample Browser. The browser
supports validated WAV selection and explicit audition. MIDI and Sine Synth share
the slot, Type and status layout. On capable firmware, MIDI Channel is editable
and saved per instrument. Preparation, rollback and errors
appear in the middle frame. Sample uses the largest, lower frame for the
[acknowledged Sample waveform](INSTRUMENT_FOUNDATION.md#sample-waveform).
FIT fills progressively, with validated reuse through the
[persistent cache](INSTRUMENT_FOUNDATION.md#persistent-terminal-waveform-cache).
MIDI and Sine Synth leave that frame empty.

The bottom line gives the focused action and the platform's keep/rollback
bindings. The OPT/INS/MIX sidebar stays on Pattern. The Instrument editor
shows the current working fields and omits unimplemented parameters.
See [current controls](BTX_CONTROLS.md#instrument) for entry, focus and return.

### 4. Future Instrument editing

Common identity and navigation: number, name, type, availability, usage, Back and
Previous/Next instrument. Type-specific pages expose supported capabilities:

| Type | Proposed useful controls | Staged capabilities / limits |
| --- | --- | --- |
| Sample | Resource, gain, reference note, fine tuning, playback start/end range | Loops, envelopes, slicing and tempo matching later; expose each only when supported. |
| MIDI | Port/channel, bank/program and device notes | Supported CC mapping and external state capture/restore later; validate device capabilities and route availability. |
| Synth (Native) | Planned three oscillators with waveforms, tuning/detune and levels; envelope/filter pages | Exact synthesis limits and parameters pending; modulation later. No complete synth engine/editor is claimed. |

For samples, display source sample rate independently of reference pitch and
optional original BPM. Preserve explicit tuning metadata; fallback reference is
internal note 60 (Yamaha C-3), zero fine correction, not a measured root-note claim.
Do not infer BPM from duration without a known musical beat count. Tempo matching
requires explicit enablement and defined interaction with pitch transposition.
The current PCM16 mono 44100 Hz baseline does not imply other rates or tuning
metadata integration already work.

MIDI state transfer is capability-dependent, normally before playback; large
device-state transfers do not belong in the realtime event path. SysEx and
MIDI-CI/device-state mechanisms remain future work as documented in MIDI Support.
The [minimal sine Synth foundation](SYNTH_FOUNDATION.md) now replaces the development
beeper: one sine, fixed one-shot envelope and eight monophonic channel voices.
This is not completion of the planned three-oscillator Synth or its editor.
Instrument 02 USB MIDI is implemented (see MIDI Foundation); its instrument editor
remains planned. Modular Synth2 is separate future work.

Optional instrument modules use this same navigation/capability model. Unsupported
types/resources must be reported honestly. D0042's subsystem boundary does not
imply an existing dynamic runtime plugin loader; binary loading/ABI/memory details
remain unresolved in D0043/D0051.

### 5. Sample Browser

Directory navigation, filename/format, sample rate, channels, duration where
validated, availability and explicit Preview / Import operations. Browsing alone
must neither replace the current instrument nor modify the project. Preview is
an explicit audition with a stop/cancel path; import requires explicit destination
and resource validation before assignment.

Show estimated resource/memory implications and storage needs, distinguishing
known measurements from unknown costs. Unsupported, malformed or too-large files
need actionable reasons; do not advertise arbitrary WAV support, guaranteed
streaming or PSRAM. Import conversion and resource ownership remain prerequisites.

### 6. Sample Editor

Waveform with playback start/end and, when supported, loop boundaries and region
audition. Begin with nondestructive playback parameters referencing the source;
displaying boundaries must not imply loop playback is already implemented.
Destructive processing and slicing are later proposals requiring undo, shared
sample/data ownership, copy behavior and durable-save design. Slices belong to
the instrument layer, per Sample Format.

### 7. Master Mix

Down from Pattern to Master Mix is proposed, not a settled assignment or
implemented route. Eight channel levels and master information remain its scope.
First expose existing gain semantics
through validated capability-aware controls/readback; add pan, meters or master
gain only as supported. Report applied versus pending gain state accurately.

Channel gain/audio silencing differs from BroTracker channel mute: zero gain
silences an audio contribution, whereas channel mute suppresses pattern-generated
note, instrument, FX and other events while playback advances. Supported manual
input can still play/control the selected global instrument. Do not claim the
entire designed mute/manual-input path is implemented merely because gains exist.

MIDI event activity is an event indicator, never measured external audio level.
External audio meters require an actual audio measurement path. Meter snapshots
must be bounded and optional, with stale/unavailable states; metering must not
make UI host refresh or communication responsible for realtime audio timing.

### 8. Song / Arrangement

Proposal pending sequencing and data-model decisions: an ordered sequence of whole
patterns, showing pattern names, stored lengths, repetition and song position.
Repeated entries may refer to the same pattern; order-entry identity differs from
pattern identity. Repetition representation and editing semantics remain pending.
Do not establish per-channel chain/phrase hierarchies or independent channel song
advancement. Existing single-pattern looping remains the implemented baseline.

D0056's future Break/Jump direction completes the current row before moving to
order-entry targets. Conflicts, invalid targets, sequence end, note continuation,
deferred OFF and paused replay interactions must be resolved before sequencing UI
can promise those actions. Arrangement does not redefine stored pattern length.

### 9. Project Settings

Established persistence scope: New Project means **New Tune**, replacing the one
current session on Teensy SD. It must preserve complete working music and portable
UI (screen, cursor, focus, selection, scroll/page, waveform zoom/range and return
context) independently of BTT Save. Current BTM has only one pattern/definition
table and four view bytes; BTSC now retains complete accepted BTT music plus the
same limited view through explicit stopped session SAVE and boot. Ordinary working
overlays and broader UI persistence remain missing. Different
terminals must recover from the same Teensy/SD without previous-host files. Clamp
logical coordinates and fall back from unsupported screens; optional presentation
must not prevent musical recovery. No undo persistence or automatic playback resume.

BTX owns the complete working tune, editing, order planning and session musical/
portable UI composition (approved 2026-11-29), superseding full Teensy editor
ownership. Teensy owns realtime playback and checked storage; BTT and exactly one
current session remain on its SD. Host RAM/cache is not durable, and unsent or
uncheckpointed edits are unsaved. Reconnect reconciliation remains open; no cache
overwrite or automatic START/CONTINUE. Current implementation restores SD music
stopped; attaching to a powered device discovers live state, retaining reconnect
holds. BTT on Teensy SD contains tune settings, definitions/references/parameters,
all patterns/order/three FX lanes, without UI or undo. LOAD/SAVE entry retains the
confirmed-IDLE shortcut; otherwise wait for acknowledged STOP. Readiness, settled
edits and successful SD session SAVE precede activation. Failed/uncertain replacement
preserves prior recoverable work. Project folders, sample collection/copies and
project cache packaging remain deferred. See [ownership and proposals](FILE_FORMATS.md#teensy-sd-current-session-ownership-contract-2026-11-28).

The planned Right destination from Pattern is Project Settings. Propose New /
Load / Save / Save As, project name, BPM, description, pattern management and
missing-resource recovery. Load opens the single shared Load screen for modules,
projects or tunes, rather than a separate project loader. Follow the established
responsibilities:

- BTT: lightweight tune/instrument definitions with external sample references;
  retain missing instrument definitions/parameters and mark samples **not located**.
- BTP / `.btp`: standalone BroTracker Pattern; `.btdev` remains a supported
  development/legacy Pattern file.
- `.btproj` (reserved): project directory containing its BTT, collected samples
  and rebuildable waveform cache; renaming coordinates the project name and
  associated directory. Precise representation remains to be specified; the
  designation defines no manifest, codec, directory suffix or packaging layout.
- BTX: terminal/UI host name.
- BTM: future ZIP container of a complete project for transfer/backup/distribution, not another
  playback representation. Packaging is later work, not currently available Save.

Distinguish local draft/live working state, volatile device-applied preview,
published pattern baseline and durable SD save. Publication/readback success does
not mean saved to SD; dirty-versus-published and unsaved-project indicators must
be separately defined. Show pending/rejected/uncertain operations explicitly.

Before New/Load, replacement, deletion, resizing or overwrite, propose confirmation
that identifies affected data and offers cancel plus save/recovery where supported.
Failed/cancelled load or save must preserve a recoverable current project; success
must be reported only after durable completion. Missing-sample relinking must
validate compatibility before replacing a resource. Save transactions, recovery
and SD read/write exclusivity (D0046) are backend prerequisites; persistent session
undo is deferred. These are not implemented
guarantees supplied by these screen names.

### 10. OPT — Settings

Keep Program/Interface settings separate from Project settings/operations.
Project Settings is the planned Right destination from Pattern; access to program
settings through a menu or contextual sub-screen remains undecided. Program
settings include display notation, row
numbering, controls, audio selection, MIDI/sync, logging and connection/capability
status. Project-specific BPM, metadata and patterns belong to Project. A default
for newly created patterns must not resize existing patterns.

Preserve current validated INI semantics, precedence, built-ins, startup loading,
safe-config recovery and logging behavior. Normal startup does not automatically
rewrite configuration. Future settings UI must use the same validation and policy,
with explicit apply/save and restart-required feedback where applicable, rather
than inventing a competing settings system. Unsupported settings stay unavailable.

Preserve the mutually exclusive audio-module model. Current production
`[audio] output=bridge/pt8211/audio_shield` selection requests the Teensy route, not a host
playback-device selector; preserve documented defaults, negotiation and restart
requirements in [Teensy Audio Architecture](TEENSY_AUDIO_ARCHITECTURE.md).
MIDI/sync controls must reflect supported roles and capabilities without moving
timing authority to the host or claiming all planned MIDI backends exist.

### 11. Export

Future WAV mix export first; stems and portable BTM packaging later. No export or
offline rendering support is claimed. Define source snapshot, render range,
tail handling, destination and external-MIDI limitations before exposing Export.
MIDI events alone cannot render an external instrument's audio into a WAV.

Propose progress, cancellation and actionable failure reporting, with partial
output cleanup/recovery and no false success. Export requires a render/storage
workflow that respects realtime operation and SD ownership; cancellation semantics
must be designed before offering a Cancel control.

### 12. Help / Status

Contextual parameter/action help, versions, capabilities, connection and resource
status. Explain supported ranges and unavailable actions near the selection.
Normal music screens expose concise actionable status, not automated diagnostic
control panels. Detailed diagnostics remain a separate offline workflow; this
proposal neither changes the paused bridge-pop investigation nor its validation status.

## Incremental implementation direction

Direct Instrument editing, Keep/Cancel, per-instrument MIDI Channel, Sample
Browser and progressive, persistent FIT visualization are implemented. Sample
parameter editing, waveform zoom, loops/slices and Synth controls remain future
work. The table records the broader implementation direction. Controls become
actionable as their backend support is established.

| Stage | User benefit | Minimum useful scope | Backend prerequisites and dependencies |
| --- | --- | --- | --- |
| 1. Direct Instrument foundation | Reach instruments directly and return without losing editing context. | Implemented direct routing, previous/next, capability-gated editing and Keep/Cancel with return context. | Separate view state from musical state; bounded authoritative binding identity and capability discovery; define selection versus assignment. Preserve existing editing/transport/preview contracts. |
| 2. Sample browser and minimal sample instrument editor | Choose and audition usable sounds deliberately. | Implemented validated file browsing, explicit audition, WAV assignment and FIT display. Playback parameters remain future work. | Stage 1; bounded file inspection/loading, audition ownership, instrument-resource binding, memory/storage validation and supported parameter command/readback. Gain, tuning and ranges need backend support before controls. |
| 3. Project persistence and missing-sample recovery | Save work durably and recover unresolved resources. | Versioned BTT/Project (`.btproj` reserved) subset, New/Load/Save/Save As, metadata, dirty visibility and validated relinking. | Stages 1–2 resource/identity model; serialization design (binary layout is not yet fixed), resource copying/path policy, atomic/recoverable writes, SD exclusivity and explicit working/published/saved semantics. |
| 4. Mixer controls over existing gains, then additional supported functionality | Balance channels without confusing audio level and sequencing mute. | Eight supported gain controls with authoritative readback, master information and pending/error status. | Gain-capable player/protocol path and host coordination; capability gating and ownership/application semantics. Later pan/meters/master gain require their own DSP/telemetry support; tracker mute requires its separate event-suppression path. Coordinate persistence with stage 3. |
| 5. Multiple patterns and song arrangement | Build complete songs from reusable patterns. | Pattern management and proposed whole-pattern order list with names, lengths, repeats and position. | Stage 3 project model extended to multiple patterns/order entries; stage 1 navigation/paging; D0056 transition, repeat/end, flow-FX conflict, continuation/OFF and undo decisions. Existing bounded capacity alone is insufficient. |
| 6. FX detail, MIDI instrument and Native Synth editing | Shape events and author additional instrument types through one model. | Common contextual FX editing plus future MIDI route/program and Synth oscillator/envelope/filter parameters. Per-instrument MIDI Channel already works. | Stages 1–3 identity/persistence/capabilities; finalized event semantics, three-layer representation and engine mappings; MIDI scheduler/backend support; actual synth DSP and bounded parameter updates. Flow FX additionally depend on stage 5. Basic selected-event panel work may precede full FX support. |
| 7. Advanced sample editing and export | Refine resources and produce shareable audio/projects. | Supported waveform regions/loops first, WAV mix export first; destructive editing, slicing, stems and BTM later. | Stages 2–3 resource ownership/persistence; undo and copy semantics, loop/DSP support, render snapshot/range/tail policy, storage scheduling, cancellation and failure recovery. Stage 5 is needed for whole-song rendering; external MIDI audio capture is separate. |

## Contradictions and remaining design questions

- Older UI/UX Playback/Edit and effect-detail passages imply a stopped-only editor
  and a playback-following panel. Current live editing and independent cursors
  require an explicit focus/inspection policy. How should optional playback follow
  coexist with a pinned selected-event editor without changing its target?
- UI/UX Beat Highlighting uses LPB terminology; D0029/D0056 fix four rows per
  quarter note. Treat that older example as fixed-grid illustration, not a setting.
  Older centered-scroll descriptions also conflict with the current fixed view
  and pending paging comparison. Final paging/follow behavior remains undecided.
- Instrument entry and previous/next/return bindings are provisional owner-validation
  choices. Headers, NOTE_OFF timing fields and IDs outside 01-99
  remain unavailable; their future interpretation needs an owner decision.
- D0042 allows compiled modules without dynamic loading, while D0043 proposes
  binary loading and D0051 leaves execution/memory mechanisms undecided. What
  capability/interface contract can be supported first? No loader UI is assumed.
- Some older implementation notes in D0055 through D0057 predate variable-rate Sample
  playback and bounded 64-row capacity. Consult [SD streaming](SD_SAMPLE_STREAMING.md)
  and [scheduler timing](SCHEDULER.md) for current behavior. Instrument parameter
  authoring and Pattern length workflow remain separate design work.
- Resolve order repetition representation, transition/flow conflict rules, sequence
  end and sounding-note/OFF behavior before arrangement implementation. Define
  project dirty baselines, save/recovery transactions, sample sharing and undo
  before persistence/destructive editors. Mute-time instrument changes
  now preserve actual selection by suppressing pattern updates; see D0036 and
  [session channel mute](CHANNEL_MUTE.md).
- Decide whether Down from Pattern opens Master Mix, placement of other contextual
  sub-screens and menu destinations, final parameter ranges and
  display units, resource budgets, audio metering sources, export render scope and
  settings write/apply behavior as their backends mature. These questions do not
  reserve new input bindings or alter existing runtime behavior.

## Implemented native BTT LOAD addition (2026-12-01)

The shared TUNE header (corrected 2026-12-02) resolves active project name, then
accepted BTT basename with extension, then exact `new tune`. Native project
context/persistence is not implemented; no project is fabricated from dummy tune
data. Accepted/restored document destination, where already available to BTX,
remains authoritative across navigation/reconnect and unsuccessful replacement.
The full name is preserved in context; glyphs are clipped to the existing title
space without moving BPM/PAT/POS. Connection/mismatch stays in status areas.
The general Load / Save layout is implemented; see the current controls below.

The general Load / Save screen shares the Instrument browser and full-width Pattern
header on Windows/ArkOS. Its eight-action column shows unsupported Project
and BTT Save operations disabled. New Tune performs a complete unnamed tune and
current-session replacement after stopped application and durable acknowledgement. Save modes have a separate Name row. BTT Load
uses the selected SD-relative path; legacy Pattern load/save remains limited to
`/BroTracker/development`. The preferred initial directory is `/BoTracker`, distinct
from the existing `/BroTracker` storage spelling. Missing-only fallback and retained
BTX location follow the shared browser policy. STOP/session checkpoint
entry precedes actual device LOAD, binary current download and complete RAM model
adoption. The selected editor projection uses stable pattern/instrument identities;
all other patterns/order/FX/settings/opaque data remain in the model. Supported
cell/BPM edits are unsaved; native BTT upload/Save and arrangement UI remain pending.
Failure retains the previous draft, exposes device/host mismatch where needed and
blocks stale publication. This is implemented behavior, unlike proposed screens
elsewhere in this map. See BTX_CONTROLS and `build/btx-btt-load/REPORT.md`.
