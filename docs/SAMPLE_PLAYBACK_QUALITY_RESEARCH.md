# Sample Playback Quality: Interpolation and Click Reduction

Status: Research proposal. No implementation or architecture decision.
Purpose: Support a later audit of BroTracker's sample playback engine.

## 1. Scope and priorities

Investigate two related but distinct aspects of sample playback:

1. Resampling quality during pitch changes.
2. Click reduction at playback and parameter transitions.

The baseline remains reliable eight-channel playback on Teensy 4.1
without PSRAM. Musical timing, streaming reliability and bounded realtime
cost take priority over additional processing.

This document does not establish the current implementation.
Audit the active code and existing transition handling before proposing changes.

## 2. Terminology

### Bit depth

Bit depth describes amplitude resolution.

Converting an 8-bit source to a 16-bit representation does not recover
information lost during its original quantization. It can provide useful
precision for interpolation, gain changes and mixing.

### Resampling and interpolation

Pitch changes make the playback position advance by a potentially
fractional number of source frames per output frame.

Let:

- Fs: source sample rate;
- Fo: output sample rate;
- p: pitch multiplier, where 1 is the original pitch;
- r = p * Fs / Fo: source frames consumed per output frame.

Playback position advances by r. Interpolation estimates the signal value
at fractional source positions.

### Oversampling

Oversampling normally means processing at a higher sample rate.

Do not confuse it with:

- source-position fractional precision;
- interpolation-table resolution;
- output bit depth;
- FIR filter length;
- the number of simultaneous voices.

A large historical "oversampling" number does not by itself establish
high resampling quality.

### Aliasing and imaging

Resampling can introduce unwanted spectral components.

Raising pitch can move source frequencies above the output Nyquist limit,
causing aliasing unless sufficiently attenuated before resampling.

Lowering pitch or increasing the sampling rate can expose spectral images
when reconstruction is inadequate.

Interpolation quality and antialias filtering are connected, but are not
interchangeable terms.

## 3. Interpolation candidates

| Method | Principle | Main tradeoff |
| --- | --- | --- |
| Nearest neighbour | Select a nearby source frame | Minimal work; strong reconstruction artifacts |
| Linear | Blend two adjacent source frames | Low cost; attenuates high frequencies and provides limited rejection |
| Cubic | Fit a curve using neighbouring frames | More work and context; response depends on the specific kernel |
| Windowed sinc / FIR | Approximate band-limited reconstruction | Better controlled response; greater CPU and buffer requirements |

"Cubic" is a family of methods, not one uniquely defined sound or quality level.

For linear interpolation:

    i = floor(position)
    f = position - i
    output = x[i] + f * (x[i + 1] - x[i])

Higher fractional precision makes position and coefficient quantization
finer. It does not turn a linear interpolator into a band-limited resampler.

For upward transposition, a fixed interpolation kernel is not automatically
an adequate antialias filter at every playback ratio.

With r source frames consumed per output frame, a suitable source-domain
low-pass cutoff must be below:

    min(0.5, 0.5 / r) cycles per source frame

A practical filter also needs transition bandwidth. This relationship is a
design constraint, not a complete filter specification.

Sources: [1], [2].

## 4. Why samples click

A sudden discontinuity creates broadband energy that may be heard as a click.

Typical causes include:

- starting playback at a nonzero amplitude;
- abruptly replacing a playing voice;
- cutting a note or reaching an abrupt sample end;
- jumping between offsets, slices or loop boundaries;
- stepping gain, pan or mute state;
- switching instruments while a voice is sounding;
- streaming starvation followed by abrupt recovery;
- invalid buffer data or incorrect published frame ranges.

A slope mismatch can also remain audible even when amplitudes match.

Distinguish these problems from clipping, source-recorded clicks,
USB discontinuities and analog output noise.

Interpolation alone does not remove a discontinuity introduced by an
event, bad loop boundary or missing stream data.

## 5. Click-reduction candidates

These are options for evaluation, not approved defaults.

### 5.1 Short gain ramps

Ramp a voice or parameter over a bounded number of output frames.

Candidate applications:

- voice start and release;
- mute/unmute;
- gain and pan changes;
- controlled shutdown.

