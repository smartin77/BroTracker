# Teensy Audio Architecture

This document defines the current working architecture for audio on the Teensy 4.1 realtime platform.

The document is intentionally focused on the Teensy platform and its interaction with external host systems such as ArkOS handhelds.

The shared BroTracker audio engine must remain platform-independent.

## Current Sample/Synth development renderer

`teensy41_dev` and `teensy41_pattern_variable_rate` now use the
[minimal sine Synth foundation](SYNTH_FOUNDATION.md) instead of the development
beeper instruments. Existing output selection, USB_BRIDGE default, SD preparation,
channel gains/mixing and paused bridge diagnostics remain unchanged. Historical
native-rate pattern environments retain their diagnostic PCM fixtures as regression
workloads; they are not the current project instrument list.

## Session master volume (implemented 2026-10-25)

The audio owner applies one portable `MasterVolume` stage to the combined mono
Sample/Synth PCM in `BasicPatternBringUpControl::AudioBlock`, after existing
channel gain/mix/saturation and before `PatternAudioSource` transmits to any
production backend. There was no active master attenuator in this production
path: channel gains and the legacy diagnostic mixer are separate. PT8211 and USB
bridge consume the same already-scaled source; neither adds another master stage.
Future Shield routing must consume this source too; Shield support is not added.
Existing instrument/channel gains, fixture0.8 Sample gain and PCM data are intact.
Attenuation after saturation does not recover headroom lost in the existing mix.

The scale is0..100% linear amplitude, capped at the previous exact unity level;
boot default100% is bit-identical to the previous output. Physical presses step
5 percentage points. The audio owner ramps Q16 gain from its current value to the
new target over ceil(sample_rate/100) samples (10 ms), using fixed integer state
and signed rounding. Retargeting starts from the current gain;0% reaches exact
silence. No extra PCM buffer, heap allocation, filesystem access or waiting is
added to rendering. This smooths master changes, not abrupt channel-gain edits.
On 2026-10-25 the user confirmed R36H physical buttons, displayed updates and basic
PT8211 listening-volume control. Hold-repeat, exact silence and OS-control
restoration are not confirmed. USB-bridge listening, detailed ramp/click checks
and worst-case Teensy callback cost remain unverified; linker headroom is not
timing proof. The compact `Vol n%` display is for listening volume; detailed mixing
belongs to the future main mixer. The 100% default/cap is unchanged.

Volume0 does not stop voices, suppress events or pause the sample timeline. It
is different from channel mute, which releases a voice. External MIDI messages,
velocity, ownership and volume CCs are unchanged; external synth audio is outside
this internal master stage. A silent internal output does not silence that synth.

