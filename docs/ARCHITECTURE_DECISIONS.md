# BroTracker Design Decisions

This document records major architectural and project decisions.

The purpose is to preserve the reasoning behind important choices so they remain understandable as the project evolves.

## D0001 — Reference Platform

Reference platform: **Teensy 4.1**

Reason:

- Excellent realtime performance.
- Mature Arduino ecosystem.
- USB Host support.
- Enough CPU power and RAM for deterministic playback.

## D0002 — Headless Architecture

BroTracker follows a headless architecture.

The realtime playback engine runs on Teensy 4.1.

The user interface is a client responsible only for presentation, user interaction and communication.

## D0003 — Playback First

Realtime playback always has higher priority than user interface updates.

Timing accuracy must never depend on rendering performance.

## D0004 — First Playback Engine

The first playback engine will be a sample-based engine.

Reasons:

- Immediately usable.
- Validates the engine architecture.
- Provides a reference implementation for future playback engines.

Future engines may include FM synthesis, wavetable synthesis or other technologies.

## D0005 — Incremental Development

Development should proceed in small, self-contained milestones.

Every completed milestone should leave the repository in a usable and buildable state.

## D0006 — Native Import Philosophy

BroTracker prioritizes its own internal architecture over external file format compatibility.

Importers should convert supported external formats into BroTracker's internal representation whenever practical.

The playback engine should operate only on BroTracker's internal data structures and should not contain format-specific logic.

The importer should be permissive, while the playback engine should remain deterministic, simple and predictable.

## D0007 — WAV Import

WAV is considered a first-class import format.

BroTracker should support importing the most common PCM WAV variants used in music production, within the practical limits of the reference platform.

When possible, incompatible but convertible WAV formats should be automatically converted during import into BroTracker's internal sample representation.

Engine limitations should be defined by the capabilities of the reference hardware, not by the WAV container itself.

## D0008 — Project and Sample Storage

