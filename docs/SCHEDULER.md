# Scheduler Specification

## Status

Draft

## Purpose

This document defines the timing architecture of BroTracker.

The scheduler is responsible for deterministic playback timing of all time-critical events.

## Design Goals

The scheduler shall provide a single timing reference for the entire playback engine.

All real-time events are scheduled from the same timing source.

This includes:

- sample playback
- MIDI note output
- MIDI clock generation
- transport control
- future synchronized engine events

## Core Principle

Audio playback and MIDI output shall originate from the same scheduler.

BroTracker should minimize timing differences between internal sample playback and external MIDI devices by scheduling both from the same timeline.

The scheduler should not treat audio playback and MIDI output as independent systems.

## Audio-Driven Realtime Timeline

For audio-capable playback, the realtime timeline should be advanced according to the number of audio samples processed by the audio engine.

The scheduler owns the logical playback position. The audio processing boundary provides the realtime execution context in which that timeline advances.

This allows tracker timing to remain independent of CPU frequency and platform-specific wall-clock implementations.

For a sample rate of 44100 Hz, processing 44100 audio samples represents one second of audio time.

Tracker ticks are therefore scheduled against the audio sample timeline rather than against CPU cycles or general-purpose wall-clock timers.

The platform audio layer may process samples in blocks, but tick and event positions must remain sample-accurate within those blocks where required.

The same realtime timeline is used for:

- internal audio events;
- sample playback;
- software synthesis;
- MIDI Note On/Off events;
- MIDI Clock;
- transport events;
- other synchronized realtime events.

The exact platform implementation of the audio processing callback is platform-specific.

## Output Transport Independence

The scheduler is the authoritative timing source for BroTracker realtime playback.

Audio output transports must not become the realtime timing authority.

Native Teensy audio output and USB Audio may have different buffering, latency and clock characteristics. These differences must not change the logical timing of scheduled tracker events.

Host-side audio routing must therefore be treated as an output path, not as the source of the BroTracker realtime clock.

For platform-specific audio transport behaviour, see [TEENSY_AUDIO_ARCHITECTURE.md](TEENSY_AUDIO_ARCHITECTURE.md).

## Deterministic Timing

Whenever possible, events occurring on the same tracker row should be dispatched from the same scheduling cycle.

Example:

- trigger kick sample
- send MIDI Note On
- generate MIDI Clock (if required)

These events should remain time-aligned.

## Implementation

The scheduler implementation must preserve the common logical timing model independently of the underlying platform.

For audio-capable playback, the audio sample timeline provides the realtime representation of playback position.

Audio processing callbacks, interrupts or equivalent platform mechanisms provide execution opportunities for processing audio and scheduled events.

The scheduler must not derive logical playback timing from CPU cycles or CPU frequency.

Platform-specific audio processing mechanisms are defined by the corresponding platform architecture.

## Performance Goals

The scheduler should prioritize:

- deterministic timing
- low jitter
- predictable latency
- minimal CPU overhead

Implementation details remain subject to future profiling and hardware testing.

## Timing Measurement

Realtime timing performance shall be evaluated separately from the logical playback timeline.

The scheduler's logical playback position is not a measurement clock.

The scheduler represents playback time in the audio sample domain. Measurement instrumentation may use a platform-specific high-resolution timing source to measure execution duration, jitter and processing margin, but such instrumentation must not become part of the playback timing model.

The distinction is:

    Measurement Clock
        |
        +---- measures execution duration
        +---- measures jitter
        +---- measures processing margin

    Scheduler Timeline
        |
        +---- represents logical playback time
        +---- schedules realtime events
        +---- advances according to processed audio samples

Measurement instrumentation must not modify, drive or otherwise become authoritative for the scheduler timeline.

## Realtime Determinism

The realtime system should be evaluated not only by average processing time but also by timing variation.

A processing path with a low average execution time but large timing variation may be unsuitable for reliable synchronization.

Measurements should therefore consider at least:

- minimum execution time;
- average execution time;
- maximum execution time;
- execution-time spread or jitter;
- processing budget;
- number of processing overruns.

The primary objective is predictable realtime behaviour rather than minimum average execution time alone.

## Audio and MIDI Timing Consistency

Audio events and MIDI events must continue to originate from the same scheduler timeline regardless of their physical output path.

Physical output paths may introduce different constant latencies.

A constant latency difference can be measured and compensated for later without changing the logical timing model.