Volume is device-owned session state, retained across host reconnect, START/STOP,
Pause/Continue, preview, Publish/Restore and SD pattern/session loading. It is not
part of any session/file format or INI setting. Host reconnect reads authoritative
state and drops old intent, never resetting gain or replaying a possibly sent SET.
See [BTVOL1 protocol](TEENSY_PATTERN_BRINGUP.md#session-master-volume-btvol1-2026-10-25)
and [controls](BTX_CONTROLS.md).

## Shared engine and output-backend planning

The isolated [Audio Shield smoke test](AUDIO_SHIELD_SMOKE_TEST.md) exercises one
Teensy 4.x SGTL5000 board without optional memory. It remains a separate graph;
the user confirmed clean separated headphone tones on Rev D2 at amplitude 0.20 /
headphone volume 0.50. This is an isolated listening observation; line-out,
amplifier and older/dual-board validation remain pending. Separately, the user
confirmed successful Windows production headphone playback at codec volume 0.50;
ArkOS hardware validation remains open.
See [external-amplifier connection preparation](AUDIO_SHIELD_AMPLIFIER.md).

The Teensy remains authoritative for scheduling, Sample/Synth rendering, musical
DSP and MIDI timing. Eight tracker channels are logical voices, not eight physical
outputs. Today the engine renders mono PCM and duplicates it into left/right for
the selected PT8211, Audio Shield headphone or USB route; the bridge route uses
MQS as its hardware update owner. Future shared stereo mixing/effects could feed PT8211, Audio Shield or USB,
but true stereo engine rendering/effects and Shield input/line-out integration
are not implemented.
[Production Shield headphones](AUDIO_SHIELD_OUTPUT.md) duplicate existing mono PCM;
that route has passed stopped codec selection/readback on the connected board;
Windows production playback at 0.50 was confirmed by the user. Current fixed
production volume is 0.80 (not yet uploaded/listened); electrical/timing and ArkOS
hardware validation remain open.

At most one hardware audio module is attached: PT8211 or an Audio Shield. Explicit
config may still select the USB bridge while that module is installed; there is
no module priority hierarchy. Current config supports bridge/pt8211/audio_shield.
Existing route retention/restart rules and USB_BRIDGE default stay unchanged; module attachment does not choose a route automatically.

| Backend/capability | Audio connections | Processing/control boundary |
| --- | --- | --- |
| [PT8211](https://www.pjrc.com/store/pt8211_kit.html) | Stereo DAC, line-level output; no analog input | No configurable codec DSP or hardware volume control; engine-side levels remain software responsibilities |
| [Audio Shield / SGTL5000](https://www.pjrc.com/store/teensy3_audio.html) | Stereo headphone/line output; stereo line input **or** mono microphone input | I2S audio, I2C control; codec capabilities below; headphone integration implemented, Windows playback confirmed at 0.50; ArkOS validation open; line-out muted and input unsupported |
| [USB Audio bridge](https://www.pjrc.com/teensy/td_libs_Audio.html) | Teensy PCM over USB Audio, then host playback | Host buffering, scheduling and physical output remain part of latency and failure behavior |

Adding a Shield supplies neither more Teensy CPU capacity nor general-purpose RAM.
The existing manual confirmations remain recorded in the linked instrument/output
docs; they do not validate an unattached Shield or future processing paths.

### Optional SGTL5000 processing boundary

PJRC's [SGTL5000 control reference](https://www.pjrc.com/teensy/gui/?info=AudioControlSGTL5000)
([underlying help text](https://github.com/PaulStoffregen/Audio/blob/master/gui/index.html))
describes codec-side automatic volume control (compressor/expander or limiter),
surround, bass enhancement, then frequency shaping in a hardware-defined order.
Frequency shaping selects alternative seven-band parametric EQ, five-band graphic
EQ or bass/treble tone-control modes; these are not three simultaneous EQ stages.
Processing runs in the codec, not as Teensy CPU DSP; its input-preprocessing versus
output-postprocessing routing and fixed stage order constrain reuse.

Treat this as a future capability/optimization candidate only. Codec output
post-processing is downstream of Teensy's outgoing PCM and does not automatically
appear in USB PCM or PT8211 output. Shared musical effects belonging to the
tune/project should remain consistent across backends; distinguish them from
hardware-specific output conditioning. No effects, presets or offload policy are
enabled/selected here. Shield hardware and its processing/latency still require
physical validation.

### PJRC graph integration and optimization boundaries

The [Audio System Design Tool](https://www.pjrc.com/teensy/gui/) is a reference and
source of reusable components, not authorization to replace BroTracker's scheduler
or sample-positioned events with generated graphs. Standard Audio Library data is
[PCM16 / 44.1 kHz](https://www.pjrc.com/teensy/td_libs_Audio.html), in
[128-sample blocks](https://www.pjrc.com/teensy/td_libs_AudioConnection.html).
Block transport does not permit quantizing tracker events to block boundaries.

Inspect the installed implementation for every proposed graph. The installed
`AudioStream` construction/update list follows object creation order; a backward
connection can defer consumption to another update/block and retain extra blocks.
`receiveWritable()` can allocate/copy a shared block. These inspected mechanisms
are not a universal latency prediction for every graph or future library version.
Review copies, intermediate precision, clipping/headroom, audio-block pool maxima,
[CPU maxima](https://www.pjrc.com/teensy/td_libs_AudioProcessorUsage.html) and measured
latency before choosing optimizations. Stock objects are candidates, not automatic
proof of compatibility with bounded allocation/I/O and timing constraints.

Maintain one intended audio clock/update owner for the selected route, preserving
the existing guarded activation boundary. Later MIDI/audio alignment measurements
must separate fixed route/effect latency from jitter for the measured topology.
No compensation values are established. External MIDI/audible synchronization,
bridge crackling and other pending physical checks remain unresolved; this plan
does not reopen bridge diagnostics.

For the bare-board eight-channel baseline, optional memory capacity and shared
bandwidth constraints, use the [streaming outline](#production-sd-streamed-sample-playback)
and [PSRAM partition plan](TEENSY_MEMORY_ARCHITECTURE.md#proposed-psram-partitions-and-capability-levels).
More memory alone does not supply more DSP throughput or higher audio resolution;
future "HD" Sample formats remain unspecified.

<a id="future-sd-streamed-sample-playback"></a>

## Production SD-streamed Sample playback

The production variable-rate configurations now use unified SD-backed playback
for Sample01/raw0 (`Samples/test2.wav`), Sample04/raw3 (`Samples/test3.wav`) and
Sample05/raw4 (`Samples/test.wav`). All are PCM16 mono 44100 Hz with reference
note 60 and the existing fixture-only 80% level. MIDI02/raw1 and Synth03/raw2,
the default pattern and output/USB bridge implementation are unchanged.
Historical native-rate environments and reusable RAM primitives remain available.
See [production streaming](SD_SAMPLE_STREAMING.md) for the ownership contract,
measured memory, published ring-range correction, deterministic production producer
fault tests and remaining validation. Later owner Windows mixed-workload listening
(streaming/Synth/editing/mute/OFF/transport) is accepted there, separately from
physical SD robustness, CDC and performance/headroom investigations.

The fixed internal-RAM layout is eight 8 KiB rings, three shared 4 KiB immutable
starts and one shared 4 KiB staging buffer (80 KiB total). Short samples whose
entire PCM fits a start cache use the same voice path without subsequent reads.
Foreground refills use 4 KiB reads and a 50% source-frame threshold, additionally
refilling earlier when pitched depletion time falls below 2048 output frames.
Refill priority compares source-frame availability divided by the Q32.32 step.

Audio consumes published spans with the existing fractional interpolation and
scheduled command offsets. Validation and tentative render copies have no storage
side effects. Only committed renderer state is exported to the foreground owner.
Generation and source identity must match before a read completion is published.
Starvation emits silence and advances the source timeline; normal EOF has its
own counter. I/O errors latch per generation to avoid unlimited failing retries;
a later note starts a new generation. Other voices and scheduling continue.

Preparation is boot-only. A source descriptor and its start cache remain immutable
for the configured bindings' lifetime. Reconfiguration/Stop/retrigger/Note Off
invalidate prior generations; there is no runtime file replacement/editor API.
Future replacement must first release voices and prepare a new immutable source.
No slicing, reverse, time stretching, new sample loops or tempo matching is added.

Existing pitch acceptance is preserved (notes 24..127). This is not a guarantee
that eight voices at every accepted pitch can stream without underruns: at high
rates the 4 KiB start and 8 KiB ring cover progressively less output time. Report
measured workloads and failures rather than restricting or transposing notes.
Fragmentation, other cards, extreme aggregate pitch demand and future loops need
separate throughput/endpoint validation; optional PSRAM is not required here.

## Reference Platform

Teensy 4.1 is the reference realtime audio platform for BroTracker.

The Teensy is responsible for realtime audio generation, processing and scheduling.

A host device such as an ArkOS handheld may provide the UI, project management and communication transport without becoming the authoritative realtime audio clock.

## Audio Architecture

The BroTracker audio architecture separates the realtime audio engine from platform-specific audio output interfaces.

The conceptual architecture is:

    BroTracker Core
        |
    Audio Engine
        |
        +-------------------+
        |                   |
        v                   v
    Native Audio        USB Audio
    Output              Interface
        |                   |
        v                   v
    I2S / DMA             USB
        |                   |
        v                   v
    DAC / Codec        Host system

The audio engine must not depend on a specific DAC, USB implementation or host operating system.

## Platform Audio Boundary

The shared audio engine must expose a platform-independent sample processing interface.

The platform layer provides:

- audio callback or equivalent realtime execution;
- output buffer;
- sample count;
- sample rate;
- platform-specific synchronization and hardware handling.

The shared engine provides:

- sample generation;
- tracker timing;
- event scheduling;
- software synthesis;
- sample playback;
- synchronized MIDI events.

This boundary allows the same audio engine architecture to run on Teensy and on host platforms using different audio backends.

## Current manual production output selection

BTX reads the existing user `config.ini` once at host startup. The authoritative
path is logged, resolved from the executable directory with SDL_GetBasePath:
`config/config.ini` beside Windows BroTrackerTerminal.exe, or
`/roms/ports/brotracker/config/config.ini` on ArkOS/dArkOS. There is no fallback to
the former per-user location. Missing config uses built-in defaults.
`config/config.ini.example` is the distributed template; retain its required
`[btx]` settings. Add:

```ini
[audio]
output=bridge
swap_channels=off
```

Supported explicit values are `bridge` (Teensy USB Audio -> existing host bridge)
and `pt8211` (Teensy analog DAC). Sections, keys and values are case-sensitive;
ASCII whitespace is trimmed, matching the existing parser. This changes Teensy's
production route, not the host playback-device selection. The template explicitly
selects bridge. Absent/empty output, missing file or `--safe-config` supplies no
override: retain an already active route, otherwise use firmware fallback
**USB_BRIDGE**. Invalid nonempty output logs a clear warning, ignores only the
audio override and retains other valid settings. Other structural INI errors
keep the parser's existing transactional failure/default behavior.

Precedence is explicit INI preference, then existing firmware selection logic.
`firmware/teensy/BroTracker/audio_output_config.h` defines the fallback:

```cpp
#define BROTRACKER_AUDIO_OUTPUT BROTRACKER_OUTPUT_USB_BRIDGE
```

Normal INI changes do not require firmware rebuild/upload, but require restarting
BTX to reload the file. Once Teensy has activated a route, selecting a different
route requires restarting Teensy too. No hot switch, probing or automatic fallback
is implemented. Changing the firmware fallback itself requires rebuild/upload.

`swap_channels` controls final stereo order independently of `output`. It applies
after Teensy mixing and panning, including sample audition, for USB bridge
playback on ArkOS and Windows, PT8211, and Audio Shield. The source channels used
for WAV decoding, panning, and waveforms retain their original order. Use
`yes/on/true/1` to enable or `no/off/false/0` to disable. Missing or empty uses
off, and an invalid value logs a warning and uses off.

Restart BTX after editing the config. BTX applies the value on the next serial
connection and repeats it on reconnect. Updated production firmware acknowledges
the channel order together with the route. Changing channel order alone requires
no Teensy restart. Older firmware supports the default off behavior. Enabling the
setting requires updated firmware and blocks START if the request fails.

### Startup and reconnect protocol

Production firmware advertises `BTAUDIO1 CAP 2` before the handshake state and
retains `BTAUDIO1 CAP 1` for older terminals. BTX uses
`BTAUDIO1 SET 2 <route> <0|1>` and verifies both fields in
`BTAUDIO1 SELECTED 2 <active-route> <0|1>`.

With version 1 firmware and channel swapping off, BTX
sends exactly one `BTAUDIO1 SET 1 bridge` or `pt8211` per connection for an explicit
preference, or `BTAUDIO1 SET 1 default` on capable firmware without an override.
`default` is a wire operation, not a supported explicit INI value. Teensy replies
`BTAUDIO1 SELECTED 1 bridge` or `pt8211` only after activating that route. BTX
requires a matching acknowledgment before allowing START for a requested route;
mismatch, unsupported old firmware, rejection or timeout is visible in status/logs.
There is no silent acknowledgment of a different output.

The shared host additionally negotiates optional fixed MIDI note delay after
audio confirmation; see [MIDI setup protocol](MIDI_FOUNDATION.md#configuration-and-acknowledged-setup).
Only actual initialized Bridge permits nonzero delay. GET is read-only; a changed
value requires stopped transport and completed MIDI cleanup. START/CONTINUE wait
for acknowledged applicable setup, PAUSE/STOP stay available, and no automatic
STOP/reset/playback is added. The audio graph lifetime is unchanged.

The same audio-readiness gate applies to CONTINUE. Space while stopped or paused
reports whether selection is still waiting or has failed, including the requested
and device-reported active routes on `restart-required` and the instruction to
restart Teensy to change route. An ERROR's `active=` field is reported state only;
it never confirms the requested route. Rejection persists for that connection,
including after STOP; STOP acknowledgement means transport stopped, not that every
playback prerequisite passed. PAUSE and STOP remain available. Conflicting
reconnects never automatically stop, reset, start or replay transport. A new
connection requires a fresh matching acknowledgement before START or CONTINUE.

To change an already-active route with current firmware, first preserve/save work
and verify success, close BTX, genuinely reboot Teensy, then reconnect BTX with
the desired INI preference and verify `SELECTED` before playback. Host restart or
USB reconnect without an MCU reset does not unlock the graph. The host retains
the preference in INI and resends it; firmware does not persist a rejected request.
No firmware rebuild is needed for the existing runtime PT8211 selection.

Audio hardware and AudioMemory activation are deferred until selection, or the
first pattern transport command (START/STOP/PAUSE/CONTINUE), or legacy WAV
START, using the fallback.
An explicit first selection locks the route for this Teensy boot. Same-route
requests and no-override reconnects are idempotent, without resetting audio.
A different explicit request returns `BTAUDIO1 ERROR 1 restart-required active=...`;
the existing route/playback is retained, and no host START is replayed. Reconnect
never starts playback automatically. Older firmware without audio negotiation
continues normal controls when no override is requested; an explicit unsupported
request fails visibly instead of pretending it applied.

### Read-only device and application-boot facts

Production pattern firmware advertises `BTDEVICE1 CAP 1` on HELLO and reports
facts on HELLO, STATUS, or the exact read-only request `BTDEVICE1 GET 1`:

```text
BTDEVICE1 FACTS 1 <board> <boot> <audio-state> <route>
```

`board` reuses the core's existing USB serial descriptor (1..10 decimal digits),
not a new board-ID algorithm. Current Teensy core 1.162.0 derives its default from
OTP MAC bits; it is stable over application reboot and USB reconnect, but is not
a cryptographic identity or guaranteed globally unique. A custom firmware serial
override must keep its existing stable numeric identity or this field reports
`unavailable`. `boot` is a once-per-application-start 128-bit hardware-random nonce,
32 lowercase hex digits, or `unavailable`. No SD/EEPROM writes are involved.

Production and the isolated diagnostic share the installed Entropy library's
TRNG initialization and a cache-free hardware adapter. Initialization runs once,
after blocking serial/SD/session boot preparation, so that work cannot consume
the identity deadline. It does not wait for entropy. The shared startup policy
polls at most one bounded step per foreground turn for up to **1,000 ms**; audio
and MIDI remain interrupt-owned, and refill plus existing serial/storage/live
services run before identity servicing. No identity polling occurs in an ISR,
protocol request or SD operation. A ready healthy block supplies four words;
reading ENT15 acknowledges/discards the rest. There is no duplicated entropy
cache, waiting random() call, heap allocation, sleep or spin loop.

Pending facts keep the existing `unavailable` boot field. Error, startup timeout
or all-zero words latch unavailable; only valid nonzero hardware entropy becomes
a nonce. Existing validation/formatting is reused (the low-level validator's
50 ms default remains available; production/diagnostic use its shared 1 s startup
policy). GET/HELLO/STATUS only read snapshots and never retry generation. A late
valid nonce fills a missing RAM session lineage once, without overwriting a
restored/claimed lineage or issuing SD writes. It does not establish durability.
Ordinary Arduino random(), timestamps, board serial and host/constant fallbacks
are not used. Application startup clears this BSS state on warm reset;
USB/serial reconnect does not.
For independent uniform nonces, one pair collides with probability 2^-128; after
n boots the birthday approximation is n(n-1)/2^129. Hardware health, bias or defects
can invalidate that statistical model. This is not authentication or a monotonic
boot counter, and a same nonce must never be accepted as evidence of reboot.

`audio-state` is `uninitialized`, `initialized` or `failed`. Uninitialized pairs
with route `default` (no graph constructed). Initialized/failed pair with the
actual selected/reserved `bridge`, `pt8211` or `audio_shield`. A sticky Shield
initialization error is `failed`, even though its route is reserved; initialized
means driver/codec setup returned successfully, not physical audio verification.
Facts are last-observed main-loop state, not live telemetry or requested intent.

Lines fit a fixed 96-byte LF/NUL-inclusive buffer. Parsing is strict version 1,
exact fields, bounded identifiers and valid state/route pairs. GET only reads
cached identity and actual output facts; it does not construct the graph, change
transport, clean up MIDI or request storage. Malformed/unsupported GET responds
`BTDEVICE1 ERROR 1 malformed`. The shared host accepts facts only after the known
capability, clears them on disconnect and invalidates malformed/incomplete facts.
Unknown capabilities/old firmware keep existing behavior. No new transport gate,
automatic GET, reset/recovery action or UI is introduced. Normal STATUS polling
refreshes facts; GET is available to a future observer.

A future restart operation must retain an explicit pre-operation facts copy,
require available matching board identities and available boot identities, then
compare: same board/same boot = reconnect, same board/different boot = evidence
of a new application boot, different board = wrong device, unavailable = unknown.
It must additionally verify stopped transport, restored work and matching audio
selection ACK. Facts never substitute for `BTAUDIO1 SELECTED`, and identity changes
never send START/CONTINUE. Automated host tests simulate delayed readiness, failure and new application
objects. Separately, automated physical protocol verification on 2026-11-30
confirmed the production nonce stayed stable across serial reconnects and changed
after a controlled application restart, with the fixed normal image left IDLE
and serial closed. Evidence: `build/production-boot-identity/REPORT.md`.
This does not qualify entropy distribution, listening, audio/MIDI/sample-refill
load or realtime worst-case latency. No production bulk capability was added.

### Driver ownership and routing

A fixed aligned static buffer holds exactly one constructed hardware output and
fixed storage holds its connections; outputs are never destroyed/reconstructed.
The hardware constructor claims update responsibility before `AudioMemory(8)`;
an independent BASEPRI threshold of 16 blocks the installed DMA (priority 128)
and software Audio (208) IRQs throughout construction, patching and pool setup.
PJRC DMA allocation, AudioConnection::connect and AudioMemory internally enable
PRIMASK, so an outer PRIMASK guard alone is insufficient. BASEPRI_MAX never weakens
a stricter caller priority mask; both original PRIMASK and BASEPRI are restored,
with barriers. This does not claim continuous global IRQ masking: priority-zero
IRQs and faults are outside BASEPRI protection and do not run the audio handlers.
Do not assign priority zero to these audio IRQs; installed-source guards check
the priority assumptions. The original harness omitted internal interrupt enables
and did not establish this property.
This avoids AudioMemory's heap-allocated fallback timer. USB never owns the graph
clock. Source initialization and pending control processing still occur on the
first audio callback; SD preparation remains boot-only. No general configuration
framework or realtime allocation was added.

PT8211 uses SAI1/DMA, DIN=7, WS=20, BCK=21, 3.3 V and common GND. The mono source/mix
feeds both DAC channels; no production PCM connections feed USB Audio, so the
retained USB interface sends silence. Bridge uses the existing MQS SAI3/DMA timing
path on pins 10/12 and mono PCM to both USB channels. USB enumeration, serial,
MIDI, telemetry and existing core fixes remain enabled. Disconnect all power for
hardware wiring changes. Selection indicates a driver, never attachment or DAC
health. The isolated diagnostics, experimental host-only classifier and historical
evidence are unchanged. Future automatic selection follows the mutually exclusive
module model below, with explicit configuration precedence and USB bridge fallback.
Audio Shield diagnostics and production detection integration await physical hardware.

### Offline validation

Run `python -B tools/teensy_audio/check_selection.py --build build/audio-selection`.
This compiles the actual activation method with instrumented driver/connection/pool
stubs and modeled ARM interrupt masks, including internal interrupt enables and
pending DMA/audio-update interrupts during activation. All 36 activation cases
passed across PT8211/bridge paths and pattern/legacy graphs, checking deferred
construction, one owner, mono routing, idempotence, rejection and mask restoration.
The two PRIMASK-only negative controls reproduce the unsafe activation failure.
These checks do not validate DMA clocks or physical audio. Existing host config/controls tests
cover precedence, case/whitespace, acknowledgments, rejection, timeout and reconnect.

### Windows serial hardware validation (2026-10-19)

The corrected teensy41_dev firmware was uploaded to Teensy serial 17681760 on COM3.
Bridge selection/default retention, different-route rejection, invalid-route
rejection, START/STOP, live version-2 telemetry, idle reconnect without START and
playing reconnect without resetting the timeline passed. Absolute ticks advanced
from 1099 to 2956 across the playing reconnect. Playback was left stopped.
Raw serial and reports are in
`build/activation-review/serial-20261019T191518Z-33f86245/` (untracked review artifacts).
Two failed test-script attempts are preserved: one expected old version-1 telemetry,
the other incorrectly required no partial line at a serial-session boundary.
Those automated serial checks did not establish listening results.

### User-confirmed INI output selection (2026-10-19)

With PT8211 attached, the user confirmed that production INI selection works
correctly for both `[audio] output=pt8211` and `output=bridge` on Windows.
In bridge mode, Windows USB bridge audio plays while PT8211 remains silent.
This confirmation is separate from the earlier isolated 440 Hz left / 880 Hz
right smoke test. USB_BRIDGE remains the development default. Physical ArkOS
and dArkOS validation remains pending; neither is established by Windows results.

### Additional hardware and host regression checks

The basic Windows INI output selection is user-confirmed; the following checklist
retains the detailed lifecycle and playback checks for further validation.

1. For repeat validation with PT8211 attached, stop BTX; merge/edit the
   user INI (retain required `[btx]`) to `output=pt8211`. With all power disconnected,
   verify module wiring, then reconnect Teensy and launch the rebuilt BTX.
2. With channel swapping off, confirm the logged config path/value,
   `BTAUDIO1 SET 2 pt8211 0` and matching `BTAUDIO1 SELECTED 2 pt8211 0`.
   No playback should start without START. Start,
   stop and restart; verify equal mono on DAC L/R, silent USB PCM, SD samples and
   telemetry. Check pause/continue where supported.
3. Reconnect serial/BTX using the same configuration, both idle and during playback.
   Confirm one request/ack per connection, no audio reset or automatic START.
4. While Teensy remains powered, restart BTX with `output=bridge`. Expect explicit
   `restart-required active=pt8211`, no applied bridge acknowledgment and no route
   replacement. STOP must remain usable. Stop BTX, disconnect all Teensy power,
   reconnect and launch BTX: now expect SELECTED bridge and normal USB PCM playback.
5. Repeat startup with output missing, empty and invalid (e.g. `PT8211`): on a fresh
   Teensy boot the fallback is bridge; invalid logs a warning. On a locked PT8211
   route a missing/empty/invalid override retains PT8211. Test `--safe-config` too.

## Realtime Audio Output

The primary realtime audio path is a native Teensy 4.1 audio output path.

The initial preferred hardware path is:

    BroTracker Audio Engine
        |
       I2S
        |
    PT8211
        |
    Physical audio output

PT8211 is the initial reference DAC for native Teensy audio output.

The base BroTracker system must nevertheless remain functional without PT8211 or another external DAC.

Native audio output hardware is therefore an optional hardware capability, not a prerequisite for the BroTracker core or basic tracker operation.

The platform audio boundary must allow additional native audio hardware without requiring changes to the shared BroTracker audio engine.

Potential future native audio backends include:

- other I2S DACs;
- audio codecs;
- headphone/line-out hardware;
- other Teensy-compatible audio output hardware.

### USB Audio

USB Audio is a mandatory supported host capability.

The intended path is:

    BroTracker Audio Engine
        |
    USB Audio
        |
       Host
        |
    Host audio system / DAC

USB Audio must remain an output interface and transport mechanism.

It must not become the authoritative BroTracker realtime clock.

The Teensy scheduler and audio timeline remain authoritative.

USB Audio must coexist architecturally with USB MIDI and other supported USB functionality.

### User-Configurable Audio Processing

BroTracker may eventually support user-configurable audio processing paths.

A future implementation could allow users to construct audio paths from reusable processing components, for example:

    Source
      |
    Mixer
      |
    Filter
      |
    Effect
      |
    Output

The exact model is intentionally not defined yet.

Any such system must remain subordinate to the BroTracker architecture.

In particular:

- the BroTracker scheduler remains authoritative;
- the BroTracker sample timeline remains authoritative;
- realtime execution constraints remain mandatory;
- platform-specific audio components remain behind the audio boundary;
- user-configurable audio graphs must not introduce uncontrolled realtime behaviour.

### PJRC Audio System Design Tool / Audio Library

The PJRC Audio System Design Tool and associated Teensy Audio Library shall be investigated as a potential source of reusable audio processing components and architecture ideas.

This is a future investigation, not an adopted implementation decision.

The investigation should determine whether selected PJRC audio components can be integrated or wrapped as BroTracker audio backends or processing nodes while preserving the BroTracker architecture.

The investigation must specifically evaluate:

- compatibility with the BroTracker audio engine;
- realtime processing behaviour on Teensy 4.1;
- memory and CPU requirements;
- DMA and buffer requirements;
- interaction with the BroTracker scheduler and sample timeline;
- suitability for user-configurable audio paths;
- whether components can be isolated behind a clean BroTracker audio abstraction.

PJRC Audio Library components must not become mandatory dependencies of the BroTracker core merely to provide optional audio functionality.

The goal is to use proven Teensy audio building blocks where they provide clear benefit, while keeping BroTracker's architecture and realtime control authoritative.

## Audio Processing Blocks

The Teensy audio implementation is expected to process audio in fixed-size blocks determined by the selected audio platform and driver.

The BroTracker audio engine must therefore support block-based processing while retaining a sample-based internal timeline.

A block boundary must not become a tracker timing boundary.

If a tracker event occurs part-way through an audio block, the engine must preserve the event's position within that block.

This allows tracker timing to remain independent of the selected audio block size.

## USB Audio Integration

Teensy 4.1 may also expose a USB Audio interface to a connected host.

The host may enumerate the device as a USB audio device, for example:

    BroTracker Audio

USB Audio should be treated as a platform interface and host integration feature.

It must not become the authoritative timing source for the BroTracker realtime engine.

A combined USB configuration may also expose MIDI and other USB interfaces alongside USB Audio, subject to the selected Teensy USB configuration and platform implementation.

### Host-Side USB Audio Routing

When BroTracker is connected to an ArkOS or another Linux-based host, the host may enumerate BroTracker as a USB Audio device.

This does not mean that audio automatically appears on the host's physical headphone output.

A possible host-side path is:

    BroTracker
        |
      USB Audio
        |
        v
    ArkOS / Linux
        |
    ALSA / audio routing
        |
        v
    Host DAC
        |
        v
    Headphone output

The host therefore becomes an additional audio processing and buffering layer.

This routing may be useful for monitoring, recording or other host integration, but it is not considered the primary BroTracker realtime audio path.

## Audio Output Layer

The Audio Engine is separated from concrete audio output hardware through an abstract audio output layer.
The Audio Engine determines what audio should be produced. The audio output layer determines where the resulting audio is delivered.
The Audio Engine must not depend directly on a specific output device or hardware implementation.

The conceptual architecture is:

    Tracker / Scheduler
           ↓
       AudioEngine
           ↓
        AudioBuffer
           ↓
      AudioOutput
           ↓
    +------+---------+
    |                |
    PT8211        USB Audio
    backend        backend
    |                |
    Teensy I2S     USB Audio
    |                |
    physical DAC      Host

Concrete output backends are replaceable modules behind the AudioOutput boundary.

The initial output backends are:

- Teensy PT8211 Audio Kit
- USB Audio

Additional output backends may be added later without requiring changes to the Audio Engine or scheduler.

The Audio Engine must not contain PT8211-specific or USB Audio-specific implementation details.

The architectural principle is:

    Core determines what is played.
    Backend determines where the audio goes.

### Audio Output Modularity

Audio functionality should be divided into clearly defined modules with explicit boundaries.

The intended structure is conceptually:

    Audio
    ├── AudioEngine
    ├── AudioOutput
    │   ├── AudioOutputPT8211
    │   ├── AudioOutputUSB
    │   └── future output backends
    ├── Mixer
    ├── SamplePlayer
    ├── Voice
    ├── Effects
    └── other audio modules

Each significant audio subsystem should have its own file or set of files where practical.

Individual modules should be replaceable without requiring unrelated parts of the Audio Engine to be rewritten.

Examples:

- changing DSP processing must not require changing an output backend;
- changing the sampler must not require changing the DAC implementation;
- replacing the PT8211 backend must not require rewriting the Audio Engine;
- adding USB Audio must not require changing the scheduler;
- adding a future DAC should require adding a new backend rather than modifying the Audio Engine;
- changing output selection should be handled by audio output configuration rather than by the Audio Engine itself.

This modularity is an architectural requirement, not merely an implementation preference.

### Audio Output Selection

Current production selection uses the existing `config.ini` values documented
above: `bridge` and `pt8211`, with USB_BRIDGE as the development default. This
section describes the future model; it adds no INI values or implemented UI modes.

At most one hardware audio module may be attached to Teensy 4.1: either Audio
Shield or PT8211. There is no priority between these mutually exclusive modules.

An explicit user configuration takes precedence: select the installed hardware
output or USB bridge, including USB bridge while a hardware module is attached.
Without an explicit override, future boot-time selection uses a reliably
recognized supported module. Absent, uncertain or conflicting evidence falls
back to USB bridge; it must not select a hardware output by guessing.

PT8211_LIKE remains experimental host-only loading evidence, not approved module
detection, chip identification or DAC-health validation. Audio Shield recognition
requires diagnostics validated on physical hardware. Automatic selection policy
and production detection integration are deferred until that hardware is available.
Current manual INI selection and the USB_BRIDGE default remain unchanged.

Future selection must preserve static allocation, bounded realtime execution and
one intended hardware owner of audio clocks and updates. User configuration may
be exposed through a future UI, but host controls do not implement audio processing
or alter Teensy scheduler/timeline authority. No live switching is implied.

## Instrument Architecture

BroTracker audio playback shall support replaceable instrument modules behind a common instrument architecture.

The initial instrument foundation consists of:

- Sample Instrument;
- MIDI Instrument;
- Native Synth Instrument.

The conceptual architecture is:

Tracker / Pattern
       |
   Scheduler
       |
   Instrument
   /        \
  /          \
 v            v

Audio path    MIDI path
|             |
v             v
AudioEngine    MIDI Engine

### Sample Instrument

The Sample Instrument plays PCM sample data through the BroTracker audio engine.

Sample storage and streaming remain subject to the BroTracker sample architecture, including bounded RAM buffering and SD-backed streaming where required.

The Sample Instrument must not contain platform-specific audio output logic.

### MIDI Instrument

The MIDI Instrument represents an external hardware or software instrument controlled through MIDI.

It does not generate local audio.

MIDI events generated by a MIDI Instrument must use the same realtime scheduler and logical timing model as internal audio events.

The MIDI Instrument must therefore not introduce an independent sequencing or timing system.

### Native Synth Instrument

BroTracker shall include a built-in Native Synth Instrument as part of the initial instrument foundation.

The initial Native Synth architecture is a simple three-oscillator synthesizer intended as a general-purpose built-in sound source.

The initial implementation may provide:

- multiple basic oscillator waveforms;
- oscillator pitch and detune;
- filtering;
- amplitude envelope;
- basic modulation and sound-shaping controls.

The exact synthesis feature set is an implementation decision and may be expanded incrementally.

The Native Synth is not intended to emulate a specific commercial synthesizer.

### Optional Instrument Modules

Additional specialized synthesis engines may be implemented as optional Instrument Modules.

Potential examples include:

- AY / YM-style synthesis;
- SID-style synthesis;
- TB-303-style synthesis;
- FM synthesis;
- wavetable synthesis;
- other specialized synthesis engines.

These modules must remain behind the instrument architecture and must not require changes to the scheduler or unrelated audio modules.

The initial Teensy implementation does not require a dynamic runtime plugin loader.

Instrument Modules may be compiled into the firmware while remaining independently replaceable logical components.

The architecture should therefore allow a new instrument implementation to be added without rewriting the Audio Engine.

The architectural principle is:

Instrument defines how a musical event is realized.
Scheduler defines when it happens.

## Realtime Timing

The Teensy realtime scheduler remains authoritative for BroTracker playback timing.

Audio events and MIDI events must originate from the same realtime scheduling model.

The audio output interface must consume the scheduled audio stream without changing the logical timing of tracker events.

The USB host must not become responsible for BroTracker playback timing.

## Audio-Driven Timing

On the Teensy realtime platform, audio processing provides the primary execution boundary for the audio-capable playback timeline.

The audio engine processes samples in platform-defined audio blocks. The scheduler tracks the logical playback position within that sample timeline.

For example, at a 44100 Hz sample rate:

    44100 samples = 1 second of audio time

A tracker tick is therefore represented by a position on the audio sample timeline rather than by a CPU-cycle count.

When a tick or other scheduled event falls within an audio block, the audio engine must be able to identify its sample position and dispatch the corresponding realtime events at the appropriate point in the block.

This allows:

- software synthesis;
- sample playback;
- internal audio events;
- MIDI events;
- MIDI clock;
- transport events

to originate from the same logical timeline.

The audio callback or interrupt provides the execution context.

It does not replace the scheduler as the owner of logical playback time.

## Audio Clock Domains

Native Teensy audio output and USB Audio may involve different hardware or host clock domains.

The following distinction is therefore important:

    BroTracker realtime clock
        |
        +---- scheduler
        |
        +---- audio engine
        |
        +---- MIDI timing
        |
        +---- native audio output

USB Audio introduces a host-side transport and audio clock domain:

    BroTracker audio
        |
        v
    USB Audio
        |
        v
    Host USB audio subsystem
        |
        v
    Host audio clock / DAC

The USB Audio path must therefore not be assumed to have identical timing characteristics to the native Teensy audio path.

## Audio Timeline and Clock Synchronization

The Teensy audio sample clock provides a stable reference for the audio processing timeline.

The scheduler may be advanced from the audio processing boundary as audio samples are processed. This establishes a deterministic relationship between processed audio samples and the BroTracker logical playback timeline.

This does not make the physical audio output latency part of the scheduler timeline.

            Audio sample processing
                    |
                    v
            Audio block boundary
                    |
            +-------+-------+
            |               |
            v               v
    process samples   advance logical
                        timeline
                            |
                            v
                        Scheduler
                            |
                        +------+------+
                        |             |
                        v             v
                    Audio          MIDI

The scheduler therefore represents logical playback time, while the physical audio output path may introduce additional latency after the audio samples have been generated.

Other realtime timing sources may operate in separate clock domains.

These may include:

- internal Teensy hardware timing;
- MIDI 1.0 Clock;
- future MIDI 2.0 timing;
- external synchronization sources.

Such sources must be synchronized to the BroTracker logical timeline rather than directly replacing the audio processing timeline.

MIDI timing must therefore be treated as a realtime synchronization domain rather than as a direct audio processing clock.

The architecture should allow MIDI 1.0 and future MIDI 2.0 implementations to share the same logical timing model while using different transport and timestamp mechanisms.

The exact implementation of internal hardware timers, interrupts, timestamping and MIDI timing remains subject to Teensy hardware verification.

## Latency and Jitter

USB Audio may introduce:

- transport latency;
- buffering latency;
- host-side audio buffering;
- scheduling jitter;
- host audio routing latency;
- resampling or clock-domain conversion where required.

Common constant latency may be harmless, but differential latency between internal and external audio can be an audible synchronization error.

A fixed additional delay may be acceptable for monitoring.

Variable latency, jitter or clock drift are more significant for realtime synchronization.

The BroTracker architecture must therefore avoid relying on the host USB Audio playback path for latency-critical realtime synchronization.

## Realtime Audio Benchmark

The first Teensy audio benchmark shall establish the realtime processing characteristics of the audio platform before implementing the complete BroTracker audio engine.

The benchmark is intended to measure the behaviour of the platform audio processing boundary and the minimal BroTracker timing path.

It is not intended to implement the audio engine.

The initial benchmark should measure:

- audio processing block duration;
- scheduler advancement overhead;
- minimum processing time;
- average processing time;
- maximum processing time;
- processing-time variation;
- available processing margin;
- processing overruns.

The benchmark should use a deterministic audio workload so that timing results primarily represent the processing path rather than unpredictable application behaviour.

The initial benchmark should not depend on:

- tracker pattern playback;
- software synthesis;
- sample streaming from SD;
- MIDI transport;
- USB Audio host routing;
- host-side audio processing.

These systems will be benchmarked separately when their corresponding realtime paths exist.

### Measurement Clock

The benchmark must use a measurement mechanism separate from the BroTracker scheduler timeline.

The scheduler represents logical playback time in audio samples.

The measurement mechanism measures real execution duration.

These are different concepts and must remain architecturally separate.

Conceptually:

    Audio Processing Boundary
            |
            +---- Scheduler
            |       |
            |       +---- logical sample timeline
            |
            +---- Measurement
                    |
                    +---- execution duration
                    +---- jitter
                    +---- processing margin

The measurement mechanism must not become the source of playback timing.

The exact Teensy measurement mechanism remains an implementation and hardware-testing decision.

### Processing Budget

For an audio block containing N samples at a sample rate of R samples per second, the available audio processing interval is:

    block duration = N / R seconds

The benchmark should compare measured processing time against this available interval.

The resulting processing margin should be recorded.

A realtime processing overrun occurs when the processing time exceeds the available interval.

The benchmark should report overruns explicitly rather than hiding them inside an average measurement.

### Timing Stability

Average processing time alone is insufficient to characterize realtime suitability.

The benchmark should therefore distinguish between:

- average execution time;
- worst observed execution time;
- execution-time variation;
- processing overruns.

A system with a predictable constant processing time is preferable to a system with a similar average but large unpredictable timing variation.

This distinction is particularly important for synchronization with external MIDI hardware.

### Synchronization Relevance

The benchmark does not initially measure end-to-end audio-to-MIDI latency.

Instead, it establishes whether the realtime audio processing path behaves predictably enough to support the common scheduler timeline.

Later measurements may compare:

    Scheduler event position
            |
            +---- audio output path
            |
            +---- MIDI output path

The physical paths may have different constant latencies.

A stable constant latency difference may be compensated at an appropriate output boundary.

Variable latency, jitter or clock drift cannot be reliably corrected using a single fixed compensation value and must therefore be minimized.

The common scheduler timeline must remain unchanged by such output compensation.

### Initial Benchmark Scope

The initial Teensy benchmark should remain deliberately small.

It should establish the timing baseline before adding:

- software synthesis;
- sample playback;
- mixing;
- SD streaming;
- MIDI transmission;
- USB Audio;
- host audio routing.

Each later subsystem can then be benchmarked against the established realtime processing budget.

Benchmark results should be used to guide audio block size, processing architecture and realtime resource budgeting rather than being treated as fixed architectural constants.

## MIDI and Audio Synchronization

BroTracker must maintain a single authoritative realtime timeline.

For events occurring at the same tracker position, the following should remain logically aligned:

- internal audio events;
- MIDI Note On/Off events;
- MIDI Clock events;
- transport events;
- other realtime synchronized events.

The physical transport may introduce different measured latencies, but the event scheduling model must remain common.

## Host UI and Audio

A host UI may run on a device such as an ArkOS handheld.

The UI may:

- display tracker state;
- send commands;
- control transport;
- configure audio options;
- select available host audio devices.

The UI must not become responsible for generating BroTracker realtime audio timing.

The realtime engine must continue operating if the UI is delayed, disconnected or restarted.

## ArkOS / Handheld Use

For a handheld host such as an R36-series device, the preferred realtime architecture is:

    Handheld
        |
       USB
        |
        v
    Teensy 4.1
        |
        +---- realtime audio
        |
        +---- MIDI
        |
        +---- synchronization

If a native Teensy DAC or audio codec is available, the physical audio output should preferably originate directly from the Teensy.

An alternative configuration may route USB Audio back through the handheld's Linux audio system to its internal DAC.

That configuration is considered a host monitoring path rather than the primary realtime audio path.

## Practical Experience

Experience with M8 Headless on handheld platforms indicates that routing Teensy-generated audio through the host audio subsystem while synchronizing external hardware through MIDI can introduce additional timing complexity.

The relevant path is:

    Teensy audio
        |
      USB
        |
      Host
        |
    audio buffers / routing
        |
    Host DAC

while MIDI timing may follow a separate path:

    Teensy
        |
      MIDI
        |
    external hardware

These paths may have different latency, buffering and clock behaviour.

This does not mean that USB Audio is inherently unsuitable.

It means that host-routed USB Audio must not be treated as equivalent to a direct Teensy audio output when evaluating realtime synchronization.

## Preferred Architecture

The preferred BroTracker architecture is:
'
    Teensy 4.1
        |
        +---- Scheduler
        |
        +---- Audio Engine
        |
        +---- MIDI Engine
        |
        +---- Native Audio Output
        |
        +---- USB MIDI
        |
        +---- optional USB Audio

The Teensy remains the authoritative realtime system.

USB Audio is an additional interface rather than the foundation of the realtime audio path.

## Future Possibilities

The architecture should allow BroTracker to operate as a USB audio device for:

- host monitoring;
- audio recording;
- DAW integration;
- audio capture;
- USB effects processing;
- future host-based workflows.

These uses must not compromise the deterministic realtime engine.

## Open Questions

The following remain to be verified before implementation:

1. Exact Teensy USB Audio capabilities and supported configurations.
2. USB Audio sample rate and format supported by the selected Teensy implementation.
3. USB Audio endpoint buffering and latency.
4. USB Audio feedback and clock-domain behaviour.
5. I2S and Audio Library DMA requirements.
6. DAC / codec options for native Teensy output.
7. DMA buffer placement and cache requirements.
8. Interaction between USB Audio and USB MIDI in the selected Teensy USB configuration.
9. Behaviour of ArkOS / Linux when BroTracker Audio is connected.
10. Whether host-side audio routing is required, optional or disabled by default.
11. Practical latency and jitter measurements for USB Audio versus native audio output.

## CPU Frequency

The audio engine assumes a stable CPU frequency during active realtime playback.

Any Teensy CPU overclocking or performance configuration must be established before realtime playback begins.

Dynamic CPU frequency changes during active audio processing are not part of the BroTracker realtime architecture.

Realtime overload must instead be handled through CPU budgeting, voice management, DSP quality policies or other deterministic software mechanisms.

Realtime playback timing must not depend on CPU frequency, whether the Teensy is running at the reference frequency or at a validated higher performance configuration.

### SD-Backed Sample Streaming

See the [production Sample streaming](#production-sd-streamed-sample-playback) and
[D0039](ARCHITECTURE_DECISIONS.md#d0039--sd-backed-sample-streaming) for the single
storage/realtime boundary. Production SD-backed Sample streaming is implemented
without PSRAM for Sample01, Sample04 and Sample05, with foreground refills and
bounded realtime consumption. See [production streaming](SD_SAMPLE_STREAMING.md)
for completed automated and Windows hardware/owner validation and remaining checks.
Implementation does not establish full hardware qualification: handheld validation,
other cards, fragmented files, extreme aggregate pitch and physical SD fault
behavior remain separate checks; Audio Shield validation is not a prerequisite
for the already implemented streaming path.

## Implemented MIDI output boundary

See [MIDI foundation](MIDI_FOUNDATION.md) for the inspected render/DMA/USB path,
nonblocking timer dispatch, ownership and transport-failure handling. Its
render-phase deadlines do not establish physical output phase. Audible-sync
measurement is pending; no output compensation or bridge diagnostic work is
included in this milestone.

Future MIDI transports share the [engine-facing scheduling direction](MIDI_FOUNDATION.md#approved-direction-shared-midi-scheduling-and-selectable-backends),
not the PCM output-backend selector. USB device MIDI alone is implemented; USB
host, UART/DIN and Ethernet backends are future work. Protocol/UMP capabilities
are separate from transport choice. Internal PCM master gain does not control
external MIDI volume. Backend faults must remain isolated from audio/timeline;
each route needs physical timing validation without assumed compensation.


## Temporary Synth-left recording diagnostic

The default production firmware remains dual mono: the existing Sample/Synth mix
feeds both left and right at the existing level. For a temporary comparison of
internal sine audio with external WASP audio, build/upload the explicit opt-in:

```sh
pio run -e teensy41_dev_synth_left -t upload
```

Its image is `.pio/build/teensy41_dev_synth_left/firmware.hex`. The environment
extends `teensy41_dev` and defines `BROTRACKER_DIAGNOSTIC_SYNTH_LEFT`; there is no
INI key, live toggle, general panning feature or host deployment change. The
owner must perform the firmware upload with playback stopped/BTX closed.
Disable by building/uploading the ordinary default image again:

```sh
pio run -e teensy41_dev -t upload
```

That restores `.pio/build/teensy41_dev/firmware.hex`. A BTX restart or INI edit
alone cannot enable or disable this firmware mode. Reconnect BTX normally after
upload; retain the existing output/backend selection and MIDI route.

In the opt-in image the shared production renderer/mixer emits the original full
mix on output0 (left), and the Sample contribution excluding instrument #04
(display ID 04, raw ID 3, currently `test3.wav`) on output1 (right).
Sine generation is advanced once; note offsets, envelopes and MIDI command
preparation are retained. Per-channel gain/mix saturation and the master ramp
remain at their existing left levels: no stereo summing or gain increase. Both
outputs use the same master-ramp positions without advancing the live ramp twice.
Other Sample instruments remain on both sides, including their transition tails.
Synth and #04 tails are excluded from the right even after instrument replacement.
The #04 exclusion follows raw instrument identity on every tracker channel, not
the WAV filename or PCM address, under the same existing compile-time switch.
The default image has no additional right-side scratch buffers or render work.

PT8211, Audio Shield and USB use that same shared pair. The USB endpoint already
carries stereo; existing Windows and Linux ALSA bridges preserve its channel order
without a new host feature or MIDI change. The diagnostic source uses two fixed
AudioMemory blocks and retains the existing allocation-failure fail-stop policy;
both blocks must be available before a block is rendered/transmitted.

For the owner's recording, mute Sample channels (and any unwanted Synth voices),
use matching Synth/MIDI note sequences, then allow release/crossfade tails to
settle. Connect the host output's left channel to recorder left and WASP analog
output to recorder right on the same recorder/clock. Do not sum stereo outputs,
boost gain or enable mono downmix; verify the physical host/recorder mapping.
Host right contains no Synth or #04 contribution in this mode but can still
contain other unmuted Sample instruments. No additional activation step is needed
for #04; uploading `teensy41_dev` restores stereo for both Synth and #04.
No MIDI routing, capture/analysis tooling or automatic pattern changes are added.
Keep the Linux capture-holdback selection fixed and record its value: it is part
of the complete internal-audio output path; Windows does not apply that reserve.

This is a preliminary comparison of **relative onset offset and variability
across the complete two output paths** (internal synthesis/USB/host analog versus
MIDI/WASP analog). It is **not isolated MIDI latency or jitter**. Focused host
checks compare default/diagnostic left PCM and command signatures, check silent
Synth-right output, preserve streamed Sample PCM/master gain and test crossfade
transitions plus production graph wiring. Firmware builds are separate from
physical output/recording validation. Later owner Windows Bridge/H4MIDI/WASP
acceptance at 82 ms and existing sine/MIDI and sample/MIDI recordings are documented
in [MIDI Foundation](MIDI_FOUNDATION.md#optional-fixed-sequenced-note-delay); no
quantified onset/jitter result or universal latency value is established.

## Accepted bridge functionality/compensation milestone (2026-11-08)

The owner accepts Windows USB bridge/H4MIDI/WASP compensation at 82 ms and current
dArkOS integration at 25 ms. Linux `[audio] capture_holdback_frames=0..128` remains
implemented with default 0; Windows parses/logs and ignores it for audio. Current
configuration-driven delay/holdback validation is complete to the tested scope:
sine/MIDI and Sample/MIDI recordings at 45 frames, plus sine alone without WASP
at 64 frames specifically to assess crackling. The owner perceived no clear
improvement at 64; waveform analysis found no convincing reduction in transient
candidates, not definitive audible-click counts. Keep 45 as the recommended opt-in
starting value. Occasional quiet crackles remain, most noticeable on sine, and are
accepted for the fallback platform, not universally crackle-free/latency-free audio.

Latest power topology: handheld USB-C OTG -> unpowered hub -> Teensy and H4MIDI;
H4MIDI's external adapter was NOT connected. It functioned powered through the hub
from the handheld and WASP played; its LEDs went out when the console powered off.
Wi-Fi dongle was disconnected. This corrects assumptions about these latest runs;
earlier separately powered H4MIDI observations remain historical. No power-current
capacity, electrical compliance or long-term stability is inferred.

Separately, the owner reports increased handheld analog-output hum when its
charging/power connector is connected to a PC by USB. An adapter reduces the hum
only partially. No electrical measurements or controlled grounding diagnosis were
performed; ground loop, USB supply defect or other cause is not proven. Keep this
separate from discrete bridge crackles and SD streaming underruns.

Configured 82/25 ms compensation is not measured end-to-end latency; external MIDI
playback acceptance does not establish unreported mute/OFF/transport behavior or
quantified timing. Residual crackles and optional latency optimization remain
future work. Windows queue target 1323 -> 882 frames (30 -> 20 ms) remains proposed,
unexecuted and not approved as the new default. SD initialization/blocking
robustness and CDC startup receive overflow remain open; successful recent tests
do not resolve their historical causes. The Instrument screen foundation now
implements direct Ctrl+Up / Select+D-pad Up entry and the transition policy in
[BTX Controls](BTX_CONTROLS.md#instrument-entry); owner validation remains pending.

### Production CDC link-only integration (2026-11-30)

Normal firmware now uses explicit CAP/ENTER/READY/LINK negotiation with its cached
valid boot identity. Stopped/settled entry never automatically stops playback or
saves dirty state. Realtime/refill servicing precedes bounded foreground link
work. One CDC owner preserves partial frame suffixes and frames existing command
replies/diagnostics; dedicated STOP uses the actual transport submission and
applied acknowledgement. Disconnect/lifecycle reset requires a fresh nonce and
never replays commands or automatically STARTs/CONTINUEs. Upload remains Unsupported; the separately advertised current-BTT download
now uses the existing stopped immutable export lease. No editor routing or
playback admission is enabled.
See [implementation status](FILE_FORMATS.md#proposed-bidirectional-bulk-snapshot-transfer-2026-11-29)
and `build/production-bulk-link/REPORT.md` for measured memory and verification
limits. Stopped protocol checks do not qualify loaded realtime behavior.

### Stopped retained-BTT binary download (2026-12-01)

The production CDC owner now delegates only object-1 download selector `current`
to the existing export/backing coordinator. Stopped/settled admission pins a frozen
identity/generation/length/CRC; the lease blocks playback changes, musical edits,
storage and lineage mutations, including legacy export controls. Independent STOP
and safe queries remain responsive between bounded source steps. Each source step
is <=512 bytes directly into an existing pump slot, with no extra file/window bank.
Synchronous SD calls can exceed the polling budget (138 us observed); retain a
filled slot across that yield. Acquisition reuses existing synchronous snapshot
preparation, whose dirty-source timing is not qualified by the clean-source run.
Success, cancellation and observed disconnect release only that operation's pin;
retained tune/session/destination are not replaced. I/O uncertainty retains the
existing recovery/quarantine owner. No reconnect replay, automatic START/CONTINUE,
upload/Save or BTX editor integration is added. See [exact request contract](FILE_FORMATS.md#implemented-stopped-current-btt-download-2026-12-01)
and `build/production-bulk-download/REPORT.md` for target memory and separated
host/physical evidence; loaded realtime/listening and physical ArkOS remain open.

Private snapshot acquisition shares the existing process-domain/slot/generation
namespace with boot/edit recovery. LOAD now yields after each positive occupied
name, at most 256 attempts; copying remains <=512 bytes per turn. Successful
exclusive creation alone grants ownership. Failed creates stay I/O, independently
of namespace-window exhaustion, slot capacity or a live writer. No directory
index is added. Under the accepted retention policy, a stopped foreground sweep
now removes positively identified obsolete generated files after session recovery:
one raw directory record per turn, with the input wrapper, one free registry slot
and the existing workspace. Keep current private BTT plus at most one selected
backup; release obsolete owners after handoff/pins rather than accumulating files
across LOADs, edits or boots. Named files/current session remain independent.
Status exposes pending/error/retained count; ambiguous I/O preserves evidence.
This SD cleanup does not remove superseded Teensy RAM pattern copies for BTX
ownership migration. Immutable pins, generation
checks, checked cleanup/quarantine and previous tune/Save destination survive
failed acquisition. Evidence and limits: `build/btt-load-snapshot-collision/REPORT.md`.
Retirement verification: `build/btt-private-file-retirement/REPORT.md`.
