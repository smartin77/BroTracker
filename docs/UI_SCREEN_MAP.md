# BroTracker UI screen map and implementation direction

## Status and sources

This map records implemented behavior, approved future directions and open
design proposals. Validation status is stated separately.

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

Pattern is the primary workspace. Windows uses Ctrl+direction and handheld
uses Select+D-pad direction for screen navigation.

| From | Direction | Destination | Status |
| --- | --- | --- | --- |
| Pattern | Left | Load/Save | Implemented |
| Pattern | Up | Instrument | Implemented |
| Pattern | Right | Info | Approved future route |
| Pattern | Down | Mixer | Approved future route |
| Load/Save | Further Left | Project Settings | Approved future route |
| Info | Further Right | System Settings | Approved future route |
| Mixer | Further Down | Export | Approved future route |

- Keep the Pattern contextual panel and its sections in the same workspace.
  The former INS/MIX/OPT quick-access menu is superseded by directional navigation.
- Contextual screens can retain their caller's cursor, selection, page and
  scroll context. Sample Browser and Editor remain tied to sample resources.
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

### Shared text entry (implemented for Load/Save Name)

BTX owns one reusable ASCII draft editor and keyboard on Windows and ArkOS.
Callers supply character acceptance, a byte limit and final validation. Load/Save
Name is its first caller: existing Pattern stems remain 1-24 ASCII letters,
digits, underscore or hyphen. The backend still appends `.btp` and restricts
Pattern Save to `/BroTracker/development`. Symbols on the keyboard do not expand
storage support; unsupported character keys (including Space here) are dimmed and
inactive. Rejected physical text or validation leaves an actionable reason.
Tune Save, Project/Module operations and future title/instrument callers remain
unimplemented. Tune titles and filenames remain separate concepts.

The activating input determines presentation for each edit. Enter on Name or the
Save Pattern action, physical typing with Name focused, and mouse activation use
ordinary editing with explicit OK/Cancel controls. Controller A opens the full
keyboard. Neither platform nor earlier input selects presentation. SDL text events
supply characters, including physical typing while the overlay is open. Mouse
clicks activate overlay controls and position the caret inside Name.

Original value, draft and insertion position are separate. OK (click, A, or Enter
on the selected OK control) validates and commits Name only. Cancel, Escape or B
restores the original value and closes the edit. Invalid OK keeps editing open.
Ordinary editing starts with OK selected; Tab selects OK/Cancel without opening
the character grid. Modal input cannot navigate sections, browser, Pattern or
screens, or save a file. Held controls are blocked until release after closing;
B cancels even with other controls held. Global window close, Ctrl+X and Select+Start twice within 400 ms
retain exit/session coordination and discard an active draft. Automatic session
saving is unchanged. After closing the editor, Ctrl+S or controller X on focused
Name invokes the existing explicit Pattern save; activation/OK never invokes it.
Unsupported save actions remain disabled.

D-pad moves key focus independently of the caret; A activates and Y backspaces.
Physical arrows/Home/End/Backspace/Delete edit the text. On-screen Left/Right,
Home/End, Backspace and Delete provide the same caret operations. Backspace deletes
before the caret; Delete deletes after it. Long drafts scroll horizontally to keep
the caret visible. Case/layout toggles retain draft and caret. Enter activates the
selected control; Tab jumps between OK and Cancel in either presentation.

The ten-column layouts are:

```text
QWERTY                         ABCD
1 2 3 4 5 6 7 8 9 0           1 2 3 4 5 6 7 8 9 0
Q W E R T Y U I O P           A B C D E F G H I J
A S D F G H J K L BS          K L M N O P Q R S T
Z X C V B N M . _ -           U V W X Y Z . _ - BS

! & + = @ # $ % ( )
ABC/abc | QWERTY/ABCD | Space | Left | Right
Home | End | Delete | OK | Cancel
```

`BS` is Backspace. Case affects letters only; no diacritics or Random action.
The large keyboard uses small Terminus 6x12, 28x24 character keys, 6px spacing
and a calculated 342x234 panel, with measured function widths. Keys have a 1px
turquoise rounded outline (radius about 15% of the shorter side). The orange
selected frame is rectangular with square corners and sits two pixels outside
the key outline, leaving exactly one empty pixel. OK/Cancel use rectangular teal
action buttons with white labels: default RGB (0,40,40), focused RGB (0,106,106).
These owner-selected fixed constants preserve the muted teal hue without
per-frame color calculations. The original Load/Save fill is unchanged. Neither
button ever receives an orange frame.
The panel appears below the input, or above if needed, without covering the input,
caret or prompt. When neither large region fits, Terminus 6x12 and compact metrics
are used. Load/Save's header, Name/browser geometry and underlying browsing remain
unchanged. Renderer fixtures and verification evidence are under
`_backyard/text-entry`; physical, listening and visual acceptance remain with owner.

