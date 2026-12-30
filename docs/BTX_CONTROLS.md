# BTX controls quick reference

**+** means hold the modifier before pressing the other control. Handheld names
refer to the selected controller mapping: D-pad, A/B/X/Y, L1/R1, Select and Start.
Release and press again after changing screens or losing focus.

## Handheld exit (implemented)

Activate Select+Start twice: an activation is the instant both buttons become
held, in either press order. Release **both** buttons before the next activation.
The second activation must occur within **400 ms of the first activation**, using
the monotonic input clock. A late activation starts a new pair. A single chord,
holding buttons, duplicate events or waiting never exits. Chord presses/releases
are consumed in either release order, without Start transport or Select navigation.
Standalone Start and ordinary Select navigation remain available. L1+Start is
retired and consumed without transport. Focus loss and controller removal or
reselection cancel any partial pair. Releases consumed during a chord still update
physical button state. Other buttons held beyond the chord remain inactive until
released; the chord never queues navigation, value repetition or BPM changes.

This applies across Pattern, Instrument, browsers, text entry, confirmations and
blocked/recovery/disconnected states. Exit uses the existing session-save/close
workflow and does not confirm an Instrument or text draft. Physical handheld
acceptance remains separate from automated input tests.

## Windows window placement

Only one interactive Windows BTX instance can run on a host. A second launch
exits before opening a window, log, audio stream or serial connection.

Windows remembers the last normal window position on normal close. The next
startup restores it on the same monitor before showing the window, retaining the
existing window mode and 640×480 client size. Placement uses monitor interface
identity and offsets from its usable desktop area, including negative desktop
coordinates. Missing/ambiguous monitor identity, invalid preferences, or a window
that no longer fits wholly in that monitor's usable area use the existing centered
default. Display rearrangement preserves the offsets where they still fit.

Minimized, maximized, fullscreen and partially off-screen geometry never
replaces the last restorable normal position. Movement updates memory only; one checked preference replacement happens
on normal close. State is Windows-local `windows-window.state` under the same SDL
per-user preference directory as the log, normally
`%APPDATA%/BroTracker/BroTracker Terminal/`. It does not rewrite `config/config.ini`
or store musical/session data. `--safe-config` ignores and does not update placement.
Deleting this state file restores default placement. Display/DPI combinations have
not all been physically qualified; restoration validates the actual outer window
size against the current usable bounds.

## Pattern

| Visible action | Windows | Handheld |
|---|---|---|
| Move between rows (Stopped/Paused crosses pages; Playing wraps on the displayed page for 32/64 rows) | Up / Down | D-pad Up / Down |
| Previous / next page within this Pattern while Stopped/Paused | PgUp / PgDn | R2+D-pad Up / Down |
| Previous / next PAT page while Playing a contextual Tune | PgUp / PgDn | R2+D-pad Up / Down |
| Change the pending PAT target's entry page while Playing | Shift+PgUp / Shift+PgDn | R2+D-pad Left / Right |
| Move between Note and Instrument fields | Left / Right | D-pad Left / Right |
| Previous / next channel | Shift+Tab / Tab | L1+D-pad Left / Right |
| Previous / next beat | Shift+Up / Down | R1+D-pad Up / Down |
| Increase / decrease Note or Instrument value | Alt+Up / Alt+Down | L1+D-pad Up / Down |
| Enter NOTE OFF | O on Note | X on Note |
| Toggle OFF timing | Alt+Up or Alt+Down on OFF timing | L1+D-pad Up or Down on OFF timing |
| Clear the selected cell or Instrument field | Delete | Y |
| Reset OFF timing to Arrival | Delete on OFF timing | Y on OFF timing |
| Enter header from first visible row while Playing 32/64 rows | Shift+Up | R1+D-pad Up |
| Return from header to the first row of the displayed page | Down or Shift+Down | D-pad Down or R1+D-pad Down |
| Select a header and mute/unmute its channel | Click channel-number header | Move to header; A |
| Toggle selected header mute once per press | Alt+Up or Alt+Down on channel-number header | A on header |
| Start / pause / continue | Space | Start |
| Stop and reset | Enter / keypad Enter | B (also L1+B) |
| Decrease / increase BPM | Keypad - / + | R1+D-pad Left / Right |
| Open Instrument for this cell's slot | Ctrl+Up | Select+D-pad Up |
| Open Load / Save | Ctrl+Left | Select+D-pad Left |
| Exit and save session | Ctrl+X or close window | Select+Start twice within 400 ms |