Variable latency or jitter is more problematic because it cannot be corrected reliably using a single fixed compensation value.

The realtime architecture should therefore prioritize:

1. common logical timing;
2. deterministic event scheduling;
3. low timing variation;
4. predictable processing latency;
5. absolute latency measurement and compensation.

The scheduler must not introduce output-specific compensation into the logical playback timeline.

Any future latency compensation should be applied at the appropriate output boundary and should not alter the common logical event position.

## Benchmarking Principle

Initial realtime benchmarks should establish the timing characteristics of the audio processing boundary before implementing the complete audio engine.

The first benchmark should measure deterministic audio-block processing behaviour and scheduler advancement without introducing tracker-specific synthesis, sample streaming or MIDI transport complexity.

The benchmark should establish a baseline for:

- audio block processing time;
- scheduler advancement overhead;
- available processing margin;
- timing variation;
- processing overruns.

The benchmark results should be used to guide later audio-engine and platform-boundary decisions.

Specific audio block sizes, sample rates, measurement mechanisms and hardware configuration remain implementation and hardware-testing concerns.

## CPU Frequency Stability

The realtime playback system assumes a stable CPU clock during active playback.

Dynamic CPU frequency changes must not be used as an emergency mechanism for realtime overload recovery.

Performance scaling, if supported by the platform, must be configured before realtime playback begins and must not change the timing model during active playback.

## Live tempo segments

The [session-only live tempo milestone](LIVE_TEMPO_CONTROL.md) adds segment
anchoring to MusicalTickCursor while preserving constant-tempo APIs and fixtures.
It retains 96 ticks per row and 384 ticks per quarter. Changes locate the next row
boundary with the old segment, then anchor the new segment at that actual sample;
elapsed playback is never remapped. The same cursor supplies row events, telemetry
and deferred OFF deadlines, which retain musical target ticks. See the linked
contract for boundary ordering, transport and validation.

## MIDI foundation: timing evidence

The [implemented USB MIDI foundation](MIDI_FOUNDATION.md) exports the same
sample-targeted command order as Sample/Synth rendering. Its bounded timer
adapter schedules uncompensated render-phase dispatch; it does not measure DAC
phase or external audio onset. Exact engine generation, dispatch/USB jitter,
internal audio buffering and external synth response are distinct properties.
Audible alignment at the combined hardware output is the primary objective and
requires repeated simultaneous two-channel audio measurements. A successful
transport test is insufficient. Compensation is a separately reviewed follow-up
only after evidence for the chosen audio route and MIDI topology.

## Prepared Pattern transitions