Standalone BTT Tunes are editable native Tunes and may depend on external Sample
files. A self-contained Project collects all required Samples alongside its BTT
and references the collected copies independently of their original locations.
The approved future portable BTM Module packages a native BTT and all required
Sample assets in a single file. See [D0032](#d0032---brotracker-file-and-container-formats)
for the storage roles and reference policies.

The storage system must be designed with the limitations of the reference platform in mind.

Particular attention should be given to:

- Fast sequential access from SD storage.
- Efficient streaming with limited RAM.
- Predictable realtime performance.
- Independence from the original source file locations.

The internal sample representation may differ from the imported file format if it provides advantages for playback performance or storage efficiency.

### BTX-local storage and Teensy SD

BTX owns file management and browsing, import and export, external format
parsing and conversion, source and destination selection, dependency resolution
and preparation for playback. BTX also owns future container packaging and
extraction. User-directed file management runs with transport Stopped.

BTX presents Teensy SD as a distinct storage location alongside BTX-local
locations. Host locations follow the conventions of their operating system.
BTX-local file management, import and export can run without playback or
access to Teensy SD. MOD import may start from either location, and converted
BTT and Sample assets can be saved to either location. Labels, navigation and
path compatibility for host-local content remain to be designed.

The user's persistent Save destination and preparation of a playable copy
are separate. Before playback admission, the selected native content and
its required file dependencies must be available on Teensy SD. Teensy owns
realtime execution. Playback uses local prepared data and local SD resources,
independently of the BTX filesystem, host file serving, USB file streaming
and host connection continuity. This policy adds no arrangement execution
capability. Deployment, synchronization and local-copy management remain
deferred. See [D0032](#d0032---brotracker-file-and-container-formats) for
format and rights decisions.

The SD-sourced MOD import profile reserves one stopped transfer owner
through source verification and private staging. Teensy validates the
stored native bytes and exact manifest references against the intended
destination. BTX owns parsing and file generation. Each file settles
independently, and the complete private set leaves the working Tune and
session intact. Step 9C.3a keeps publication capability disabled pending
directory promotion and reconciliation. [Staging contract](USB_APPLICATION_PROTOCOL.md#private-mod-import-staging)

## D0009 — Project Memory

The GitHub repository is the primary source of truth for the BroTracker project.

Important architectural decisions, design principles and project ideas must be recorded in the project documentation instead of remaining only in discussions.

Documentation is expected to evolve together with the project.

Recording a decision does not make it permanent; decisions may be revised or replaced as better solutions are discovered through implementation and testing.

The purpose of the documentation is to preserve project knowledge, provide continuity and allow both humans and AI collaborators to understand the project's evolution.

## D00010 - Sample Format Baseline

BroTracker currently standardizes on the following minimum sample capabilities:

- PCM
- 16-bit
- Mono
- 44.1 kHz (48 kHz may be added later)
- Loop start/end
- Loop types: None, Forward, Ping-Pong, Backward
- Root note
- Fine tune

The storage format (standard WAV vs. internal format) remains an implementation decision. The detailed specification is maintained in `docs/SAMPLE_FORMAT.md`.

## D00011 - MIDI Routing Philosophy

BroTracker is primarily a tracker and sequencer.

The project shall provide reliable MIDI input and output across all supported MIDI interfaces.

A simple internal MIDI port routing mechanism between supported interfaces is considered part of the core system. Its purpose is to connect available MIDI inputs and outputs in a straightforward and predictable manner.

BroTracker is not intended to become a general-purpose MIDI processing application.

Advanced functionality such as:

- event filtering
- event transformation
- channel remapping
- scripting
- complex routing graphs

is outside the current project scope and should be handled by dedicated external software or hardware when required.

This decision keeps the MIDI subsystem focused on reliable sequencing while still allowing practical MIDI connectivity between supported interfaces.

## D0012 — External Inspiration

BroTracker may draw inspiration from existing open-source projects and proven software architectures and audio libraries (juce.com).

However, external projects should serve only as references for design ideas, workflows and architectural concepts.

BroTracker must remain an independent implementation built around its own goals and the constraints of the reference platform.

In particular:

- The realtime engine must remain optimized for Teensy 4.1.
- External frameworks should not become mandatory dependencies for the core engine.
- Ideas may be adopted, but implementations should remain native to BroTracker whenever practical.
- Proven concepts are preferred over unnecessary reinvention, provided they fit the project's architecture and philosophy.

The goal is to learn from successful projects without becoming constrained by them.

## D0013 - UI Base Resolution

The canonical UI resolution is **640×480**.

Future versions may support higher resolutions (e.g. **800×600**) while remaining fully backward compatible with the 640×480 layout.

Higher resolutions may display additional content (primarily more tracker channels), but all functionality must remain accessible at 640×480 through scrolling or page navigation.

If content extends beyond the visible 640×480 area, the UI must provide a clear visual indicator that additional content is available.

## D0014 - UI Bitmap Font

The primary BroTracker UI font is a fixed-width bitmap font.

Character bitmap size is **5×7 pixels**.

Default spacing:

- Top spacing: **1 px**
- Right spacing: **1 px**

This results in a default character cell size of **6×8 pixels**.

Word spacing and other text layout rules may be adjusted separately while preserving the character cell alignment.

The bitmap font is considered part of the BroTracker visual identity and should remain consistent across all supported platforms.

## D0015 - UI Character Set

The primary UI character set is ASCII.

Optional extended character support may be added for localized text.

To preserve the retro appearance and minimize font size, accented characters are provided only as lowercase glyphs. Uppercase accented letters reuse the corresponding lowercase accented glyph.

Example:

Á → á
Č → č
Š → š

This behavior applies only to accented characters. Standard ASCII uppercase and lowercase letters remain unchanged.

## D0016 - Pattern Row Numbering

The first column of the Pattern View displays row numbers.

The numbering format is configurable:

- H0 - hexadecimal, starting from 0
- H1 - hexadecimal, starting from 1
- D0 - decimal, starting from 0
- D1 - decimal, starting from 1

Internally, row numbering always starts at 0. The selected mode affects only the displayed values and user interaction. All internal processing remains zero-based.

Pattern View may optionally highlight bar start rows using a brighter color. The bar interval is configurable (for example every 4, 8 or 16 rows).

## D0017 – BroTracker Font Format (BTF)

BroTracker uses a custom 5×7 bitmap font with fixed spacing.

The original source format for the font is the export generated by BitFontMaker 2:

[BitFontMaker2](https://www.pentacom.jp/pentacom/bitfontmaker2/)

BitFontMaker was selected because it provides several advantages:

- pixel-perfect editing;
- simple text-based representation;
- easy version control with Git;
- convenient change tracking;
- independence from operating-system-specific font rendering;
- full control over glyph appearance.

BroTracker does not rely on TrueType (TTF), OpenType (OTF) or other scalable font formats at runtime.

## D0018 - Note Nnumbering and Octave_Cconvention

Internal:
0–127 MIDI note number

Display:
Yamaha convention
C3 = MIDI 60

Transport:
MIDI value unchanged

Compatibility:
Alternative display conventions may be supported

### Supported pattern-note range

BroTracker uses Yamaha octave numbering: note value 60 is displayed as C-3.

Supported pitched pattern notes are values 24 through 127, displayed as
C-0 through G-8. Negative octaves are not supported in pattern editing
or display.

The note field uses exactly three characters. The hyphen is exclusively
a separator between a natural note name and its octave, for example C-0.
Sharp notes use the accidental in that position, for example C#0.

Incrementing or decrementing an empty Note field inserts the nearest preceding
pitched note in the current draft channel unchanged, or C-3 (internal 60) if none
exists. Logical stepping cycles through C-0..G-8 plus NOTE_OFF: increase moves
G-8 -> OFF -> C-0; decrease moves C-0 -> OFF -> G-8. Other pitched notes change
by one semitone. Instruments are preserved; entering/leaving OFF uses Arrival
metadata. Held editing renews a 400 ms acceleration pause at the pitched endpoint
and again on entering OFF. A new physical press takes its action immediately;
the next action from OFF follows the selected logical direction.

Optional schema-1 `[editing] value_step_direction=normal|reversed` controls Note
and numeric Instrument input interpretation. The deprecated `note_step_direction`
alias remains accepted; specifying both names rejects the complete configuration.
Built-in/`--safe-config` default is normal: Alt+Up increases, Alt+Down decreases;
reversed swaps these value requests once at the shared input boundary, including
holds. Logical actions, explicit assignment, future letter-note entry, navigation
and OFF timing-field toggling retain their meanings.

Editable instrument numbers are 01..99 (raw IDs 0..98), with empty `--` (0xFF).
Increase cycles 99 -> -- -> 01; decrease cycles 01 -> -- -> 99. A fresh empty
field inserts 01 unchanged in either direction. Interaction state distinguishes
fresh entry from cycling through empty; navigation, explicit edits, history
restoration and context replacement reset it. Holds renew the endpoint 400 ms
pause at the directional endpoint and empty cycle boundary. Higher IDs received
from the device remain unchanged and readable; numeric stepping rejects them
rather than clamping or renumbering. Instrument edits never change the note;
OFF timing remains separate.


Values below 24 must not be silently clamped, transposed or relabeled.
Consumers must handle them explicitly as unsupported pattern notes.

This restriction does not redefine MIDI note numbering or restrict
future independent MIDI routing.

### User-visible instrument numbering

Instrument numbers are one-based decimal: internal ID 0 displays as `01`, ID 1
as `02`. `00` is never a displayed or editable instrument number. Internal IDs,
bindings and wire values remain unchanged; 0xFF remains no update, shown as `--`.
The formatter uses a minimum of two digits and expands to three for 100..255;
it never truncates or reinterprets `00` as 100. This introduces no 100-instrument
limit. The existing raw ID range 0..254 is unchanged. Empty-field increment or
decrement selects raw ID 0 (`01`); instrument editing remains bounded without
wrapping. NOTE_OFF timing glyphs remain separate from instrument numbering.

## D0019 - Note-Off Events

BroTracker supports an explicit `NOTE_OFF` event in pattern data.

`NOTE_OFF` is distinct from an empty pattern position. It represents an explicit note termination event at the current pattern position.

For tracker UI representation, the instrument field of a `NOTE_OFF` event uses one of two dedicated glyphs:

- `¯` — upper dash: note is terminated immediately at the beginning of the current pattern row.
- `_` — lower underscore: note remains active for the current pattern row and is terminated at the end of the row, immediately before the next pattern position is processed.

The exact runtime event representation for distinguishing these two note-off timings is intentionally deferred until the playback/scheduler implementation.

The glyphs are UI representation only and are not stored as part of the musical event data.

## D0020 - Future export

Most likely, we won't support exporting our module to other module formats. For the audio part, we’ll only support a mixdown audio file based on the internal MIX system parameters. As for MIDI, it will be a standalone MIDI file, regardless of how the user manages to connect or use it meaningfully with third-party tools. Since these involve different platforms and hardware synths controlled via MIDI, users will need their own hardware mixer or separate processing for the final audio.

## D0021 - One Core, Multiple Runtimes

BroTracker shall use a shared platform-independent tracker core.

The same core logic should be reusable by:

- the Teensy 4.1 realtime runtime;
- optional host development runtimes.

The Teensy 4.1 runtime remains the reference realtime implementation.

A host runtime is an optional environment for executing the shared core outside the Teensy hardware, primarily for development, testing and convenient standalone use.

The core must not depend directly on operating-system, display, audio or MIDI APIs.

## D0022 - Supported UI Client Platforms

BroTracker shall support multiple UI client platforms while maintaining a single logical UI design.

The primary UI client platform is an ArkOS-based gaming handheld, including R36S/H and related RGV-family devices.

Additional UI client targets are:

- Windows;
- macOS;
- Linux.

Android may be supported in a future implementation.

UI client platform support must not compromise the Teensy 4.1 realtime architecture.

## D0023 - Host Development Runtime

The shared BroTracker core shall be testable on a host computer without requiring Teensy hardware.

A host development runtime may provide platform-specific implementations for:

- audio output;
- MIDI input/output;
- display;
- keyboard;
- mouse;
- gamepad;
- file storage;
- timing.

The host development runtime must preserve the same tracker semantics and scheduling model as the Teensy implementation.

Host runtime implementations are development and convenience environments. They do not replace Teensy 4.1 as the reference realtime platform.

## D0024 - Logical UI Resolution

The canonical BroTracker UI resolution is 640 × 480.

The UI renderer shall use this logical resolution independently of the physical display platform.

ArkOS handhelds may display the framebuffer at native resolution.

Desktop frontends may display the same framebuffer using integer scaling, such as 2×, without changing the logical UI layout.

This allows desktop systems to provide a larger physical display while maintaining a single canonical BroTracker interface.

## D0025 - Shared Realtime Event Scheduling

Internal audio events and external MIDI events shall originate from the same realtime scheduling model.

MIDI OUT timing is a primary realtime performance requirement.

The scheduler architecture must therefore avoid treating MIDI output as an asynchronous secondary process that can introduce unnecessary timing differences relative to internal audio.

The actual latency and jitter characteristics of each hardware and host transport must be measured during implementation.

## D0026 - Initial USB MIDI Hardware Configuration

Initial hardware development shall use USB connectivity.

The CME H4MIDI is the initial external MIDI routing device for physical DIN MIDI connectivity.

The initial development path is:

Teensy USB device MIDI -> PC/handheld host software router -> CME H4MIDI
USB device/client -> DIN OUT -> external MIDI hardware

Direct physical DIN MIDI IN/OUT connections on the Teensy are intentionally deferred because they require additional hardware work.

The core MIDI architecture must remain independent of this temporary hardware configuration.
HxMIDI Tools configures H4MIDI routing; the PC/handheld router forwards Teensy
events. See the [approved shared MIDI direction](MIDI_FOUNDATION.md#approved-direction-shared-midi-scheduling-and-selectable-backends):
one explicitly selected backend first, Teensy-authoritative validated routing,
separate destination/channel/protocol capabilities, no automatic fallback or fan-out.
USB host is deferred pending handheld H4MIDI testing; DIN and Ethernet remain
future transports, while MIDI 2.0/UMP is a separate protocol/event capability.

## D0027 - Physical Teensy MIDI Connections Deferred

Direct physical DIN MIDI IN/OUT hardware on Teensy is deferred until a later development stage.

The initial implementation shall prioritize USB MIDI and reliable MIDI timing through the common MIDI event architecture.

Adding physical DIN MIDI hardware later must not require changes to the tracker, sequencer or core event model.

## D0028 - Candidate Ideas Under Consideration (External Inspiration)

Per the D0012 external inspiration policy, the following ideas are under consideration as potential future benefits for BroTracker. None of these are committed yet; each must be revisited and evaluated concretely during its practical implementation phase.

- **Module loader registry pattern** — a loader interface (identify + load) combined with a registry/manager that iterates registered loaders. Candidate pattern for a BroTracker MOD/XM importer that converts external formats into the internal representation (consistent with D0006).
- **Tick-based effect semantics reference** — documented `.MOD`/`.XM` tick-based effect behavior (arpeggio, portamento, vibrato, volume slide, pattern break, pattern loop, note delay/cut, retrigger) as a possible reference when interpreting imported MOD/XM pattern data into BroTracker's own event model. BroTracker's own effect/event set would not need to match legacy numbering or reproduce legacy quirks.
- **Interpolation formulas** — compact, fixed-point-friendly linear/cubic Lagrange/cubic spline resampling formulas, as a possible reference for Teensy-side sample playback interpolation given the hardware's constraints (D0003).
- **Volume ramping to avoid clicks** — ramping at sample start/end/cut as a possible technique for BroTracker's own sample engine, regardless of import format.
- **Padded sample buffers** — allocating small guard padding around sample memory to avoid per-sample bounds checks during interpolation, as a possible low-level technique for a resource-constrained realtime engine.

These remain open considerations, not adopted decisions. BroTracker continues to prefer independent, native implementations per D0012.

## D0029 - Timing Model and Microtiming

BroTracker will use **BPM (Beats Per Minute) as the primary tempo representation**.

BPM represents the number of quarter-note beats occurring per minute.

The user-facing BPM value shall be displayed with one decimal place:

`NNN.N BPM`

Examples:

- `120.0 BPM`
- `127.5 BPM`
- `130.0 BPM`
- `140.0 BPM`

The UI shall therefore provide a tempo resolution of **0.1 BPM**.

### Sequencer Timing Relationship

BroTracker uses a conventional sequencer timing relationship in which:

- one BPM beat represents one quarter note;
- one tracker row represents one sixteenth note;
- four tracker rows therefore represent one quarter-note beat;
- sixteen tracker rows represent one four-beat sequencer bar.

This relationship is independent of the internal scheduler resolution.

For example, at `130.0 BPM`:

- one quarter-note beat = approximately `461.538 ms`;
- one tracker row = approximately `115.385 ms`;
- sixteen tracker rows = approximately `1.846 s`.

A conventional 16-step sequencer pattern containing events on steps `1, 5, 9, 13` therefore maps directly to BroTracker rows `1, 5, 9, 13`.

This establishes a predictable relationship between BroTracker pattern rows and conventional drum-machine/sequencer timing.

### Internal Timing Resolution

BroTracker will use an internal timing resolution of **96 ticks per tracker row**.

These ticks are an internal scheduler resolution and are not exposed as PPQN or as a user-facing musical unit.

The resolution is intentionally finer than the visible tracker row.

Therefore:

- 1 tracker row = 96 internal ticks;
- 1 quarter-note beat = 4 tracker rows = 384 internal ticks;
- 16 tracker rows = 1536 internal ticks.

The internal tick resolution is an implementation detail of the realtime scheduler. It must not be treated as a fixed limitation of the musical model.

The scheduler architecture should allow the internal resolution to be increased in the future without changing the logical pattern row structure or the user-facing timing model.

### Timing Subdivisions

The 96-tick row resolution provides exact integer timing positions for common rhythmic subdivisions.

Examples within one tracker row:

- halves: 48 ticks;
- triplets: 32 ticks;
- quarters: 24 ticks;
- eighths: 12 ticks;
- sixteenths: 6 ticks.

This allows common rhythmic subdivisions to be represented without fractional tick positions or rounding.

The initial implementation does not need to expose all available subdivisions to the user.

The internal scheduler should nevertheless preserve the full timing resolution so that additional rhythmic divisions, microtiming and more advanced Table functionality can be introduced later without redesigning the core timing engine.

### Tables

Tables are the user-facing mechanism for rhythmic subdivisions, microtiming and other event timing details within the tracker row.

Tables are separate from BPM. They do not change the meaning of BPM and do not represent beats per minute.

Tables may define:

- straight subdivisions;
- triplets;
- other multiplets;
- timing offsets;
- future rhythmic divisions;
- other event timing relationships required by the tracker.

The initial Table implementation may expose only a subset of these capabilities.

The Table system must be designed around the internal timing resolution rather than defining a separate incompatible timing clock.

### Microtiming

The visible tracker row remains the primary editing and display unit.

Events may nevertheless occur at different internal timing positions within the row.

This allows multiple events associated with the same tracker row to have different timing positions without introducing additional visible pattern rows.

For example, multiple events may occupy a single tracker row at internal positions such as:

`0`, `32`, and `64`.

The exact user-facing representation of these positions is an implementation decision.

### Scheduler Timing

The user-facing BPM and Table values do not directly define the implementation of the realtime scheduler.

The scheduler shall operate using the internal 96-tick timing resolution.

The relationship is therefore:

`BPM → tracker row duration → internal tick duration`

At a given BPM, the duration of one internal tick is derived from the duration of one tracker row.

For example, at `130.0 BPM`:

- one quarter-note beat ≈ `461.538 ms`;
- one tracker row ≈ `115.385 ms`;
- one internal tick ≈ `1.202 ms`.

The scheduler may use a higher-resolution hardware timer or clock source internally. The 96-tick model defines the musical timing resolution, not necessarily the physical timer interrupt frequency.

### Future Resolution

The initial implementation uses 96 internal ticks per tracker row.

The timing architecture must not assume that 96 is the permanent maximum resolution.

Future implementations may use higher internal resolutions such as 192 or 384 ticks per tracker row if required for more precise microtiming, MIDI synchronization, audio scheduling or other realtime requirements.

Such an increase should not require changes to:

- the logical pattern row structure;
- the BPM model;
- the user-facing tracker grid;
- the basic Table concept;
- the musical relationship between sequencer beats and tracker rows.

The initial implementation should therefore treat 96 ticks as the **current internal timing resolution**, not as a permanent architectural limit.

## D0030 - Loading a New Tune During Playback

If a tune is currently playing and the user interface allows another tune/project to be opened during playback, opening the new tune must not require the user to manually restart playback.

The behaviour is controlled by a configuration directive:

- **Default:** the newly opened tune starts playing immediately after loading.
- **`NEW_FILE_QUEUE`:** the newly opened tune is placed into the playback queue instead.

The default behaviour is considered a **must-have core workflow**.

The queue behaviour will be evaluated and implemented later. The initial implementation shall support only the default behaviour of immediately starting playback of the newly loaded tune. The configuration directive and queue mechanism therefore do not need to be functional in the initial implementation.

The important distinction is that opening a new tune during playback must never leave the newly loaded tune stopped and require the user to exit the file browser and manually start playback.

## D0031 - External Format Import

All external tracker format parsing and conversion shall run exclusively on the
BTX host, outside the Teensy realtime engine. The engine plays BroTracker's
native internal representation.

The approved future import workflow is:

```text
External module file
-> BTX Load/Save screen
-> Host-side parser and conversion
-> Native BTT and WAV Sample files
-> Native BroTracker playback
```

The host importer interprets the source format, handles unsupported or
incompatible features during conversion, and writes a valid BTT with references
to the resulting WAV Sample files. Future BTM packaging is an optional
distribution step. Native playback uses the BTT and its WAV Samples directly.

The [standalone MOD CLI](../tools/mod_import/README.md) uses shared host-local
preparation and checked publication of native BTT and WAV files. BTX Load/Save
integration and publication to Teensy SD remain future work. XM and other
tracker formats may be considered later.

## D0032 - BroTracker File and Container Formats

BroTracker distinguishes between related file/container roles with different purposes:

- **BTT — BroTracker Tune (`.btt`)**
- **BTP — standalone BroTracker Pattern (`.btp`)**
- **.btproj — BroTracker Project (reserved designation/extension)**
- **BTM — BroTracker Module (future portable container)**

BTX remains the terminal/UI host name.

These roles are not different playback representations. The BroTracker realtime core operates on its internal data structures. The formats define how tunes and projects are stored, referenced and transported.

### BTT — BroTracker Tune

BTT is the locally valid, editable native Tune format (`<TuneName>.btt`). See
[Native BTT v2](FILE_FORMATS.md#native-btt-v2) for the implemented format. It owns
the Tune name, BPM, patterns, instrument definitions, saved instrument
parameters (including Sample Root Note and Fine Tune), and future Tune-scoped
settings. These settings remain in the Tune even without a separately saved
instrument preset. BroTracker and BTX application preferences remain outside BTT.

A standalone BTT holds external Sample references. Future external instrument
or module references can likewise point to assets outside the Tune.

The approved future Sample path policy prefers paths relative to the directory
containing the BTT, allows supported external Sample library references, and
may allow absolute paths where necessary. Existing SD-root-relative references
retain their meaning. Define compatibility and migration separately before
implementing this policy. Stored paths must never be silently reinterpreted.

Stored references and parameters are separate from runtime resolution and
validation. If a Sample is missing or invalid, BTX shall show the original
reference and let the user locate the original Sample, explicitly select a
replacement, or retain the unresolved reference. Loading, playback, ordinary
saving and failure handling must preserve unresolved references and settings
without silent replacement, discard or normalization. Unavailable external
instruments likewise retain and display their original references and saved
values. Any effective runtime fallback must be distinguishable from the saved
value.

### BTP — BroTracker Pattern

`.btp` is a standalone BroTracker Pattern. `.btdev` remains a supported
development/legacy Pattern file. The implemented writer uses the existing BTDP
bytes for both; the extension decision introduces no new binary format.

### .btproj — BroTracker Project

`.btproj` is the reserved Project designation/extension, replacing BTP as the
project designation and the proposed `.btx` project extension. Its precise
representation remains to be specified; this reservation defines no manifest,
codec, directory suffix or packaging layout.

A project remains a dedicated directory on the attached storage device containing
its BTT, copies of the samples used by the project, and a separate rebuildable
project waveform cache.

The project directory uses the tune/project name. Renaming the tune/project should also rename the associated project directory automatically.

The Project collects copies of all Samples it uses, with references relative to
the BTT directory. Unavailable Samples remain unresolved and visible. Project
collection must never silently drop them or report a complete Project while
any required Sample is unavailable. External instrument/module references do
not collect their assets or hardware.

The project waveform cache is rebuildable derived data, separate from tune data
and samples. It is future work, distinct from the implemented host-local
[working-session waveform cache](INSTRUMENT_FOUNDATION.md#persistent-terminal-waveform-cache).

The project's BTT shall support **addressable tune data**. This is a conceptual
loading goal; the binary layout remains open.

Important runtime-relevant data shall be stored so that it can be loaded first and efficiently into memory when required. Optional or non-essential information shall be placed later in the file and may be loaded independently from the storage device.

Examples of information suitable for separate, on-demand loading include:

- tune descriptions;
- instrument descriptions;
- additional descriptive metadata;
- information that is not required for realtime playback.

This allows descriptive information to have practical or effectively unrestricted text length without unnecessarily increasing the memory requirements of the realtime portion of the project.

Instrument descriptions are particularly useful for MIDI instruments. A creator may document the external hardware used, MIDI channel, bank/program information, or short notes describing the external instrument configuration.

Binary structure, schema versioning and field sizes for future extensions to
Tune, Project and Module specifications remain open.

### BTM — BroTracker Module

The approved future portable BTM is a self-contained module using standard ZIP
with the `.btm` extension. It is distinct from the historical temporary BTM
working-session format.

- Use ZIP STORE (method 0) for all entries. No compression or decompression is required.
- Include a native BTT document and all required Sample assets, using WAV as the
  supported Sample file representation.
- Resolve all packaged Sample references inside the container. A BTM must be
  independent of external Sample locations.
- Allow standard ZIP tools to open and extract the contents. The container uses
  no encryption, DRM or proprietary extraction restrictions.

BTM packages the native Tune and its Sample assets using the existing musical
representation. Inclusion of the rebuildable project waveform cache remains an
open packaging policy.

BTX shall create, manage and validate containers. Direct Sample streaming from
a BTM using validated entry offsets and lengths is an approved future direction,
subject to separate implementation and physical resource qualification. Any RAM
savings or SD streaming improvements must be demonstrated by measurement.
The realtime audio callback must never parse ZIP data, decompress or allocate.

### Copyright and content licensing

An open file format does not imply an open license for the Tune or its Samples.
Authors shall be able to declare rights independently for the Tune and each
Sample asset. Conceptual metadata includes author, copyright holder, copyright
year, license identifier, source or attribution, and an optional custom rights
notice.

Licensing concepts may include All Rights Reserved, CC0, CC BY, CC BY-SA,
CC BY-NC, Custom License and Unknown. Missing metadata conveys no ownership or
permission. Imported external content without known licensing information shall
retain an Unknown rights status.

BTX shall manage rights metadata and display applicable copyright and licensing
notices. Provide human-readable and machine-readable rights metadata, for
example `RIGHTS.md` and `rights.json`. BTM remains technically extractable using
standard ZIP tools regardless of the content license. Reuse, modification and
redistribution are subject to applicable licenses, permissions and copyright
law.

Rights metadata is informational and introduces no realtime processing or
playback restrictions. The exact metadata schema, BTT representation, container
layout, compatibility rules and UI are deferred implementation details.

## D0033 - Development Automation and CI

BroTracker shall use GitHub Actions as its primary continuous integration platform.

The purpose of CI is to automatically verify that changes remain buildable and testable, particularly as the project grows and community contributions are introduced.

The initial CI system should remain small and focused.

Initial CI responsibilities:

- build the shared BroTracker core;
- build the host development runtime;
- run available automated tests;
- report the result for pushes and pull requests.

The CI system should support the project's development principle that functional commits should leave the repository in a buildable state.

As the project matures, CI may be extended to include:

- Teensy 4.1 firmware builds;
- additional host platforms;
- static analysis;
- CodeQL or similar code scanning;
- additional automated tests;
- release artifact generation.

GitHub Actions is preferred because it is integrated directly into the project's GitHub repository and does not require separate CI infrastructure.

BroTracker shall avoid unnecessary DevOps infrastructure. Container orchestration, self-hosted CI infrastructure and other complex deployment systems are outside the current project requirements.

Dependency maintenance and security updates may use GitHub Dependabot where appropriate.

Release automation is considered a future extension. The intended release workflow is to build and verify release artifacts through CI and publish them through GitHub Releases.

The CI system must support the project rather than become a development burden. Automation should be introduced incrementally when it provides a clear practical benefit.

## D0034 - Modular Subsystem Architecture

BroTracker shall be implemented as a single integrated application composed of clearly separated logical subsystems rather than as a monolithic implementation.

The final Teensy 4.1 firmware remains a single application and executable. Modularity refers to the internal architecture of the application, not to independently running programs.

Major subsystems should have clear responsibilities, explicit interfaces and limited dependencies on other subsystems.

The primary goal is replaceability: a major subsystem should be replaceable or substantially rewritten without requiring unrelated subsystems to be redesigned.

Subsystem boundaries should therefore be established before implementing large amounts of functionality.

Major logical subsystems may include, but are not limited to:

- tracker core and data model;
- realtime scheduler;
- playback engine;
- audio engine;
- MIDI engine;
- storage and file loading;
- Teensy runtime and hardware adapters;
- UI communication/state;
- renderer;
- user interface and editing.

Subsystems should expose only the interfaces required by other subsystems. Implementation details should remain internal to the subsystem wherever practical.

The architecture should avoid unnecessary coupling between subsystems. In particular:

- the realtime scheduler must not depend on UI rendering;
- the core tracker model must not depend on Teensy hardware;
- UI code must not own realtime playback timing;
- platform-specific hardware functionality must remain behind runtime or adapter boundaries;
- storage implementation must not become part of the tracker data model;
- audio and MIDI output should receive events from the same realtime playback model rather than implementing independent sequencing logic.

Modules should be coarse-grained logical components rather than an excessive number of small classes or files. Modularity must not introduce unnecessary abstraction, runtime overhead or complexity on Teensy 4.1.

Where practical, each major subsystem should be testable independently on a host platform using test doubles or platform-independent implementations.

Development should proceed incrementally: a subsystem interface should be established, implemented, tested and integrated before building substantial functionality on top of it.

The architecture should permit future replacement of individual implementations, such as a scheduler, audio engine, MIDI backend or storage implementation, without changing the overall tracker architecture.

This decision extends the existing principles of platform separation, headless operation, one core/multiple runtimes and timing-first development.

## D0035 - Clock and Sync Architecture

BroTracker shall separate clock generation, external synchronization and realtime event scheduling into distinct responsibilities.

The realtime scheduler shall operate using the internal timing resolution defined by D0029.

Clock and synchronization mechanisms shall provide the timing reference from which the scheduler derives its internal tick progression.

The scheduler must not depend on the implementation details of a particular clock source.

Potential clock sources include:

- internal Teensy hardware timing;
- external MIDI Clock;
- external audio synchronization;
- future external hardware clock sources.

### Audio Synchronization

When audio is used as an external synchronization source, BroTracker should avoid relying on the Teensy Audio Library's block-level processing for timing-critical edge detection.

The Teensy Audio Library processes audio in blocks of 128 samples. At a nominal 44.1 kHz sample rate, one audio sample represents approximately 22.7 microseconds and one 128-sample block approximately 2.9 milliseconds.

Block-level audio processing is therefore unsuitable as the primary mechanism for detecting timing-critical synchronization edges when lower latency is required.

Where practical, an external audio synchronization signal should be converted into a suitable digital edge and captured using Teensy hardware timing facilities or hardware interrupts.

This allows synchronization timing to be measured independently of the Audio Library's block scheduling.

The exact implementation of audio synchronization, including input conditioning, edge detection, timestamping, filtering and phase correction, remains an implementation decision.

The nominal audio sample period may be used as a timing reference when appropriate, but the architecture must not assume that one audio sample represents a guaranteed absolute timing accuracy.

### MIDI Clock Relationship

MIDI Clock provides 24 timing-clock messages per quarter note.

BroTracker's internal timing resolution is 96 ticks per tracker row. One quarter note consists of four tracker rows and therefore corresponds to 384 internal ticks.

Therefore:

- 1 tracker row = 96 internal ticks;
- 1 quarter note = 384 internal ticks;
- 1 MIDI Clock = 16 internal ticks.

MIDI Clock output shall be derived from the same realtime scheduling model used for internal playback.

MIDI Clock generation must not introduce a separate independent sequencer timing mechanism.

### Timing Independence

The Clock / Sync subsystem provides timing information to the realtime scheduler.

The scheduler converts this timing into the internal BroTracker tick domain.

The playback engine consumes scheduler events and produces events for audio and MIDI output.

This separation allows the clock source to be replaced without requiring changes to tracker data, playback semantics or UI code.

The intended relationship is:

```text
Clock / Sync Source
        |
        v
Clock / Sync Subsystem
        |
        v
Realtime Scheduler
        |
        v
Playback Engine
       / \
      /   \
     v     v
  Audio   MIDI
  ```

Timing-critical functionality must not depend on UI rendering or other non-realtime application activity.

The Clock / Sync subsystem and the Realtime Scheduler should remain independently replaceable so that improved timing mechanisms can be introduced without redesigning the tracker or playback architecture.

## D0036 - Channel Mute Behaviour

Channel mute suppresses pattern-generated events for the muted channel.

A muted channel does not execute:

- note events;
- instrument events;
- effect events;
- or other pattern-generated events.

Pattern playback and the channel's playback position continue normally.

The channel retains its selected global instrument while muted.

Manual input directed to a muted channel may play that selected instrument.

Manual input is not limited to note events. A muted channel may also respond to controller and expression events that are relevant to the selected instrument, including velocity, pitch bend, modulation, aftertouch and other supported instrument-specific controls.

The exact set of supported manual input controls depends on the capabilities and input requirements of the selected instrument.

This behaviour applies to all supported BroTracker instrument types and is not limited to MIDI instruments.

Channel mute is not an audio mute and does not constitute a separate performance mode.

Session-mute decision (2026-10-22): pattern instrument changes are suppressed;
the last actual pre-mute selection is retained. Unmute has no catch-up or automatic
trigger. Entering mute explicitly releases the current voice; this is separate
from a blanket renderer/gain mute and preserves the future manual-input path.
See [session mute ordering, release and protocol](CHANNEL_MUTE.md).

## D0037 — Reusable Library Structure

Reusable BroTracker components shall be maintained under the repository `libraries/` directory when they are intended to be shared by multiple firmware components, diagnostic tools or runtimes.

The `libraries/` directory is the repository source of truth for reusable components.

Reusable libraries may be:

- platform-independent; or
- platform-specific when their implementation depends directly on a target platform, hardware or framework.

Library structure should follow the conventions required by the relevant build system.

For BroTracker, the primary repository build system is PlatformIO.

Diagnostic tools under `tools/teensy_diagnostics/` shall consume reusable libraries from the repository rather than copying, forking or locally reimplementing them.

Each reusable component should have a single maintained implementation.

Examples of reusable components include:

- scheduler and other platform-independent core libraries;
- Teensy-specific diagnostics infrastructure;
- other shared runtime or development components introduced during the project.

Platform-specific application code remains responsible for integrating these libraries into the target runtime.

Reusable libraries must not contain application-specific logic that belongs to an individual diagnostic tool or runtime.

The purpose of this structure is to provide clear ownership, avoid duplicated implementations and allow shared components to be built and tested independently where practical.

Diagnostic tools remain under `tools/teensy_diagnostics/` and are consumers of the reusable libraries rather than owners of shared infrastructure.

## D0038 — PlatformIO as the Primary Repository Build System

PlatformIO is the primary build and integration system for BroTracker repository development.

The repository shall use PlatformIO project configuration to build:

- the main BroTracker firmware;
- standalone diagnostic tools;
- other repository-side firmware targets where appropriate.

Each standalone diagnostic tool should remain independently buildable from its own project directory when practical.

Reusable libraries shall be discovered from the repository `libraries/` directory through PlatformIO configuration rather than through duplicated source files or copied library implementations.

The repository build configuration must remain reproducible from a fresh clone without requiring manually maintained copies of reusable components.

Diagnostic tools may use platform-specific settings, libraries and build configuration required by their target hardware, but they must continue to consume the repository source-of-truth libraries.

Arduino IDE compatibility is secondary to the repository's primary PlatformIO workflow.

Where Arduino IDE compatibility is retained, it must not introduce:

- a second source of truth;
- manually maintained duplicate libraries;
- repository structure changes made solely for Arduino IDE discovery;
- build-time dependencies that are required only by the Arduino IDE.

PlatformIO build success verifies repository-side compilation. Physical Teensy execution and hardware behaviour must still be verified separately on the target hardware.

The main BroTracker firmware may continue to use Arduino `.ino` integration temporarily. Converting the main firmware to a more conventional `.cpp` structure is a separate architectural change and is not required by this decision.

The build system should remain simple and incremental. Additional build tooling should be introduced only when it provides a clear practical benefit.

## D0039 — SD-Backed Sample Streaming

BroTracker samples must not require loading an entire PCM sample into RAM.

Sample playback shall use bounded RAM buffering with SD-backed streaming for samples that do not fit the available realtime memory budget.

The design shall separate storage access from realtime audio processing:

- SD card I/O runs outside the realtime audio callback.
- `AudioStream::update()` must never perform SD reads, file opens, seeks, or other blocking storage operations.
- `KernelRun()` is the intended non-realtime servicing point for SD prefetch/refill work.
- Audio playback consumes already-buffered sample data.
- Scheduler timing remains independent of SD access, buffering, and storage latency.
- Streaming buffers use statically allocated memory; runtime dynamic allocation is not used by the realtime sample path.
- Short samples may remain fully resident in RAM.
- Longer samples are streamed from SD through bounded buffers.
- Underruns must never stall the audio callback or scheduler and must be explicitly measurable.

The isolated eight-voice diagnostic informed the production variable-rate
implementation (2026-11-07): fixed 8 KiB per-voice rings, shared 4 KiB prepared
starts, 4 KiB foreground reads/staging, generation-checked completion and
pitch-aware depletion priority. Bound short and long Samples use this one path;
reusable RAM primitives remain. See [implementation and validation](SD_SAMPLE_STREAMING.md).
Baseline eight tracker channels do not require PSRAM; accepted pitch ranges do
not establish arbitrary eight-stream pitched throughput. Physical output checks
and further card/workload qualification remain separate.

The PJRC `AudioPlaySdWav` implementation is used as a reference for bounded SD streaming, but its blocking SD access from the audio update callback is not adopted for BroTracker.

### Validation

The initial SD streaming access pattern has been validated on Teensy 4.1 using the reference SD card.

The benchmark tested:

- 1 to 8 concurrent open WAV streams
- 4 KiB refill chunks
- 8 KiB per-stream ring buffer
- 44.1 kHz, 16-bit mono playback
- 200% playback rate
- 64 streaming passes per stream count
- simulated audio interrupt load

All tested stream counts from 1 through 8 completed with zero deadline misses and zero read failures.

At 8 concurrent streams:

- Worst refill latency: 3.7 ms
- Worst pass time: 20.3 ms
- Refill deadline: 23.2 ms
- Realtime margin: 12%
- Ring drain time: 46.4 ms
- Audio cadence under simulated load: stable

Note-on latency was measured separately:

- Worst case: 19.2 ms
- Minimum head cache indicated by the benchmark: approximately 3.4 KiB

These results validate the feasibility of SD-backed streaming for the tested access pattern on the reference hardware. They do not define the final BroTracker voice-count requirement.

Benchmark results are hardware- and SD-card-dependent and must be treated as a measured baseline rather than a permanent performance guarantee.

## D0040 — Teensy 4.1 First and Adaptive Hardware Capability

Teensy 4.1 =< is the only supported Teensy hardware platform for BroTracker.

BroTracker development, validation and realtime performance decisions shall be made **Teensy 4.1 first**.

BroTracker must operate on a **bare Teensy 4.1 board** without requiring optional hardware for basic tracker operation.

Lower Teensy models are not supported targets.

Optional hardware shall be treated as capability expansion rather than as a prerequisite for the base system.

Examples include:

- additional PSRAM;
- external DACs or audio codecs;
- PT8211;
- other supported audio hardware.

Where hardware capabilities can be detected reliably, BroTracker should adapt to the available hardware at runtime.

### PSRAM

BroTracker should detect available external PSRAM and use it efficiently.

The implementation must support Teensy 4.1 configurations with:

- no additional PSRAM;
- 8 MB PSRAM;
- 16 MB PSRAM.

The exact allocation strategy is an implementation decision, but additional memory must increase available BroTracker resources rather than creating a separate firmware architecture.

### Audio Hardware

The base BroTracker audio architecture must not require a specific external audio device.

The preferred native Teensy audio path is:

    Teensy 4.1
        |
       I2S
        |
    PT8211 / compatible DAC
        |
    Physical audio output

When compatible native audio hardware is not available, BroTracker shall be able to provide audio through an alternative supported output path, including USB Audio when connected to a host.

### Hardware Capability Principle

BroTracker should behave like a tunable system:

    Bare Teensy 4.1
        -> base functionality

    + PSRAM
        -> additional memory capacity

    + larger PSRAM
        -> additional usable memory capacity

    + PT8211 / DAC / codec
        -> native physical audio output

    + USB host
        -> host audio and other host integration

Additional hardware must not change the fundamental tracker, scheduler or realtime architecture.

The core system must remain deterministic and functional on the minimum supported hardware configuration.

## D0041 — Host Responsibilities and Realtime Authority

- Teensy 4.1 is the authoritative realtime platform.
- ArkOS handheld is the primary UI/UX host.
- The Teensy exclusively owns the BroTracker application/realtime clock, playback timing, scheduler, audio timeline, MIDI timing and synchronization.
- The host may provide wall-clock information such as date and time, but wall-clock time must never become the BroTracker application or realtime timing authority.
- The host should offload as much non-realtime work from the Teensy as practical.
- Host-side processing should assist the Teensy wherever practical, but must never block, delay, pace or otherwise burden Teensy realtime execution.
- Teensy realtime service must never block waiting for the host. Prepared-data
  exhaustion and disconnect behavior remain open under the 2026-11-29 decision.
- UI rendering, input handling, project/file management, configuration, import/export, caching and other non-realtime work should be performed on the host whenever practical.
- Teensy executes available prepared playback data independently of host timing;
  indefinite arrangement progress after that data runs out is not guaranteed.
- UI/UX platform priorities are:
        - ArkOS handheld — primary UI/UX platform;
        - Windows — supported, starting with Windows 11;
        - Linux/macOS — supported targets after the ArkOS implementation is established; platform-specific audio and graphics systems require validation;
        - Android — nice-to-have;
        - standalone applications without Teensy — nice-to-have.
- Host capabilities are therefore opportunistic and platform-dependent, while Teensy realtime execution is mandatory.
- The fundamental principle is:

**Host helps Teensy; Teensy never waits for the host.**

BTX owns the complete working editor model; Teensy remains the realtime playback engine. Supported
PC, Mac and handheld terminals are assumed to have more general-purpose
computing resources. Use them for presentation, descriptive metadata processing,
caching and other suitable auxiliary work. Playback-critical state and timing
remain authoritative on Teensy and playback continues independently of terminal
response time.

Cache descriptive information in the terminal and reuse it. Nonessential
exchange must yield to playback. Future device metadata exchange, if needed,
must be deferred, bounded and batched. Evaluate work placement primarily by
Teensy playback performance and resource use. Use terminal resources to reduce
Teensy work wherever this preserves correctness.

Ownership decision revised (2026-11-29): BTX owns the complete in-memory working
tune, editing, order-list planning and musical/UI session composition. This
explicitly supersedes the earlier full Teensy editor/session-model ownership
requirement. Teensy owns realtime timing, audio/MIDI, effect execution, sample
streaming from SD and checked SD storage operations. BTX prepares complete
patterns ahead of playback, with all three FX lanes; no host-timed individual-note
delivery. Teensy keeps bounded current/optional-next pattern, required instrument/
runtime state and sample buffers, rather than the full editor or arrangement.

Bulk snapshot transfer priorities (2026-11-29), in strict order:

1. Protect Teensy realtime audio/MIDI and sample-refill deadlines.
2. Minimize Teensy RAM and non-realtime processing; move suitable work to BTX.
3. Maximize useful USB throughput within those constraints.

The existing 64-byte ASCII/hex request-response BTT export is a compatibility
baseline, not the target bulk transport. The recommended design is negotiated,
windowed binary framing on the existing CDC bulk endpoints, retaining the USB
identity and audio/MIDI interfaces. This is a proposal, not implemented behavior;
see [bulk snapshot transfer](FILE_FORMATS.md#proposed-bidirectional-bulk-snapshot-transfer-2026-11-29).
Full-file storage transfer remains stopped-only. Upload/commit does not apply
playback, reconcile working models or authorize automatic START/CONTINUE.

BTT music files used for device playback and exactly one current session
remain on Teensy SD. The future BTX-local storage policy in
[D0008](#d0008--project-and-sample-storage) also allows host-local BTT
editing and persistence. BTX loads complete BTT contents and returns complete
snapshots for verified storage. It
composes session music and portable UI while Teensy stores/returns it with checked
completion. Another terminal must continue from the SD without previous-terminal
files. Host RAM/cache is not durable storage: unsent or uncheckpointed work is
unsaved. BTT contains music only; session additionally contains portable UI.
Undo persistence remains deferred.

Retain stopped LOAD/SAVE, confirmed-IDLE or acknowledged STOP, settled edits/
readiness, successful session SAVE before screen activation, playback priority and
recovery safeguards. No automatic START/CONTINUE or cache overwrite on reconnect.
Prefetch depth/deadlines, exhaustion/disconnect safety, reconnect reconciliation
and bounded instrument preparation remain open. Complete snapshot upload has the
bulk transport proposal above; its verbs/limits are not implemented and select no
playback or reconnect reconciliation policy. The next implementation must follow this boundary,
not extend the Teensy editor model or implement the audit's duplicate-overlay
refactor. Current code still implements the older selected-pattern coordinator.
See [ownership, implementation and open design](FILE_FORMATS.md#teensy-sd-current-session-ownership-contract-2026-11-28).

## D0042 — Instrument Module Architecture

BroTracker shall use a modular instrument architecture.

The initial core instrument types shall be:

- **Sample Instrument** — plays PCM sample data through the BroTracker audio engine.
- **MIDI Instrument** — represents an external MIDI-controlled instrument and produces MIDI events through the common realtime scheduling model.
- **Native Synth Instrument** — a built-in software synthesizer based on a simple three-oscillator architecture.

These instrument types form the initial BroTracker instrument foundation and shall not require an external plugin system.

The Native Synth Instrument should provide a practical general-purpose synthesis capability rather than attempting to emulate a specific commercial synthesizer.

The initial architecture should allow the Native Synth Instrument to provide multiple oscillator waveforms, pitch/detune control, filtering and envelope-based sound shaping. The exact synthesis feature set remains an implementation decision.

Additional specialized instruments may be implemented as optional instrument modules.

Potential future modules include:

- AY / YM-style chip synthesis;
- SID-style synthesis;
- TB-303-style synthesis;
- FM synthesis;
- wavetable synthesis;
- other specialized or retro-oriented synthesis engines.

Optional instrument modules must use the same BroTracker instrument architecture and must not require changes to the tracker, scheduler or unrelated audio subsystems.

BroTracker shall not require a dynamic runtime plugin system for instrument modules.

For Teensy 4.1, instrument modules may be compiled into the firmware while remaining logically replaceable subsystems.

The term **Instrument Module** therefore describes an architectural subsystem boundary. It does not imply dynamic loading of external plugins.

The architecture should allow individual instrument implementations to be added, removed or replaced without rewriting the overall Audio Engine or tracker architecture.

The realtime scheduler remains authoritative for all instrument-triggering events.

Audio-producing instruments consume the common realtime event model and produce audio through the Audio Engine.

MIDI Instruments use the same realtime event model to produce MIDI events without becoming a separate sequencing system.

The fundamental principle is:

**Instrument defines how a musical event is realized. Scheduler defines when it happens.**

## D0043 — Loadable Binary Instrument Modules

BroTracker shall support optional instrument modules distributed as --precompiled binary modules--.

Instrument modules provide a mechanism for extending the BroTracker instrument system without requiring the module implementation to be part of the main BroTracker source tree.

A module is loaded by a BroTracker module loader and exposed through a defined Instrument Module interface.

This allows both open-source and proprietary instrument implementations to be distributed independently. A module developer may therefore distribute a closed-source instrument implementation without providing its source code.

The module architecture shall provide:

- a defined Instrument Module interface;
- module identification and version information;
- capability information;
- controlled loading of module code and data;
- lifecycle operations such as initialization and reset;
- realtime note/event input;
- instrument control;
- audio rendering where applicable.

The exact module ABI, memory model, binary layout and loader implementation are intentionally deferred to a later implementation decision.

`.BIN` and `.HEX` may be used as module distribution or packaging formats where appropriate, subject to the requirements of the target platform and module loader. They must not be interpreted as arbitrary executable files that BroTracker can execute without validation.

Instrument modules must operate within the realtime constraints of the reference platform:

- they must not block realtime processing;
- they must not perform non-realtime storage operations from the realtime audio path;
- they must respect available CPU and memory resources;
- they must not interfere with scheduler timing;
- they must not change the authority of the BroTracker realtime scheduler.

Optional modules must remain optional. BroTracker's core functionality must remain usable without any additional instrument modules installed.

Users may select which optional instrument modules are installed and available for use.

The architecture should allow independently distributed instruments such as:

- AY/YM-family instruments;
- SID-family instruments;
- TB-303-style instruments;
- FM instruments;
- wavetable instruments;
- future proprietary or open-source instruments.

The specific synthesis technology and implementation remain the responsibility of each instrument module.

Module compatibility shall depend on the BroTracker Instrument Module interface and its versioning rules rather than on the internal implementation of the instrument.

The exact ABI versioning, binary format, executable memory placement, module validation, authentication, licensing and other loader mechanisms remain future implementation decisions.

## D0044 — Generic MIDI Controller Support

BroTracker shall provide initial MIDI controller support through the standard MIDI protocol rather than through device-specific controller drivers.

The initial implementation shall accept standard MIDI messages that are common to generic MIDI keyboards and controllers.

Initial supported input includes:

- `NOTE_ON`;
- `NOTE_OFF`;
- MIDI channel information;
- note velocity;
- MIDI `START`;
- MIDI `STOP`;
- MIDI `CONTINUE`, where supported by the transport implementation.

The initial implementation shall not require a dedicated driver for individual MIDI controller models.

BroTracker should therefore work with compatible standard MIDI controllers regardless of manufacturer or model, provided that the device exposes the required standard MIDI messages through a supported MIDI transport.

Device-specific protocols, proprietary controller extensions and vendor-specific MIDI messages are outside the initial implementation scope.

The following controls are explicitly deferred from the initial MIDI controller implementation:

- modulation / MIDI Control Change handling;
- pitch bend;
- aftertouch;
- other advanced controller and expression messages.

MIDI controller input must enter the common BroTracker realtime event architecture.

MIDI transport events such as `START`, `STOP` and `CONTINUE` must be handled by the realtime timing and synchronization architecture rather than by UI code or device-specific controller logic.

Controller input must not create an independent timing mechanism. The BroTracker realtime scheduler remains the authoritative timing mechanism according to the existing scheduling and synchronization architecture.

The initial implementation should therefore establish a small generic MIDI controller interface that can later be extended with additional standard MIDI message types without introducing model-specific drivers.

The exact MIDI transport implementation and platform-specific device handling remain implementation details, provided that the generic MIDI message interface and realtime timing principles are preserved.

## D0045 — Loadable Hardware Controller Modules

BroTracker shall support optional hardware controller modules distributed as --precompiled binary modules--.

Hardware Controller Modules extend the generic MIDI controller support with device-specific functionality without requiring the device implementation to become part of the BroTracker core.

The generic MIDI layer defined by D0044 remains the common baseline.

A Hardware Controller Module may provide additional functionality required by a particular controller, including:

- device-specific MIDI message handling;
- controller-specific controls and mappings;
- device initialization;
- device configuration;
- proprietary communication protocols;
- controller-specific feedback or display handling;
- other functionality required by the supported hardware.

A manufacturer may develop and distribute a proprietary Hardware Controller Module without providing its source code.

The manufacturer may therefore distribute the module as a closed and independently installable binary component, including as a commercial product.

Users may install purchased or otherwise obtained controller modules by copying them into the designated BroTracker controller-module directory.

The BroTracker core shall not require knowledge of individual controller manufacturers or models.

The intended architecture is:

MIDI Transport
      |
      v
Generic MIDI Layer
      |
      +----------------------+
      |                      |
Standard MIDI           Optional Controller
messages                Module
      |                      |
      +----------+-----------+
                 |
                 v
        BroTracker Controller
             Interface
                 |
                 v
          Tracker / UI / Core

A controller module must use the defined BroTracker Hardware Controller Module interface and must not bypass the common realtime architecture.

Controller modules must respect the realtime constraints of the reference platform and must not introduce blocking operations or an independent timing mechanism into realtime processing.

Optional controller modules must remain optional. BroTracker must continue to operate with generic MIDI controllers without any device-specific modules installed.

The architecture shall allow controller manufacturers to provide enhanced support for their own hardware while preserving generic MIDI compatibility for all other devices.

The exact Hardware Controller Module ABI, module discovery mechanism, memory model, binary format, validation, versioning, authentication, licensing and security mechanisms remain future implementation decisions.

The relationship between instrument modules and hardware controller modules should remain conceptually consistent:

- --Instrument Module-- — adds an instrument or synthesis capability.
- --Hardware Controller Module-- — adds device-specific controller capability.

Both are optional extensions to the BroTracker system and may be distributed independently from the BroTracker core.

## D0046 — SD Read/Write Exclusivity

BroTracker shall treat SD-card read and write operations as mutually exclusive activities.

SD-card reading and SD-card writing must never occur concurrently.

During Tune or Sample playback, BroTracker shall not perform SD-card write operations. SD access during realtime sample playback is therefore read-only.

SD writes may begin only after the active SD read operation has been interrupted, completed or otherwise released.

The normal BroTracker playback path shall therefore use the SD card for reading only. Writing during playback is not permitted.

Benchmark and diagnostic tools may use both SD reading and writing, but they must explicitly alternate between read and write phases.

For example:

    READ
      ↓
    stop/release READ
      ↓
    WRITE result chunk
      ↓
    stop/release WRITE
      ↓
    READ
      ↓
    ...

A benchmark must never combine SD read and write activity concurrently, including through separate modules, streams or file handles.

The SD access layer shall provide separate read and write responsibilities and enforce the mutual-exclusion rule.

The exact implementation of SD access locking, ownership, buffering and benchmark result storage remains an implementation decision.

## D0047 — External Instrument State

BroTracker plans to support saving and restoring the state of external hardware instruments.

External Instrument State is independent of the mechanism used to capture, store or restore that state.

Possible mechanisms include:

- manufacturer-specific SysEx
- MIDI-CI Property Exchange and Device State
- other future mechanisms supported by the hardware

For example, an older synthesizer such as a Novation Bass Station II may use a manufacturer-specific SysEx patch dump. A modern MIDI device may provide its state through MIDI-CI Property Exchange instead.

BroTracker should treat both as different ways of restoring the state required by an external instrument rather than designing the Tune or instrument architecture specifically around SysEx.

### Restore Before Playback

External instrument state should normally be restored when a Tune or instrument is loaded or initialized, before normal playback begins.

During playback, BroTracker should use the appropriate realtime MIDI messages such as notes, note states and Control Change (CC) messages.

SysEx or Property Exchange should therefore not become part of the normal realtime sequencing path unless a future device or feature has a specific reason to require it.

### Future Decisions

The following remain future design decisions:

- External Instrument State storage format
- SysEx buffering and transfer implementation
- MIDI-CI and Property Exchange implementation
- instrument/device module API for state capture and restore
- device discovery and capability detection
 automatic state restore workflow

## D0048 — MIDI over Ethernet

BroTracker plans to support MIDI over Ethernet.

Teensy 4.1 provides Ethernet hardware support, making network MIDI a natural future capability for the reference hardware.

### Network MIDI 2.0

Network MIDI 2.0 is an important candidate for BroTracker's future Ethernet MIDI implementation.

It is an official MIDI specification designed to transport Universal MIDI Packets (UMP) over IP networks and provides a modern path for both MIDI 1.0 and MIDI 2.0 communication over Ethernet and other IP-based networks.

Before selecting the Ethernet MIDI implementation, BroTracker should evaluate Network MIDI 2.0 and other relevant established protocols.

The evaluation should consider:

- Teensy 4.1 Ethernet hardware support
- CPU and memory requirements
- latency and timing behaviour
- buffering requirements
- reliability during realtime operation
- compatibility with existing MIDI hardware and software
- MIDI 1.0 and MIDI 2.0 interoperability

### Future Decision

No MIDI-over-Ethernet protocol is selected yet. Ethernet hardware/link support
does not select a MIDI network protocol or establish endpoint interoperability.
See the [shared MIDI direction and primary specification references](MIDI_FOUNDATION.md#approved-direction-shared-midi-scheduling-and-selectable-backends).
Raw MIDI bytes over arbitrary UDP are not an interoperability contract.

The final protocol and implementation should be chosen after the relevant specifications have been researched and tested against BroTracker's realtime requirements and the capabilities of Teensy 4.1.

## D0049 — Manufacturer-Supplied Proprietary Instrument Modules

BroTracker should allow hardware manufacturers to provide their own instrument modules for communication with their devices.

A manufacturer may use a proprietary protocol for transferring device state, patches, banks or other instrument-specific data. The protocol and its implementation do not need to be open source or publicly documented.

Instead, BroTracker will define a public interface and technical specification that manufacturer-supplied modules must follow.

This allows a manufacturer to develop, distribute or sell a closed module together with its synthesizer or other hardware while keeping the proprietary communication protocol private.

### Precompiled Modules

Manufacturer-supplied implementations may be distributed as precompiled modules.

BroTracker does not need access to the module's source code or the internal manufacturer protocol. The module only needs to implement the BroTracker module interface and follow its technical and runtime requirements.

The interface should provide the functionality required for communication between BroTracker and the external instrument, including where applicable:

- device identification and compatibility
- device capability reporting
- External Instrument State capture and restore
- patch and bank transfer
- instrument initialization
- MIDI or other supported device communication

The exact module API, binary format, loading mechanism and compatibility rules remain future design decisions.

### BroTracker Requirements

A proprietary module must not bypass BroTracker's architectural and realtime requirements.

Manufacturer modules must follow the BroTracker specification for:

- memory and resource limits
- realtime behaviour
- communication with the BroTracker core
- supported module lifecycle
- error handling and failure isolation
- compatibility with the target platform

The BroTracker core should not require knowledge of the manufacturer's proprietary protocol.

### Manufacturer Cooperation

Where possible, the BroTracker project should actively cooperate with hardware manufacturers interested in supporting their devices.

This cooperation may include defining and testing the software interface, hardware communication requirements, module behaviour and compatibility with BroTracker.

A manufacturer may keep its device protocol and module implementation proprietary while still providing first-class BroTracker integration through the published BroTracker module specification.

BroTracker's own core and official open-source components remain governed by the project's open-source license. Support for a proprietary manufacturer module does not require the manufacturer's proprietary implementation or protocol to become part of the BroTracker source code.

## D0050 — Open Core, Open Ecosystem

BroTracker itself is an open-source project licensed under GPLv3.

The BroTracker ecosystem, however, should be open to both open-source and proprietary extensions.

BroTracker should provide documented and stable interfaces that allow third parties to develop instruments, synthesizers, hardware integrations and other compatible modules without requiring those third parties to publish their own source code or intellectual property.

A BroTracker extension may therefore be:

- open-source or closed-source
- free or commercial
- developed by the BroTracker community
- developed by an independent developer
- developed by a hardware or software manufacturer

The choice belongs to the developer of the extension.

### One Ecosystem

BroTracker should not treat commercial and community development as competing models.

An independent developer should be able to create and freely distribute a BroTracker synthesizer.

A hardware manufacturer should be able to provide an official proprietary instrument module for its synthesizer.

A software company should be able to develop and sell a commercial BroTracker instrument while protecting its DSP algorithms and other intellectual property.

All of these should be first-class participants in the BroTracker ecosystem as long as they follow the published BroTracker interfaces and technical requirements.

### Public Interface, Private Implementation

BroTracker's interfaces and specifications should be publicly documented.

Third-party implementations using those interfaces do not need to expose their internal implementation.

The boundary between BroTracker and third-party modules must therefore be designed so that proprietary modules can be supported without requiring proprietary code to become part of the BroTracker core.

The exact technical and licensing mechanism for this boundary must be established before the third-party module ABI is finalized.

### Project Principle

BroTracker should remain open-source without requiring everything built around BroTracker to be open-source.

The goal is to create an ecosystem that is useful to users, attractive to independent developers and practical for commercial hardware and software manufacturers.

Technical architecture and licensing decisions should avoid unnecessarily excluding any of these groups.

## D0051 — Loadable Code and Extended Memory

BroTracker is expected to support an increasing number of optional features, instruments, device integrations and third-party modules.

The complete implementation of every supported feature should not be required to fit permanently into the Teensy 4.1 firmware flash.

BroTracker should therefore be designed so that optional functionality can eventually be provided as precompiled loadable code where the target platform and available memory architecture allow it.

This may include:

- optional BroTracker functionality
- instrument and synthesizer modules
- hardware and manufacturer integrations
- device-specific support
- future third-party extensions

### Teensy 4.1 Memory Limits

The reference Teensy 4.1 hardware has limited internal flash and may be equipped with additional external memory such as PSRAM.

BroTracker should make effective use of the available memory hierarchy instead of requiring every possible module to be permanently linked into the main firmware image.

Where technically possible, precompiled code may be loaded from storage into suitable available memory when a module is needed and unloaded when it is no longer required.

This could allow BroTracker to support a larger collection of functionality than can fit simultaneously into the main firmware image.

### Implementation Not Yet Decided

The exact implementation has not yet been selected.

Before introducing loadable executable modules, the project must evaluate:

- which Teensy 4.1 memory regions can safely and efficiently be used for loaded code
- whether external PSRAM is suitable for any part of this mechanism
- executable-code requirements and limitations of the i.MX RT1062
- module loading and relocation
- memory allocation and fragmentation
- module lifecycle and unloading
- performance and realtime behaviour
- failure isolation
- module compatibility and versioning
- interaction with the future BroTracker module ABI

The implementation may use different strategies for different types of modules.

BroTracker should therefore not assume that all precompiled modules will be loaded or executed from the same type of memory.

The final design will be selected only after the relevant Teensy 4.1 and i.MX RT1062 hardware capabilities have been researched, implemented experimentally and measured.

## D0052 — Platform Compatibility and Resource Visibility

BroTracker may eventually run its complete engine and application logic on platforms other than Teensy 4.1.

Future versions may therefore support modules, instruments and features that use resources or platform capabilities unavailable on the Teensy 4.1 reference hardware.

BroTracker should allow such platform-specific functionality without pretending that it remains compatible with Teensy hardware.

### Teensy Compatibility

Teensy 4.1 remains an important reference target for BroTracker.

The system should be able to determine whether the modules and functionality used by a Tune can run on the Teensy configuration for which the Tune is being prepared.

Where practical, BroTracker should track relevant resource requirements such as:

- firmware or loadable-code requirements
- RAM and extended-memory requirements
- required hardware capabilities
- required platform or operating system
- module and instrument compatibility

The exact resource accounting system will be designed later.

### Resource Visibility in the UI

The UI/UX should provide a clear overview of the resources and compatibility requirements of the currently loaded Tune and its modules.

When working with a Teensy-compatible target, the user should be able to see whether additional modules can still be loaded within the available hardware limits.

If a module cannot fit within the selected Teensy hardware configuration, BroTracker should clearly report that limitation rather than allowing the user to unknowingly create a Tune that cannot run on the target hardware.

The exact UI representation is a future UI/UX decision.

### Platform-Specific Modules

BroTracker may support modules that are available only on a specific platform.

For example, a future instrument may be designed exclusively for the Windows version of BroTracker and may have no Teensy-compatible implementation.

Such modules are valid parts of the BroTracker ecosystem, but their platform requirements must be explicitly declared.

The UI must clearly identify platform-specific modules before they are loaded or used.

For example:

> **Windows only — this module is not available on Teensy hardware.**

A Tune using such a module must also be clearly identified as no longer fully compatible with the Teensy target unless a compatible alternative is available.

### Compatibility Must Be Explicit

BroTracker should never silently hide the difference between portable and platform-specific functionality.

A module should declare the platforms and hardware configurations it supports, and BroTracker should use this information when presenting modules, loading Tunes and checking target compatibility.

Future desktop or other high-resource versions of BroTracker may exceed the capabilities of Teensy 4.1, but this must not make Teensy compatibility ambiguous.

Users should always be able to determine whether a Tune is:

- compatible with the selected Teensy hardware target
- compatible only with another supported platform
- using functionality that requires replacement before it can run on Teensy

The exact module metadata, compatibility model, resource accounting and UI presentation remain future design decisions.

## D0053 — BroTracker naming and role

The host application providing the user interface for the Teensy 4.1
BroTracker engine is named **BroTracker Terminal**.

The application name is the same across all supported host platforms,
including ArkOS, Windows, macOS and Linux. **BTX** is its shorthand
for communication and documentation, not a separate application name.

BroTracker Terminal handles presentation, user input and communication
with the engine. It may also route Teensy USB audio to the host's
selected audio output.

Teensy 4.1 remains the engine responsible for sequencing, synthesis,
audio processing and MIDI timing. Hosting the terminal on another
platform does not transfer these responsibilities to that platform.

## D0054 - Paused pattern row replay

Continue resumes from the beginning of the currently reported paused absolute row,
preserving its loop index. Before the first consumed tick it resumes at zero.
This supersedes next-row continuation. Pause silences voices and clears deferred
audio Stops while retaining reported position and logical instrument continuation.
The row-start and all row commands are consumed exactly once on subsequent rendering;
notes retrigger and EndOfPosition OFF schedules anew. Exact tick-to-sample conversion
and bounded cursor positioning define logical scheduling, without a new clock or
host extrapolation. Start and STOP/reset retain their existing behavior.

## D0055 — Sample Rate, Reference Pitch and Loop Tempo

Source sample rate, reference note, fine tuning and rhythmic loop tempo are separate
properties. Sample BPM must not automatically determine reference pitch. This
extends D00010 (sample format baseline), follows D0018 (Yamaha note numbering),
and uses D0029's quarter-note beat definition for tempo metadata.

### Reference pitch and initialization

Preserve valid explicit reference-note/tuning metadata when available. Without
explicit tuning metadata, default to internal reference note 60 (Yamaha C-3) and
zero tuning correction. At that note, reproduce original speed, pitch and duration.
This fallback is a playback anchor, not a claim that the recording is tuned to C.

Users may set a known/measured reference note and fine tuning. Future analysis may
suggest values but must not silently replace explicit settings. Fine tuning is a
signed playback correction: positive correction raises playback pitch/rate. Exact
storage units and precision remain an implementation decision.

The playback relationship is:

```text
source-frame step =
    (source_sample_rate / output_sample_rate)
    * 2^((target_note - reference_note) / 12)
    * fine_tuning_ratio
```

Zero tuning correction means a ratio of one. The mathematical relationship does
not prescribe floating-point processing, metadata storage or a final rate API.

### Sample-rate support and storage

PCM16 mono 44100 Hz remains the current implementation baseline. Preserve a path
for lower-rate samples, including 8000 and 22050 Hz, and future 48000 Hz. At the
reference note, source/output conversion must reproduce original speed/duration
and pitch. Source rate and PCM bit depth are independent: low rate does not mean
8-bit PCM. These additional rates/formats are not currently implemented.

Do not fix the final storage strategy: retained lower-rate PCM or correctly
converted internal PCM may be selected later. Either must preserve duration/pitch
and consistent metadata, including the effective PCM rate used for playback.

### Rhythmic loops and tempo matching

Original BPM and musical length in quarter-note beats are optional, independent
metadata. Calculate tempo from exact duration only when the musical beat count is
known (`BPM = 60 * quarter_note_beats / duration_seconds`); duration alone cannot
establish meter or bar count. Future tempo detection suggests values with manual
correction rather than silently declaring musical length.

Matching loop tempo by changing playback rate requires explicit enablement; it
is never the default for every sample:

```text
tempo_ratio = target_BPM / original_BPM
```

This changes both pitch and duration, distinct from pitch-preserving time stretching,
which remains separate future work. When requested, express speed transposition
as the nearest integer semitone offset plus a signed fractional residual. This
rate-derived offset does not identify the recording's musical root note.

Combining tempo matching with note transposition must have explicit semantics;
do not silently apply the same rate adjustment twice. Their user-facing policy
and exact representation remain future integration decisions.

### Implementation status

VariableRateSampleVoice currently accepts explicit positive Q32.32 steps and
requires matching source/output rates. Reference-note interval mapping is the next
foundation. General source/output conversion, tuning metadata integration, tempo
matching, analysis and time stretching remain pending. Current beeper C-3/D-3
bindings are trigger anchors, not measured physical tuning. This decision adds no
playback implementation or changes to the native-rate baseline.

## D0056 — Pattern Length and Playback Flow

Production playback and native BTT v2 Tunes use exactly 32 rows per
Pattern under
[D0063](#d0063---fixed-32-row-native-patterns). Stored length is distinct
from playback flow and from the number of rows visible in the UI. Row numbering remains a presentation choice
per [D0016](#d0016---pattern-row-numbering), with zero-based internal indices.

### Playback flow

Future Pattern Break FX completes the current row, then continues at an explicitly
selected row of the next order-list entry. Future Position Jump FX completes the
current row, then continues at a selected order-list entry. Jump targets refer to
sequence/order entries, not directly to pattern IDs: one pattern may occur more
than once in the sequence. Combining Jump and Break may select both the destination
order entry and destination row; exact combination rules remain pending.

These FX do not resize patterns or delete skipped events. For example, a stored
64-row pattern with a break on displayed row 16 (decimal one-based) plays its first
16 rows before continuing elsewhere, retaining all 64 stored rows. Break also
permits shorter played sections, such as 12 rows within a stored 32-row Pattern.

Keep four rows per quarter note per
[D0029](#d0029---timing-model-and-microtiming). Variable pattern length does not
introduce LPB or change the timing model. External-format importers remain
responsible for conversion per [D0031](#d0031---external-format-import); this
decision does not adopt an external format's FX encoding or combination rules.

### Approved navigation and playback intent

Historical mixed-length design. For the native 32-row implementation and
removed page selection, see [D0063](#d0063---fixed-32-row-native-patterns).

The owner-approved [Pattern navigation/playback contract](UI_SCREEN_MAP.md#future-pattern-paging---owner-agreed-draft-not-implemented)
is the canonical UI specification: fixed 32-row pages, independent edit/playback
positions, state-specific arrows and PgUp/PgDn, one pending Pattern target with
independent page selection, and display-only Tune POS browsing until the
playing POS completes. Teensy remains authoritative for committed transitions.
BTX handles UI and preparation.

Use state-based transition protection to prevent inconsistent playback and UI
state during accelerated Pattern browsing. Keep displayed, playing and pending
Pattern contexts distinct. Maintain one accepted pending target that a newer
accepted request can replace. During unresolved playback-context handover,
ignore additional Pattern-change requests without queuing them. Release
protection when the new playback context is consistent and confirmed.
Realtime playback and ordinary editing continue. Apply the same protection
in either navigation direction, at any Pattern distance and for either entry
page.

Retire the fixed four-row lock as the preferred design, subject to successful
qualification of state-based protection during production integration.
Production PAT uses contextual handoff protection over the binary USB
protocol and supports accelerated browsing. Broader hardware qualification
remains open. If state-based protection proves insufficient, consult
the owner before adopting another lock policy.

D0054 remains unchanged: Continue replays the beginning of the reported paused
row with its loop index and exactly-once commands. Returning the display to the
original paused playback Pattern/page is intended UI behavior consistent with
D0054, not an implemented claim. Editor browsing never selects the resume point.
Live mode and explicit Play Page remain separate deferred proposals; 16-row UI
work is deferred. Existing format support remains. The canonical contract
lists held-input, release-barrier and cross-Pattern Pause UI details still
requiring qualification or decisions.

### Prepared Pattern transition foundation

The realtime foundation, production handoff and binary USB target delivery
are implemented. The production controller validates foreground
snapshots and preserves the originating playback context in ordered edit and
transition feedback. A new activation creates a new context even when it
targets the same Pattern. BTX binds confirmed activations to stable Pattern
IDs in the working Tune, with separate target request and Pattern revision
records. It preserves outgoing edits under their original Pattern ID and
binds the editor to the incoming Pattern after matching contextual readback.
When the confirmed incoming activation still carries the committed target
revision and the local Pattern has a newer revision, BTX may send that revision
once as a fresh contextual edit. Verified application releases the handoff.
Ambiguity retains the draft and protection. PAT navigation during playback
is implemented. Tune sequencing remains deferred.

The realtime player finishes the stored Pattern independently of the visible
page. It holds one prepared target. A newer accepted request replaces it and a
rejected request preserves it. Entry is at internal row 0 or, for a 64-row
Pattern, row 32. Skipped rows contribute neither commands nor logical instrument
selections. Local loop index starts at zero on either page. The first natural
wrap starts at row zero with loop index one.

The global timeline continues across the boundary. Due outgoing EndOfPosition
OFF commands precede incoming row commands. Sounding Sample, Synth and MIDI
voices, logical instrument selections, mute and gain carry forward under the
existing musical command rules. Pending tempo follows the existing row-boundary
order. Pause retains the target and Continue follows D0054. STOP cancels the
target and resets playback of the active Pattern.

Successful render commit makes the transition actual and publishes an internal
occurrence. Internal foreground preparation supports a staged working edit
and a prepared target together. A valid edit cancels an incompatible target.
When their application boundaries coincide, the accepted edit belongs to
the outgoing Pattern and the target starts from actual inherited playback state.
See [Scheduler](SCHEDULER.md#prepared-pattern-transitions) for ownership and
editing behavior. PAT and TUN both require realtime editing. LIVE arrangement
remains a separate mode proposal.

### Approved playback modes and transitions

PAT mode loops the playing Pattern. Changing the PAT identifier in this mode
preserves POS.
TUN starts at the selected POS and loops the Tune order continuously by default,
wrapping from the final POS to POS 01. Configurable Stop At End is deferred.

During Playing, apply a requested mode change at the actual end of the currently
playing Pattern. An internal 32-row display-page boundary does not trigger a mode
change. TUN to PAT finishes the playing POS and starts looping its Pattern.
PAT to TUN finishes the playing Pattern and continues at the POS after the
preserved playback POS, wrapping to POS 01 as needed.

Use authoritative playback context for these transitions. Browsed PAT/POS
display context does not determine the transition source or destination. Teensy
owns realtime timing and transitions. BTX owns UI and preparation. Existing
approved PAT/POS browsing and selected-page entry still apply. Pattern switching
uses the state-based protection above. Continue follows D0054.

Pending mode request behavior, interactions with Pause and overlapping
transitions, and pending-mode indication require separate owner decisions. See
the [mode controls and header](UI_SCREEN_MAP.md#playback-mode-controls-and-header).

### Pending decisions

- FX names, codes and parameter representation.
- Conflict resolution for multiple flow commands on one row.
- Invalid destination handling.
- Configurable Stop At End behavior. Default Tune looping and POS wrap are approved.
- Live length changes, resizing/data retention and undo semantics.
- Remaining navigation interactions listed in the approved contract; fixed pages
  and the state-specific browsing lifecycle are decided, not scrolling.

### Implementation status

Production admission now requires 32 rows under D0063. Paging remains
in place for the later implementation stage.
Production binary USB delivers prepared PAT targets and contextual readback.
BTX supports accelerated PAT browsing during playback. Teensy commits a
prepared handoff at the actual Pattern boundary, and BTX resumes editing under
the confirmed Pattern context. Native regressions cover slot coordination and
continuation. Scoped Windows/Teensy checks covered live handoff and editing.
Physical dArkOS qualification and the remaining navigation interactions in the
approved contract are open. Tune sequencing, playback mode selection and
transitions, and flow FX remain deferred.

## D0057 — Host Configuration and Safe Recovery

BTX has optional `config.ini` settings with versioned validation. The later
manual `[audio] output=bridge/pt8211/audio_shield` extension requests the Teensy production
route through serial negotiation; it is not a host playback-device selector.
See `TEENSY_AUDIO_ARCHITECTURE.md` for precedence and restart requirements.
Built-in defaults use schema version 1. New native Patterns always contain
32 rows under [D0063](#d0063---fixed-32-row-native-patterns). Earlier versions
of the application exposed a creation preference for 16, 32 or 64 rows.

Windows and ArkOS resolve `config/config.ini` beside the loaded executable using
SDL_GetBasePath, independent of launch working directory (location corrected
2026-10-23). ArkOS/dArkOS uses `/roms/ports/brotracker/config/config.ini`; the Windows
delivery uses `deploy/windows/config/config.ini`. There is no preference-directory,
XDG, HOME or example fallback. The absolute path and load/error status are logged.
No actual config is created, rewritten or deleted automatically; installers preserve
it byte-for-byte. Standalone MIDI Connect reads the same startup file. The
optional `[midi_connect]` destination defaults to H4MIDI and stays fixed until
restart. BTX recognizes the section while the standalone helper owns routing.
Diagnostic evidence and Windows logs retain their independent
per-user locations, so existing evidence does not move with configuration.

Schema 1 requires one `[btx]` section containing `schema_version=1`. Keys and
section names are case-sensitive. Remove the retired `new_pattern_length`
directive manually. If it remains, strict validation rejects the entire file
and BTX uses built-in defaults. BTX preserves the user file byte-for-byte.
ASCII spaces/tabs/CR around fields and whole-line `;`/`#` comments are accepted;
inline comments, unknown settings, duplicate settings/sections, malformed unsigned
decimals and unsupported versions are rejected. File size is bounded to 8192 bytes;
validation is transactional. Missing files normally use built-ins; unreadable,
oversized or invalid files use built-ins with an actionable startup log diagnostic.
Loading occurs only at host startup, outside realtime processing.

Both hosts accept `--safe-config`, bypassing external configuration and using
built-ins even when a future mapping is syntactically valid but unusable. This
restores application defaults, not necessarily system SDL mappings. Configuration
failure must not block startup, transport or existing input controls. Configurable
input mappings, profile identification and final handheld/keyboard bindings remain
future work; this foundation reserves no controls.


### Approved future BTX-local runtime overrides

System Settings, reached through Info, will apply validated BTX-local runtime
overrides above `config/config.ini`, which takes precedence over built-in
defaults. Preserve the INI file unchanged. Save overrides alongside normal
session persistence in a separate local BTX file. Restore them at subsequent
startup of the same installation. This state belongs to that BTX installation
and platform. It stays outside portable Tune and Teensy SD session data and
does not synchronize automatically across platforms.

Future controls remove individual overrides or reset all overrides to the
underlying configuration. Keep existing validation and require safe
initialization or restart for startup-only changes. `--safe-config` bypasses
both the INI and runtime overrides. File name, schema, persistence timing,
eligible settings and implementation remain deferred.

The planned `keep_session_forever=false` directive controls Session validity
after an explicit save. Its behavior and activation rules are defined in
[D0069](#d0069---session-validity-and-lifecycle). The current configuration
schema does not accept this directive.

## D0058 - BTX Logging Modes and Startup Log Retention

Logging is exclusively BTX-owned. Schema 1 gains optional `[logging]` settings:
`mode=basic|debug`, `preserve_last=0..20`; built-ins are Basic and zero archives.
D0057's required `[btx]` fields remain unchanged. Validation is transactional;
invalid configuration and `--safe-config` use all built-ins. Normal startup never
creates/rewrites user configuration. The example explicitly opts into Debug/5.

Basic records startup identity/configuration, session and applied transport changes,
errors/rejections/recovery and clean shutdown. Routine CELL/POS/PERF, per-edit detail
and periodic audio statistics are Debug-only. Bounded duplicate suppression retains
meaningful waiting/error/state changes. Debug adds one-time host OS, architecture,
CPU/memory and SDL backend information. Unavailable information is explicit; host
resources cannot establish Teensy CPU/RAM/PSRAM or firmware build identity.

Host events carry UTC, local time with timezone offset and steady-clock `mono_ms`.
Shared serial diagnostics retain SDL `host_ms` with a separate clock origin. These
are host observations, not exact device/audio times. No firmware logging, diagnostic
formatting, telemetry frequency or realtime callback work changes.

Debug with N>0 rotates once before opening current: `name(1).log` is newest, through
`name(N).log`. Only this logger's exact archive names up to 20 are considered. Current
is renamed to archive 1 only after descending archive renames and retention pruning
succeed. Same-directory renames preserve file identity without copying. On Windows, capture
and restore the moved source's exact original timestamps through its open handle
to counter NTFS filename tunneling; do not invent times or disguise copying. A new current is opened only on success.
Rotation failure falls back to appending unarchived current with a diagnostic.
Earlier archive moves/removals are not rolled back; failure may leave archives
partially shifted but must not authorize truncating unarchived current. Failed
opening falls back to stderr (plus a Windows debugger notice) without blocking
startup. `BROTRACKER_APPEND_LOG=1` skips rotation and reports that decision. No runtime
rotation/compression or arbitrary cleanup occurs.

Windows retains its SDL per-user terminal log directory; ArkOS retains the documented
`/tmp/brotracker-arkos.log`, while configuration is executable-relative per D0057. `/tmp`
is not durable evidence storage. See [BTX logging](LOGGING.md) for exact paths and
validation. Manual Windows/ArkOS validation remains pending.

## D0059 — Transactional Sparse Working-Pattern Preview

Ordinary live edits transfer changed cells rather than a complete pattern when
`BTPREVIEW1 DELTACAP 1` is negotiated. Capture coordinates and complete
note/instrument/OFF-timing values at mutation time; navigation never retargets
queued edits. Fixed latest-value slots coalesce unsent changes to the same cell
and preserve changes across cells. One immutable in-flight revision and one latest
candidate bound storage; Restore may change all 512 cells without truncation.

Each transaction names its nonzero preview identity and authoritative base working
revision: the accepted pending revision when present, otherwise the applied one.
The device reconstructs a same-dimension candidate in existing fixed staging,
checks strict unique row/channel order and checksum, then uses the existing frozen
audio-owner handoff and complete playback validation. Stale bases and conflicting
reused identities reject without changing playback. ACCEPTED means validated and
staged; APPLIED means actual application, including next-row application while
Playing. Publication, musical timing and input acceleration are unchanged.

A matched SUBMITTED/ACCEPTED/APPLIED chain for the immutable sparse candidate
establishes the working revision without a full per-edit readback. Identity/state
mismatch, uncertain completion and reconnect require authoritative STATE and full
readback. Never blindly repeat COMMIT or automatically Start/publish. Initial
synchronization still reads complete snapshots. Older firmware retains full-preview
fallback. Published baseline, dirty comparison and F5 exact published readback
remain separate; volatile preview provides no SD persistence.

See [bring-up protocol](TEENSY_PATTERN_BRINGUP.md#transactional-sparse-working-preview)
for grammar, limits and recovery. Hardware latency/interaction validation remains
pending; protocol timings do not measure audible or physical sample timing.

Verified cell copies remain bound to their published/applied/pending identities in
all host phases. Unexpected STATE changes invalidate those copies before another
sparse base can be selected. Recovery also invalidates uninstalled readback results.
A pre-staging BEGIN rejection may leave device NEXT unchanged: accept that discovery,
but keep a separate host attempted-ID floor across disconnect and skip attempted
identities for later explicit revisions. Only established device-counter rollback
clears that floor; exhaustion never wraps. No uncertain transaction is blindly retried.
Undo/Restore reaching a verified applied or pending revision requires no new transfer;
report synchronized or waiting-for-application respectively, preserving the baseline.

## D0060 - Non-Destructive Sample Slicing

Sample slicing is a required planned BroTracker capability, not implemented
functionality. It extends the sample storage and instrument foundation (D0008,
D00010, D0042) and follows the host/realtime separation in D0039 and D0041.

Represent slicing non-destructively as one source sample plus persistent slice
boundaries; duplication into separate audio files must not be mandatory.
Support transient-based automatic slicing, equal subdivision, and manual boundary
addition, adjustment and removal, with slice audition.

Support two playback modes:

1. Play the selected slice and stop at its end: the next boundary, or sample end
   for the final slice.
2. Start at the selected slice and continue through subsequent boundaries to
   sample end.

Patterns must be able to select slices. Exact command encoding, note mapping and
UI controls remain undecided.

The host performs analysis and boundary editing. Teensy owns realtime playback
using prepared, validated boundaries, independently of host availability. No
transient analysis or dynamic allocation belongs in the realtime audio path.

Preserve slice metadata with the instrument/project. Exact serialization, limits
and interaction with looping, envelopes and streaming remain deferred.

The inspiration was a modified original OctaMED 4 on Amiga with ReCycle-style
transient slicing and commands 39xx/59xx. OctaMEDIC is a separate clone; this
feature is not attributed to it. Those command numbers are not adopted for
BroTracker.

## D0061 - Sample-to-Mono Conversion

Conversion to mono is a future Sample editor feature. It runs only on explicit
user request and never automatically. Preserve the source file and create a
separate mono sample.

Proposed choices are to mix L+R, use only L, or use only R. The default L+R mix
uses 50% of each channel. Other mixing ratios are under consideration.

At the same bit depth and sample rate, mono uses half the PCM payload and
requires half the SD streaming payload bandwidth of stereo.

Agree on final mixing gain options, clipping and phase handling, destination
naming, and instrument reassignment before implementation. This decision
records design only.

## D0062 - Uniform Pattern length within a Tune

Historical decision. Superseded by [D0063](#d0063---fixed-32-row-native-patterns).

A future native Tune will have one configured Pattern length in Project/Tune
settings. All its Patterns will use that length. Users will choose 32 or 64
rows for the Tune as a whole. A 16-row Tune setting remains deferred.

Future length conversion follows these rules.

- **64 to 32 rows.** Split each Pattern into two consecutive 32-row Patterns.
  Replace each corresponding Order List reference with the ordered pair,
  including every repeated occurrence.
- **32 to 64 rows.** Keep each Pattern's original 32 rows and leave rows
  33–64 empty. Neighboring Patterns remain separate.

Future Pattern Break provides shorter effective playback within the common
stored length, as described in [D0056](#d0056--pattern-length-and-playback-flow).
Detailed conversion rules, stable identity handling, 16-row conversion, FX
references and data-protection workflows belong to the future Project/Tune
settings design. Import normalization and migration of mixed-length Tunes
require separate decisions.

Legacy codecs and offline conversion retain their mixed-length capabilities
and regression coverage. Production admission follows D0063. Playback
scheduling and navigation paging remain as implemented.

## D0063 - Fixed 32-row native Patterns

All native Patterns contain exactly 32 stored rows. Project and Tune
share this fixed geometry.
Future playback-flow FX such as Pattern Break provide shorter effective
playback. Native BTT v2 storage and production runtime admission use exactly
32 rows. Production loading requires BTT v2. Complete Pattern transfers use
entry row zero. Step 8B uses a fixed playback cycle and removes stored
production entry offsets. Step 8C reserves 32 rows per production
Pattern buffer and retains all three playback slots. Legacy codec limits
and recovery reads remain available. Step 8D.0 removes BTX Pattern paging
and a/b suffixes. Step 8E owns final navigation and shortcut reassignment.

At four rows per quarter note, a Pattern spans two bars in 4/4. The geometry
supports sequencer-oriented composition and realtime editing, with reusable
Patterns and variations arranged through the Order List. Matching geometry
simplifies whole-Pattern and single-channel Copy/Paste in BTX and reduces
Teensy memory and implementation complexity. A 32-row by 16-channel Pattern
has the same cell payload capacity as 64 rows by eight channels. Realtime
channel scaling and optional PSRAM require separate evaluation. Preserve
eight-channel operation without PSRAM.

### Fixed-32 PAT playback and display

The active Pattern loops until another prepared target commits or transport
pauses or stops. A PAT change selects one replaceable pending transition
target. Teensy completes the current Pattern first. The latest successfully
accepted target takes precedence. If a newer selection is still being
prepared at the boundary, Teensy uses the previous accepted compatible
target if available, or continues the active Pattern. Playback never waits
for BTX or USB. Preserve state-based handoff protection, realtime editing,
voice continuation, authoritative Teensy timing and the paused-row replay
contract in D0054. A fixed four-row lock remains outside this contract.

Step 8E.1 adds confirmed activation while Stopped to the existing PAT
Target transaction. An explicit stopped-mode request validates a complete
32-row draft for an existing stable Pattern ID in the working Tune. It
activates at row zero without advancing playback and uses the existing
commit notice and contextual readback to establish editor ownership.
Transport stays Stopped. The active Tune, unsaved working drafts, saved
checkpoint and POS remain distinct. Step 8E.2 connects the existing PAT
controls to stopped activation and preserves Playing and Paused behavior.
Physical qualification remains for Step 8E.3.


PAT identifies the displayed Pattern. Invert its label and value using the
existing playback-mode colors only while the displayed Pattern is actually
playing. An uncommitted browsed or accepted target has no playing inversion.
Both highlights are 20 logical pixels high and vertically centered, with two
logical pixels of the original header background at the top and bottom.
The native header displays a one-based Pattern-list index such as `PAT:01`.
Each native Pattern corresponds to one 32-row editor view. Stable Pattern
IDs and Tune order positions retain their existing meanings.

### BTT and migration

The approved native BTT schema update is implemented in BTT v2 with an
implicit 32-row count. Keep legacy decoding as needed for migration tooling.
Production retains unsupported saved session data for recovery and blocks
its playback. Offline BTT v1 validation and migration remain available.

Split every 64-row Pattern into two independent 32-row Patterns. Keep its
stable ID for the first half and allocate a fresh ID for the second half.
Replace every Order List occurrence with the ordered pair, including repeated
occurrences. The [Step 9A offline MOD converter](../tools/mod_import/README.md)
uses this identity policy and writes native BTT v2 directly. Existing project
Tunes can be migrated offline. Protect source data and retained sessions
during migration, and defer 16-row migration until appropriate playback-flow
FX exist.

Fixed-32 PAT intentionally loops only the selected 32-row Pattern. Migration
can proceed before TUN playback. Full converted arrangement playback requires
future POS sequencing.

### Resource verification

The production-profile ARM ELF used in the analysis measured 128,832 bytes
of static DTCM and 223,552 bytes of static RAM2. The modeled reduction from
shrinking nine eight-channel Pattern copies is 6,912 payload bytes of DTCM.
That reduction remains an estimate until a fixed-32 build is linked. CPU,
Flash, ITCM bank recovery and wider-channel feasibility remain unverified.

## D0064 - Session persistence and explicit recovery

Realtime playback and STOP keep priority. Use bounded foreground work and
reuse existing buffers and transfer mechanisms. Avoid disproportionate
memory, CPU, storage and protocol costs to guarantee preservation of
uncheckpointed changes.

STOP is the primary checkpoint trigger. Normal BTX shutdown is the secondary
trigger. Closing during playback requests STOP first, waits for acknowledged
settlement, reconciles the working state, confirms the checkpoint and releases
ownership before exit. A still-valid, unchanged checkpoint is reused without an
SD write or rollback rotation. Checkpoint work stays outside the audio callback.
Other automatic triggers are secondary and can be optimized separately.

System consistency and recoverability take precedence over guaranteed
preservation of uncheckpointed work. Unexpected failures can lose unsaved
changes. BTX must report unresolved normal shutdown and must never silently
replace a live Tune. If ordinary ownership adoption is unavailable, an
explicit recovery may replace the stopped live context with the verified
canonical checkpoint. Show the saved Tune and PAT and warn about unsaved
changes before OK or Cancel. Cancel keeps the live context. OK uses the
existing stopped Tune admission and checked activation path.

Preserve checkpoint integrity checks, canonical and rollback data, and
unrelated ownership and mutation safeguards.

On binary BTX startup, the confirmed saved session supplies the working
Tune. The existing checked runtime readback verifies that working state.
The published playback baseline may differ after realtime edits.

## D0065 - Diagnostic logging and performance measurement

Optional Debug logging may add measurable host processing and communication
overhead. This cost is acceptable when users can disable Debug for normal
operation. Diagnostics must preserve Teensy realtime playback and bounded
work in realtime paths. Record the active logging level in performance results
and compare equivalent logging configurations when reporting gains.

The Windows startup measurements show lower editor-ready times in optimized
normal-logging runs than in optimized Debug runs. The measured startup
improvement uses matched Debug runs. The observed timings describe those
test runs and do not set performance targets.
[Windows startup measurements](../_backyard/windows-btx-startup-optimization/REPORT.md)

### Preventing resource growth in production firmware

Teensy realtime performance has the highest priority under D0003 and D0041.
Prevent avoidable resource growth as part of implementation. Move suitable
non-realtime processing to BTX within the ownership and timing boundaries in
D0041. Reuse existing transfer engines, buffers, storage ownership mechanisms
and validation infrastructure while preserving typed admission and
format-specific safety checks. Avoid redundant buffers, copies, validation
passes, allocations and duplicated code paths.

Keep realtime-critical code in ITCM. Check call paths and timing requirements
before using existing `FLASHMEM` placement mechanisms for suitable foreground
or other non-realtime code. Preserve eight-channel operation without PSRAM and
keep the production image within eight ITCM banks. A bank-count change requires
a measured justification and explicit owner approval. Consider the impact on
future 9–16-channel operation and optional PSRAM under D0040 and D0063.
Necessary resource growth is acceptable when justified.

### Resource review for production firmware changes

1. **Before implementation.** Identify reusable mechanisms, consider what BTX
   could handle, estimate the expected resource impact and preserve the latest
   relevant verified baseline and available link evidence.
2. **First pass.** Implement the requested functionality with the existing
   resource and realtime constraints in effect from the start.
3. **Second pass.** Review the actual implementation and linked resource
   delta for avoidable cost. Check buffer ownership, allocations, duplicated
   code, redundant work and code placement. Use ELF, link maps or symbol
   attribution where necessary to explain significant ITCM growth. Make
   narrowly scoped improvements where justified. Keep unrelated code outside
   the change and preserve realtime behavior, data integrity, protocol
   guarantees and maintainability.
4. **Final verification.** Report final linked values and deltas, and explain
   necessary remaining growth. Distinguish linked measurements, runtime
   observations, estimates and theoretical capacities.

The second pass requires a review. Reuse successful builds and verification
when relevant code is unchanged. A second implementation or build is needed
only when justified by the review and the resulting changes. Host-only and
documentation-only tasks require a Teensy rebuild only if they affect
production firmware inputs.

### Resource reporting

For applicable firmware tasks, report Flash including headers, ITCM code and
bank count, static RAM1 (DTCM), available RAM1 for local variables, static
RAM2 and available RAM2 heap capacity. Compare against the preceding verified
implementation and the latest consolidated production qualification baseline
where available and applicable. Include runtime measurements when required by
the task, especially for changes affecting realtime execution. Scale profiling
to the affected paths and the timing risk.

## D0066 - Direct named Tune Save with one backup

The owner approved one previous valid version for a named BTT Save or Save As
overwrite. After validating the existing destination against the expected
baseline, Teensy retires any validated older backup and renames the current
file to the same path with `.previous` appended. It opens the destination
for direct writing only after the rename succeeds. A failed write leaves the
backup intact. An incomplete destination cannot replace the backup on retry.
An unreadable or invalid backup blocks rotation so that an unrelated or
uncertain file is preserved.

This uses one rename, with no staged payload, file copy, additional permanent
buffer, automatic restoration, or version history. Pattern export remains a
direct write without automatic backup. The canonical session and its existing
single rollback remain independent.

## D0067 - 64-bit binary USB connection identity

Use the version 2.0 binary envelope with a 64-bit Connection Session ID and
a 16-byte header. The device allocates a fresh ID on open from the sequence
seeded by its hardware-generated Boot ID. The mutual handshake binds the
connection ID to the full Boot ID and the host's attempt nonce. Ordinary
payloads omit the Boot ID. Reboot detection and application ownership and
recovery checks still use the full Boot ID where needed.

The Connection Session ID identifies one CDC connection. Request retirement
and asynchronous result delivery use the full ID alongside the 32-bit request
ID. Saved Tune lineage, Pattern activation, transfer operation identity and
restart ownership retain their own scopes. CRC, COBS and the dedicated STOP
lane remain part of the link. The coordinated production cutover is complete.
The [production wire contract](USB_APPLICATION_PROTOCOL.md) describes the
subsequent version 2.1 priority STOP handling and its qualification limits.

Keep the device-assigned sequence independently of the host nonce. A replayed
HELLO would otherwise reproduce the old connection ID. Its recorded
STATE_PROBE would then still match on the same boot. The device sequence
uses the existing connection ID field, with no additional buffer, random
read per open, or audio-path work.

## D0068 - Confirmed consistency takes precedence over transient recovery

System consistency and realtime performance take precedence over recovering
transient, unconfirmed user edits. Losing unconfirmed work is acceptable
when preserving it would introduce disproportionate resource costs,
complexity, recovery delays or failure modes. Confirmed edits and persisted
Tune and session data remain protected according to existing policies.

Keep confirms an Instrument visit. BTX stages live Instrument changes until
Keep. Escape and loss of the BTX connection restore the last confirmed state
using the existing device rollback snapshot and source pins. Normal close
continues to require visit settlement before checkpointing. When a Keep reply
is lost, BTX uses the existing read-only Tune verification before it accepts
or saves the staged Instrument changes. Discarded changes never enter a
checkpoint or named Tune save.

## D0069 - Session validity and lifecycle

This owner-approved policy is for future implementation. The current
persistence, startup and configuration behavior remains in effect.

### Activation and replacement

Opening a Project activates a Session. New Tune and loading an existing
Tune start with no active Session for that Tune. The first actual musical
edit or confirmed Instrument modification activates a Session. Merely
opening, browsing or playing a Tune, moving the editor cursor, or changing
the displayed position leaves Session activation unchanged.

Track the editing cursor from the first actual Note or FX event write in
the Pattern screen. This applies even when a Project open or an Instrument
confirmation activated the Session earlier. Once active, the Session
retains its applicable workspace state and confirmed unsaved musical changes.

New Tune, loading another Tune, and opening another Project replace the
preceding Session according to the incoming context's activation rules.

### Saved content and workspace state

A saved Project or Tune contains its musical content. Channel mute, the
editing cursor, and current playback or browsing POS and PAT selection
belong to the Session. Loading a saved Project or Tune starts at
`POS:01` and `PAT:01` with all channels unmuted. A valid Session also
restores its mute state, eligible editing cursor, current POS and PAT,
and confirmed unsaved musical changes.

### Explicit save

The planned configuration directive defaults to
`keep_session_forever=false`. Both values use the same activation rules.

- With `false`, a successful explicit Project or Tune save invalidates
  the Session and leaves the current Project or Tune open. A subsequent
  musical edit or confirmed Instrument modification activates a new
  Session.
- With `true`, an already active Session stays valid after an explicit
  save. Reopening BTX restores that Session and its workspace state.
  Saving or loading a Tune without an activating edit leaves an inactive
  Session inactive.

### Startup, recovery and write policy

Restore a valid Session at startup. When none is valid, start with an
empty New Tune. Rollback and reconnect recovery must honor invalidation
and cannot resurrect the invalidated Session.

Session validity belongs to the saved working context and is independent
of USB connection identity or continuity. For a valid Session, STOP
remains the primary checkpoint trigger and normal close the secondary
trigger. Reuse an unchanged verified checkpoint and avoid unnecessary
SD writes, following [D0064](#d0064---session-persistence-and-explicit-recovery).
Instrument changes enter a Session only after confirmation, with rollback
and normal-close settlement governed by
[D0068](#d0068---confirmed-consistency-takes-precedence-over-transient-recovery).

Close Project and Close Tune are deferred. Their detailed behavior remains
to be designed.