Up/Down and field/channel/beat navigation repeat when held. Note, Instrument and
BPM value controls also repeat. The Pattern value-direction preference affects
Alt+Up/Down and L1+Up/Down, not Instrument editor Left/Right, OFF timing or BPM.
While Stopped or Paused, page navigation is bounded within the current Pattern
and preserves the relative cursor row, field and channel. While Playing a
contextual Tune, each fresh Pattern navigation press steps through the working
Tune's fixed pages. Holding the navigation control repeats with acceleration. Moving forward across a Pattern boundary selects its first
page; moving backward selects its last page. A boundary selection prepares a
target and leaves playback on Teensy. Cell input follows the verified editor
owner. A browsing view of a different target is read-only. Beat steps stay
within the current page. Outside Playing 32/64 rows,
Up or Previous Beat from absolute row 1 enters the header, and Down or Next Beat
returns to absolute row 1. Alt+arrows do not fall through to ordinary arrow navigation.
No Undo/Redo or direct typed note/slot shortcut is currently mapped.

The rightmost PAT indicator displays the current supported mode. It inverts
while the device reports Playing and remains visible while Stopped or Paused.
Mode selection is future work.

### Approved future playback mode controls

| Action | Windows | Handheld |
|---|---|---|
| Cycle playback mode backward / forward | Home / End | Standalone Select cycles forward on release |
| Start / Pause / Continue | Space | Start |
| Stop | Enter | B |

A single left click anywhere on the mode indicator (triangle, label, or
background) cycles forward like End or standalone Select. Mouse, keyboard and
handheld requests follow the same transition rules.

