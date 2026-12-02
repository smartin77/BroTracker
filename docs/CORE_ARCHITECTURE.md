# Teensy Runtime

The Teensy 4.1 runtime is the reference realtime implementation of BroTracker.

It is responsible for integrating the shared core with Teensy-specific hardware capabilities, including:

- audio hardware;
- USB;
- MIDI interfaces;
- SD storage;
- hardware timing facilities;
- DMA and other realtime hardware resources where appropriate.

The Teensy runtime must not contain the graphical or text-based UI.

The realtime service must not block on a connected UI client. Continued
arrangement progress after prepared data runs out is an open design detail.

## Approved ownership boundary (2026-11-29)

BTX owns the complete working tune, editing, order-list planning and session
composition. Teensy owns realtime timing, audio/MIDI, effect execution, SD sample
streaming and checked storage. BTX sends complete prepared patterns ahead of
playback, including three FX lanes; there is no host-timed note delivery. Teensy
retains bounded current/optional-next pattern and required runtime/instrument/
sample-buffer state. The full editor model and arrangement need not reside there.
BTT files and exactly one durable current session remain on Teensy SD; BTX loads
complete music and composes complete snapshots and portable session UI for verified
storage. Host cache is not durable. This supersedes full Teensy editor/session
ownership. The subsystem diagram below is a logical decomposition, not a mandate
to place the full tracker model on Teensy.