Step 8A admits exactly 32 rows and prepared targets at entry row zero.
Step 8B maps the absolute row relative to the most recent activation, using
a 32-row cycle. The production player no longer stores active or pending
entry offsets. It preserves absolute ticks, voice continuation, state-based handoff
and D0054. At the end of the active Pattern, the latest successfully accepted
compatible target takes precedence. If a newer selection is still being
prepared, the prior accepted compatible target can commit. Otherwise the
active Pattern loops. The realtime callback never waits for BTX or USB.
Step 8D.0 removes host Pattern pages and page-relative entry selection.
The compatible target entry field still carries zero for native BTX.
[D0063](ARCHITECTURE_DECISIONS.md#d0063---fixed-32-row-native-patterns)

The existing musical tick cursor owns the global timeline, with four rows per
quarter note and 96 ticks per row. The variable-length diagnostic player
derives local row and loop from the absolute activation row and the selected
entry row. Row
interpretation uses the local position with the cursor's original tick and sample.
Pause retains the mapping and target. Continue replays the reported row start.
Replaying an already consumed wrap preserves the pending transition.

Foreground requests validate metadata and project selections through the
outgoing remainder using a temporary copy of the existing preparer. The
incoming Pattern is checked over two full passes, preceded by the entry suffix
for nonzero entry. The second full pass checks inherited selections
established by rows skipped at entry. Preparation uses the request-time mute
mask. Rendering uses actual inherited selections and the current mute mask.
Unmuting can expose a previously suppressed invalid instrument reference,
which follows the existing render error and rollback rules. Bound PCM and stream descriptors retain their existing lifetimes.
Requests use single-owner access. Live binding changes are rejected while a
prepared target is pending.

The player owns three fixed DTCM Pattern slots in production, with separate
roles for active playback, the working preview and the transition target.
Production captures a compact validation snapshot under audio-owner exclusion.
The foreground checks its Pattern and binding sources against the captured
context and revisions, then validates with the audio owner free to run.
The queue submits a frozen candidate and its prepared decision. The audio
owner checks the version, and for projections of a target boundary also
checks the relevant next and consumed rows. Stale work receives a rejection
without changing transport or disturbing an already accepted candidate.
A playing edit applies at the next unconsumed row start. A paused edit applies
immediately and Continue replays the reported local row and loop under D0054.

Foreground preparation projects the edited remainder and checks the incoming
target against the resulting logical state. A valid edit keeps a compatible
target and cancels an incompatible target. Rejection leaves earlier accepted
candidates intact. Preparation also checks the alternative boundary if Pause
and Continue could replay the outgoing row before the staged edit would
otherwise apply. Replay can then cancel an incompatible target at successful
edit application without running revalidation in the callback.
A later mute change clears that cached replay decision and follows the existing
render and rollback rules.

Replacement validation starts with the captured outgoing logical channel state
and checks the entry suffix (for row 32) and two full passes, with the existing
unmasked edit validation. Reconstruction starts from the same inherited state
and interprets only the portion of the edited Pattern already reached before
the application or replay row. For row-32 entry it uses the reached entry suffix,
then at most one complete pass and the current prefix as playback wraps. Existing
mute-history preservation still applies. This bounded logical scan emits no
audio commands. Due OFFs and sounding voices follow the existing preview rules.

At the actual end, render flushes due OFFs, applies pending tempo under the
existing rules and interprets the selected entry row. Render commits the
tentative slot and position alongside its existing transactional state, then
exposes the latest committed occurrence for internal consumption. A failed
render retains both candidates and produces no occurrence or edit disposition.
When a preview and a transition coincide, the preview is accepted for the
outgoing Pattern and the target owns the boundary row. The edit emits no
outgoing row commands or logical reconstruction, and the target starts with
actual inherited selections. The internal disposition lets a submitter retain
its accepted outgoing edit. Slot changes require no Pattern copy or validation
scan at the transition boundary. STOP still adopts a staged edit and cancels
the target. Sample streaming uses its existing service path.

### Internal coordination notice consumption

`TakePatternCoordination()` reads and clears two coalesced flags. An accepted
foreground edit can report target cancellation immediately. A successful
render can report cancellation when replay applies an edit, or report a
coincident edit retained on the outgoing Pattern. The flags carry no Pattern
identity or payload. STOP, START and subsequent candidate submissions leave
unread flags latched. Successful Configure clears them. The transition
occurrence is separate and STOP or START clears it.

The single owner must consume notices at the end of each preparation call
and each render before performing another operation or changing its Pattern
context. After a successful render, take both the coordination flags and the
transition occurrence in the same context. Resolve an outgoing edit against
the outgoing Pattern and its accepted payload before adopting the target
context. Keep each accepted payload associated with its originating Pattern
until its disposition is handled. In particular, drain both results before
STOP, START or Configure and before submitting a replacement. A late read
can recover latched flags, but cannot date them or associate them with a
new request, a reused slot or the currently active Pattern.

The production controller drains those flags and the committed occurrence
at the source after each request and successful render. It queues separate
target acceptance, cancellation and transition notices. At a coincident boundary
it emits the outgoing edit disposition and then the committed transition, tagged
with their originating context and request IDs. The target submitter retains
accepted target data through its disposition and supplies the current immutable
Pattern sources for subsequent preparation. Render faults preserve the core
rollback, then the production controller stops and reports the resulting target
cancellation and pending working edit disposition.

USB target delivery reuses the bounded Pattern publication assembler. The
foreground leases the existing file scratch to the accepted target through
consumption of its terminal notice. At commit it resolves the outgoing edit
before adopting the target as working readback. The audio owner's transition
occurrence supplies both absolute tick and sample time.

BTX target delivery and navigation, Tune order execution, outgoing-edit
persistence in a multi-Pattern Tune, and physical timing and resource
qualification remain open.


The [binary transport fixture](USB_APPLICATION_PROTOCOL.md#transport-and-telemetry-fixtures)
uses the audio owner's consumed position and the existing Pattern lifecycle
origin. Reliable transport and lifecycle records take precedence over periodic
telemetry and startup diagnostics at each complete frame boundary.
