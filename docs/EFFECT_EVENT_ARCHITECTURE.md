# Effect Event Architecture

## Status

The visual direction is approved for future implementation. RGB values are
provisional. Effect semantics and execution remain under development.

## Purpose

This document defines the architecture and visual behavior of effect events in BroTracker.

BroTracker supports effect events as independent events associated with a pattern position.

An effect event does not require a new note or instrument to be present at the same position.

Effect events may modify the playback state while the currently active note continues to play, unless the note has been explicitly terminated by a `NOTE_OFF` event.

The exact list of supported effect events will be defined and expanded as tracker formats and existing implementations are researched.

## Pattern Position Events

A pattern position may contain a note, an instrument, and zero or more effect events.

For example:

    C-5  01

represents a note `C-5` played using instrument `01`.

Effect events may also exist at the same position, but their values are not displayed directly inside the Pattern View.

The Pattern View only indicates the presence of additional events through its visual state.

## Event State Continuation

Pattern positions are processed as a continuous sequence of events.

A missing note, instrument, or effect event does not clear the corresponding previous state.

Each event type updates only the part of the playback state that it represents.

Conceptually:

    Pattern Position
          │
          ├── Note
          │     └── updates current note
          │
          ├── Instrument
          │     └── updates current instrument
          │
          └── Effect
                └── updates effect state

An empty field leaves the corresponding state unchanged.

For example:

    Row    Note    Instrument    Effect
    -------------------------------------
    00     C-4     01             ---
    01     ---     ---            ---
    02     ---     02             ---
    03     ---     ---            E01
    04     ---     ---            ---
    05     OFF     ---            ---

The resulting playback state can be understood as:

    Row 00
        note = C-4
        instrument = 01

    Row 01
        note = C-4
        instrument = 01

    Row 02
        note = C-4
        instrument = 02

    Row 03
        note = C-4
        instrument = 02
        effect = E01

    Row 04
        note = C-4
        instrument = 02
        effect = E01

    Row 05
        note = OFF
        active note terminated

A note event therefore does not require an instrument event, and an instrument event does not require a note event.

If an instrument is specified without a new note, the previous active note is retained and is associated with the newly specified instrument according to the playback semantics of the instrument.

Similarly, an effect event may exist without a note or instrument event. In that case, the effect modifies the currently active playback state rather than creating a new note.

An explicit `NOTE_OFF` event terminates the active note. Empty note fields do not terminate it.

This state-continuation model is fundamental to the BroTracker event architecture and is intended to support tracker-style pattern authoring and compatibility with traditional tracker formats.

## Independent Effect Events

An Effect Event can exist without a note or instrument at the same Pattern
position. The grid indicates FX presence, and the Effect Event section displays
the selected cell's individual lanes and values.

## Pattern View Visual State

Approved future direction: an Effect Event in any of the three lanes gives
the note foreground of that row/channel a yellow tint, including NOTE OFF.
Instrument foreground and the other cells in the row retain their colors.
Keep separate normal and beat brightness levels. An empty note with FX uses a
dimmer yellow placeholder. Completely empty cells retain the existing colors.
The playback ribbon and edit cursor retain their independent visual semantics.

| Note state | Provisional RGB |
| --- | --- |
| Normal | 217, 203, 104 |
| Beat | 255, 242, 140 |
| Empty normal | 128, 118, 56 |
| Empty beat | 160, 153, 80 |

These values are provisional for owner evaluation on hardware. Tune final
contrast so yellow identifies FX presence without overpowering musical events.

## Effect Event Section

