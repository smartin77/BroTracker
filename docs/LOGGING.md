# BTX host logging

Logging is BTX-owned ([D0058](ARCHITECTURE_DECISIONS.md#d0058---btx-logging-modes-and-startup-log-retention)).
No firmware logging, diagnostic formatting/frequency or audio-callback work changes.

## Configuration and recovery

Schema 1 retains its required `[btx]` fields and accepts optional settings:

```ini
[logging]
mode=debug
preserve_last=5
```

Built-ins are Basic/0; supported modes are `basic` and `debug`, retention 0..20.
Duplicate settings/sections, unknown keys, invalid modes/ranges reject the complete
file transactionally. Missing optional settings use built-ins. `--safe-config`
bypasses external config and uses Basic/0. Startup never creates/rewrites config.
The example opts into Debug/5. On explicit authorization, the Windows user file
was created (none previously existed) with schema 1, new-pattern length 32, Debug/5.

Windows window placement is a separate host-local preference, not a `config.ini`
setting or musical checkpoint. `windows-window.state` lives in the SDL per-user
preference directory. Basic logs record restored/default placement and the result
of its single normal-close write; movement does not cause per-event disk writes or
log traffic. See [Windows window placement](BTX_CONTROLS.md#windows-window-placement).

Runtime config is `config/config.ini` beside the installed executable on both
hosts, resolved from SDL_GetBasePath, never the shell working directory.
ArkOS/dArkOS: `/roms/ports/brotracker/config/config.ini`.
Windows delivery: `deploy/windows/config/config.ini` beside BroTrackerTerminal.exe.
Missing config uses built-ins; `config.ini.example` and the former per-user config
are never runtime fallbacks. Startup logs the absolute config path and load/error
status. Packages/installers preserve an existing config byte-for-byte.

Windows logs retain their SDL user-data directory, normally
`%APPDATA%\BroTracker\BroTracker Terminal\brotracker-terminal.log`.
ArkOS log remains `/tmp/brotracker-arkos.log`; this is not permanent evidence storage.
Listening evidence retains its existing SDL/XDG user-data location independently
of config (see the bridge guide); existing recordings are never moved or deleted.

## Modes and timestamps

Basic includes startup UTC/local time, application/build information, configuration
resolution/effective mode, connection/session transitions, applied transport changes,
errors/faults/rejections/recovery and clean shutdown. Routine CELL/POS/PERF payloads,
per-edit diagnostics, periodic Windows audio statistics and other protocol detail
are excluded. Bounded storage suppresses unchanged waiting/error/state observations;
meaningful changes/recovery remain visible.

Debug includes Basic and existing detailed diagnostics. A one-time startup summary
uses platform APIs for OS/version, architecture, CPU count and physical memory,
plus SDL versions/backends. Existing USB/device identities and Windows audio
formats/buffer capabilities remain Debug details. Unavailable fields are explicit;
no unrelated inventory or sensitive environment dump is taken. Host resources do
not identify Teensy CPU/RAM/PSRAM or firmware build. Build date/time identifies the
host compilation, not a firmware revision.

Events carry UTC, local time with signed timezone offset and steady `mono_ms`.
Shared serial detail retains SDL `host_ms` with its separate application origin.
Compare like clocks; these are host observations, not exact physical device/audio
timing. Logging stays outside realtime audio processing. Host file writes are
serialized across workers. Formatting is bounded; oversized messages are omitted
with a diagnostic, rather than silently appearing complete.

### Teensy wall-clock exchange

The current production path uses the exchange below. Binary USB v2 specifies
typed clock GET and SET operations for the production cutover. The same RTC,
clock quality and filesystem calendar rules apply. See
[the binary transport contract](USB_APPLICATION_PROTOCOL.md#transport-and-telemetry-fixtures).

Production firmware advertises `BTCLOCK1 CAP 1` on HELLO. BTX queries with
`BTCLOCK1 GET 1 <id>` and receives
`BTCLOCK1 STATE 1 <id> <connection> <utc-seconds> <quality>`.
Once the foreground transmit lane is available, it samples the OS clock
again and submits `BTCLOCK1 SET 1 <id> <connection> <utc-seconds> <quality> <offset-code>`.
All fields are unsigned decimal. Offset-code is the OS local UTC offset in
minutes plus 840, allowing offsets -14:00 through +14:00. UTC updates
accept dates from 2020 through 2099 inclusive.

Quality values are 0 unknown, 1 plausible retained RTC, 2 host-supplied
with unverified synchronization, and 3 host-supplied with observed OS
synchronization. Linux reads kernel time status using read-only adjtimex;
a failed query or unsynchronized state uses quality 2. Windows uses quality
2 because this client does not verify its time service. Neither RTC
plausibility nor the quality value is a guarantee of accuracy. Neither
terminal synchronizes the OS or reads the handheld hardware RTC.

An update consumes its matching GET within a five-second monotonic window.
HELLO changes the connection generation and disconnect drops the query.
The response is ACK with the same fields as STATE, or KEPT when quality 2
offers a clock after quality 3 was accepted during this boot. KEPT retains
UTC and still refreshes the valid terminal offset. ERROR reports correlation
and a malformed, invalid, stale or busy reason. Backward corrections of
acceptable quality are allowed. This is a guard for the current USB CDC
handshake and monotonic request IDs, with no authentication or multi-terminal
arbitration. Older peers simply omit or ignore this capability.

BTX probes after handshake/reconnect and checks wall-clock displacement
against monotonic elapsed time every two seconds once established. A
correction of at least two seconds, an offset change including DST, or a
quality change initiates an exchange. Firmware may defer updates while
Playing if SD refill headroom is insufficient. Clock I/O is foreground-only.
Neither the RTC nor host calendar time participates in playback scheduling,
transport deadlines or waveform budgets.

## Startup retention

Debug with N>0 rotates once before opening current: `brotracker-terminal(1).log`
(or ArkOS `brotracker-arkos(1).log`) is newest, then `(2)` through `(N)`. Only this
logger's exact numbered names 1..20 are touched, never unrelated captures. Basic
or zero retention retains prior overwrite behavior. No current log means no shift
of existing archives within the configured limit. `BROTRACKER_APPEND_LOG=1` appends, skips rotation and logs the
decision in either mode. There is no runtime rotation or compression.

Preflight rejects nonregular archive entries. Rotation removes the oldest retained
archive, prunes exact-name archives beyond the limit, then renames descending:
(N-1) to (N), through (1) to (2), and current to (1). All renames stay in the same
directory; no copying is used. Windows filename tunneling can inherit the deleted
destination creation time even during a rename. Capture source timestamps on an
open handle before each move and restore those exact original values afterward;
this counters tunneling, not copying or artificial timestamp generation. Opening a new current log
is allowed only after successful rotation. Windows fixture tests verify unchanged
creation/access/last-write timestamps and file identity for moved current and archives.
Rotation failure uses append fallback and an actionable diagnostic, preserving an
unarchived current. Earlier archive moves/removals may already have completed;
rotation is not an atomic multi-file transaction and does not roll them back.
If restoring metadata fails after current has already moved, retain that archive
and use stderr instead of opening a new current on a failed rotation. If opening also fails, startup
continues with stderr and a Windows debugger notice. Archive validated evidence
separately before Basic/zero runs; numbered retention is not permanent archival.

## Validation status

Portable tests cover schema compatibility/defaults, full rollback/safe bypass,
filtering, repeated observations/recovery, UTC/timezone offsets, rotation order and
limits, unrelated-file preservation, append and failure fallback. Windows package
build/tests are required; manual Windows output/rotation checks and ArkOS build and
runtime validation remain pending. No postponed hardware scenario is run here.

1. Compare Basic and Debug logs, including rejected operations and clean shutdown.
2. With Debug/5, launch repeatedly and verify newest-first archives and unrelated
   file preservation; confirm an invalid archive/permissions condition preserves
   current with a diagnostic.
3. Verify append skips rotation and `--safe-config` selects Basic/0 without rewriting
   config. Archive evidence before testing overwrite behavior.


## Editing setting compatibility

Schema 1 also accepts optional `[editing] note_step_direction=normal|reversed`.
The built-in/`--safe-config` default is normal. This changes only Note-field input
stepping (including held repeats), not logging, logical actions, instruments or
OFF timing toggles. It is validated transactionally with `[btx]` and `[logging]`;
invalid editing settings reject the complete file. See D0018 and the bring-up
controls. Normal startup never rewrites configuration.

## Opt-in Linux bridge listening evidence

`[diagnostics] bridge_audible_test=no` is disabled by default. Lowercase
`yes/on/true/1` enable; `no/off/false/0` disable; invalid values warn and disable
this field. Windows recognizes the shared setting but does not record. Normal
Ports launch uses the persistent SDL user-data diagnostics directory, with a
separate log/manifest per confirmed playback segment. Observer overhead, bounds,
Pause/Continue semantics and retrieval are documented in the
[bridge guide](../tools/alsa_bridge/README.md#manual-listening-correlation-normal-ports-launch).
No automatic playback or analysis at exit; this is not an audible-onset timestamp.


## Development interaction trace

The existing `[logging] mode=debug` also enables host interaction tracing in the
same log. Basic mode retains its filtering and format: held-input tracking,
state serialization and trace formatting are disabled. No firmware feature,
additional protocol request or diagnostic polling is enabled by tracing.

Each Debug line carries the existing UTC/local/monotonic timestamps plus
`trace_seq` and `cause`. Sequence IDs are process-scoped, not persistent request
receipts. An SDL event owns a cause; nested `Trace request` begin/parameters/end
records link their parent. A request accepted by BTX is not proof of device
completion. Automatic work has no input parent and is identified as automatic.

Windows and ArkOS record keyboard down/up (scancode, key, repeat, fresh press,
modifiers), controller/raw joystick down/up, mouse button down/up and click
position before modal/readiness filtering. Held sets make overlapping presses
visible. Focus loss resets all trace-held inputs; device removal clears that
device and logs the reset. This does not change application release barriers.
Raw SDL controller and joystick streams are identified separately; normalized
modal events are not logged again as raw input. Wheel/text/hat events are also
recorded. Pointer/axis noise is omitted unless dispatch changes state or issues
an action, when its triggering coordinates/value are recorded.

`Trace input` records the active screen/focus/modal state and final dispatch
route. `Trace input filter` explains modal release, duplicate-down, double-click
and focus barriers. `Trace state` emits change-only snapshots, including browser
directory/selection, accepted Name and text draft/caret, instrument assignment,
transport/storage admission flags, document revision and save/load result.
Long snapshots are split into numbered parts with a shared change ID. Tick
changes carry an automatic-result cause; identical frames are not emitted.
Text and paths are development evidence. Control characters are escaped so an
input cannot create a fake log line.

Application request traces include relevant browser, save/load, audition,
instrument, transport and editor parameters, boolean admission and rejection
flags. Existing wire payload logs are retained once, including responses that
previously returned before logging. Debug preserves repeated responses so a Busy
flood is countable. TX metadata distinguishes queued-to-adapter, partial/pending,
adapter-completed and failed writes; `TX complete` retains the actual payload.
Adapter completion means transport acceptance, not device execution. Bulk BIND,
COMMIT and RESULT/VERIFIED metadata uses operation IDs and integrity facts without
logging binary data blocks or duplicating text response payloads.

### Interpretation and remaining coverage limits

- Exact response correlation uses existing wire request/operation IDs. A
  `family_request` link is the latest admitted request in that family, explicitly
  advisory; automatic follow-up requests may share it. There is no new wire ID.
- Void UI actions report observable change or no change; cached error/status and
  admission flags are evidence, not a fabricated per-branch rejection reason.
  Some modal handlers combine handled and filtered outcomes; the raw event,
  explicit filter record, child request and state transition resolve the route.
- Automatic held-key repeats retain their editor request but may have no original
  input parent. Raw held state and timestamps connect them. Hat values are logged
  as events rather than added to the button-held set.
- Existing timeout/completion reasons remain in protocol/workflow and change-only
  state logs; tracing adds no device-side observability. Binary framing/data
  packets are summarized, not payload-dumped, and OS acceptance cannot prove
  physical USB delivery, sound or a physical key transition not delivered by SDL.
- Existing bounded formatting still applies (2048-byte formatted record,
  1024-byte request detail); overlong details are marked truncated and oversized
  general records produce the existing omission diagnostic. This is diagnostic
  evidence, not lossless recording under process termination or disk failure.

Automated tests cover overlapping keys/modifiers, repeats/releases, scoped device
removal, focus loss, modal raw-event uniqueness, unchanged-state suppression,
noise omission, parent IDs, control-character escaping and Basic-mode bypass.
Live device/UI acceptance is separate; tests do not start playback.


## Checkpoint and recovery failure follow-up

Teensy may emit `BTSTORE1 CHECKPOINT 1 <blocker>` on a checkpoint-blocker change,
using the existing reply queue without host polling. Reasons include paused,
playing, instrument-visit/operation, sample-browser, audition, SD unavailable,
storage ownership/recovery and existing core/MIDI readiness reasons.
`ready-or-idle` clears the blocked diagnostic; it is not a persistence receipt.
Ordinary `session-auto ok` remains the completion report. Temporarily blocked
checkpoints stay pending and repeated Busy outcomes are not emitted every turn.
Dirty/in-flight visits keep rollback ownership across disconnect; only untouched
or fully restored visits can retire and unpin automatically.

Debug `Recovery attempt` records identify connection attempts, startup versus
retained reconnect, read-only BTT discovery/readback attempts, elapsed/deadline
facts and abandonment without mutation replay. Existing request/wire IDs and
result/state records complete the correlation; a connection is not document
restoration. Explicit framed STOP can use the existing priority control lane
while another TEXT write remains owned. The queued-control record is not an ACK.

Host serial service yields after a 4ms burst budget (checked between passes) and
uses a 256-byte RX quantum. Existing OS I/O/log flushing and an individual service
step can overrun that budget; this is cooperative scheduling, not a hard realtime
guarantee. Window close uses one 5000ms overall deadline from the exit request,
including pending direct writes and every close stage. It preserves partial/
uncertain ownership and reports not-saved/uncertain on expiry. Deadline checking
precedes polling/readback, so late acknowledgements cannot relabel an expired
close as saved. Other command and transfer timeouts are unchanged.
Normal acknowledged STOP/readiness/session saving may finish earlier. Deadline
expiry never means a transmitted mutation was undone or safe to replay.


## Post-STOP command ownership

The production framed dispatcher owns one complete, NUL-terminated command until
reply capacity permits exactly one dispatch. `BTBULK1 COMMAND 1 <transition>
<length> <raw-CRC32>` reports admission, one-time deferral, dispatch or explicit
rejection/cancellation through the existing reply queue (best effort, never an
admission dependency). The command slot costs 640 bytes; there is no heap/backlog.
STOP remains independent and explicitly cancels a deferred START/CONTINUE/PAUSE
before execution. A full slot rejects the new unadmitted request. If even the
bounded rejection cannot be owned, the link becomes lost/uncertain rather than
silently dropping an accepted command or replaying a mutation.

Read-only MIDI GET rejection retains its ID in the existing ERROR response with
Busy condition 3. Host verification retries GET after 250ms within its existing
6000ms budget, discards late/wrong IDs and requires a fresh valid STATE before
restart. Debug MIDI verification records correlation, guard state and retry/ignore
decisions. Cached effective delay is never fresh confirmation.
`BTTEST1 STATUSREJECTED 1 <reason>` settles only a completed pending STATUS.
`BTTEST1 REJECTED 1 <START|CONTINUE|PAUSE> <reason>` settles only the matching
explicitly unexecuted transport request, without reporting an ACK or retrying it.
Legacy generic errors may settle a pending read-only STATUS but do not settle
unrelated mutations or relabel valid playback as disconnected. Qualified pattern
faults still invalidate playback telemetry. Timeouts and physical loss retain
normal disconnect/uncertainty handling.