A ramp begins at the scheduled event. It must not move that event to a
later row, tick or convenient waveform position.

An attack ramp changes the audible transient even when scheduling is exact.
A release ramp extends audible output beyond the release event.
Both effects require explicit policy.

Linear ramps are inexpensive. Smooth curves may reduce endpoint slope
changes but require comparison for cost and transient preservation.

Multiplicative smoothing needs special handling to reach exact silence.

Source: [3].

### 5.2 Bounded outgoing tails

Keep a short outgoing voice tail while the replacement voice starts at
its scheduled time.

This can preserve continuity more faithfully than simply discarding the
old voice, but requires:

- bounded additional voice state;
- access to outgoing source frames;
- a policy for repeated retriggers;
- headroom during overlap;
- lifetime protection for replaced sample resources.

Do not assume the previous stream buffer remains valid after retriggering.

### 5.3 Short continuity correction

An alternative to retaining the full outgoing voice is a temporary
correction applied to the new output:

    output[k] = new_signal[k] + correction * w[k]

Here w starts at 1 and reaches 0 after a bounded duration. The correction
can be chosen to reduce the transition's amplitude mismatch.

This is not equivalent to replaying the old waveform. It may add a short
low-frequency transient and does not inherently match the slope.

Treat it as an experimental candidate. Compare it with existing tails
and ramps before considering adoption.

### 5.4 Loop and slice boundary preparation

Useful preparation tools include:

- selecting compatible boundary amplitudes and slopes;
- optional zero-crossing adjustment;
- optional crossfades;
- DC-offset analysis.

Zero crossings can help but do not guarantee a seamless boundary,
especially for stereo signals.

Crossfades can alter waveform shape, phase and perceived level.
Their overlap and playback-position rules must preserve the intended
loop duration and rhythmic alignment.

Boundary adjustment should be an explicit editing operation.
Do not silently move musically positioned slices.

Source: [4].

### 5.5 Crossfade law

For an outgoing signal a and incoming signal b:

    output = wa * a + wb * b

A complementary linear fade has:

    wa + wb = 1

An equal-power fade has:

    wa^2 + wb^2 = 1

The appropriate law depends on signal correlation. Equal-power fades can
boost highly correlated material; linear fades can dip with uncorrelated
material. Neither is universally transparent.

### 5.6 Streaming starvation

Prevent underruns first through correct buffering, scheduling and metadata.

If starvation occurs, consider a bounded fade toward silence and a
controlled recovery when valid data becomes available.

Concealment must not:

- hide underrun counters;
- read invalid or stale frames;
- block the callback;
- silently redefine the musical timeline.

Whether source position advances during missing audio must follow an
explicit recovery policy. Do not change that policy as an incidental
part of click reduction.

## 6. Keep playback rules explicit

Define the behavior of each event independently:

| Event | Policy question |
| --- | --- |
| Note On | Is a short protective attack needed? |
| Retrigger | Replace immediately, retain a tail, or apply correction? |
| Note Off | Follow the instrument envelope or a safety release? |
| Explicit Cut | Must this remain a hard cut? |
| Mute | What happens to sounding audio and future events? |
| Stop | How does audio settle without delaying transport acknowledgement? |
| EOF | How is an abrupt ending handled? |
| Loop / slice jump | Is boundary preparation sufficient? |

Audio smoothing must not delay MIDI cleanup or change event ordering.

Protection should preserve intentional percussion attacks and deliberate
hard cuts where those semantics are required.

## 7. Teensy and streaming constraints

Any candidate implementation must provide:

- fixed, documented memory bounds;
- no filesystem access, allocation or blocking work in the audio callback;
- bounded work under simultaneous eight-channel transitions;
- correct ownership of active and outgoing sample resources;
- valid interpolation context at block, ring, EOF and future loop boundaries;
- generation-safe cancellation and stream publication;
- persistent ramp state across audio blocks;
- exact completion at the target, including silence;
- adequate arithmetic range and mixing headroom.

Cubic and FIR methods need more neighbouring frames than linear methods.
The streamer must provide valid context rather than treating ring
boundaries as signal boundaries.

Calculate ramp duration in output frames so it remains consistent across
source sample rates and pitches.

For reference at 44.1 kHz:

