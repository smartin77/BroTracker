# Windows MIDI Connect physical verification

Coordinate cable changes and listening with the owner. The owner operates BTX
and the receiver. Use a user-supplied looping Pattern with spaced short notes
and clear Note Offs. Record the setup, Windows version, executable SHA-256,
timestamped MIDI Connect log, BTX MIDI health and the owner's listening results.

1. With BTX stopped, connect Teensy and H4MIDI to the Windows USB host. Connect
   the intended CME DIN OUT to the external synth. Verify CME USB port 1 feeds
   that DIN OUT and the receiver listens on the test Pattern's channel.
2. Run `BroTrackerMidiConnect.exe --list`. Record the Teensy input
   `BroTracker USB audio` (`16c0:048a`) and first H4MIDI output `H4MIDI-WC`
   (`7104:2100`). Leave the shared `config.ini` destination absent or select `h4midi`. Start MIDI
   Connect and record discovery and native route establishment. Start BTX and
   play the Pattern. Confirm audible onsets and releases.
3. Stop playback in BTX. Unplug the H4MIDI USB device cable and wait for MIDI
   Connect to report loss. Reconnect it and record matching names and USB IDs
   alongside the old and new WinMM ID values. If IDs are reused, record reuse.
   Confirm that the same process restores a single route. Start playback
   explicitly and confirm audible onsets and releases again.
4. Repeat the loss and rediscovery check with the Teensy USB cable. Wait for
   BTX to reconnect. If BTX shows a MIDI fault, use its existing explicit
   STOP and cleanup procedure before starting again. Record fault and
   cleanup observations separately from WinMM route status.
5. Stop playback, then press Ctrl+C in the MIDI Connect console. Record the
   owned-resource release message and successful exit. Relaunch the same
   destination, confirm the route can be opened again and stop it cleanly.
6. Exit BTX and MIDI Connect, set `destination=fm1`, connect FM-1 and repeat
   the discovery, listening, reconnect and shutdown checks. Use its qualified
   WinMM name `M-VAVE FM-1` and USB identity `4d4a:4155`. Verify a receiver
   channel matching the Pattern or use Omni. If practical, repeat with a
   second MIDI channel to exercise transparent forwarding.

Mark discovery, native connection, transport failures and audible delivery
separately. Record any disconnect or driver hang that prevents a check.
A successful start and recovery do not establish long-duration USB stability
or resolve the historical Teensy MIDI completion fault 8.