## Screen responsibilities

### 1. PAT — Pattern

Primary workspace: eight visible channels with note/instrument columns, beat
highlighting, distinct edit cursor and playback position. Preserve editing during
playback, existing Start/Stop/Pause/Continue semantics and automatic volatile
preview versus explicit publication. Navigation must not retarget queued edits.
The approved workspace has three independently focusable sections on the same
screen: the Pattern grid, [POS/PAT order list](#pospat-order-list-section)
and [Effect Event](#effect-event-section). The existing grey frames remain
visible. The active POS/PAT or Effect Event section has an orange editing frame
inside its grey boundary. Future POS/PAT action controls use the established
[teal OK/Cancel button focus style](#shared-text-entry-implemented-for-loadsave-name).
Orange marks section editing focus. Playback highlighting remains independent.

| Future focus shortcut | Windows | Handheld |
| --- | --- | --- |
| Pattern grid ↔ POS/PAT | Alt+Left | Select+L1 |
| Pattern grid ↔ Effect Event | Alt+Right | Select+R1 |

Return to the grid restores its independent edit cursor. Existing channel
navigation, value editing, screen navigation and transport controls retain their
roles. Select in a chord does not cycle playback mode. These focus bindings
require practical qualification.

Highlight each quarter-note start every four rows regardless of row-number mode.
The shared renderer now extends this foreground treatment across all eight channels:
white beat notes, dimmer ordinary notes, purple instrument levels and independently
dimmed empty fields. Existing selection/playback/edit priorities remain intact;
no new background bands. See [palette and priorities](UI_UX_ARCHITECTURE.md).
Implemented 2026-10-22; actual Windows BTX changes visually approved by the user.
Handheld visual approval remains pending.

#### Future Pattern and channel Copy/Paste

BTX will manage the clipboard and support copying and pasting a whole Pattern
or one Pattern channel. Fixed 32-row native Patterns give source and destination
the same row range under
[D0063](ARCHITECTURE_DECISIONS.md#d0063---fixed-32-row-native-patterns).
Paste will preserve instrument identities and use the existing Pattern editing
and ownership mechanisms when the destination is active, preserving realtime
playback and protecting user data. Shortcuts, clipboard scope, cross-Tune
compatibility, overwrite behavior and undo semantics remain deferred.

#### POS/PAT order-list section

Initially display actual order positions and whole-Pattern references from the
BTX working Tune, including MOD imports converted to BTT. Repeated references
to one Pattern remain distinct POS entries. The PAT column uses whole-Pattern
IDs without page suffixes. Keep displayed PAT/POS, playing PAT/POS, pending
playback target, order contents and editing selection distinct. Browsing and
playback target selection leave the order list intact.

PAT changes preserve POS. An unreferenced Pattern does not create an order
entry. TUN advances through actual POS entries. Use turquoise for authoritative
playback context and orange for independent editing focus. Avoid highlighting
duplicate entries solely on a shared Pattern ID or implying an order position
for an unreferenced Pattern.

The list stays visible and read-only during playback. Future direct order
editing is Stopped-only, with operations, validation, focus navigation and
mutation semantics deferred. Move PAT closer to POS and leave space to the
right for future manipulation controls using the established teal OK/Cancel
button focus style.
Place a vertical scrollbar at the right edge of the list, with clickable up and
down arrow buttons at its ends. Future mouse actions include arrow clicks,
viewport scrolling and entry selection. Scrolling leaves playback unchanged.
Keyboard and handheld interaction take priority. Final geometry and interaction
require qualification.

Default Tune looping returns to POS 01. Repeat Start and configurable repeat
destinations are deferred. FastTracker serves as a conceptual workflow reference.
Use BroTracker's visual design.

#### Effect Event section

The approved section follows the actual orange edit cursor. Its context is the
selected Pattern identity, absolute row and channel. When automatic Pattern
page following remaps the cursor's absolute row, the FX context follows the
remapped cell. Playback ribbon movement alone leaves the context unchanged.
Reserve three fixed rows for the independent FX lanes, with a three-character
mnemonic and two
hexadecimal parameter digits. An empty slot uses a fixed placeholder such as
`--- --`. Row and control positions stay fixed as the selected cell changes.

The first row is intended to become functional initially. The other rows may
be inactive placeholders while preserving every existing lane's data, including
unsupported data. See [Effect Event Architecture](EFFECT_EVENT_ARCHITECTURE.md)
for the approved note-field indication, provisional colors and Layer 1 import
mapping. Editing, encoding and effect execution remain future work.

<a id="future-pattern-paging---owner-agreed-draft-not-implemented"></a>

### Pattern navigation/playback contract - partial implementation

Approved intended navigation/playback contract (owner revision, 2026-12-22).
This replaces conflicting paging drafts; it does not claim implementation or
qualification of the full contract. The same-Pattern foundation is described
in the implementation notes below. The owner is architect and final decision-maker; ChatGPT provides
technical guidance/review and Codex implements agreed tasks. See
[D0056](ARCHITECTURE_DECISIONS.md#d0056--pattern-length-and-playback-flow).

#### Common page and cursor model

32-row Patterns use one page; 64-row Patterns use two fixed 32-row pages with no
row scrolling. Examples use decimal one-based rows **01-32** and **33-64**.
D0016's alternative numbering modes remain presentation choices. 16-row UI work
is deferred; existing 16-row format support is preserved.

Playback ribbon and edit cursor are independent. Playback-driven page changes
preserve cursor channel, field and relative on-screen row: screen row 16 maps to
absolute row 16 or 48. Page changes cancel held edit repetition and require a
fresh press. Realtime editing/jamming and the independent edit frame remain
available while Playing. Native display follows actual playback with priority,
subject to the explicit browsing intervals below. Teensy owns actual playback
timing/transitions; BTX owns UI and suitable preparation. This contract designs
no new protocol or host-driven playback clock.

#### Mode table

The table describes the approved contract. See implementation notes below for current controls.

| State / mode | Ribbon and row arrows | PgUp / PgDn and display return |
|---|---|---|
| Stopped | No playback ribbon. The edit frame and arrows can cross the page boundary. | Previous/next page of the displayed Pattern. |
| Paused | Same edit navigation as Stopped. | Independent page browsing preserves saved playback continuation. |
| Playing - Pattern | Independent edit frame; ordinary row arrows wrap within the displayed page (32 -> 1), without changing pages. | Browse/select previous/next Patterns immediately; one replaceable pending target. Transition after the previous playing Pattern finishes; enter at the selected displayed page's beginning. Pattern changes are protected during unresolved playback-context handover. |
| Playing - Tune | Same page-local arrow wrapping and independent editing. | Browse previous/next POS entries, including repeated references to the same Pattern. Display-only browsing persists until the currently playing POS finishes; at actual next-POS transition, follow the now-playing POS/page. Key release and internal page boundaries do not end browsing. |

While Playing, Shift+PgUp/PgDn selects the previous/next page of the browsed
Pattern independently of PAT/POS selection. In PAT it selects the pending
target's entry page and retains the selection on release. With no pending
target it temporarily browses the active Pattern's pages. Release returns to
the current playback page, preserving the editing cursor's page-relative
row, channel and field. In TUN it changes the displayed page only.
These gestures introduce no separate playback command or Play Page action.

Mapped R2+D-pad Up/Down mirrors PgUp/PgDn. R2+D-pad Left/Right selects the
browsed page independently. Physical R2 availability and mapping remain unverified.

#### Pause and Continue

[D0054](ARCHITECTURE_DECISIONS.md#d0054---paused-pattern-row-replay) remains
unchanged and authoritative: Continue resumes from the **beginning of the reported
paused row**, preserving its loop index and existing exactly-once row-command
semantics. It does not resume at the next row. Browsing/editing while Paused must
not move this saved continuation.

Intended UI behavior consistent with D0054: Continue restores the display to the
original paused playback Pattern/page, even after another page or screen was
browsed or edited. The edit cursor's browsing position must not become the resume
point. Playback continuation context and editor/view context are independent.
Playback-page return is implemented in the Pattern screen, including after
browsing a pending PAT target. Cross-screen return remains future work.

#### Pattern playback browsing and switching

PgUp/PgDn traverses the working Tune Pattern list as a continuous page sequence.
Each 32-row Pattern contributes one page, and each 64-row Pattern contributes two.
The current navigation supports mixed lengths. In the approved fixed-32
design, each Pattern occupies one screen. PAT navigation selects the next
or previous Pattern in the existing list. The header drops page suffixes
and inverts the displayed PAT value in the playback-mode style only when
that Pattern is actually playing. Browsing and acceptance alone leave the
target unhighlighted.
[D0063](ARCHITECTURE_DECISIONS.md#d0063---fixed-32-row-native-patterns)
Moving forward across a Pattern boundary enters its first page. Moving backward
enters its last page. Both ends clamp. PAT navigation leaves POS unchanged.

Across a Pattern boundary, the selected page is displayed while the
previous Pattern continues playing. Held navigation uses the existing
navigation repeat timing. Each admitted boundary step submits one target.
Ordinary PgUp/PgDn browsing keeps the last page selected on release. There is
one pending target and subsequent admitted selections replace it. A browsed target is read-only
until confirmed and synchronized. Rejection returns to the still-accepted
target if present, or to the playing Pattern. STOP and Pause/Continue show
the active Pattern. Pause retains the pending target. The previous playing Pattern
finishes before the seamless transition. At actual transition playback starts at
the beginning of the selected displayed page: for a 64-row target this can be
absolute row 33, rather than always row 1. The ribbon appears in the now-playing
displayed page.

The [D0056 protection policy](ARCHITECTURE_DECISIONS.md#approved-navigation-and-playback-intent)
keeps the displayed, playing and pending contexts distinct during accelerated
browsing. Teensy confirms actual committed transitions. While playback-context
handover is unresolved, ignore further Pattern-change requests without queuing
them for later execution. Release protection once the new playback context is
consistent and confirmed. Direction, Pattern distance and entry page use
the same policy. Editing and playback continue, with normal automatic page
following when no pending target replaces that flow. Entry at the selected
page is distinct from deferred Play Page.

#### Tune playback browsing

PgUp/PgDn browses previous/next **POS entries in the Tune order list**, not unique
Patterns. Two POS entries referencing the same Pattern remain distinct positions.
Browsing changes display only: playback order, timing, playing POS and its
completion remain unchanged. Releasing PgUp/PgDn does not immediately restore
playback following. The selected browsing view remains until the currently playing
POS finishes. Further browsing before that transition updates the viewed POS
without changing the playback transition.

At the actual transition to the next POS, restore the display to the now-playing
POS and its playback page containing the ribbon. An internal 32-row page boundary
within the same playing POS does not end this browsing interval. Ordinary Tune
browsing is distinct from deferred Live mode.

#### Playback mode controls and header

Approved future behavior. Home/End cycles backward/forward through available
playback modes. A standalone handheld Select press cycles forward on release.
Select used in any chord must not change mode. Preserve existing Select
combinations and double Select+Start Exit. Space/Start handles Start, Pause and
Continue. Enter/B stops playback. Mode selection is allowed while Stopped and
Playing. Starting in TUN starts at the selected POS. During Playing the actual
Pattern end controls the mode transition under
[D0056](ARCHITECTURE_DECISIONS.md#approved-playback-modes-and-transitions).

Implemented PAT header order and example:

```text
TUNE: Joes04.btt    BPM:140.00  PAT:01  POS:01  ► PAT
```

PAT identifies the displayed Pattern even during browsing. The header uses
one-based Pattern list positions such as `01`, `02`, `03` for one-page
Patterns and `01a`, `01b`, `02a`, `02b` for 64-row Patterns. The
stable Pattern ID remains the ownership and protocol identity. Reserve fixed
space for a lowercase suffix and sufficient numeric width so neighboring fields
stay aligned. In TUN browsing POS identifies the displayed order entry and
actual playback is indicated independently. PAT changes preserve POS context.

The mode indicator is rightmost and always visible. This implementation displays
only `► PAT`. The owner visually confirmed Playing inversion and
Stopped/Paused presentation before the label was capitalized. The approved
future labels are `► TUN` and `► LIVE`. While Playing, use the existing
turquoise background with black text. While Stopped or Paused,
show the indicator without inversion. Draw the four-pixel-wide, seven-pixel-high
isosceles triangle directly in the UI and align it with the uppercase glyphs.
Leave four blank pixels between the tip and the label, and use the same gap
for future modes. Pending-mode indication is a separate owner decision.

For future mouse activation, the entire mode indicator is clickable, including its triangle, label and
background. A single left mouse click cycles forward through available modes,
equivalent to End or standalone Select. During Playing, the same seamless
transition rules apply at the actual playing Pattern end.

#### Deferred proposals and unresolved decisions

- **Live mode:** deferred intent for seamless realtime selection/reordering of
  playing Patterns for live arrangement. Requires later design and practical
  qualification; ordinary Tune browsing does not provide it.
- **Play Page:** separate deferred explicit action; its playback scope/controls
  need later design. It is not Pattern-switch entry at a selected page.
- Qualify accelerated PAT browsing, cross-Pattern display return and mapped R2
  on hardware. Consult the owner before adopting another lock policy if
  state-based protection proves insufficient.

#### Current implementation differences

Implemented same-Pattern foundation (2026-12-22): one fixed page for 32 rows,
two for existing 64-row Patterns, with absolute row labels/cell targeting and all
existing numbering modes. Stopped/Paused row navigation reveals the adjacent page
at 32/33. Windows PgUp/PgDn selects the previous/next page, bounded within the
current Pattern and preserving cursor channel/field/relative screen row.

Fresh, validated Playing telemetry follows page boundaries and loop wrap, preserving
the independent edit frame's relative row/channel/field. Stopped/Paused has no
ribbon; a Playing ribbon requires matching displayed dimensions/data and page.
Page changes cancel held value repetition until a physical release/fresh press;
already captured edits retain their original absolute cells. Continue follows
D0054 unchanged and returns the viewport to the reported playback page after
same-Pattern paused browsing. No viewport change sends a playback command.
Existing 16-row support remains; its UI is not redesigned.

BTX implements the PAT path above with keyboard and mapped R2 input, held
navigation, read-only target browsing and the confirmed ownership handoff.
Teensy's existing POS frames carry the absolute tick and local row and loop.
For a contextual activation these coordinates use the committed origin and
entry page. BTX rejects outgoing positions against that origin once known,
and uses received telemetry to place the ribbon and follow the active page.

While Playing a 32- or 64-row Pattern, Up/Down wraps on the displayed page
and preserves channel and field. Previous Beat from the first visible row
enters the channel header. Down or Next Beat returns to the first row of the
current page, including after playback changes pages with a header selected.
Beat steps stay within the page. Stopped/Paused and 16-row navigation retain
their existing behavior. Cross-screen/Pattern Continue display return remains
deferred.

The [internal Pattern transition foundation](SCHEDULER.md#prepared-pattern-transitions)
supports PAT delivery, handover protection, Playing Pattern/page selection, and
the PAT header and page suffix. Tune POS browsing and sequencing, playback mode
cycling, LIVE and Play Page remain future work. The owner physically accepted
single-Pattern paging and editing. See the [remaining TODO](TODO_LIST.md#pattern-paging-next-implementation).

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

### 7. Mixer

Mixer is the approved future Down destination from Pattern. It supports
adjustment during playback. Eight channel levels and master information remain its scope.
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

### 8. Arrangement

The Pattern workspace hosts the native Tune order list. Tune sequencing follows
[D0056](ARCHITECTURE_DECISIONS.md#d0056--pattern-length-and-playback-flow).
LIVE arrangement architecture and Break/Jump semantics remain separate future
decisions.

### 9. Project Settings

The existing working-session contract retains one current session on Teensy SD.
Its persistence goals cover complete working music and portable UI (screen, cursor, focus, selection, scroll/page, waveform zoom/range and return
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

Project Settings is the future Left destination from Load/Save. It holds
Project/Tune details and additional project properties. Native Projects and
Tunes share the fixed 32-row Pattern geometry. Migration of older Tunes is a
separate workflow that protects source data and retained sessions.
[D0063](ARCHITECTURE_DECISIONS.md#d0063---fixed-32-row-native-patterns)

Keep the existing inactive New Project action in Load/Save for future creation and saving of a new
empty project. Project creation and session activation details remain deferred.
[New Tune](BTX_CONTROLS.md#load--save) retains its implemented current-session
replacement workflow. Existing format responsibilities apply:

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

### 10. System Settings

System Settings is the approved future Right destination from Info. It provides
BTX configuration controls using existing validation. Project properties remain
in Project Settings. See [D0057](ARCHITECTURE_DECISIONS.md#d0057--host-configuration-and-safe-recovery)
for precedence, local runtime override persistence and safe recovery.

Preserve the mutually exclusive audio-module model. Current production
`[audio] output=bridge/pt8211/audio_shield` selection requests the Teensy route, not a host
playback-device selector; preserve documented defaults, negotiation and restart
requirements in [Teensy Audio Architecture](TEENSY_AUDIO_ARCHITECTURE.md).
MIDI/sync controls must reflect supported roles and capabilities without moving
timing authority to the host or claiming all planned MIDI backends exist.

### 11. Export

Export is the future Down destination from Mixer. Future WAV mix export first; stems and portable BTM packaging later. No export or
offline rendering support is claimed. Define source snapshot, render range,
tail handling, destination and external-MIDI limitations before exposing Export.
MIDI events alone cannot render an external instrument's audio into a WAV.

Propose progress, cancellation and actionable failure reporting, with partial
output cleanup/recovery and no false success. Export requires a render/storage
workflow that respects realtime operation and SD ownership; cancellation semantics
must be designed before offering a Cancel control.

### 12. Info

Info is the approved future Right destination from Pattern. It holds auxiliary
connection details, synchronization status, MIDI routing and relevant resource
and debug information. Essential actionable errors and unavailable-state
warnings remain visible in the main workflow.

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
| 5. Multiple patterns and song arrangement | Build complete songs from reusable patterns. | Pattern management and approved POS/PAT list of actual order entries. | Stage 3 project model extended to multiple patterns/order entries; stage 1 navigation/paging; Production transition delivery and Tune sequencing; flow-FX and editor decisions. Existing bounded capacity alone is insufficient. |
| 6. FX detail, MIDI instrument and Native Synth editing | Shape events and author additional instrument types through one model. | Common contextual FX editing plus future MIDI route/program and Synth oscillator/envelope/filter parameters. Per-instrument MIDI Channel already works. | Stages 1–3 identity/persistence/capabilities; finalized event semantics, three-layer representation and engine mappings; MIDI scheduler/backend support; actual synth DSP and bounded parameter updates. Flow FX additionally depend on stage 5. Basic selected-event panel work may precede full FX support. |
| 7. Advanced sample editing and export | Refine resources and produce shareable audio/projects. | Supported waveform regions/loops first, WAV mix export first; destructive editing, slicing, stems and BTM later. | Stages 2–3 resource ownership/persistence; undo and copy semantics, loop/DSP support, render snapshot/range/tail policy, storage scheduling, cancellation and failure recovery. Stage 5 is needed for whole-song rendering; external MIDI audio capture is separate. |

## Contradictions and remaining design questions

- Qualify workspace focus, scrollbar geometry and held-input behavior
  before final acceptance. The effect editor stays pinned to its selected cell.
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
- Resolve order editing and repetition, flow-FX conflicts, final parameter
  ranges, resource budgets, audio metering sources and export render scope.
  See [D0057](ARCHITECTURE_DECISIONS.md#d0057--host-configuration-and-safe-recovery)
  for deferred runtime override details.

## Implemented native BTT LOAD addition (2026-12-01)

The shared TUNE header (corrected 2026-12-02) resolves active project name, then
accepted BTT basename with extension, then exact `new tune`. Native project
context/persistence is not implemented; no project is fabricated from dummy tune
data. Accepted/restored document destination, where already available to BTX,
remains authoritative across navigation/reconnect and unsuccessful replacement.
The full name is preserved in context; glyphs are clipped to the existing title
space before BPM. The shared header uses BPM/PAT/POS followed by the PAT
indicator. Connection/mismatch stays in status areas.
The general Load / Save layout is implemented; see the current controls below.

The general Load / Save screen shares the Instrument browser and full-width Pattern
header on Windows/ArkOS. Its eight-action column shows unsupported Project
and BTT Save operations disabled. New Tune performs a complete unnamed tune and
current-session replacement after stopped application and durable acknowledgement. Save modes have a separate Name row. BTT Load
uses the selected SD-relative path; legacy Pattern load/save remains limited to
`/BroTracker/development`. The preferred initial directory is `/BroTracker`. Missing-only fallback and retained
BTX location follow the shared browser policy. STOP/session checkpoint
entry precedes actual device LOAD, binary current download and complete RAM model
adoption. The selected editor projection uses stable pattern/instrument identities;
all other patterns/order/FX/settings/opaque data remain in the model. Supported
cell/BPM edits are unsaved; native BTT upload/Save and arrangement UI remain pending.
Failure retains the previous draft, exposes device/host mismatch where needed and
blocks stale publication. This is implemented behavior, unlike proposed screens
elsewhere in this map. See BTX_CONTROLS and `build/btx-btt-load/REPORT.md`.