Mode selection is allowed while Stopped and Playing. Select in any chord must
leave the mode unchanged, including existing Select combinations and double
Select+Start Exit. Existing transport bindings remain in use. The mode cycling
actions and seamless transitions are future work. Start in TUN uses the selected
POS. During Playing a mode request takes effect at the actual playing Pattern's
end. The full rules and pending decisions are in
[D0056](ARCHITECTURE_DECISIONS.md#approved-playback-modes-and-transitions).

### Approved navigation contract and implemented foundation

The [Pattern navigation/playback contract](UI_SCREEN_MAP.md#mode-table) is
canonical for the currently implemented Playing PgUp/PgDn, independent
target-entry page selection, and state-based protection during unresolved
Pattern handover. Held navigation uses
the existing repeat timing. Ordinary PAT browsing and a pending target's
entry-page selection survive release. With no pending target, the entry-page
chords temporarily browse the active Pattern's pages. Release restores
automatic following of the current playback page and preserves the editing
cursor's page-relative row, channel and field. SDL's mapped R2 routes the handheld
chords. Physical mapping and listening qualification remain open. Further
Pattern-change requests during handover are ignored. Browsing can resume
after verified context synchronization if the same direction is still held.
Release or a direction change during handover cancels that hold. The
[screen map](UI_SCREEN_MAP.md#shared-interaction-and-navigation) distinguishes
implemented routes from future directions and
[Pattern section focus shortcuts](UI_SCREEN_MAP.md#1-pat--pattern).

Stopped/Paused has no ribbon. Continue retains D0054's reported paused-row
beginning and loop index; intended UI return is to the original paused playback
Pattern/page, independently of editor browsing. See the contract for deferred
Play Page/LIVE and unresolved policies. The approved future handheld R2
direction mappings require physical availability and mapping verification.
The controls table above describes implemented behavior.

The PAT header inverts its label and value while Teensy confirms playback of
the displayed Pattern. Browsed targets, paused and stopped Patterns, and
unverified playback use normal colors. Both highlights are 20 logical pixels
high and preserve the original glyph positions. The PAT field reserves its
legacy page-suffix column at either Pattern length.
The fixed-32 simplification will
remove page selection and page suffixes.
[D0063](ARCHITECTURE_DECISIONS.md#d0063---fixed-32-row-native-patterns)
The [same-Pattern foundation notes](UI_SCREEN_MAP.md#current-implementation-differences)
identify completed paging/following, paused ribbon removal, same-Pattern Continue
page return, held-value cancellation and Playing page-local arrows and headers.
Pattern selection, Tune POS browsing and cross-screen Continue return remain
deferred; the full navigation contract is not implemented.

Instrument entry preserves Pattern playback with current live-edit firmware and
captures the visit baseline in RAM. It opens the cell's explicit slot, otherwise
the nearest preceding explicit slot in the same channel, otherwise 01. Select a
trailing undefined reference on Pattern before entry; its default Type is Sample.
Load / Save retains STOP and session-save entry coordination.

## Instrument

| Visible action | Windows | Handheld |
|---|---|---|
| Previous / next actionable field | Up / Down (also Shift+Tab / Tab) | D-pad Up / Down |
| Previous / next defined slot (focus Instrument slot) | Left / Right | D-pad Left / Right |
| Edit MIDI Channel 1-16, on Channel | Left / Right | D-pad Left / Right |
| Edit Sample Root Note or Fine Tune | Left / Right | D-pad Left / Right |
| Cycle Type backward / forward | Left / Right on Type | D-pad Left / Right on Type |
| Open Sample Browser | Enter on Load | A on Load |
| Start / pause / continue Pattern playback | Space | Start |
| Keep visit changes and return to Pattern | Ctrl+Down | Select+D-pad Down |
| Restore visit baseline and return to Pattern | Escape (also Backspace) | B |
| Exit without confirming Instrument draft | Ctrl+X or close window | Select+Start twice within 400 ms |

The full-width editor groups slot and Type above the Sample WAV section, which
shows the assigned path and opens Sample Browser via Load WAV. In the top group,
Name shows the acknowledged filename. Description stays blank until embedded WAV
title metadata is available. Save is dimmed. The footer shows the current
field's binding alongside keep and rollback. Preparation and errors appear in
the middle frame. Sample shows the acknowledged WAV from Teensy SD when
connected to firmware with waveform support.
Preview, Zoom 1x, Fit, Set Start, Set End and the orange endpoints are visual
placeholders. See [Sample waveform](INSTRUMENT_FOUNDATION.md#sample-waveform).

Entry focuses Type. The orange frame marks focus; field navigation cycles Type,
Sample Root Note and Fine Tune when available, Load WAV or MIDI Channel as
applicable, and Instrument slot. Root Note steps by semitone from C-0 to G-8.
Fine Tune steps by one cent, accelerates when held, and clamps at 00 and 99.
Left/Right on slot clamps to 01-N (at
most 99). Browsing leaves the captured Pattern cell unchanged. Keep assigns
a different browsed slot. Keeping the resolved entry slot preserves its raw
assignment, including an empty source cell. `*` marks outstanding visit changes.
` * [NN]` also identifies the resolved entry slot when browsing a different slot.
It cannot select N+1. Slot changes wait for known collection and live Pattern
synchronization, an unlocked editor, no pending file/publication/transport work,
no recovery barrier, no retained Type/WAV draft and settled live acknowledgements.

Type cycles Sample, MIDI and Sine Synth for existing and new slots, including
built-in slots. Existing-slot Type/WAV changes apply live in Teensy RAM. Sample
conversion retains the previous playable binding until Load supplies a valid WAV.
Load requires confirmed stopped transport or a ready live Instrument visit,
subject to the existing Sample/browser, pending-operation and recovery guards.
Sample replacement affects subsequent triggers while Pattern transport continues.
Voices already playing retain their trigger-time source.
Failures retain the previous binding and show a reason;
unconfirmed outcomes require reconciliation/restoration, not assumed success.

Ctrl+Down / Select+Down keeps live changes; Escape / unmodified B restores the
original source assignment and every touched existing definition/binding. Return
waits for definition, working-Pattern and visit-end acknowledgements as applicable;
disconnection/recovery can keep it pending. Both restore the captured cursor.
Browser cancellation only leaves the picker, preserving previous Instrument work.
A rejected Instrument visit is shown explicitly and does not retry entry. Escape
or Backspace can leave that visit. A pending entry is ended before return;
acknowledged edits still require the existing exact rollback acknowledgements.
Acknowledged Sample tuning edits affect subsequent triggers during playback.
Keep retains both values for normal session saving and Cancel restores both
entry values. The pitch of an already sounding voice stays at its trigger setting.

A trailing undefined slot is a local draft, not a live-created instrument. Confirmed
return requires STOP: without a WAV its default Sample stays undefined and its
reference is assigned; explicit MIDI/Synth or a selected WAV can qualify for DEFINE.
Only successful acknowledgement advances N and exposes the next trailing slot.
Failure retains the draft, source cell and count. Escape/B discards the draft.
An untouched inherited/default selection keeps its empty raw reference on return.

Alt+Up/Down, L1 value stepping, 1/2/3 and X do not change Instrument Type. Ctrl/Select
is used only for confirmed return within this editor (Ctrl+X remains global exit).
Modified Left/Right does not change slots. Enter/A on Type or slot does nothing.

## Sample Browser

| Visible action | Windows | Handheld |
|---|---|---|
| Move selection | Up / Down | D-pad Up / Down |
| Audition highlighted supported WAV (Stopped, Paused, Playing) | P | X |
| Open folder, including `..` | Enter | A |
| Choose supported WAV and return to Instrument | Enter | A |
| Cancel and retain previous Instrument draft | Escape / Backspace | B |
| Cancel via existing screen-navigation chord | Ctrl+Left / Right | Select+D-pad Left / Right |

Production accepts PCM8 and PCM16 mono/stereo at 7.040, 8, 8.363, 10, 11.025,
14.019, 16, 17.5, 20, 22.05, 32 and 44.1 kHz with current firmware.
Audition plays once at the file's original pitch and speed. Press P/X again to
restart the highlighted WAV, including while preparation is queued. Navigation
is silent, and leaving the browser cancels audition. Pattern transport continues
independently. Pattern SD reads take priority, so audition can wait for headroom
or stop if its own buffer runs dry. Older audition-capable firmware supports
this shortcut only while Stopped.

The confirmed SD directory is at the top. The list fills the middle; one bottom
line shows selected-file metadata, rejection, empty state or folder error. All
WAVs remain visible. Enter/A on an unsupported WAV or invalid resource path keeps
the browser and draft unchanged. Rows appear in directory scan order as bounded
batches arrive; you can navigate and choose confirmed rows while loading continues.
New batches append without moving the highlight or scroll position. The footer
shows `NN samples read` for WAV entries in this directory only (including rejected
WAVs), excluding folders and `..`, alongside selected-file metadata or useful errors.
The final count remains after loading. Changing folders or leaving ignores old replies.

In both file lists, Home highlights the first entry, and End highlights the
last entry currently shown by the list. Sample Browser can receive more entries
after End without moving the highlight. Mouse-wheel steps move the highlight
and keep it visible. A left click highlights a visible entry. A double-click
opens the folder or selects the file through the same validation and
confirmation as Enter/A. Keyboard and mouse controls also work with peripherals
connected to ArkOS.
Paths up to 255 ASCII bytes, including ordinary spaces in folder/file names, are
supported with long-path firmware. Long directory headers wrap to show the full
path. Over-limit paths and exhausted shared storage are rejected without replacing
the previous assignment; see [path storage](SAMPLE_PATH_STORAGE.md).

On the first Sample Browser opening of an Instrument visit, BTX starts in the
selected instrument's assigned WAV directory, when available. With no assignment,
it tries `/Samples`, then `/BroTracker`, then `/`. A missing preferred directory can
fall back through these roots. An empty directory counts as success, and other
SD errors remain visible. Explicit navigation does not run the startup chain.

The last successfully opened directory is remembered in BTX until the Instrument
visit ends. Reopening after choosing a WAV or cancelling the browser uses that
directory. A new visit resolves the initial directory again. No setting is saved.
The header displays the actual opened directory. `..` is absent at SD root.
Choosing a different path
for an existing Sample opens the replacement confirmation below. Choosing a WAV
starts live preparation when `StageLiveSample()` accepts it. If live staging is
unavailable, the candidate stays local, including with current firmware. Stopped
application is possible only if confirmed return reaches the fallback path. If
the visit already has a live assignment or tracked live definition edits,
Ctrl+Down / Select+Down can reject the unapplied draft even after STOP.

Press P (Windows) or X (ArkOS) in Sample Browser to audition the highlighted
supported WAV. Current firmware supports this while Stopped, Paused or Playing.
A new press restarts at frame zero. Leaving the browser cancels audition.
Navigation remains silent, and audition is independent of Pattern transport
and Instrument assignments.

The separate instrument-file Load action has no browser yet. Its intended,
independent startup chain is `/Instruments` -> `/BroTracker` -> `/`, with the same
missing-only fallback and empty-directory/error rules. Current Load WAV uses the
Sample Browser chain above.

## WAV replacement confirmation

| Visible action | Windows | Handheld |
|---|---|---|
| Accept the displayed new path | Enter | A |
| Keep the saved path | Escape / Backspace | B |

Review both paths. Accepting starts live preparation when `StageLiveSample()`
accepts the request; successful preparation applies the replacement and awaits
acknowledgement. If live staging is unavailable, the candidate stays local,
including with current firmware. It can apply through stopped confirmation only
when the controller reaches that fallback path; a live assignment or tracked live
definition edits can make Ctrl+Down / Select+Down reject the unapplied draft even
after STOP.
Ctrl+Down / Select+Down later keeps the whole visit; Escape / unmodified B in
Instrument restores the visit baseline. Declining this prompt only keeps the current
path and returns to Instrument.

## Load / Save

The full-width Pattern header is shared unchanged. An unframed action column
contains New Project, New Tune, Load Project, Save Project, Load Tune, Save Tune,
Load Pattern and Save Pattern in that order. Grey text marks unavailable actions.
Action labels use the existing Terminus 6x12 asset (`ter-u12n.bdf`).
The right side uses the same browser as Instrument, with the same highlight,
progressive scan order, parent entry, Home/End, wheel and click controls. Space
for the Name row is fixed in every mode. Its label and input text share the
Load / Save heading baseline in the right column; the browser starts 8px below
the input and expands upward into the released space. The bottom checkbox stays
at its existing position. Switching actions never moves or
resizes the browser. Outside Save mode, that space stays blank and Name is excluded
from section focus.

One orange editing frame surrounds the active section: the entire action-button
area, the browser area, the checkbox row, or the Name input when shown. Exactly one empty pixel
separates the action-area frame from the button outlines on all four sides;
inter-button spacing is unchanged and mouse hitboxes match the narrower buttons.
It follows the authoritative
section focus, including mouse clicks; the selected action and browser row keep
their existing appearance and do not determine the orange frame. Clicking a button
or its action-area gap, the browser area, or an active Name input changes section
focus. Operation/confirmation guards still prevent focus changes while blocked.

The browser reserves one existing 18px row at the bottom for an unchecked
**Show all files** checkbox. Unchecked, Tune Load/Save shows `.btt`, Pattern
Load/Save shows standalone Pattern `.btp` and supported development/legacy
Pattern `.btdev`. The current Project filter still uses `.btx`; the owner's
reserved Project designation/extension is now `.btproj`. Updating that filter
is a required follow-up; no code is changed by this naming decision. BTX remains
the terminal/UI host name. See [D0032](ARCHITECTURE_DECISIONS.md#d0032---brotracker-file-and-container-formats).
Suffixes match case-insensitively; directories and `..` always remain visible.
Project actions remain unavailable. Checked shows all enumerated files without
weakening load/save validation. Filtering happens in BTX over the existing
progressive scan: toggling never restarts SD enumeration, preserves the selected
entry by identity when possible, and safely clamps when it becomes hidden.
Instrument browser behavior is unchanged.

Tab wraps **actions -> Name -> browser -> Show all files -> actions** in Save
mode. Shift+Tab reverses it: **actions -> Show all files -> browser -> Name ->
actions**. Outside Save mode, Name is skipped. Right/D-pad Right follow the
forward order; Left/D-pad Left reverse it. Enter/A on Save Tune focuses Name.
The authoritative orange focus frame encloses only the checkbox square,
with one empty pixel of padding on all four sides; its label stays outside.
Click its box/label or focus it and press Space/Enter (keyboard) or A (handheld) to toggle.
Space only toggles the focused checkbox; existing browser commands stay intact.
The checkbox resets unchecked on each Load/Save visit and persists across actions
within that visit. Mouse activation uses the whole checkbox row.

| Visible action | Windows | Handheld |
|---|---|---|
| Move through actions / file entries | Up / Down | D-pad Up / Down |
| Cycle section focus forward (wrapping) | Tab / Right | D-pad Right |
| Cycle section focus backward (wrapping) | Shift+Tab / Left | D-pad Left |
| Activate action / open directory / confirm load | Enter | A |
| Edit Tune Save Name | Type / Backspace on Name | Y on Name opens keyboard |
| Confirm Tune Save target (editor closed, Name focused) | Enter; double-click Name | A |
| Quick Save current named Tune | Ctrl+S | X on Tune Save Name |
| Existing Save Pattern (editor closed, Name focused) | Ctrl+S | X |
| Toggle Show all files (when focused) | Space / Enter; click checkbox row | A |
| Cancel replacement confirmation | Escape / Backspace | B |
| Return focus to actions | Backspace / Ctrl+Left | B / Select+D-pad Left |
| Return to Pattern | Escape / Ctrl+Right | B from actions / Select+D-pad Right |

Tune Save Name has its own persistent accepted draft: focus changes, browser
navigation and switching to Load and back do not overwrite it. A single mouse
click focuses the section/control; double-click invokes its Enter action.
Browser directory/file double-click navigation remains unchanged. General and
Sample browsing locations retain their independent policies.

Name edits a separate draft. Physical keyboard activation shows OK/Cancel;
controller activation shows the shared QWERTY/ABCD keyboard. Physical typing uses
SDL text events in both modes. Tab selects OK/Cancel; Enter activates the selected
control. Only OK validates and commits Name; it does not save a file. Cancel,
Escape or B rolls back the entire edit. Invalid input stays editable with a reason.
The existing 1-24 letter/digit/underscore/hyphen Pattern-stem restriction remains;
other character keys, including Space, are dimmed and inactive for this caller.
An independent Enter/A after Name editing opens a Save/Save As confirmation with
the full resulting `.btt` path. Cancel is selected initially; Tab/Shift+Tab or
arrows/D-pad select OK or Cancel. Enter/A activates the selection, Escape/B
cancels. Mouse click focuses a dialog button; double-click activates it. Held
keys, repeats and post-modal double clicks cannot advance through multiple stages.
Only explicit OK starts the existing checked inspection/upload/commit operation.
Cancellation or failure retains the name; the target stays frozen during Save.

Quick Save uses the committed named destination, independent of an uncommitted
Tune Save name/directory draft. Without a named destination it opens the explicit
naming flow; it invents no filename. Modal input keeps ownership of Ctrl+S/X.
The existing standalone Save Pattern shortcut remains scoped to Save Pattern.
Only acknowledged success updates the named baseline and refreshes the saved
directory, selects the `.btt` and scrolls it into view. Selection intent survives
progressive listing pages; when Quick Save runs outside the browser, refresh/
selection is applied on the next browser opening. No success is shown on request
admission alone. Project operations remain unavailable.

Navigation redesign remains UX debt: consolidate action/name/browser traversal
and confirmation presentation in a later batch without changing checked storage.

While the keyboard is open, D-pad moves key focus, A activates and Y backspaces.
Physical Left/Right, Home/End, Backspace/Delete and the equivalent on-screen keys
move/edit at the independent insertion caret. Case changes letters only; changing
case or QWERTY/ABCD preserves draft/caret. Click a key to activate it, or click in
Name to position the caret. Long drafts scroll to keep the caret visible. Modal
input consumes navigation and Save bindings; held controls must be released after
closing. B cancels even with other buttons held. Ctrl+X, Select+Start twice within 400 ms and window close
discard the draft and preserve normal exit/session saving.

The overlay uses small Terminus 6x12 and rounded turquoise key outlines, with a
square-cornered orange selected frame separated by one empty pixel. OK/Cancel
use rectangular muted teal action buttons with white labels: default RGB
(0,40,40), focused (0,106,106). Their fill distinguishes focus; neither receives
an orange outline. The overlay stays below or above Name;
compact Terminus 6x12 metrics are used if the large panel cannot fit either region.
See [shared text entry](UI_SCREEN_MAP.md#shared-text-entry-implemented-for-loadsave-name).

The shared browser identifies the mounted built-in Teensy SDIO card as **SD1**,
for example `SD1: /BroTracker/`. The prefix is presentation only; USB directory and
file paths contain no `SD1:` text. An initial failed request still displays its
requested path. SD2 names the Audio Shield SPI slot, but no SD2 backend, mounting,
availability indication or routing is implemented. Numbering can extend to future
backends without changing filesystem-relative names.

General Load/Save first requests `/BroTracker`. Only a missing `/BroTracker`
falls back to SD root `/`; it never probes `/BoTracker` or `/Samples`. Empty
success stops fallback, while read errors, not-directory, busy and invalid-path
errors stay visible. Later visits reopen the last successfully selected directory,
including root after fallback. Failed navigation does not replace that location.
Switching Tune/Pattern actions or Show all files preserves it without reopening.

Each shared-browser screen has its own location context in BTX. Opening Sample
Browser cannot overwrite General's directory/choice or fallback state, and General
cannot seed Sample's location. Sample retains its existing Instrument-visit policy:
use its last confirmed directory within that visit, otherwise the saved Sample's
folder, otherwise `/Samples`; its missing-only startup chain remains `/Samples`,
`/BroTracker`, `/`. Leaving Instrument clears only the Sample visit location.
The shared browser and Teensy protocol carry no screen-specific location state.
Browsing creates no SD folders. No project/tune subdirectory convention is imposed.

Load Tune uses existing native BTT validation, selected-pattern admission and
complete host adoption, retaining the selected SD-relative destination, including
files at SD root. Explicit browser paths are distinct from legacy bare filenames,
which retain their development-directory resolution. Load Pattern
accepts `.btp` and legacy `.btdev` through the existing standalone Pattern operation
at SD root or in nested directories, including supported spaces in paths.
Save Pattern starts with an empty name every screen visit or action change. It uses
the last confirmed General browser directory plus the accepted 1–24 character stem
(letters, digits, underscore and hyphen), appending `.btp` through the existing
checked atomic writer. The parent must already exist; no directories are created.
Existing `.btdev` files
are never renamed or converted automatically.
No overwrite confirmation is added. Only a confirmed successful save changes the
acknowledged destination; failed Save As retains the old destination and editor.
Path operations require `PATTERNPATHCAP 1`; legacy bare-filename callers retain
their development-directory resolution. Protocol/filesystem paths never include
the SD1 display prefix. General browser startup/reentry still uses the remembered
confirmed directory, otherwise `/BroTracker`, with root fallback only on Missing.
Changing mode or filter does not reset that directory. From a retained BTT, Save
Pattern freezes the authoritative selected host pattern, including edits not yet
published to the device. Standalone BTDP files store current instrument **slot
indices** (255 means no assignment/inherit), note and OFF timing, dimensions and
BPM. They contain no instrument definitions or samples. Into a retained Tune,
Load Pattern replaces the currently selected Pattern's cells/rows, preserving its
stable identity, order references and the surrounding Tune. The destination Tune's
BPM is retained, and slot references resolve against its current acknowledged map.
Undefined slots reject the whole import. Different Tune-wide channel counts are
rejected explicitly. Import applies while stopped through complete-snapshot
adoption and checkpoints the automatic session; the named Tune remains unsaved
until explicit Save. Cancel before application preserves current work; after
application is requested, the UI waits for its checked outcome. Stable BTT IDs are translated only through the acknowledged
current slot map. Unresolved references, FX, opaque Pattern fields and geometry
that the standalone format cannot preserve are rejected explicitly; they are not
silently stripped or remapped. Other Tune patterns and opaque Tune data are not
part of standalone Pattern export.

New Tune creates a complete unnamed empty BTT tune (one empty pattern/order entry,
no instruments, default tempo and configured new-pattern length). It checkpoints
the previous work, stages and validates the whole replacement, waits for audio
application, then persists the new current session before reporting success. It
clears the committed destination; the separate accepted Save draft and existing saved BTT file are retained.
Project actions remain disabled. Save Tune requires the complete-save firmware
capabilities. Its separate accepted name draft starts from the committed filename
when first opened, or empty when unnamed. Accept text first, then use a fresh
Enter/A on Name for the full-path Save/Save As confirmation. Only explicit OK
starts Save; Cancel retains the draft. Save uses the confirmed browser directory
and appends `.btt`; a changed name/directory performs Save As with the same tune
identity/title. Existing backend collision/admission checks remain authoritative;
there is no additional overwrite-specific dialog. Editing and competing mutations are blocked
temporarily; STOP remains available. With current `DIRECTCAP 1` firmware, the
complete frozen RAM Tune is written and verified directly; Save does not request
device application or a session checkpoint. The older scoped candidate path
requires upload, target inspection, named commit and saved-context handoff
capabilities: it checked-commits the Tune, integrity-binds the exact copied backing
before device audio application, then checkpoints the same document. Host
selection/view and mute are retained. See [capability requirements](FILE_FORMATS.md#current-tune-save--save-as-workflow).
File saved, device applied and session checkpoint confirmed are separate facts:
a later handoff/checkpoint failure does not undo a successful named-file write.
Timeout/disconnect may leave the result unconfirmed; mutations are never replayed
automatically. Later edits remain unsaved to the named file, while stopped automatic
checkpoints preserve complete working data under the accepted device context.
The session checkpoint
on screen entry remains separate from these file actions and still requires STOP
acknowledgement and synchronization. Successful Load returns to Pattern stopped.

## Recovery, warnings and listening volume

| Visible action | Windows | Handheld |
|---|---|---|
| Review retained work after reconnect | Ctrl+Left from Pattern | Select+D-pad Left from Pattern |
| Select recovery / confirm replacement | Enter, then Enter again | A, then A again |
| Cancel recovery confirmation / leave recovery | Escape / Backspace | B |
| Stop playback while device state is uncertain | Enter | B |
| Exit during device/storage warning | Ctrl+X or close window | Select+Start twice within 400 ms |
| Raise / lower internal listening volume | No keyboard binding | Physical volume + / - when captured by BTX |
| Cancel an opt-in diagnostic run | Escape / close window | B / Select |

Recovery never starts playback automatically. Physical volume keys remain OS
controls when BTX shows `OS keys`.

Exit stops active or paused playback, waits for confirmed STOP and storage readiness,
synchronizes the latest edits, and closes only after session SAVE acknowledgement.
If STOP or session SAVE fails, BTX logs the specific failure and closes automatically.
Pattern Save remains a manual action.

The preceding exit behavior uses device session SAVE. Retained accepted BTT now
checkpoints through BTSC v1 on Teensy SD; ordinary pattern editing uses legacy BTM.
Both retain the current four-byte view; broader UI remains incomplete. Retained
BTTs now support the existing selected-pattern note, instrument-assignment, NOTE
OFF timing and BPM controls within existing geometry. Preview acceptance, playback
application/publication and SD durability remain separate: edits while Playing
stay in bounded RAM until an acknowledged stopped session SAVE. Complete export
and explicit BTT Save use the same coherent edited music; export alone is not a
save. Rejected/uncertain edits keep the existing readback/reconnect hold and never
authorize replay of a cached draft. Instrument definitions, pattern resizing and
arrangement remain locked; mute/gain policy is unchanged. Details:
[retained edits](FILE_FORMATS.md#retained-selected-pattern-and-bpm-edits-2026-11-29).
Required target: the one Teensy SD current session retains complete working music
plus portable screen/cursor/focus/selection/scroll/waveform context. BTX may cache
it, but recovery and terminal switching cannot depend on host files. LOAD/SAVE
continues to save that SD session before activation: confirmed IDLE needs no new
STOP; otherwise require acknowledged STOP, followed by settled edits/readiness and
successful SAVE. Failure/uncertainty retains the caller and prior recoverable work.
Explicit BTT Save is independent, music-only on Teensy SD, without UI or undo.
New Project is inactive. Future project creation, saving and session activation
details remain deferred. The implemented New Tune action uses the current-session
replacement workflow described above. Persistent undo is deferred.
Failed-exit keep-open/retry versus explicit unsaved-exit UX remains proposed.
See [ownership and transaction contract](FILE_FORMATS.md#teensy-sd-current-session-ownership-contract-2026-11-28).

Details: [Instrument editing](INSTRUMENT_FOUNDATION.md),
[session and file rules](FILE_FORMATS.md), [reconnect recovery](RECONNECT_CONTINUITY.md),
[tempo](LIVE_TEMPO_CONTROL.md), [mute](CHANNEL_MUTE.md),
[handheld mapping](../tools/arkos/README.md) and
[technical verification records](TEENSY_PATTERN_BRINGUP.md).

### BTT in the existing LOAD screen (2026-12-01)

TUNE uses one shared Windows/ArkOS title resolver: active project name when a
project context is supplied, otherwise the accepted BTT filename including its
extension and without directories, otherwise exact `new tune`. The present native
application has no active project context; the dummy JSON title is not a project.
BTT title changes only on validated adoption and remains across navigation,
failed/cancelled LOAD and reconnect with the retained model. Private/candidate
names and highlighted browser entries never supply the title. Full identity is
retained; only proportional glyph rendering is clipped before BPM/PAT/POS.
This title policy also applies to the general Load / Save screen. Project
persistence remains unavailable; `.btproj` is reserved and its precise
representation is open.

Open Load / Save with Ctrl+Left / Select+D-pad Left, choose Load Tune, select a
`.btt` entry and confirm replacement using the existing Enter / A controls.
STOP/session checkpoint entry remains required; recovery Busy is deferred. BTT
LOAD finishes only after complete validated binary download, RAM adoption and
selected-pattern readback. The editor header shows the stable pattern ID. Existing
note/instrument/OFF and BPM controls update the complete host model; edits show
unsaved and rejected playback remains explicit. Complete Tune Save uses the
checked Save/Save As confirmation workflow described above.
Cancel uses the existing browser cancel control; an admitted LOAD can leave a
visible device/host mismatch with the prior draft locked. Explicit confirmed Load
can replace it after validation. Reconnect does not replace dirty RAM automatically.
