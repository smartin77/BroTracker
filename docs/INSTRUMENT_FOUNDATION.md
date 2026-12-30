# Instrument foundation

See the [native instrument-file foundation draft](INSTRUMENT_FILE_FOUNDATION.md)
for saved presets, engine-scoped parameters and the approved BTX/runtime ownership
boundary. Production Instrument visits use binary USB and follow
[D0068](ARCHITECTURE_DECISIONS.md#d0068---confirmed-consistency-takes-precedence-over-transient-recovery).
Keep confirms staged changes, Escape and connection loss restore the last
confirmed state, and an uncertain Keep reply requires read-only Tune
verification. Normal close settles the visit before checkpointing. The text
exchanges below describe earlier firmware.

Agreed Instrument behavior on feature/instrument-screen. Changes to these rules
require explicit agreement with the project owner and a corresponding documentation
update. Physical verification is recorded separately from automated tests.
Pattern opens Instrument directly (no Inventory) with Ctrl+Up on Windows or
Select+Up on ArkOS. With current LIVEEDITCAP firmware, entry captures the source
and Pattern baseline in BTX RAM and begins a Teensy visit; it does not issue STOP
or save a session. Pattern playback continues. Legacy stopped entry retains the
STOP/acknowledged IDLE/edit synchronization/session-save path; failed or uncertain
STOP/save retains Pattern. Pattern Load/Save and exit retain their STOP requirements.

## Pattern-cell selector

Entry captures the originating row/channel/field and original explicit instrument.
Raw IDs 0-98 display as 01-99; 0xff means no explicit update. The source cell's
explicit ID wins; otherwise the nearest preceding explicit ID in the same channel
(including instrument-only events) supplies the initial slot, defaulting to 01.
Lookup never wraps or uses playback history or another channel. Headers and
NOTE_OFF timing fields cannot open Instrument; note-only cells can.
Collection-capable firmware permits inspection of out-of-collection references,
including received IDs beyond 99; legacy entry rejects IDs outside 01-99.

An untouched visit shows the resolved slot alone. A star indicates an outstanding
assignment or definition change anywhere in the visit. When the browsed slot
differs from the resolved entry slot, the suffix is ` * [NN]`. Local drafts,
pending writes and acknowledged differences count. Returning to the entry slot
removes the bracketed number. The star clears when no differences remain,
including acknowledgement of any restoration. An error alone adds no marker.
Keep on the resolved entry slot preserves an empty raw assignment.

See [exact controls](BTX_CONTROLS.md#instrument). Entry focuses Type. Up/Down
(or Windows Shift+Tab/Tab) cycles Type, available Load WAV, and Instrument slot;
the orange frame identifies focus. Left/Right on slot clamps to **01 through N**
(maximum 99), without wrapping or selecting N+1. Browsing keeps the original
resolved slot frozen and leaves the captured cell unchanged. Keep assigns the
browsed slot through normal live Pattern editing. Note/timing data and source
field are preserved. An empty cell becomes an instrument-only event. Byte-identical assignment adds no history or
preview work. Slot stepping requires a known collection, synchronized live Pattern
editing and an unlocked editor. Pending file/publication/transport operations,
disconnect/recovery barriers, a retained Type/WAV draft, or unsettled/failed live
Type/WAV acknowledgement block it. With N=0 there is no defined slot to step to.

Left/Right on Type cycles Sample, MIDI and Sine Synth independently of the Pattern
value-direction preference. For existing slots, changes apply to Teensy RAM during
the visit, including built-in slots. Converting to Sample exposes Load WAV; until
a WAV is chosen the previous playable binding remains and confirmed return is
blocked. MIDI and Synth use their development defaults. Enter/A only activates
Load WAV; it does nothing on Type or slot. Alt+Up/Down, L1 value stepping, 1/2/3 and
X do not edit Type.

Ctrl+Down / Select+Down keeps the live source assignment and all applied Type/WAV
changes made during this visit. Escape / unmodified B restores the original source
cell instrument and every touched existing definition/binding, then restores the
captured cursor. Backspace also cancels through the browser-back mapping. Rollback
uses the retained Teensy snapshot, including original unavailable bindings; it
requires acknowledgement rather than immediately leaving the screen. Neither
return starts playback. Modified handheld B retains its STOP combinations.
Closing BTX is not visit confirmation.

Keep/rollback waits for live definition results, verified working-Pattern application
when the assignment changed, and visit-end acknowledgement. Original Sample sources
remain pinned until the visit ends. Disconnection/recovery or uncertain results may
leave Instrument visible with a pending/unavailable reason; cancellation requests
restoration but cannot promise an immediate offline rollback. Recovery remains an
explicit Pattern action, never automatic. A rejected preparation/installation keeps
the old binding; Load can retry or Escape can restore. An unconfirmed outcome is
reported separately and Escape restores the retained snapshot. Do not infer success
from a locally displayed desired Type or path.

In a retained BTT Tune, Load WAV can replace the resource of an existing
Sample. BTX resolves the acknowledged runtime slot to its stable instrument
ID and prepares a validated resource edit before submitting the request.
Teensy prepares and installs the binding for subsequent triggers. Voices
already playing retain their source. BTX applies the resource edit after
the correlated application acknowledgement and requests fresh Sample identity
and waveform data. Native and imported BTT files use this same path.

Keep confirms the visit. BTX stages live WAV replacements until that confirmation.
Escape restores the last confirmed state. If BTX terminates or the connection
drops, Teensy cancels pending preparation and rolls back unconfirmed changes
using the original binding and source pins. BTX checks the retained Tune before
settling a lost Keep reply. Discarded changes never enter a save or checkpoint.

Keep waits for visit-end acknowledgement before Save and checkpoint become
available. Escape restores the original binding and resource reference.
Rejected or unresolved changes cannot enter a Save or checkpoint. Type and
parameter mutations remain gated for retained Tunes.

Capable firmware pairs the visit number with a separate BTX process identity.
A visit ends when its connection is lost. Automatic rollback restores touched
Instrument bindings and releases their affected voices. The original source
pins remain until restoration finishes. Reconnect leaves the transport and
unrelated Tune edits alone.
See [session continuity](RECONNECT_CONTINUITY.md) for the ownership contract.

When the device rejects a live EDIT or RESTORE before dispatch, it returns the
request ID and a failure result. A rejected edit leaves the acknowledged Sample
identity available for waveform selection when the draft returns to Sample.
Escape ends an unchanged visit after the device acknowledges END. When a
RESTORE is rejected while a change remains outstanding, the visit keeps the
rollback snapshot and Escape can explicitly retry. Shutdown ends an unchanged
visit before requesting checkpoint readiness and waits for acknowledgement.


Outside the live slot Keep path, a changed reference requires STOP. Keeping an
unchanged resolved entry slot preserves its raw assignment. There is no queued automatic assignment across safety barriers.

## Definitions and read-only availability

Teensy is authoritative. `kDevelopmentInstrumentDefinitions` initializes the single runtime
`InstrumentDefinitions` authority: raw0/display01 Sample `Samples/test2.wav`,
02 MIDI, 03 Sine Synth, 04 Sample `Samples/test3.wav`, 05 Sample `Samples/test.wav`.
IDs identify instances, not Types. Definitions carry only Type and an optional
resource reference. The existing playable binding table is derived boot output,
not a definition registry: preparation failure omits playback but retains the same
ID, Type and reference. No replacement instrument is substituted. Existing binding
order, sample ownership, 80% fixture gains, timing and routing remain unchanged.

Preparation/inspection reports supply the immutable boot-preparation snapshot separately;
Prepared is not a guarantee against future streaming I/O errors. Sample status may
be Prepared, No sample selected, Resource unavailable, Preparation failed,
Not prepared or SD unavailable. Missing/open-failed resource is distinguished from
an inspected resource that failed validation/preparation. MIDI definition reports
External MIDI device unknown; neither definition nor this exchange proves an
external receiver is present. Synth reports Ready. No audio callback accesses
files, allocates memory or mutates definitions.

New firmware advertises both `BTINS1 CAP 1` and `BTINS1 CAP 2`. New BTX prefers
`BTINS1 GET 2 raw_id`, receiving exactly
`BTINS1 STATE 2 raw_id type availability reference`. Raw IDs are 0-98;
Type is 0 undefined, 1 Sample, 2 MIDI, 3 existing sine Synth. Availability codes
are 0 undefined, 1 prepared/ready, 2 no resource, 3 resource unavailable,
4 preparation failed, 5 not prepared, 6 storage unavailable, 7 external MIDI
unknown. This legacy v2 resource is a single ASCII path token (maximum 63 characters)
or `-` for none. Current negotiated long-path facts use GET/STATE 3 and the
[bounded shared path extension](SAMPLE_PATH_STORAGE.md); no path is truncated. Parsers enforce matching
Type/status/reference combinations; undefined is not an unavailable Sample.

`GET 1` / `STATE 1` semantics remain frozen binding facts for older hosts. New BTX
on CAP1-only firmware reports the binding Type with availability/resource Unknown
(legacy firmware); absent legacy binding is Unbound (legacy binding only), never
claimed to prove undefined. Unknown/disconnected/awaiting facts remain distinct.
Selection changes and disconnect clear all cached extension facts. Only negotiated,
valid, matching-ID replies are accepted; late legacy replies cannot replace v2 facts.
The Instrument screen shows Type, Availability and Resource separately.

Definitions start with the five firmware development instruments when no session
is restored. Temporary BTM session persistence now stores the entire authoritative
table, including unused and appended definitions; restore preserves slot numbers.
Legacy sessions without a table use the original five. Deletion and renumbering
remain deferred. Sample paths can be replaced through the live workflow below.

A valid definition is structurally complete: Sample requires a valid SD-relative
WAV reference; current MIDI and Sine Synth require only their explicit Type.
Definition validation does not open or prepare WAVs. An unavailable Sample remains
a defined instrument, contributes to N, and retains its WAV reference and Pattern
references. It stops/produces no Sample voice rather than substituting another
instrument. A malformed definition rejects the entire session before activation.
The stopped foreground and boot restorer now prepare selected SD WAVs by saved
path through the shared streaming engine, including non-development assets. Up to
16 cached sources (including three reserved development sources) can be retained
at once; unreferenced dynamic entries are reusable after stopped replacement. Exceeding source capacity rejects a new commit; saved definitions whose
resources cannot be prepared remain defined and unavailable. See the temporary BTM and standalone
Pattern rules in [FILE_FORMATS.md](FILE_FORMATS.md#temporary-btm-session-version-1).

## Text presentation and deferred work

The production shared renderer uses existing Terminus 14 bitmap text and the
existing translation catalog, with stable Type, Name, Load, Save, Root Note and Fine Tune
rows. Load is enabled for the default Sample draft in the trailing undefined slot and
for defined Samples, including unavailable resources.
Instrument file Save is deferred. With current firmware, defined Samples expose
Root Note as a BroTracker note name and Fine Tune as two decimal digits. Left and
Right step Root Note by a semitone and Fine Tune by a cent. Holding a Fine Tune
arrow accelerates the steps. Both values clamp at their endpoints.
Both arrows remain visible at the endpoints. BTX displays C-3 and 00 while
waiting for tuning metadata or when connected to firmware without tuning support.
Edits require a confirmed Sample baseline from compatible firmware.
Transpose remains undecided. Sample waveform/parameters together, graphical
Synth controls, presets and engine parameter editing are deferred. Browser audition
behavior is documented below.

## Session snapshot

Revised ownership (2026-11-28): exactly one current session on Teensy SD must
retain the complete working tune and portable UI, independently of explicit BTT
Save. Teensy owns application/realtime/session authority; terminal switching must
not require the previous host's files. The current bounded BTM snapshot below
is incomplete: its whole development definition table is not the whole lossless
BTT instrument collection. Preserve original saved paths/settings, unused and
unavailable definitions and optional unknown data through the lossless document;
never reconstruct them solely from representable runtime slots/facts. Screen,
focus, selection, scroll, return context and waveform zoom must be retained where
applicable, with safe cross-terminal fallback. Persistent undo is deferred.
See [the ownership contract](FILE_FORMATS.md#teensy-sd-current-session-ownership-contract-2026-11-28).
Accepted-BTT explicit stopped session SAVE/boot now preserves the whole lossless
document in [BTSC v1](FILE_FORMATS.md#complete-accepted-btt-sd-session-btsc-version-1),
including unavailable/unused definitions and original settings/paths. Runtime
admission is separate and may block playback without losing saved music. Ordinary
working overlays and broader UI metadata remain deferred.

See [format](FILE_FORMATS.md#instrument-foundation-session-snapshot-2026-11-09).
Legacy stopped Instrument entry requires snapshot-capable firmware; otherwise
Pattern shows an update-required reason. Current live entry uses the RAM visit
snapshot instead of an entry-time session save.
Temporary BTM reuses the candidate/previous writer and retains host cursor plus
audio-owner mute mask with the working Pattern, BPM and definitions. Legacy BTWS
v2 remains readable. Legacy sessions
load with default cursor/unmuted channels. View data is main-owned and never sent
to the realtime player. Fresh hosts restore saved view; surviving hosts retain
current view and existing reconnect recovery. Boot mute restoration uses SubmitMute
and its audio-owner acknowledgment, never a reconnect write or automatic START.

Representative actual-renderer BMPs, build/test logs, report and complete diff are
in ignored `diagnostics/instrument-foundation/`. Owner should review 640x480 text,
provisional navigation, Windows/handheld chord behavior, snapshot power-cycle and
running reconnect on physical devices. Automated results are not physical proof.

Cursor restoration validates the full stored pattern dimensions, including valid
rows beyond the existing 32-row viewport. It does not resize a pattern or implement
paging; the separate 64-row paging/layout policy remains deferred.

## Numbered collection and trailing undefined slot

Instrument numbers are 01-99 (wire/raw IDs 0-98). Defined instruments occupy
consecutive slots 01 through N. Teensy reports N through `BTINS1 COLLECTIONCAP 1`,
`BTINS1 COLLECTION GET 1` and `BTINS1 COLLECTION STATE 1 N`. Valid counts are
0-99 inclusive, derived from the definition table, including unavailable Samples.
Pending/unknown is distinct from confirmed zero. Disconnect invalidates the count;
reconnect reacquires it. Repeated capability lines do not repeat queries.

Pattern value selection and confirmed-return validation use **01 through
min(N + 1, 99)**, inclusive:

| Confirmed N | Defined | Sole trailing undefined slot | Selectable |
|---|---|---|---|
| 0 | None | 01 | 01 |
| 5 | 01-05 | 06 | 01-06 |
| 98 | 01-98 | 99 | 01-99 |
| 99 | 01-99 | None | 01-99 |

This is an ordinary numbered slot, not a transient New Instrument action.
Pattern displays and may store its actual reference through normal history/preview.
An empty Pattern uses the same pool bounds. Numeric editing and assignment wait
while a capable device's count is pending; Clear remains available on otherwise
editable Instrument fields, preserving the note/timing and existing lock/OFF rules.
Legacy firmware retains its 01-99 behavior after snapshot readback.

The **Pattern** instrument value range includes N+1 when N<99; select that
reference on Pattern, then Ctrl+Up / Select+Up opens it. In-screen live slot
stepping only selects defined slots 01-N. The trailing slot reads **Not defined
yet** and defaults locally to Sample. Out-of-range stored references remain
inspectable/cancellable, but only an in-bounds reference can be assigned on return.

Notes using undefined valid references (01-99) stop that channel's voice, retain
the logical reference and never fall back to a prior/other instrument. An
instrument-only event updates the logical reference without triggering a note. They are safe in preview,
publication and rendering. Invalid legacy bytes can still be retained in stopped
metadata for inspection/repair; normal pitch/timing/shape validation remains.

## Draft qualification and confirmed return

New-slot editing is a local draft, separate from existing-slot live editing.
An untouched undefined draft stays undefined.
A Sample draft qualifies only with an assigned sample reference; choosing Sample
or changing volume/pan without a sample does not qualify. Resource preparation
success is separate from definition identity. Sample Load opens the Teensy WAV
picker described below; volume/pan editing remains deferred.

**Temporary development exceptions:** explicitly choosing MIDI or Sine Synth
qualifies even with default parameters. An implicit default type never qualifies.
Use the focused Type field's Left/Right controls on both hosts to make an
explicit choice; the retired numeric/X shortcuts do not change Type.

Ctrl+Down / Select+Down confirms the trailing-slot draft while stopped. During
playback it retains the draft with a STOP-required reason. If ineligible, return
normally and assign the numbered undefined reference; N stays unchanged and N+2 remains
unavailable. If eligible, confirmed return **commits the definition on Teensy**
first. The host advances its confirmed N and exposes the next slot only after
successful acknowledgement, then assigns through the existing Pattern history,
preview and source-cursor restoration paths. Failure retains Instrument, its draft,
the original source cell and the old confirmed count, with an error. Disconnect,
editor and retained-work recovery barriers still apply. A byte-identical Pattern
assignment creates no unnecessary history/transport work.

Escape / unmodified B discards the local draft and returns without a new assignment,
restoring the captured cursor and preserving an already stored reference. This also
works during disconnect/recovery and pending screen entry. It never starts recovery
or playback. An already transmitted definition commit still finishes acknowledgement
coordination, but cannot assign the cancelled source or reopen Instrument. Cancellation
cannot undo a definition that Teensy has already accepted after confirmed return.
Late entry-save replies cannot reopen a cancelled screen. Closing BTX is never
assignment/definition confirmation. Enter activates the focused Instrument field; modified handheld STOP chords retain STOP.

The separate **Save** command is reserved for future file operations and is outside
this workflow. New-slot DEFINE still requires STOP/storage readiness; the shared
session snapshot durably includes definitions in temporary BTM.

## Bounded definition commit extension

New firmware advertises `BTINS1 DEFINECAP 1`; older firmware remains usable for
inspection/numbered selection, with unavailable commit reported honestly. The host
sends legacy `BTINS1 DEFINE 1 request expected_count type reference` (63-character
ASCII token, or `-`), or negotiated DEFINE 2 with an encoded full path. Teensy requires stopped/storage-ready coordination,
exact expected count, available capacity and a qualifying definition. MIDI/Synth
append their existing binding types. New Sample commits require successful
foreground preparation before the bounded binding/definition append; SD I/O is
never performed under the interrupt guard or in the audio callback. Failed
preparation leaves N and the originating cell unchanged. Boot restore separately
retains valid unavailable definitions. Existing prepared paths share immutable
source ownership.

Reply: `BTINS1 DEFINED 1 request result count`. Result 0 succeeds; 1 malformed,
2 stale/full collection, 3 not ready, 4 invalid definition/resource, 5 binding
installation rejected, 6 WAV preparation/format/read/source-capacity failure,
9 bounded shared path-storage capacity exhausted (previous binding retained). Identical retries of the last request replay its result;
expected-count checking prevents duplicate creation. The host does not advance N
on rejection/timeout, nor automatically retry an uncertain commit. Reconnect
reacquires authoritative facts. Identity CAP1/CAP2 formats remain unchanged.

## Sample Load for the trailing slot

The trailing slot defaults to Sample. Focus **Load WAV**, then activate it with
Windows Enter or handheld A. The shared picker lists regular `.wav`/`.WAV` files
and folders on Teensy SD, using the BTX startup chain `/Samples` -> `/BroTracker`
-> `/`. Only missing candidates trigger fallback; an empty directory is valid and
other SD errors remain visible. It uses the existing bordered list and paging controls. Hosts never browse their local filesystem. Up/Down selects an entry;
Enter/A opens a folder or chooses a WAV and returns to Instrument, setting only the draft SD-relative
path (for example `Samples/kick.wav`). Escape, Backspace or B in the
picker returns to Instrument with the previous draft intact. Escape/B in Instrument
discards the draft and returns to Pattern with its source cell unchanged.

Ctrl+Down / Select+Down confirms return. Teensy validates and prepares the WAV while
stopped, then acknowledges the definition before the host assigns its slot and
exposes the next trailing slot. Unsupported/missing/read-failed WAVs or rejected
binding installation retain Instrument, the draft, old N and the original cell;
the reason is shown. Choosing a filename is not a definition commit or audition.
Enter/A activates Load. Existing-slot live editing is described below.

Supported files use the existing RIFF validator: PCM16, mono, 44100 Hz, nonempty
sample data and bounded metadata/chunk traversal. Current filenames may contain ordinary spaces and use any case of `.wav`; the
validated full SD-relative path is bounded at 255 ASCII bytes. Folder navigation,
audition, assignment and persistence use the same bound. Legacy WAVLIST retains
its original filename rules. See [path storage](SAMPLE_PATH_STORAGE.md). The Teensy browser supports directory
navigation. Sample parameter editing remains deferred.
Replacing a saved Sample path requires the explicit confirmation below. Temporary BTM stores the path
unchanged. Boot prepares it again by path; missing or failed resources keep their
slot, definition and Pattern references, report unavailable, and never substitute
another sound. Development resources at `Samples/test*.wav` remain compatible.

## Existing-slot WAV browsing and replacement

Focus Load WAV and press Enter/A. Its transport gate is confirmed stopped
transport or a ready live Instrument visit. The other guards still require
Sample Type, browser capability, no open picker or confirmed-return operation,
no user-action/recovery barrier and no pending file, transport or publication
operation; live-edit firmware also requires no pending definition commit.
A defined unavailable Sample remains eligible and shows a load warning.

Choosing a different path from a current Sample opens an old/new-path confirmation.
Escape/Backspace/B declines it and returns to Instrument with the current binding.
Enter/A accepts the candidate; it is not confirmation of the whole visit. Both
WAV selection and replacement acceptance start live preparation when
`StageLiveSample()` accepts the request. If live staging is unavailable, the
candidate stays local, including with current firmware. It can apply through
stopped confirmation only when the controller reaches that fallback path. If the
visit already has a live assignment or tracked live definition edits
(`live_assignment_ || HasLiveTypes()`), Ctrl+Down / Select+Down rejects an unapplied
Type/WAV draft before reaching the stopped fallback, even after STOP. The screen
asks to discard the draft or cancel before returning. When live staging succeeds, Teensy prepares
incrementally outside the audio interrupt guard, then installs the binding and
definition together.
Failure retains the old definition/binding and count; the screen reports the reason.
Slot identity and all Pattern references remain unchanged. Same-type Sample
replacement preserves Root Note, Fine Tune and level. Conversion to Sample and
new Sample definitions start at C-3 and Fine Tune 00.

Tuning edits use the live Instrument visit and require an acknowledgement.
They change pitch for subsequent triggers while Pattern playback continues,
including on channels already sounding. The active voice keeps its trigger-time
pitch. Keep retains the two values through normal session saving. Cancel restores
both values from the visit baseline. Sample Browser audition uses the source WAV
pitch and speed. Older sessions without tuning fields default to C-3 and 00.

Pattern transport continues through replacement and restoration. Voices belonging
to the replaced binding are released (including MIDI cancellation); this is not
a Pattern STOP or timeline reset. Future events use the replacement binding.
Ctrl+Down keeps these live changes; Escape restores all touched slots for the visit.

LIVEEDITCAP uses VISIT BEGIN/READY, EDIT/REPLACED, CANCEL, RESTORE and VISIT
END/ENDED coordination. The original definitions, bindings and availability are
retained, and original sources pinned, for rollback. SD work stays in foreground;
source capacity remains bounded and preparation can fail without replacing the old
binding. When live staging is unavailable, candidates remain local. Only when the
confirmed-return guards allow the stopped fallback can RELINKCAP/REPLACECAP
transactions apply them; STOP alone does not bypass the live-visit draft guard.
Their result/uncertain-outcome rules still apply. Temporary
BTM stores the resulting authoritative table and paths; boot prepares by path and
retains unavailable definitions without substituting sounds.

If a terminal leaves an active visit behind, another visit can claim it once
there are no pending live edits or outstanding rollback changes. A visit with
unrestored edits retains its exact rollback snapshot and reports BUSY to another
visit ID. Paused Load WAV still requires the ordinary ready live visit and all
transport, browser and recovery guards.

## Teensy SD directory browser

On Sample Browser entry, BTX requests an exact initial listing of `/Samples` on
Teensy SD. A missing-directory result advances to `/BroTracker`, then `/`; no
other error triggers fallback. Empty directories count as successful opens. The
first successful listing is reused as the first progressive batch, without a
second open/probe. The header changes only to a confirmed opened directory.
Progressive continuation and explicit folder navigation do not run this startup
chain. BTX sends the directory-listing request with Teensy's automatic-parent
fallback disabled, so read errors are surfaced rather than hidden. No directories
are created by browsing.

The separate **instrument-file Load** action has no browser implementation yet.
Its intended independent startup chain is `/Instruments` -> `/BroTracker` -> `/`,
also missing-only, accepting empty directories and surfacing other SD errors.
This is distinct from the existing **Load WAV** action and its Sample Browser.

Subdirectories and all WAV filenames appear together in directory scan order. Below
the SD root a visible `..` opens the parent. Enter/A opens the selected folder or
stages the selected file's complete SD-relative path. Escape/B cancels to
Instrument, preserving the previous draft. Modified screen chords retain their
existing meaning. See [exact controls](BTX_CONTROLS.md#sample-browser).

Empty listings show `No supported samples`. Missing-directory and SD read errors
use the approved single-line folder messages and preserve the last fully listed
directory and selection. WAV metadata and rejection reasons come from the actual
firmware validator; applying a candidate still prepares it again. A file whose full
SD-relative path exceeds 255 bytes stays visible but cannot be selected. Directory
paths must also fit 255 bytes and the validated component
character rules. Browser paging, file opens and directory reads run on Teensy in
foreground code using the shared SD read guard. Active live visits use bounded
background browse jobs paced behind streaming refill/headroom; the legacy path
still requires stopped transport. Windows and ArkOS render the same confirmed listings and never enumerate their own disks.


## Sample Browser validation and stereo import follow-up

The Sample Browser uses the complete host viewport: confirmed SD path at the top,
a scrollable list through the remaining middle area, and exactly one status line
at the bottom. Diagnostics and repeated control hints are hidden. Directory rows
(including `..` below root) show the sample count without file metadata. Empty
listings show `No supported samples`; navigation failures use `Folder not found` or
`Unable to read folder`, while retaining the last confirmed directory/list.

All WAV filenames remain visible, including invalid and unsupported files;
unrelated files are excluded. Teensy reads actual metadata with the same bounded
`InspectWavMetadata` validator as streaming preparation, without reading PCM.
Current firmware scans at most 64 directory entries and returns at most eight
rows per batch. Each foreground turn performs at most one directory operation or
bounded metadata read; the existing per-file chunk limit applies. The first batch
is usable immediately, and further batches fill the 24-row viewport and append
without resetting highlight or scroll. BTX does not wait for a full-directory scan,
sort or metadata pass. Only this directory is listed. The footer shows
`NN samples read` as WAV entries arrive, excluding folders and the parent row;
selected-file facts and errors remain alongside it, and the completed count stays
visible. Folder changes and browser exit invalidate outstanding listing replies.
Metadata/results travel with the correlated listing, so moving the highlight does not issue metadata SD reads.
A supported file displays its actual PCM format, bit depth and sample rate. Rejected files
display the corresponding approved reason on that single line. Enter/A on a
rejected WAV leaves the browser and Instrument draft unchanged. Live application
(existing slots) or confirmed return (new slots) revalidates/prepares supported
candidates before defining or replacing a binding; listing metadata is not a
preparation acknowledgement.

Current streaming supports PCM16 mono at 44100 Hz, not stereo WAV, IFF or 8-bit
samples. Future stereo import may either downmix to one mono sample or split the
left and right channels into two separate mono samples. Both import options and
their controls are deferred; this change does not implement conversion or splitting.


## Manual Sample Browser audition

P on Windows / X on ArkOS auditions the highlighted supported WAV while
Stopped, Paused or Playing on firmware that advertises live audition. Older
audition-capable firmware allows this only while Stopped. Enter/A chooses a WAV
or opens a directory. Navigation and row selection are silent; directories and
unsupported WAVs cannot audition. Pressing P/X again replaces active or queued
audition and restarts at frame zero. Holding the control does not retrigger.

Settled retained BTT Tunes use the same audition path for native and imported
material. Load, storage recovery and bulk transfer keep their existing exclusion
for PLAY. CANCEL remains available to stop audition and drain its own preparation.
On the framed link it also cancels a covered PLAY waiting in the command slot.

Audition uses the existing Teensy SD streaming engine with a separate ninth voice
ring (4096 frames), the bounded immutable start (2048 frames) and bounded refill
reads. It does not load an entire file or truncate playback to a preview duration.
Supported [WAV formats](SAMPLE_FORMAT.md) play through EOF at their original
pitch and duration without instrument tuning or Pattern tempo input. Listening volume
still applies. Audition never changes bindings, source-cell assignments, WAV drafts
or Pattern transport. Pattern refill has priority. Audition preparation can wait
for streaming headroom, and an audition underrun stops the audition voice.
Changing folders, leaving the browser or losing the connection cancels active
and queued work. Cancelled or superseded preparation cannot start audio.
Unused dynamic sources are reclaimed after the voice releases them.

`BTWAV1 CAP 1` advertises stopped-only audition. `BTWAV1 CAP 2` also permits
Paused/Playing audition during an active Instrument visit. BTX sends
`BTWAV1 PLAY 2 request encoded_resource` after BTPATH1 negotiation, or legacy
PLAY 1; `BTWAV1 CANCEL 1 request` is unchanged. Resources use the bounded
255-byte SD-relative path rules described in [path storage](SAMPLE_PATH_STORAGE.md). `BTWAV1 RESULT 1 request result` is
correlated to the latest host request. QUEUED reports admission. Result 0 confirms
voice start, 1 means invalid request,
3 transport/coordination unavailable, 4 preparation/playback setup failed,
8 streaming underrun, 9 shared path storage exhausted, 10 preparation timeout.
Queued device preparation expires after 12 seconds. BTX also cancels after
12 seconds without a result. Cancelled work cannot start and retains SD ownership
until its cleanup completes under the existing refill priority.
Firmware checks transport, visit and coordination readiness independently of
the host gate. Preparation runs outside the audio interrupt guard. The audio
owner renders prepared streaming PCM. Automatic preview remains deferred.
Mouse wheel moves the highlight, a click selects a visible row, and a double-click
uses the same validation and confirmation as Enter/A. See
[Sample Browser controls](BTX_CONTROLS.md#sample-browser).

Manual audition checklist

- With current firmware, audition a supported WAV with Pattern Stopped, Paused
  and Playing. Verify original pitch/rate, an unchanged Instrument draft and
  unchanged Pattern transport. Under streaming load, check that Pattern refill
  keeps priority over audition.
- Hold P/X and verify no repeated starts. Press again during playback or while
  preparation is queued and verify restart at frame zero. Highlight a different
  WAV and press again to replace the previous audition.
- Use a long WAV to check streaming through EOF when headroom is sufficient.
  Directories and unsupported WAVs remain silent. On CAP 1-only firmware, also
  verify P/X is unavailable while Paused or Playing.
- Change folders or leave while audition is active and while preparation is
  queued. Check for silence from the audition voice, no late restart and no loss
  of Pattern audio during Play. Repeat to check resource reclamation.

## MIDI channel and descriptive fields

Channel is editable from 1 through 16 on a defined MIDI instrument with
compatible firmware. Field navigation includes Channel, and Left/Right clamps
at the endpoints. The displayed channel is the acknowledged device value.
Changes use the existing live visit, acknowledgement, Keep and rollback.
Keep retains the channel and schedules a normal session save. Cancel restores
the exact entry channel and binding. A new MIDI definition, including a Type
conversion, starts at channel 1 on Teensy. Successful live MIDI edits return
the applied channel with the acknowledgement so Channel is editable even
while the general instrument readback is pending. Legacy MIDI definitions
without a stored channel migrate to the former default of 12. See
[BTM version 3](FILE_FORMATS.md#btm-version-3-midi-channels). Future Tune and Project
formats must carry each MIDI instrument's channel.

Name is the instrument name. Sample currently derives it from the acknowledged
WAV filename. MIDI and Sine Synth Name values are undefined. Description is
short informational text. Future Sample Description may use WAV Title, and
MIDI/Synth descriptions may use device identity, bank or patch information.
Unavailable values are empty and do not affect modification markers.

BTX caches the filename derived from the existing resource readback, reusing
it until the acknowledged resource changes, becomes unavailable or refreshes
after reconnect. These fields add no metadata polling, SD reads or audio
callback text processing. There is no transfer for empty metadata. See
[D0041](ARCHITECTURE_DECISIONS.md#d0041--host-responsibilities-and-realtime-authority)
for playback priority and terminal assistance.

## Sample waveform

The Sample panel displays the acknowledged, prepared WAV from Teensy SD.
An unacknowledged selection cannot supply waveform data. Missing or
unprepared sources, read failure and older firmware show Waveform unavailable.
BTX draws received FIT columns as they arrive. Unobserved columns have no
waveform trace, partial columns use a muted color, and observed extrema become
exact for each column as coverage fills. Approximate FIT readiness and complete
PCM coverage are separate. Stereo FIT uses the arithmetic mean of L and R per
frame; native interleaved stereo PCM is retained and playback stays stereo.
Preview, Zoom 1x, Fit, Set Start, Set End and the endpoint markers remain
display-only.

### Source and cache identity

A capability-gated GET supplies the zero-based slot and exact acknowledged SD
path, encoded with the existing path token. Teensy matches the path to its
definition, then resolves the actual prepared playback binding. The reply
carries a boot-scoped source generation plus validated frame count, native
rate, channels and bit depth. A source generation is assigned when a file is
prepared and survives alias bindings and exact rollback of the pinned source.
Reclaiming and preparing a source, even at the same path, assigns a new
generation. Supported PCM matches the production playback validator.

BTX revalidates the binding on slot changes and screen entry before showing
any cached entry. Four entries retain partial or complete native PCM,
merged half-open original-frame ranges, and a 598-column FIT summary.
New sources replace entries in insertion order. The key is the connection
session, source generation and geometry. Acknowledged replacement selects the
new source, and exact rollback can reuse the old generation while retained.
PCM is allocated lazily in 16 KiB pages with a 32 MiB limit per entry (128 MiB
total PCM, plus page/range metadata and peaks). A source exceeding the cache
can still display an approximate FIT; gap filling stops at the entry limit.
Unallocated bytes never count as received. Disconnect invalidates live generation
keys; disk reuse requires fresh validation.
Playing allowance history is tracked separately for 16 generations; older
evicted generations are treated as exhausted.
The runtime treats prepared SD resources as immutable while mounted,
as playback does. Offline card edits or media replacement require remounting
by restarting Teensy. Live external edits and SD hot swap are outside the
supported storage lifecycle.

### Foreground transfer and playback priority

`BTWAVE1 FPCAP 1` enables `BTWAVE1 GET 2` with the same request ID, slot
and path fields as GET 1. An accepted request sends the usual META followed
by `BTWAVE1 FP 1 <request> <generation> <file-size-hi> <file-size-lo>
<pcm-offset> <prefix-bytes> <digest-hi> <digest-lo>` on one line. The
digest is FNV-1a 64 of up to 4 KiB of the prepared native PCM prefix.
File extent and PCM geometry come from the existing inspection. Capturing
the fingerprint adds no SD reads. It does not include modification times,
which are not collected by that inspection. Changes beyond the prefix that
preserve the file extent and geometry may go undetected.

BTX checks request and live source generation before accepting the record.
Only the first GET on selection requests it. GET 1 remains available to older
BTX. The live generation guard remains independent of disk identity.

### Persistent terminal waveform cache

This cache is rebuildable terminal-derived data, not the authoritative current
session or a complete musical snapshot. Its current durable lineage originates
from the Teensy SD save acknowledgment. Session format evolution must switch
cache identity/cleanup only after the device checkpoint is durable and reconciled;
unknown/uncertain identities must not delete recoverable state. Preserve source
validation, live-generation guards and current quota behavior. Project cache
packaging, sample copying and new filesystem/benchmark work remain deferred.

BTX uses `[btx] waveform_cache_mb` in executable-relative `config/config.ini`.
The default, zero, keeps an on-disk cache for the current durable saved-session
lineage with no separate session disk quota. Ordinary saves, autosaves, Pattern
loading and reconnect keep that lineage. Once another durable lineage is
confirmed, BTX removes files from the previous session namespace. A missing,
unknown or unpersisted lineage causes no deletion. Future create/load-project
operations must establish a new durable lineage before switching namespaces.
A positive whole-number value retains namespaces across lineages with an LRU
limit in decimal MB (1,000,000 bytes). The two modes use separate directories.

The base is `%LOCALAPPDATA%/BroTracker/waveforms-v1` on Windows or
`$XDG_CACHE_HOME/BroTracker/waveforms-v1` on ArkOS, falling back to
`~/.cache/BroTracker/waveforms-v1` when the XDG path is unset or relative.
The subdirectory is `session` for zero and `shared` for a positive limit.
Each journal key includes the durable lineage, exact validated WAV path,
native PCM geometry and versioned prepared-source fingerprint. The live token
and wall-clock timestamps do not participate in source identity. The fingerprint
can miss changes outside the inspected prefix. Cached replacement and rollback
sources are independent and require fresh correlated validation.

Journal format v1 uses a checksummed little-endian header with magic/version,
fingerprint version and fields, PCM geometry and length-prefixed path. Append
records contain exact PCM byte offset, length, CRC-32, and native PCM. Replay
bounds-checks offsets, size and frame alignment; it ignores the suffix at the
first corrupt or interrupted record. The next successful write trims the
uncommitted suffix. Missing bytes never materialize as silence; BTX rebuilds
FIT peaks and frame coverage from received records. A single native worker
batches and flushes appends outside UI service, and shutdown drains queued
writes. Forced exit can lose the unflushed tail. A terminal instance that
cannot take the cache's user-local lock, or encounters a disk error, can still
use the RAM cache. Positive budgets count complete journal files including
headers and record overhead. No temporary copy is needed. The writer leaves
the current entry pinned and skips a batch if it cannot fit after eviction.
Recency uses an increasing stored ordering rather than current OS wall time.
The existing per-entry RAM/acquisition limits remain in force.

After a fresh correlated fingerprint, hydration runs before PCM credits.
A complete hit can display in Playing, including stereo. Partial coverage
uses bounded credits for missing ranges and existing Playing admission
and stereo deferral. Disk waits do not charge the six-second PCM allowance;
the existing metadata wait still counts. An unavailable fingerprint or
slow disk falls back to live/RAM behavior. Only samples already selected
for visualization acquire waveform data.

`BTWAVE1 CAP 3` advertises support. GET replaces the current transfer, NEXT
grants one credit for a request ID and exact PCM byte cursor, and CANCEL
discards matching work. After GET validates the same source generation and
geometry, RESUME can grant the first credit at any frame-aligned byte
offset. Later credits require the exact cursor. BTX starts a fresh GET to
jump between disjoint ranges, keeping one credit outstanding. DATA carries
raw PCM as hex. A stopped waveform reply can exceed the 639-byte device command
limit. BTX reassembles framed replies in a host buffer sized for a full waveform
line. The Teensy command workspace and individual frame limits stay unchanged.
BTX validates request ID and expected byte offset and retains only newly covered
PCM. The optional `BTWAVE1 RANGECAP 1` capability adds
`BTWAVE1 RANGE 1 <id> <offset> <bytes>` for refinement. It reads a frame-aligned
slice within the validated source, with the requested size as a ceiling.
Older firmware uses GET/RESUME at discontinuities. Its fixed-size replies can
overlap an already cached range when a gap is smaller than a reply. BTX keeps
one copy of those frames. A credit
times out after 12 active seconds. Intentional playback deferral freezes
the deadline and still accepts an already outstanding response or error.

Teensy uses the existing prepared file handle and a scoped SD read guard for
one positional read per credit. The production serial FIFO accepts the bounded
reply when the output lane is idle and has room for the whole line. Playback refill, control, storage, audition, preparation and browser
work take precedence. A read also requires no refill demand and sufficient
audio headroom. The guard uses the existing reserve and accounts for the
largest waveform read observed so far.

Playing allows at most 64 PCM bytes per response and one read per 25 ms or
slower. Stopped and Paused allow up to 768 PCM bytes per credit. The player
silences voices and stops timeline advancement on Pause while retaining
logical continuation. A queued control request or pending acknowledgement
defers waveform service. The next credit uses the fresh applied transport
state. On START or CONTINUE, at most one already transmitted high-budget
reply can still be in flight. It is bounded and the next reply uses the
Playing budget.

BTX reads sources up to 4,096 frames and 16 KiB completely in its initial
pass. For larger sources, it divides the timeline into strata targeting one
window per 12 FIT columns, easing toward one per 24 around three seconds.
It also caps the count by bytes relative to the idle reply size, with at least
four strata. The first and last windows anchor the endpoints; the other
positions are deterministically jittered within their strata. Endpoints
and then subdivisions across the timeline arrive first. Each target covers
64 PCM bytes, with actual replies up to the current transport limit. The FIT
overview is ready when all target intervals are covered. Refinement selects
a window centered in the largest missing interval, breaking ties by earliest
frame. It reduces the window to the gap size when necessary and repeats across
the timeline until coverage is complete or the cache limit is reached. Original coordinates
and PCM remain available for future viewport refinement. Zoom and sample editing
are outside this change.

While Playing, new stereo PCM acquisition defers after metadata validation;
a completed cache remains displayable. Mono admission estimates only the
remaining initial overview against six cumulative playing seconds. The
estimate uses the existing conservative credit/hex estimate and adds 75 ms
per distributed target for GET/META overhead. Playback time is charged
across screen visits and transport changes; BTX stops granting credits if
the allowance expires. Once the overview is ready, each mono refinement credit
must fit the remaining allowance, including GET/META cost on legacy
discontinuous reads. Paused and Stopped acquisition continues with their
existing bounded credit size. No waveform aggregation runs in the audio callback.
See [D0041](ARCHITECTURE_DECISIONS.md#d0041--host-responsibilities-and-realtime-authority).
Hardware timing and underrun margins still require device measurements.

### Deferred short-sample waveform fidelity

The owner observed visually rough Instrument waveforms after importing JOES04.
The cause remains unverified. Evaluate preferring complete PCM acquisition
for eligible short samples, with sparse initial acquisition and progressive
refinement retained for longer samples. Start the evaluation with samples
around one to two seconds, especially those originating from 8-bit sources.

Base eligibility on actual prepared PCM geometry, including frame count,
channel count, bytes per frame and estimated transfer cost under the current
transport limits. Duration and original source bit depth guide test selection.
Measurements on Windows and dArkOS will determine the final thresholds.

FIT displays the full sample duration even with partial PCM coverage. Complete
coverage means BTX holds every prepared PCM frame and can evaluate accurate
per-pixel extrema over each displayed interval. Evaluate sample-level drawing
where future zoom resolution permits it. Reuse the existing BTX waveform
acquisition, cache and renderer, and keep waveform processing on BTX.
Preserve Teensy's realtime playback and refill priority, bounded SD access
and transport-dependent acquisition limits.

### Binary USB fixtures

The native binary fixtures use the existing Instrument collection and
binding commits, SD preparation, retained Tune stable-ID map, visit
rollback, and cooperative Sample Browser audition. They also connect the
BTX waveform scheduler and cache to the bounded foreground PCM pull
fixture. The production CDC handlers continue to use their current wire
format. See the [binary USB Instrument messages](USB_APPLICATION_PROTOCOL.md#instrument-fixture-messages).

Instrument-screen note audition remains separate deferred work.
