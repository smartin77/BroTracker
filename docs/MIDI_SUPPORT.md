# MIDI Support Specification

## Status

Initial USB device note-output foundation implemented; see [MIDI foundation](MIDI_FOUNDATION.md) for the current scope, timing design and remaining physical alignment measurement. Other capabilities below remain planned.

## Purpose

This document defines the MIDI capabilities currently planned for BroTracker.

The implementation is intentionally conservative and focused on reliable sequencing rather than advanced MIDI processing.

## Supported Interfaces

BroTracker is designed to support MIDI through platform-specific interfaces.

The initial implementation prioritizes USB MIDI.

Direct physical DIN MIDI connections on the Teensy are planned but intentionally deferred.

The MIDI subsystem must remain independent of the physical transport. The
core consumes and produces transport-independent MIDI events, while
platform-specific MIDI backends are responsible for receiving and transmitting
them through the available hardware or operating-system interface.

### Future MIDI over Ethernet

Teensy 4.1 provides Ethernet capability, so Ethernet may become an additional
MIDI transport in a future BroTracker implementation.

No MIDI-over-network protocol or implementation is selected by this document.
The eventual choice must follow research and evaluation of applicable official
or established specifications and protocols. It must also be practical within
Teensy 4.1 CPU, memory, buffering, latency and realtime constraints.

Where practical, Ethernet MIDI should enter and leave BroTracker through the
same transport-independent MIDI boundary as USB, future DIN MIDI and host MIDI
backends. Tracker, scheduler and instrument logic must not become coupled to a
particular network transport. The exact protocol and implementation remain a
future architecture decision.

## MIDI OUT Priority

MIDI OUT is a primary BroTracker feature.

MIDI sequencing is not treated as a secondary or optional extension of the internal audio engine.

Internal audio events and MIDI OUT events should originate from the same realtime scheduling model.

The primary realtime performance goals are:

- low MIDI OUT latency;
- low MIDI jitter;
- deterministic event ordering;
- close timing alignment between internal audio and external MIDI devices.

The exact latency characteristics of each host platform or transport are implementation and measurement concerns.

MIDI timing must remain independent of the audio transport used by the host platform.

In particular, USB Audio and USB MIDI may pass through different buffering and clock domains when a host system is involved.

The Teensy realtime scheduler remains the authoritative timing source for both internal audio events and MIDI events.

## Initial Development Configuration

During initial hardware development, BroTracker will use USB connectivity.

The primary external MIDI routing hardware is the CME H4MIDI.

### M-VAVE FM-1 qualification

On dArkOS, the owner heard FM-1 play USB MIDI sent from the host command line
using direct ALSA raw MIDI output, with Wi-Fi active on the unpowered OTG hub.
The FM-1 receiver was in Omni mode. The reported ALSA kernel client is
`M-VAVE FM-1`, with bidirectional port `M-VAVE FM-1 MIDI 1` and raw card ID
`FM1`. Its USB identity is `4d4a:4155` and it enumerates at Full Speed.
A controlled dArkOS run also confirmed audible Teensy-to-FM-1 playback on
MIDI channel 12 through a native ALSA subscription on the unpowered OTG hub
with Wi-Fi removed. The source monitor recorded six Note On/Off pairs and
BTX reported no MIDI fault. The earlier completion stall did not recur.
Its cause and long-run stability remain open.

Windows enumerated native WinMM input and output endpoints named
`M-VAVE FM-1` and `BroTracker USB audio`. WinMM accepted a native route from
the BroTracker input to the FM-1 output. The FM-1 output driver accepted
direct Note On and Note Off messages. The owner confirmed audible native
Teensy-to-FM-1 routing on channel 12. See the [WinMM diagnostic](../tools/midi/qualify-fm1-winmm.py)
and [offline ALSA diagnostic](../tools/arkos/qualify-fm1.py).

### H4MIDI routing

