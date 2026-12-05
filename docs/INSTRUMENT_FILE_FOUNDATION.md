# Native instrument-file foundation

Status: focused draft, 2026-11-29. No standalone preset format, browser or Save
implementation is introduced. Container details below are proposals. The approved
principle is engine-scoped parameter identity: interpret a parameter through its
engine identity, schema version and parameter ID, never its numeric ID alone.
Common parameters may share definitions where useful; unrelated engines need not
share layouts or semantics.

Dirtywave M8 community instrument-format screenshots are inspiration only.
BroTracker requires no M8 compatibility, offsets, IDs, mnemonics or engine behavior.
This draft makes no claims about missing M8 details and adopts no external layout.

## Objects and ownership

A **saved preset** is declarative instrument data: engine selection, persisted
defaults, external references and optional descriptive metadata. An instrument
instance in a tune owns its own definition, whether or not any preset was saved.
A **runtime voice** is transient execution (phase, envelope position, active note,
trigger-time settings); an **engine** is the implementation that interprets the
definition. Pattern FX are event-time commands, not preset fields. A complete tune
also owns patterns, order, BPM and an instrument collection; a preset is not a tune.

Follow the approved [BTX/Teensy ownership contract](FILE_FORMATS.md#teensy-sd-current-session-ownership-contract-2026-11-28):
BTX owns parsing, editing, preset composition and suitable non-realtime preparation.
Teensy receives only validated, bounded runtime parameters and resources needed
for execution; it owns timing, audio/MIDI, FX execution, sample streaming and checked
SD storage. Do not add a full preset/editor model or per-voice preset copies for
file support. Copy only necessary trigger-time runtime values. Admission, resource
capacity and preparation must remain bounded; exact preparation limits are open.
Realtime audio/MIDI/refill takes priority over storage and UI work.

The existing device definition registry/live visits in
[Instrument foundation](INSTRUMENT_FOUNDATION.md) describe current implementation,
not a requirement to extend the Teensy editor model. BTT and the one current session
remain on Teensy SD; BTX RAM/cache is not durable. BTT is music only, while the
session additionally preserves portable UI. A preset Save is neither a BTT Save
nor a session checkpoint. No automatic START/CONTINUE or cache overwrite on reconnect.

## Proposed container and shared definition

Use a small versioned container around the same logical instrument definition
used inside BTT. Propose a recognizable container identity/version, bounded total
length and integrity check, followed by engine identity/schema version and
length-delimited typed parameter/resource/metadata records. Records distinguish
required semantics from optional content. Container version governs framing;
engine schema governs parameter meaning and migration. Engine implementation
version is separate from both. Reject malformed lengths, duplicates and ambiguous
identities before replacing an existing definition; never allocate from unchecked
lengths. Exact extension, magic, numeric registries, widths, integrity algorithm,
binary layout and size limits require a later reviewed specification.

Do not create a second parameter model for standalone files. The current BTT
`INST` TLVs and their preservation/default rules remain authoritative for existing
files; this draft does not renumber them or migrate bytes. A future shared schema
must explicitly map existing fields and preserve opaque data. Tune-owned settings
exist without a preset pathname. Loading a preset makes an explicit definition
copy into the tune; later edits to that external preset never silently update it.
An optional provenance reference is informational, not a live dependency on preset
contents. Instance-ID mapping is checked separately when installing a definition.

Engine/parameter identity is separate from stable tune instrument instance IDs,
runtime slot numbers, UI names and FX command IDs. A runtime slot is not a stable
ID. Names are not lookup keys. Engine identity may distinguish future native
engines instead of forcing all synths into one layout.

Illustrative IDs below are **non-normative**, not current BTT tags or proposed
registry assignments:

| Illustrative engine/schema | Parameter ID | Meaning | Value domain |
| --- | --- | --- | --- |
| Sample / example schema | 1 | Root Note | note number 24..127 |
| MIDI / example schema | 1 | Output Channel | integer 1..16 |
| Future native synth / example schema | 1 | Operator ratio | positive ratio; bounds TBD |

This reuse is legitimate because the complete key differs. Common metadata such
as name/description and resource-reference structure can share definitions. A
level control should be shared only after units, reference level and behavior agree;
MIDI velocity, Sample gain and oscillator modulation depth are not interchangeable.

## Values, defaults and preservation

Each schema must specify type (boolean, enum, signed/unsigned integer, fixed-point
quantity, bounded text, resource reference or opaque optional bytes), units,
supported range, default and absence rule. Enum values are explicit; numeric
scaling/rounding must be defined before encoding. Do not infer units from UI text.
Future ranges/defaults marked TBD below are not executable behavior.

Keep saved presence/value distinct from effective runtime value and availability.
Missing fields may use a documented schema default. An explicit unsupported saved
value is never absence: preserve and display it, mark the affected instrument
unsupported, and do not clamp, substitute or overwrite it with a default on Save.
Malformed structure rejects adoption; structurally accepted but unsupported content
can remain editable/preservable without a playable binding. Unknown required
engine/schema semantics block playable admission; reject acceptance when the
container requires understanding, or retain as explicitly opaque/unplayable under
a supported wrapper. Never claim it is playable merely because bytes were retained.
Accepted unknown optional records retain their values, type/flags and opaque bytes
through unrelated edits and saving. Inability to preserve them blocks lossless Save
visibly. Unsupported engine/schema status differs from a missing resource.

Existing rules retained:

| Field | Implemented semantics and absence behavior |
| --- | --- |
| Sample Root Note | raw 24..127, default 60 = C-3; zero in BTT is explicit unsupported, not absence |
| Sample Fine Tune | unsigned 0..99 cents, displayed 00–99; default 00; 99 is +99 cents, no wrap into Root Note |
| MIDI Channel | 1..16; new definitions and absent BTT channel default to 1; legacy session migration without channel uses its documented former default 12 |

Absent Sample tuning defaults independently. Existing BTT normal Save writes the
resolved default for each missing tuning tag; this explicit absence-normalization
exception never replaces a present value. Absent BTT MIDI channel remains absent
on Save. Preserve these distinctions rather than applying legacy session sentinels
to the new container. See [BTT instrument fields](FILE_FORMATS.md#btt--brotracker-tune)
and [Sample tuning](SAMPLE_FORMAT.md).

Persisted defaults are separate from temporary Pattern FX overrides. The agreed
future finetune FX **replaces** the instrument Fine Tune default for one trigger;
explicit zero means zero cents. It never rewrites the preset, tune definition or
Root Note. FX execution is not implemented by this draft. Other FX ranges,
lifetimes, combination rules and engine mappings remain open.

## Concise parameter inventory

“Implemented” below means current runtime/editor capability, not standalone preset
serialization. Existing BTT supports Sample tuning/resource and MIDI channel;
it defines no synth patch schema. Fixed sine engine constants are behavior, not
implemented editable preset parameters.

| Engine | Implemented foundation | Useful next candidates (proposed) | Deferred |
| --- | --- | --- | --- |
| Sample | Type, external WAV reference, Root Note and Fine Tune; source-rate streaming; Sample name derived from WAV filename | Explicit instrument level with agreed units/default; start/end in source frames with validated bounds; editable descriptive metadata | Loop modes/points and tempo matching, slicing, transpose distinct from Root/Fine, original-tempo/musical-length metadata |
| MIDI | Type, channel 1..16, scheduler-driven note/NOTE OFF output; no local audio | Descriptive device/patch metadata; explicit bank/program selection and routing only after their defaults/ranges/application rules are agreed | Device-state capture/restore, device-specific controls, broader controller mapping |
| Native Synth (current Sine) | Type selects plain sine; note tuning, fixed one-second envelope and NOTE OFF release; no editable patch controls | Staged Two Operator sine PM, operator ratio/modulation depth and envelopes, instrument pitch-decay envelope, preserving plain-sine defaults | OP3/routing expansion, LFO, additional waveforms/engines, feedback/AM/RM, filters, sends and general modulation |

The last row follows [Sine Synth Design](SINE_SYNTH_DESIGN.md), a proposal;
[Synth foundation](SYNTH_FOUNDATION.md) records the implemented voice. The broader
three-oscillator direction in D0042 does not mean three oscillators, editable ADSR,
filters or LFOs already exist. Neither M8 envelopes/LFOs/filters/sends nor other
engines are promised as implemented. Candidate controls need explicit types, units,
bounds/defaults, CPU/RAM admission and schema review before implementation.

## External resources and availability

Reuse BTT resource-reference semantics: explicit base plus original path/reference,
with SD-workspace-relative and project-relative resolution as documented there.
Keep original spelling/base separately from any normalized runtime resolution.
Validate traversal and supported path bounds before resource access. Standalone
files need an explicit resolution context; directory relocation/rebasing policy is
open and must not silently rewrite saved references. Do not resolve against a
terminal's working directory or substitute a different sample.

Show missing, invalid, unsupported format/settings, unprepared/capacity-limited
and ready status separately from stored definition data. A missing WAV leaves the
definition and original reference intact. Presets do not implicitly collect/copy
samples or embed WAV/PCM. Project asset collection remains separate future work.
Resource preparation and playback admission are distinct from successful parsing
or checked file storage.

## Load/Save integration sketch

Instrument-file Load is separate from Load WAV and has no implemented browser.
Reuse the intended `/Instruments` -> `/BroTracker` -> `/` missing-directory-only
startup chain from Instrument foundation. Parse and validate a candidate in BTX
without replacing the previous definition. Show unsupported/missing resources
explicitly. Installation must use acknowledged bounded preparation/application;
rejection preserves the previous definition/binding. Pending or uncertain results
remain pending/recovery, not success. Existing live capability guards and stopped
fallback rules continue to apply; this draft grants no new playback-time operation.

Keep accepts the acknowledged visit changes under existing barriers. Cancel
restores the exact entry definition/binding and waits for rollback acknowledgement;
an offline request cannot promise immediate restoration. Local file parsing is
neither Keep nor a durable checkpoint. Save should capture a coherent immutable
definition, preserve optional bytes, validate, then use checked SD transaction and
recovery completion before displaying saved. Failed/uncertain Save retains recovery
and does not implicitly Keep or Cancel the visit. The selection of acknowledged
versus explicit draft content for preset Save, destination/overwrite UX and
**instrument Save-during-playback policy remain open**. Retain existing stopped
Tune/Project/Module Load/Save and playback/storage priority. No new protocol is
defined and no bulk-transfer design change is required by this draft.

## Presets, executable modules and external device state

Preset data contains no executable module. D0042 defines instrument subsystems;
D0043 and D0051 leave binary ABI/loading/memory validation to later decisions.
D0049 covers manufacturer modules. This draft neither designs nor introduces a
plugin loader. A preset may name an unavailable engine without installing code.

External MIDI device-state dumps are also distinct from ordinary preset defaults.
Follow D0047 and [Future External Instrument State](FILE_FORMATS.md#future-external-instrument-state):
SysEx, MIDI-CI or other device state has separate future capture/restore semantics,
capabilities and before-playback restoration constraints. Channel/name metadata
does not claim to reproduce a hardware patch. No state dump format or automatic
restore is specified here. See [architecture decisions](ARCHITECTURE_DECISIONS.md).

## Remaining specification decisions

Review container limits/extension/layout and registry allocation, engine/schema
compatibility/migration, complete parameter domains/defaults, standalone resolution
context, coherent Save/visit integration and playback policy before implementing
the codec or UI. Keep these separate from transport and executable-module design.
