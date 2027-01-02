# BroTracker Roadmap

## Phase 0

- Repository structure and documentation cleanup
- Define architecture boundaries between core, firmware, UI and tools

## Phase 1

- Timing engine foundation
- Deterministic playback and scheduling primitives
- Implement the common logical playback timeline
- Define the scheduler's sample-based timing representation
- Establish the relationship between scheduler time and audio processing boundaries
- Verify deterministic scheduler behaviour on the Teensy 4.1 reference platform
- Measure scheduler timing stability, jitter and CPU overhead

The scheduler shall remain the authoritative source of logical playback time.

Audio processing callbacks or blocks provide realtime execution opportunities but do not become the timing authority.

The scheduler timing model must remain independent of CPU frequency and platform-specific wall-clock timers.

## Phase 2

- Basic sample player
- Simple instrument and sample loading workflow
- Integrate sample playback with the common scheduler timeline
- Verify sample-accurate event positioning within audio processing blocks
- Establish the initial Teensy audio processing path

## Phase 3

- Pattern editor
- Basic pattern editing and transport controls
- Connect pattern playback to the common scheduler timing model

## Phase 4

- MIDI support
- External clock and device integration
- Synchronize MIDI events with the common realtime timeline
- Verify MIDI/audio event alignment

## Phase 5

- Additional playback engines
- Host-side MOD import through BTX Load/Save. Step 9A delivers fixed-32 BTT v2
  conversion. Step 9B delivers the shared host-local workflow used by the CLI.
  Step 9C.2 adds stopped, read-only MOD download over USB 2.1. Step 9C.2.4
  completed the required FAT32 qualification on Teensy 4.1, including
  verified transfer, host conversion, recovery and priority STOP.
  Step 9C.3a implements private verified staging with native harness
  coverage. Production publication capability stays disabled.
  Physical staging qualification, directory promotion and reconciliation,
  exFAT and full 8 MiB source checks, and Load/Save integration remain pending.
  [Step 9 status](TODO_LIST.md#mod-import-remaining-work)
- BTX-local file browsing, import, export and native saving alongside the
  separate Teensy SD location. Prepare required native files on Teensy SD
  before playback through a separately designed deployment workflow.
  Cross-storage path compatibility, shared asset reuse, local-copy
  management and future Project and BTM deployment remain deferred.
  [Storage policy](ARCHITECTURE_DECISIONS.md#btx-local-storage-and-teensy-sd)

External module import is not a core engine priority. MOD may be supported first, with XM and other tracker formats considered later as independent importer functionality.

## Draft / Consideration - Internal Sound Engines

Future BroTracker development may include a small set of native sound engines designed specifically for the tracker rather than exact emulations of existing commercial instruments or hardware.

The exact engines, sound architecture and implementation priority remain subject to evaluation during development.

### Consideration 1 - Chiptune Engines

Potential native chiptune-oriented engines:

- AY-style chip synth
- SID-style chip synth
- Amiga-style period/sample waveform synth

These engines should be inspired by the characteristic sound and sequencing behaviour of their respective platforms without requiring cycle-accurate hardware emulation.

### Consideration 2 - Acid-style Synth

A simple native acid/bass synth inspired by the workflow and sound characteristics of classic 303-style instruments.

Potential features may include:

- oscillator and waveform selection;
- filter and resonance;
- envelope;
- accent;
- slide;
- drive/distortion.

The goal would be a compact tracker-oriented instrument rather than an exact hardware emulation.

### Consideration 3 - Sample-based Drum Kits

A basic native sample-based drum instrument or drum kit system.

Initial consideration may include common drum voices such as:

- kick;
- snare;
- closed and open hi-hat;
- clap;
- toms;
- rim;
- crash.

User-provided samples should remain supported, allowing native drum instruments to coexist with custom sample-based instruments.

### Development Approach

These engines are considered future additions and are not part of the initial core implementation.

A possible development order is:

1. Sample and MIDI instruments
2. AY-style, SID-style and Amiga-style chiptune engines
3. Acid-style synth
4. Sample-based drum kits
5. Additional engines as required

The actual order may change based on development experience, hardware performance, memory usage and the usefulness of each engine within the BroTracker workflow.

All native engines should integrate through the common Instrument abstraction and remain compatible with the core scheduler without unnecessarily complicating the core engine.

Internal synth engines will be strongly evaluated, estimated and tested to ensure that they do not negatively affect the performance of the reference hardware. Playback accuracy and accurate synchronization with MIDI OUT hardware come first.