| Output frames | Approximate duration |
| --- | --- |
| 16 | 0.36 ms |
| 32 | 0.73 ms |
| 64 | 1.45 ms |
| 128 | 2.90 ms |

These are comparison points, not chosen defaults.

## 8. Suggested investigation sequence

1. Audit current interpolation, fractional position precision, ramps,
   transition tails and starvation behavior.
2. Establish baseline memory and worst-case callback measurements.
3. Classify audible artifacts before selecting a remedy.
4. Evaluate one focused improvement at a time.
5. Keep existing behavior as a comparison reference.
6. Record sound changes, CPU cost, memory cost and remaining limitations.

Do not introduce a general DSP framework merely to add one protective ramp.

## 9. Validation plan

Use synthetic test signals and authorized sample fixtures.

### Resampling tests

- sine waves and frequency sweeps;
- low-rate sources;
- downward and upward transposition;
- mixed playback ratios across eight channels;
- interpolation across ring boundaries;
- short samples, EOF and future loop boundaries.

Measure spectral artifacts and gain response. Do not judge aliasing only
from waveform smoothness.

### Transition tests

- start, retrigger and cut at different waveform phases;
- positive and negative DC-biased signals;
- abrupt EOF;
- rapid alternating gain, pan and mute changes;
- overlapping retriggers before a previous ramp finishes;
- stop/start and pause/continue;
- stale reads and controlled starvation/recovery;
- simultaneous transitions on all eight channels.

Measure continuity at the transition and ramp endpoints, residual tails,
peak level and scheduling accuracy. Inspect and listen to percussion
attacks to detect unwanted softening.

Separate deterministic offline output checks from physical listening
and audio capture.

For resource qualification, measure the complete relevant audio path.
A source callback benchmark alone is not total audio CPU usage.

## 10. Historical note: Impulse Tracker

The original IT 2.12 driver documentation describes its WAV Disk Writer
as using 16-bit interpolation, labelled "65536x 'oversampling'", alongside
32-bit mixing, volume ramping and sample-cut click reduction.

The later IT 2.14 changelog records a change from quadratic to cubic
spline interpolation.

The released WAV mixer source normalizes a fractional interpolation
position by 65536. This supports interpreting the advertised number as
fractional position resolution, not literal 65536-times output-rate
processing.

These findings concern specific historical drivers and versions.
Do not generalize them to every realtime playback mode.

The remembered "255x oversampling" feature has not been verified.

Sources: [5], [6], [7].

## 11. Sources

[1] Julius O. Smith III — Physical Audio Signal Processing:
Linear Interpolation as Resampling
https://www.dsprelated.com/freebooks/pasp/Linear_Interpolation_Resampling.html

[2] Julius O. Smith III — Physical Audio Signal Processing:
Windowed Sinc Interpolation
https://www.dsprelated.com/freebooks/pasp/Windowed_Sinc_Interpolation.html

[3] JUCE — SmoothedValue documentation
Practical parameter smoothing reference; not a proposal to add JUCE.
https://docs.juce.com/master/classjuce_1_1SmoothedValue.html

[4] Audacity — Making audio loops
Practical reference for loop-boundary editing and zero crossings.
https://support.audacityteam.org/music/working-with-audio-loops/making-audio-loops

[5] Impulse Tracker 2.12 — original DRIVERS.TXT, preserved archive
https://files.mpoli.fi/unpacked/software/dos/audio/it212.zip/drivers.txt

[6] Jeffrey Lim — original Impulse Tracker release changelog
https://github.com/jthlim/impulse-tracker/blob/main/ReleaseDocumentation/UPDATE.TXT

[7] Jeffrey Lim — original WAV mixer source
https://github.com/jthlim/impulse-tracker/blob/main/SoundDrivers/WAV.MIX

## 12. Open decisions

- Which artifacts exist in the current BroTracker implementation?
- Which transitions already have adequate protection?
- What resampling quality is sufficient for the baseline hardware?
- Which events must preserve hard-cut semantics?
- Can better boundary preparation avoid additional realtime processing?
- What is the measured cost of a candidate with eight active voices?
- Should higher-quality modes be optional or hardware-dependent?

Resolve these through code inspection, measurements and listening before
creating an architecture decision or implementation task.