H4MIDI is the current development routing hardware and should remain a supported
external routing alternative alongside future BroTracker routing options. This is
an interoperability direction, not a new built-in H4MIDI integration or implemented
BroTracker router. Keep the MIDI core independent of this hardware choice.
Platform-specific confirmations and open issues are recorded in the MIDI foundation:
[Windows tests](MIDI_FOUNDATION.md#user-confirmed-windows-shared-hub-tests-2026-10-31)
and the ArkOS [manual ALSA test](MIDI_FOUNDATION.md#user-confirmed-arkos-manual-midi-route-2026-11-02)
and later [MIDI Connect keeper test](MIDI_FOUNDATION.md#user-confirmed-arkos-midi-connect-keeper-test-2026-11-02).
The keeper test confirms offline BTX/PT8211 and H4MIDI/WASP playback. Separate
[dArkOS confirmations](MIDI_FOUNDATION.md#user-confirmed-darkos-offline-midi-connect-tests-2026-11-02)
cover the same offline topology and a successful repeat after reboot, with prompt
Wi-Fi reconnection after swapping out Teensy. These tests establish neither
simultaneous Teensy/H4MIDI/Wi-Fi operation, general handheld stability, automatic
keeper fault recovery nor the cause of earlier USB failures.

The confirmed route is Teensy USB device -> host MIDI router (Windows PC or ArkOS ALSA) ->
CME USB client port -> configured CME DIN OUT -> external synth. Two USB devices
do not route between themselves. The H4MIDI WC USB-A host port is a different
physical topology and does not automatically preserve BTX's Teensy CDC control.
See [routing prerequisites and measurement procedure](MIDI_FOUNDATION.md#actual-routing-prerequisites).
Direct physical DIN MIDI circuitry on Teensy remains deferred.

## Standalone MIDI Connect route recovery

Both keepers read the shared BTX `config/config.ini` at startup. Use
`[midi_connect]` with `destination=fm1` for M-VAVE FM-1, the current primary
test device. H4MIDI remains supported and is the built-in default when the
setting is absent. MIDI Connect is a temporary standalone component. Direct
BTX integration is planned, with architecture and UI to be designed later.

Standalone dArkOS MIDI Connect maintains one configured ALSA route from
Teensy to CME H4MIDI (default) or M-VAVE FM-1. See the [installed
configuration and verification procedure](../tools/arkos/README.md#selecting-the-midi-connect-destination).
The selection is fixed at startup and used throughout recovery. A destination
change requires restarting BTX and MIDI Connect.

Standalone [Windows MIDI Connect](../tools/windows/README.md#standalone-midi-connect)
uses the same destination contract and maintains an owned WinMM route. It uses
exact WinMM names and checks USB identity when available. It revalidates after
endpoint changes, PnP removal and WinMM MIDI input errors. The Windows route
ends with the keeper process. Windows BTX health is available in BTX itself.
WinMM route establishment leaves delivery unverified, and silent transport
stalls can remain invisible.

On dArkOS the keeper polls for endpoint and subscription changes, retries
missing routes with bounded backoff and revalidates routing after an observable
stall. It uses existing BTX health observations when fresh. A healthy
subscription remains in place. A silent transport stall with a present
subscription can be invisible to the host. The earlier FM-1 fault 8 and long-term
stability remain open. The qualification above covers the native ALSA path,
and the keeper's configurable routing is covered by autonomous regression tests.
In a dArkOS handheld trial, the owner confirmed audible FM-1 playback and
the same keeper restored the route after FM-1 and Teensy re-enumerated.
ALSA reused the numeric addresses in that trial. Changing ALSA addresses
is covered by the autonomous tests. A fresh H4MIDI physical regression
was deferred by the owner.

- Rediscover the source and selected destination by their configured endpoint
  names. Verify USB VID/PID where available. Treat numeric endpoint identifiers
  as temporary and resolve them again after re-enumeration. Require an
  unambiguous match before restoring a route.
- Revalidate endpoint identity and route state before restoring a missing or
  invalid route. Repeated recovery attempts must leave one valid route without
  creating duplicate connections or taking ownership of unrelated subscriptions.
  Release or replace only connections owned by MIDI Connect.
- Keep host route recovery independent of Teensy playback recovery. Restoring
  a route must never send playback commands, replay missed events, or clear a
  Teensy MIDI fault. Preserve the existing explicit Teensy recovery procedure,
  MIDI fault protection, and realtime audio and MIDI scheduling priorities.

## MIDI Input

MIDI input is supported through platform-specific MIDI backends.

The shared core should consume a common internal MIDI event representation rather than depending on a specific MIDI device or driver.

On Teensy, the initial MIDI input implementation will use the available USB MIDI path.

Host platforms may support additional MIDI input devices through their native or common MIDI APIs.

Specific host MIDI devices are not part of the core architecture.

## External Instrument State

BroTracker plans to support saving and restoring the state of external MIDI instruments.

This is intentionally designed as a general instrument capability rather than a SysEx-specific feature. Different hardware may provide different ways to capture and restore its state.

### Manufacturer SysEx

BroTracker plans to support both sending and receiving MIDI System Exclusive (SysEx) messages.

For many existing MIDI synthesizers, manufacturer-specific SysEx is the standard way to transfer patches or other device state.

For example, a Novation Bass Station II instrument module could store the SysEx patch data used by a Tune. When the Tune is later loaded with a compatible Bass Station II connected, BroTracker could send the stored patch back to the synthesizer before playback begins.

Device-specific SysEx behaviour should belong to the appropriate instrument or device module. The generic MIDI subsystem should transport SysEx data without containing manufacturer-specific knowledge about its contents.

### MIDI-CI Property Exchange

Modern MIDI devices may provide a more standardized way to discover capabilities and exchange device state through MIDI Capability Inquiry (MIDI-CI) and Property Exchange.

Where supported by the hardware, BroTracker may use MIDI-CI Property Exchange features such as Device State instead of manufacturer-specific SysEx handling.

This provides a future path for compatible devices without removing support for the large amount of existing MIDI hardware that relies on traditional SysEx.

The exact MIDI-CI and Property Exchange implementation will be designed later according to the official MIDI specifications and the capabilities of Teensy 4.1.

### State Restore and Playback

External instrument state should normally be restored when a Tune or instrument is loaded or initialized.

The intended workflow is:

1. Load the Tune and its instruments.
2. Identify the connected compatible MIDI device.
3. Restore the required External Instrument State where available.
4. Begin normal playback.
5. Control the instrument during playback using realtime MIDI messages such as notes, note states and CC messages.

Large SysEx or device-state transfers are therefore not intended to be part of the normal realtime playback path.

Future devices may have valid reasons to use SysEx, Property Exchange or other state-related messages during playback, but such behaviour should be implemented only when specifically required.

### Implementation Limits

SysEx messages and other device-state transfers can vary greatly in size.

Their buffering and transfer must respect Teensy 4.1 memory limits and must not interfere with BroTracker's realtime operation.

The exact buffering strategy, External Instrument State storage format, device-module API and automatic restore workflow remain future design decisions.

## Host MIDI

Windows, macOS and Linux host implementations may provide MIDI input and output through platform-specific backends.

The host MIDI implementation must translate platform-specific MIDI APIs into the common BroTracker MIDI event model.

The shared core must not depend on a specific operating-system MIDI API.

Android MIDI support may be added in a future platform implementation.

## DIN MIDI

Direct Teensy DIN MIDI IN/OUT hardware is planned for a future development stage.

It is intentionally not required for the initial realtime engine implementation.

The MIDI core and scheduler must nevertheless be designed so that a future DIN MIDI backend can be added without changing tracker or sequencing logic.

## Core Principles

BroTracker shall:

- receive MIDI events
- transmit MIDI events
- support external MIDI synchronization
- support internal MIDI sequencing
- provide deterministic real-time MIDI timing

## Scope

BroTracker is not intended to become a full-featured MIDI routing application.

Advanced functionality such as:

- event filtering
- event transformation
- channel remapping
- scripting
- MIDI merging
- complex routing graphs

is intentionally left to dedicated external software or hardware.

## Compatibility

BroTracker should interoperate with existing MIDI routing solutions whenever possible.

Examples include:

- MIDI-OX
- loopMIDI
- Pocket MIDI
- TXL MIDI Router
- CME H4MIDI

These are external interoperability examples, not built-in integrations. The
long-term H4MIDI compatibility direction above does not require a device-specific
implementation.

## Future Considerations

A simple internal MIDI Patchbay may be considered in a future revision.

The intention would be to provide straightforward routing between supported MIDI interfaces (for example USB and DIN) without implementing a full-featured MIDI router.

This remains a future design consideration and is not part of the current specification.

MIDI timing follows the common realtime scheduling model defined in [SCHEDULER.md](SCHEDULER.md).

Platform-specific MIDI transport characteristics, including latency and buffering, are implementation and measurement concerns and must not change the logical timing model.
The realtime timing model is defined in [SCHEDULER.md](SCHEDULER.md).

MIDI-specific behaviour is defined in [MIDI_SUPPORT.md](MIDI_SUPPORT.md).