The [Pattern workspace contract](UI_SCREEN_MAP.md#effect-event-section)
defines the edit-cursor context, three fixed rows, native mnemonic/parameter
notation and initial first-lane scope. The editor follows cursor remapping on
automatic page changes. Playback ribbon movement alone leaves its target
unchanged. Visualization, editing and execution have separate implementation
scope.

## Effect Layers

BroTracker will initially support three effect layers per pattern position.

The layered structure is inspired by the approach used by the Dirtywave M8.

Conceptually:

    Layer 1
    Layer 2
    Layer 3

Each layer provides one independent effect event slot.

The exact set of supported effects and the rules governing their use will be defined separately.

## Layer 1 and Compatibility

Layer 1 has a special compatibility role for imported module formats.

For imported Amiga and other module formats, Layer 1 is reserved for volume-related events where required by the source format.

This provides a predictable mapping for formats in which volume commands occupy a dedicated volume field or equivalent structure.

This restriction applies to the import mapping convention, not to the native BroTracker effect system.

Native BroTracker pattern data may use Layer 1 for any supported effect event.

In other words:

    Native BroTracker data
              │
              └── Layer 1 → any supported effect

    Imported module data
              │
              └── Layer 1 → mapped volume event(s), where required

## Relative and Absolute Effect Values

Some effect events act as absolute values, while others act as relative offsets applied to the current value of the parameter they control.

An absolute value sets the parameter directly. For example, a Set Volume event with value `20` sets the volume to `0x20` regardless of its previous value.

A relative value is added to (or subtracted from) the current value of the parameter each time the event is processed. Repeating the same relative event on subsequent rows therefore continues to move the parameter away from its previous value rather than resetting it, allowing finer, less step-wise changes than an absolute-only value.

Relative effect state is expected to reset to the instrument's assigned default whenever the associated note or instrument is retriggered.

This distinction is inspired by the Dirtywave M8's relative/absolute command model.

Whether a given BroTracker event is absolute or relative is part of its semantic definition, to be defined individually as each effect type is specified.

## Common Effect Semantics and Engine Mapping

Effect events should be defined by their semantic meaning rather than by the playback technology used to realize them.

The same BroTracker effect event may therefore be handled differently by different playback engines while retaining the same logical meaning.

Conceptually:

                    Effect Event
                         │
             ┌───────────┴───────────┐
             │                       │
       Sample Engine             MIDI Engine
             │                       │
       native mechanism        MIDI equivalent

For example:

    Set Volume
         │
         ├── Sample Engine → set the volume of the sample voice
         │
         └── MIDI Engine   → use the appropriate MIDI volume control

Another example may be:

    Pitch Slide
         │
         ├── Sample Engine → change playback pitch over time
         │
         └── MIDI Engine   → use MIDI Pitch Bend or another appropriate mechanism

An effect that has no meaningful MIDI equivalent may be implemented by the Sample Engine while being ignored or otherwise treated as unsupported by the MIDI Engine.

    Sample Reverse
         │
         ├── Sample Engine → reverse playback
         │
         └── MIDI Engine   → no direct equivalent

This model avoids maintaining completely separate sets of sample effects and MIDI effects. Each playback engine instead maps common BroTracker effect semantics to the mechanisms available to it.

The exact mapping for individual effects will be defined as each effect is researched and specified.

**Please keep in mind that the MIDI part with a separate HW layer in particular might have different representations—especially for volume and potentially some events for the HW section—considering that it is a logically and audibly completely separate representation.**

## Engine-Agnostic Event Semantics

BroTracker events should represent a musical or playback intent rather than a specific underlying implementation.

The same event may therefore be realized differently by different playback engines.

For example:

    BroTracker Event
           │
           ├── Sample Engine
           │      └── native sample realization
           │
           ├── MIDI Engine
           │      └── appropriate MIDI realization
           │
           └── Other Engine
                  └── engine-specific realization

The MIDI Engine should support the same BroTracker events whenever a meaningful MIDI representation exists.

For example:

    Pitch Event
         │
         ├── Sample Engine → sample playback pitch
         │
         └── MIDI Engine   → MIDI Pitch Bend

    Volume Event
         │
         ├── Sample Engine → voice volume
         │
         └── MIDI Engine   → appropriate MIDI volume control

    Sample Offset
         │
         ├── Sample Engine → sample playback offset
         │
         └── MIDI Engine   → no direct equivalent

This principle does not require every event to have a MIDI implementation.

Events that have no meaningful MIDI equivalent may remain specific to the playback engines that can realize them.

MIDI control and MIDI mapping are separate concepts from BroTracker effect events. MIDI mapping may be used to control parameters remotely, while effect events represent playback intent originating from the BroTracker pattern or sequencer.

The exact MIDI realization of each event will be defined together with the specification of that event.

## Event Representation

Effect events are logical playback events and must not depend on their visual representation.

The internal event representation must allow effect events to exist independently from note and instrument data at the same pattern position.

The note-field tint indicates FX presence in the UI.

The exact internal data structure and encoding will be defined during implementation of the pattern and playback engine.

## Supported Effects

The supported effect event types will be added to this document as they are researched and agreed upon.

Each effect type should eventually define:

- event name
- purpose
- parameter range
- parameter representation
- playback behavior
- interaction with an active note
- interaction with other effect layers
- mapping to supported playback engines, where applicable
- import mapping, where applicable

### Volume Events

The initial Volume event group is expected to include both absolute and relative volume operations:

- **Set Volume** — sets the current volume to an explicit value.
- **Volume Slide Up** — increases the current volume by a specified amount.
- **Volume Slide Down** — decreases the current volume by a specified amount.

These entries are currently a working draft and may be renamed, changed, expanded, or removed as the supported tracker formats and BroTracker playback model are researched.

For imported module formats, volume-related events are mapped to Effect Layer 1 where applicable.

The exact parameter ranges and the interaction between sample/instrument volume, event volume, channel volume, and MIDI volume control remain subject to further research.

This section will evolve as the BroTracker effect system is defined.

## Candidate Effect Set

BroTracker will consider support for the effect semantics found in ProTracker and compatible Amiga tracker formats.

The ProTracker command set is used as a reference for:

- module import compatibility
- identifying commonly used tracker effect semantics
- defining the minimum capabilities expected from the BroTracker effect system

The original ProTracker command letters and numbers are not currently part of the BroTracker event format.

BroTracker may use different event names, codes, or visual representations.

For example:

    ProTracker command
        B01
            │
            ▼
    BroTracker event
        HOP 01

or:

    ProTracker command
        ED3
            │
            ▼
    BroTracker event
        DEL 03

The internal event model should preserve the semantic meaning of the source command while allowing BroTracker to use terminology and notation that are more suitable for its own user interface.

## ProTracker Reference Events

The following commands are currently considered candidates for MOD import support and for comparison when defining native BroTracker events.

### Standard Commands

| ProTracker | Meaning | Candidate BroTracker semantic |
|------------|---------|--------------------------------|
| `0xy` | Arpeggio | Arpeggio |
| `1xx` | Portamento Up | Pitch Slide Up |
| `2xx` | Portamento Down | Pitch Slide Down |
| `3xx` | Tone Portamento | Tone Portamento |
| `4xy` | Vibrato | Vibrato |
| `5xy` | Tone Portamento + Volume Slide | Tone Portamento + Volume Slide |
| `6xy` | Vibrato + Volume Slide | Vibrato + Volume Slide |
| `7xy` | Tremolo | Tremolo |
| `9xx` | Sample Offset | Sample Offset |
| `Axy` | Volume Slide | Volume Slide |
| `Bxx` | Position Jump | Pattern/Position Jump |
| `Cxx` | Set Volume | Set Volume |
| `Dxx` | Pattern Break | Pattern Break |
| `Fxx` | Set Speed / BPM | Speed / Tempo |

### Extended Commands (`E`)

| ProTracker | Meaning | Candidate BroTracker semantic |
|------------|---------|--------------------------------|
| `E0x` | Set Filter | Filter |
| `E1x` | Fine Slide Up | Fine Pitch Slide Up |
| `E2x` | Fine Slide Down | Fine Pitch Slide Down |
| `E3x` | Glissando Control | Glissando |
| `E4x` | Vibrato Waveform | Vibrato Waveform |
| `E5x` | Set Fine Tune | Fine Tune |
| `E6x` | Pattern Loop | Pattern Loop |
| `E7x` | Tremolo Waveform | Tremolo Waveform |
| `E9x` | Retrigger Note | Note Retrigger |
| `EAx` | Fine Volume Slide Up | Fine Volume Slide Up |
| `EBx` | Fine Volume Slide Down | Fine Volume Slide Down |
| `ECx` | Note Cut | Note Cut |
| `EDx` | Note Delay | Note Delay |
| `EEx` | Pattern Delay | Pattern Delay |
| `EFx` | Invert Loop | Loop Invert |

This list is a reference and is not yet a commitment to support every command.

## MOD Import Compatibility

When importing MOD and related Amiga tracker formats, BroTracker will consider mapping the source effects represented by the ProTracker command set into its own effect model.

The importer should preserve the musical intent of a supported command whenever practical.

The source command code does not need to be preserved as the BroTracker representation.

Conceptually:

    External module
          │
          ▼
    ProTracker-style command
          │
          ▼
    BroTracker semantic event
          │
       ┌──┴──┐
       ▼     ▼
    Sample  MIDI
     Engine Engine

This allows BroTracker to remain compatible with important tracker concepts without forcing its native event notation to reproduce the historical MOD command layout.

## Native Event Naming

BroTracker event names may use descriptive names instead of traditional tracker command letters.

Examples:

    DEL 03     → Note Delay
    HOP 01     → Position Jump
    VOL 20     → Set Volume
    PUP 04     → Pitch Slide Up

The exact names, abbreviations, parameter formats, and display notation will be defined during UX and event-system research.

The naming should prioritize readability and intuitive editing while preserving compatibility with the semantics of established tracker effects.

## Global Events

Some events may affect the entire pattern, sequencer, or transport rather than an individual note, instrument, or channel.

These events are not inherently associated with a particular playback voice.

As a practical editing convention, global events may be placed in an otherwise unused pattern channel. Their scope remains global regardless of the channel in which they are stored.

Conceptually:

    Pattern Position
          │
          ├── Channel Events
          │      └── affect individual playback state
          │
          └── Global Events
                 └── affect pattern, sequencer, or transport state

For example, a tempo or playback-speed event may be placed in an unused channel:

    Channel 8    --- --    BPM 140

The event does not affect Channel 8. It changes the global playback state at that pattern position.

Global events should follow the same semantic event model as other BroTracker events and should not depend on their visual or storage location.

## Event Scope

BroTracker events may have different scopes.

Conceptually:

    Event
      │
      ├── Voice / Channel
      │      └── affects a specific playback voice or channel
      │
      ├── Pattern / Sequencer
      │      └── affects pattern or sequencer behavior
      │
      └── Transport / Global
             └── affects global playback or transport behavior

The scope of an event is part of its semantic definition and is independent of its visual representation or storage location.

A global event may be stored in an otherwise unused pattern channel as a practical editing convention. Its scope remains global and it does not affect the channel in which it is stored.

Each event should also be evaluated for compatibility with the available playback engines, including the MIDI Engine where a meaningful MIDI realization exists.

### MIDI Compatibility

Global events must also be evaluated for MIDI compatibility.

A global event may have different realizations depending on the current MIDI synchronization role of BroTracker.

For example:

    Tempo Event
         │
         ├── Internal playback → changes sequencer tempo
         │
         ├── MIDI Master       → changes outgoing MIDI Clock timing
         │
         └── MIDI Slave        → may be constrained by external MIDI Clock

The exact behavior of individual global events will be defined as they are specified.

Not every global event is expected to have a direct MIDI equivalent.

## MIDI Compatibility

Each supported BroTracker event should be evaluated for compatibility with the MIDI playback engine.

Where a meaningful MIDI equivalent exists, the MIDI engine should implement the same logical event semantics using the appropriate MIDI mechanism.

Where no meaningful equivalent exists, the event may remain available to the Sample Engine without requiring an artificial MIDI implementation.

Examples:

    Set Volume
         │
         ├── Sample Engine → voice volume
         └── MIDI Engine   → MIDI volume control

    Pitch Slide
         │
         ├── Sample Engine → playback pitch change
         └── MIDI Engine   → Pitch Bend

    Sample Offset
         │
         ├── Sample Engine → start playback at offset
         └── MIDI Engine   → no direct equivalent

The exact MIDI mapping is part of the individual event specification and should not be assumed from the source tracker command alone.

## Future Refinement

This section is intentionally a working list.

Individual events may be:

- added
- removed
- renamed
- merged
- split into multiple semantic events
- assigned to different effect layers
- given different native BroTracker parameters

The ProTracker command set is therefore a compatibility and research reference, not a fixed BroTracker command specification.