Current implementation still uses the older selected-pattern editor/player and
retained BTT coordinator. See the [ownership contract and open design details](FILE_FORMATS.md#teensy-sd-current-session-ownership-contract-2026-11-28)
for transition constraints and the next implementation direction.

Detailed Teensy audio architecture is documented in [TEENSY_AUDIO_ARCHITECTURE.md](TEENSY_AUDIO_ARCHITECTURE.md).

Detailed Teensy memory architecture is documented in [TEENSY_MEMORY_ARCHITECTURE.md](TEENSY_MEMORY_ARCHITECTURE.md).

See [D0041](ARCHITECTURE_DECISIONS.md#d0041--host-responsibilities-and-realtime-authority)
for playback authority, terminal assistance and cached non-realtime information.

## Subsystem Architecture

The BroTracker runtime is composed of multiple logical subsystems integrated into a single application.

The main architectural boundary is between platform-independent tracker logic and platform-specific runtime functionality.

The intended high-level structure is:

```text
                    BroTracker Application
                            |
             +--------------+--------------+
             |                             |
        Shared Core                    Runtime
             |                             |
     +-------+-------+          +---------+---------+
     |       |       |          |         |         |
  Tracker Scheduler Playback   Audio     MIDI      SD
   Model              Engine
             |
             +----------------------+
                                    |
                              UI Communication
                                    |
                                  UI Client
```

The exact number and boundaries of subsystems may evolve as implementation progresses.

Major subsystems should remain independently replaceable where practical. A subsystem may be rewritten or replaced as long as its externally visible contract remains compatible with the surrounding architecture.

The architecture should prefer clear subsystem boundaries over deep abstraction hierarchies.

The final Teensy firmware remains one integrated application. Subsystems are not intended to run as independent processes or separately deployed programs.

### Subsystem Responsibilities

The shared core contains platform-independent tracker concepts and behaviour.

The realtime scheduler is responsible for deterministic time progression and scheduling of tracker events.

The playback engine translates tracker state and scheduled positions into playback events.

The playback engine must respect the channel mute state when processing pattern playback.

For a muted channel, pattern-generated events must be suppressed while pattern playback and channel position continue normally.

Manual input to a muted channel remains independent of pattern event suppression and may control the channel's selected instrument using the input controls supported by that instrument.

The audio subsystem is responsible for audio generation and playback.

The MIDI subsystem is responsible for MIDI event input and output through
hardware or platform-specific MIDI transports.

The storage subsystem is responsible for accessing persistent tracker and sample data.

The Teensy runtime integrates these subsystems with Teensy-specific hardware resources.

The UI client is responsible for presentation, input and editing. It must not become responsible for realtime playback timing.

### Dependency Direction

Dependencies should generally point from higher-level application orchestration toward subsystem interfaces rather than allowing arbitrary cross-dependencies.

Platform-independent core code must not depend on Teensy-specific runtime code.

Realtime subsystems must not depend on UI rendering performance.

The renderer must consume state intended for presentation rather than directly controlling realtime playback.

Subsystem boundaries should be reviewed whenever a new feature would introduce a dependency between otherwise independent components.

### Clock / Sync Subsystem

Clock generation and external synchronization are handled by a dedicated Clock / Sync subsystem.

The subsystem provides a timing reference to the realtime scheduler without exposing the scheduler to the implementation details of the underlying clock source.

Potential clock sources include:

- internal Teensy hardware timing;
- external MIDI Clock;
- external audio synchronization;
- future external hardware clock sources.

The Clock / Sync subsystem is responsible for timing-source-specific functionality such as:

- clock generation or capture;
- hardware timestamping where available;
- edge detection;
- synchronization measurement;
- filtering;
- phase correction;
- tempo estimation where required.

The realtime scheduler converts the resulting timing information into BroTracker's internal timing domain.

The scheduler uses the internal timing resolution defined by D0029: 96 ticks per tracker row.

One quarter note consists of four tracker rows and therefore corresponds to 384 internal ticks.

MIDI Clock provides 24 clocks per quarter note, resulting in 16 internal scheduler ticks per MIDI Clock.

The MIDI Clock output must be derived from the same scheduler timing model as internal playback.

### Realtime Clock Domains

BroTracker may contain multiple realtime clock domains.

These may include:

- the audio sample clock;
- internal Teensy hardware timing;
- external MIDI Clock;
- future MIDI 2.0 timing mechanisms;
- other external synchronization sources.

These clock domains must not be treated as interchangeable timing sources.

The Clock / Sync subsystem provides the mechanism for relating external and internal timing references to BroTracker's common logical timeline.

The realtime scheduler operates on this common timeline rather than directly depending on a specific hardware timer or transport.

```text
             Realtime Clock Domains
                      |
    +-----------------+-----------------+
    |                 |                 |
    v                 v                 v
Audio clock      Internal timing    MIDI timing
    |                 |                 |
    +-----------------+-----------------+
                      |
                      v
              BroTracker Timeline
                      |
                      v
                Scheduler
                      |
              +-------+-------+
              |               |
              v               v
            Audio           MIDI
```

The audio sample clock may provide the primary execution reference for audio processing, while MIDI and other timing sources may operate in their own transport or hardware domains.

Synchronization between these domains must preserve the common logical playback position.

Physical output latency must not change the logical scheduler position. Output paths may introduce different constant latencies, while variable latency, jitter or clock drift require separate handling by the appropriate synchronization or output layer.

The exact hardware implementation of internal timing, timestamping and interrupt handling remains an implementation and hardware-testing decision.

This section is a working architectural draft and does not define a specific Teensy timer or interrupt implementation.

### Audio Synchronization

This section concerns audio used as an external synchronization source.

External audio synchronization signals may provide timing information to BroTracker, for example through a digital sync or clock input.

Timing-critical edge detection should not depend on the Teensy Audio Library's normal 128-sample block processing.

At a nominal 44.1 kHz sample rate, one sample represents approximately 22.7 microseconds and one 128-sample audio block approximately 2.9 milliseconds.

Where practical, an external audio synchronization signal should therefore be captured through a suitable digital hardware input and Teensy's hardware timing facilities or interrupts rather than relying on block-level audio callbacks.

The external audio synchronization implementation must remain independent of the Audio Library's normal audio processing path.

The resulting timing information is provided to the Clock / Sync subsystem, which relates it to the BroTracker common logical timeline.

This external synchronization path must remain distinct from the normal internal audio processing timeline. The internal audio engine may advance the scheduler according to processed audio samples, while an external audio synchronization source may instead provide timing information to the Clock / Sync subsystem.

The exact signal conditioning, capture and filtering implementation will be defined during implementation and hardware testing.

### Timing Flow

The intended timing relationship is:

```text
External / Internal Clock Source
              |
              v
       Clock / Sync
              |
              v
      Realtime Scheduler
         96 ticks/row
              |
              v
       Playback Engine
          /        \
         v          v
      Audio        MIDI
```

The Clock / Sync subsystem and the Realtime Scheduler should remain independently replaceable.

Changing the clock source or its implementation must not require changes to tracker pattern data, playback semantics or UI rendering.

## Minimal Synth foundation (2026-10-21)

Instrument categories are **Sample, MIDI and Synth**. IDs identify instances, not
categories: future projects may have multiple instances of each type. The existing
fixed binding table now carries a type; no registry, editor, loader, plugin ABI or
persistence format is introduced. MIDI remains an explicitly unsupported silent
placeholder and produces no MIDI events. See [Synth foundation](SYNTH_FOUNDATION.md)
for current fixture identities, DSP contracts and validation.

The production variable-rate player retains the existing scheduler, event offsets,
eight monophonic channels, gains, mixer and sample interpolation. `SineOscillator`,
`SynthEnvelope` and `SineSynthVoice` keep tuning/phase, amplitude and voice concerns
separate. Channel orchestration owns the bounded replacement transition. Rendering
uses only fixed storage and sample counts; no allocation, file access, logging,
locks or host timing. Future Synth waveform selection/combinations build on this
foundation; modular **Synth2** is separate future work. The planned three-oscillator
editor in the [UI screen map](UI_SCREEN_MAP.md) is not implemented by this milestone.

## Live tune tempo (2026-10-21)

Tune/transport tempo is integer hundredths of BPM. The bounded audio-owned handoff,
segmented scheduler, capability-gated host coordination and coherent published /
working readback are described in [Live tempo control](LIVE_TEMPO_CONTROL.md).
The [working session](FILE_FORMATS.md#working-session-separate-from-tunesprojects)
now persists applied and published tempo independently, without writing config.ini. Pattern cells and
cell-preview traffic do not own tempo. Sample rates/pitch and Synth tuning /
envelope duration remain independent of tempo; output/bridge policy is unchanged.

## Firmware-initialized instrument definitions

The [instrument definition/availability foundation](INSTRUMENT_FOUNDATION.md#definitions-and-read-only-availability)
separates instance existence and Type/resource reference from derived playable
bindings. Five immutable development definitions remain authoritative on Teensy;
preparation failure never removes a definition or substitutes another instrument.
Read-only protocol v2 exposes availability independently. Definitions currently
have no user creation or durable instrument persistence; those are deferred.
Realtime player bindings, ownership, gains, timing and routing remain unchanged.

## Native BTT LOAD ownership implemented (2026-12-01)

Windows/ArkOS now use the existing LOAD screen, stopped session checkpoint and
production BTT LOAD, then validated binary current download into the shared complete
RAM working tune. One serial owner multiplexes existing TEXT after negotiation.
The selected editor projection uses stable IDs; supported cells/BPM modify the
complete RAM model before existing acknowledged playback publication. Failure
preserves the prior draft; device/host mismatch blocks stale publication. All
new transfer storage is RAM and transient candidates are released. Original SD
Save destination stays separate; native complete-host upload/Save remains absent.
Existing device edit/session/pattern copies remain necessary for current durability
and playback paths; zero RAM reclaimed, no new banks. Continue their explicit
removal TODO as ownership migration proceeds. See FILE_FORMATS and
`build/btx-btt-load/REPORT.md` for limits and evidence.
