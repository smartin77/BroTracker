# BTX working session and reconnect continuity

Teensy owns the engine and SD workspace. Unexpected BTX termination or CDC loss
does not enqueue STOP, reset MIDI ownership, or prevent the main loop from draining
accepted audio-owner notifications. Audio and connected hardware service continue
while Teensy remains powered. Physical USB removal can independently disrupt USB
MIDI/audio endpoints; CDC continuity is not a guarantee of external delivery.

The approved future [Session lifecycle policy](ARCHITECTURE_DECISIONS.md#d0069---session-validity-and-lifecycle)
governs activation, validity across explicit saves, and startup fallback.
USB continuity and ownership verification remain separate from Session validity.
Production uses the [binary USB 2.1 contract](USB_APPLICATION_PROTOCOL.md)
for contextual checkpoints and same-boot RELEASE/CLAIM. A fresh BTX process
verifies the checkpoint and runtime context before claiming ownership. Normal
close settles the Instrument visit under [D0068](ARCHITECTURE_DECISIONS.md#d0068---confirmed-consistency-takes-precedence-over-transient-recovery)
before checkpointing. Dated CDC text exchanges below describe earlier stages.

## Current two-session/direct-Save review corrections (2026-12-21)

The approved two-path implementation uses `/BroTracker/current.btsession` and
`/BroTracker/previous.btsession`, with complete BTX RAM snapshots and independent,
stopped-only direct named Tune/Pattern Save. No working BTT/candidate copy is made.
This supersedes historical storage transactions later in this document; broader
portable UI and playback-preparation goals remain target architecture.

Save As alone advances the host named-file destination, not the device session.
An independent successful checkpoint persists that destination in BTSC and updates
live device `CONTEXT` at commit and after checked session-reader reopening. Fresh
BTX reconnect in the same boot validates/adopts the complete body and the same
path through existing context/map/readback checks. It does not reload the named
Tune or write a duplicate checkpoint. Failed/uncertain operations retain existing
ownership/recovery protections and do not imply rollback.

Normal close has one **5000 ms overall deadline from the exit request**, including
already pending direct writes, STOP, readiness, restoration and session completion.
Confirmed success may finish sooner. Expiry is checked before I/O polling/readback;
late replies cannot turn an expired close into a saved result. Expiry reports
not-saved/uncertain without replaying or claiming to undo transmitted writes.
Other command/transfer timeouts remain unchanged. This is cooperative host service,
not a hard realtime bound on an individual OS/logging call.

### BTT version during recovery

The BTSC envelope is unchanged. Production checkpoints and playable Tune
recovery use fixed 32-row BTT v2. A retained BTSC session carrying BTT v1
remains available as data with playback blocked. Reconnect preserves the
saved bytes and performs no conversion. New Tune starts a v2 payload. Use the separate
[offline migration tool](BTT_MIGRATION.md) for named Tune files. Keep retained
session and draft files as recovery copies.

### Retained Tune Instrument visits

Instrument rollback ownership lasts for one visit. BTX sends a process
identity independently of its visit number, and Teensy retains the original
bindings until Keep or automatic rollback. On connection loss, Teensy closes
pending preparation and restores touched bindings using their pinned sources.
A new visit can start after rollback completes. No STOP, restart, or Tune Load
is needed for that rollback.

BTX stages WAV replacements until Keep. If the Keep reply is lost, the
surviving BTX process verifies the retained Tune on the same boot before
committing or discarding the staged candidate. A different boot or an
unverified result leaves saving blocked by the existing reconciliation guard.
Normal close waits for visit settlement before checkpointing.

## Corrected product ownership and lifecycle

The approved 2026-11-29 architecture puts the complete in-memory working tune,
editing, order-list planning and session composition in BTX. It supersedes the
previous full Teensy editor/session-model requirement. Teensy owns realtime
playback and checked storage; exactly one current session and BTT files remain on
Teensy SD. A different terminal must recover checkpointed music and portable UI
without previous-terminal files. BTT contains music only; undo persistence is
deferred. Host cache is not durable and unsent/uncheckpointed edits are unsaved.

See the authoritative [ownership contract and open design details](FILE_FORMATS.md#teensy-sd-current-session-ownership-contract-2026-11-28).
Prefetch/deadlines, safe exhaustion/disconnect behavior, reconnect reconciliation,
bounded instrument preparation and complete snapshot upload remain undecided.
No automatic START/CONTINUE or host-cache overwrite is permitted on reconnect.
Playback priority and stopped Load/Save safeguards remain required.

The remainder records current implementation and existing safeguards, not the
future full editor ownership model. Keep session/recovery files and boot/autosave
guards until validated replacement commits. Current live readbacks do not imply
that future bounded playback state contains a complete BTX working tune.

On device restart, boot restores the validated SD session stopped; a fresh terminal
reads live state and compatible saved view. Switching terminals on a powered device
must discover its current RAM state without STOP/load/replay. A surviving host keeps
its UI and retained draft under the existing readback/recovery hold. IDLE alone is
not permission to replace conflicting work. Missing/corrupt/unsupported SD sessions,
readback failures and optional UI incompatibility have distinct handling; optional
presentation cannot block musical recovery. No automatic START/CONTINUE.

Saved logical screen, cursor, focus, selection, scroll and waveform zoom must adapt
to terminal capabilities and geometry. Unsupported screens fall back safely and
coordinates clamp without changing music or executing stale actions. These broader
fields and exchange are still missing; current saved view is four bytes only.
Waveform caches remain disposable, keyed by confirmed device durable lineage;
cache cleanup cannot delete recoverable work on uncertain identity.

## Current session and explicit files (implemented, incomplete payload)

The legacy-pattern path still writes temporary BTM in `/BroTracker/current.btsession`;
complete accepted BTT checkpoints use [BTSC v1](FILE_FORMATS.md#complete-accepted-btt-sd-session-btsc-version-1).
BTSC retains exact complete bytes, original Save destination and current view/mute/
lineage. Boot keeps music even when FX/resources block playback, and stays stopped.
It does not depend on a previous terminal or replay a cached host session.

The temporary BTM encoding writes
one working pattern and its BPM; on restore, published pattern and tempo are
reconstructed from that working record. Unpublished edits delivered through
working preview are therefore recoverable, but the earlier published baseline is
not stored separately by the current writer. Older BTWS sessions remain readable
and can contain separate published/working records and tempos. See
`src/bringup/working_session.h` (`WorkingSessionStore::Save`, `DecodeWorkingSession`
BTM branch versus the older BTWS branch).
The current BTM format also retains Instrument definitions, view and acknowledged
channel mute. Gains, master volume, transport position,
voice phase, host-only edits, routing, Sample PCM and external instrument state
are outside this bounded format. See
[file formats](FILE_FORMATS.md#working-session-separate-from-tunesprojects).

Normal BTX launch reads the actual device baseline and working/pending readbacks.
A valid session takes precedence over the configured development fallback.
Startup and reconnect do not start playback.
An initial/reconnect baseline readback that times out or is rejected gets at most
two read-only retries, separated by one second (three attempts per connection).
Each request uses a new transfer identity. Failed verification remains visible;
available host work is retained and STOP remains available. This does not retry
an uncertain file load/publication or automatically overwrite a different baseline.
The device reads its latest validated session at boot and remains stopped. Missing
sessions leave the boot fixture available; corrupt/unrecoverable sessions are
reported explicitly, without overwriting the file or pretending recovery succeeded.
A valid previous copy can be read with a `backup-retained` warning. Interrupted
replacement files are retained for manual recovery and block subsequent writes.

Ordinary Pattern edits are sent through automatic working preview. Open Pattern
Load/Save with Ctrl+Left or Select+D-pad Left. Entry uses the confirmed-IDLE shortcut, or waits for acknowledged STOP,
then readiness/edit synchronization and a successful session SAVE before activation. Load validates the selected file before replacement and returns
stopped. Save writes the last successfully loaded Pattern source when one is
known. Rejected loads retain current work. See
[Pattern Load/Save controls](BTX_CONTROLS.md#pattern-loadsave).

## Storage and audio priority

Device absence/CDC failure, failed RAM readback, and SD/session failure are separate
conditions. An empty or unverified editor does not prove firmware has no pattern;
an unavailable exit save does not prove an SD error or that no saved session exists.
The current firmware initializes SD and attempts session restoration at boot only.
It does not remount/reload SD automatically after a transient failure; such recovery
must account for retained RAM work, prepared audio bindings and safe storage access.
Software cannot confirm persistence or repair physical USB/power/SD faults merely
because communication resumes.

On ArkOS the normal launcher may supervise the independent ALSA bridge even when
BTX selects PT8211. Bridge discovery/retry is not serial/session recovery, and a
missing capture endpoint is not proof SD or the firmware pattern is unavailable.
Standalone MIDI Connect routes the named Teensy source to the configured
H4MIDI or FM-1 destination through native ALSA on dArkOS or WinMM on Windows.
MIDI health and route recovery remain
separate from internal audio and device/session verification. Do not start a second
serial owner to recover MIDI while BTX owns the device.

The existing SD backend performs synchronous writes/sync/verification/rename, whose
card latency has no realtime upper bound. It therefore performs **no persistence
I/O while Playing**. Fixed main-owned working/pending metadata retains the newest
accepted pattern in RAM. Legacy working-session persistence can save at settled
Pause/Stop after queued controls and audio acknowledgments drain; a paused pending
preview can be saved as working intent without applying it early or continuing
playback. This does not apply to a complete retained BTT Tune: its automatic
checkpoint remains pending at Pause and waits for stopped, settled admission,
including storage, publication/preview/MIDI, ownership and recovery guards.
STOP alone does not establish persistence; checked checkpoint success is required.
In the newer `BTT_RAM_SESSION` profile BTX coalesces complete RAM checkpoints
after one second of quiet musical/mute changes under stopped/settled guards;
device-projection autosaves are disabled. Failed I/O is latched, not tightly retried.
No filesystem work runs in an ISR and no SD I/O runs under interrupt exclusion.

Sudden power loss before persistence can lose RAM-only changes.

Normal Exit stops active or paused playback, waits for confirmed STOP and storage
readiness, synchronizes the latest edits, then waits for session SAVE
acknowledgement. An unconfirmed exit does not establish persistence. Host-only
edits lost in a crash are not recoverable. See
[Exit and recovery controls](BTX_CONTROLS.md#recovery-warnings-and-listening-volume).

## Reconnect protection

Production `BTDEVICE1` facts now obtain the boot nonce through bounded foreground
startup servicing, below realtime/refill work. Pending/unavailable identity means
unknown, not a fresh boot or permission to replay work. Queries only read cached
facts. Once valid, the nonce survives CDC reconnect and changes on a new application
boot; 2026-11-30 automated physical protocol checks verified both transitions.
See [identity behavior and limits](TEENSY_AUDIO_ARCHITECTURE.md#read-only-device-and-application-boot-facts)
and `build/production-boot-identity/REPORT.md`. Identity does not establish saved
music, playback continuity or automatic START/CONTINUE authority.

A surviving BTX retains its draft/baseline before disconnected Sync could clear it.
After complete baseline and working/pending readbacks, matching contents release
the hold without writing. The editor cursor is retained, including field/header
selection, and clamped to valid visible rows/channels when installing a context.

A playing edit can exist in BTX and device RAM while SD still contains an older
working pattern. Power loss then restores the older disk session, stopped. When
its published pattern/tempo matches the retained baseline, its working namespace
has restored zero revision IDs, and authoritative transport is IDLE, BTX makes
one automatic working-preview recovery attempt. It sends the retained draft as
working data and restores the retained verified working tempo where supported.
A full transfer requires complete checksum readback before editing and START/
CONTINUE unlock. The published baseline stays separate and the recovered edit
remains unpublished. Recovery does not send a publication, file load or START.
This recovers available host RAM; it does not claim the edit survived on SD before
power loss. Normal stopped firmware persistence may subsequently save it.

Running/paused devices, advanced working revisions, differing published baselines
or dimensions, missing capabilities, rejected transfers and incomplete/failed
readbacks do not authorize a blind overwrite. BTX retains available work and
shows the recovery hold/failure. STOP remains available; a rejected/uncertain
recovery is not automatically retransmitted in a loop. A fresh connection can
perform new authoritative discovery. Revision counters alone are not boot UUIDs;
the matching baseline, verified working data and stopped-state checks are also
required. A newer working revision on a powered device is never overwritten
automatically with the retained host draft.

For an unresolved hold, open recovery from Pattern with Ctrl+Left or Select+D-pad
Left. Choose **Recover retained host work** and confirm with Enter/A again.
Escape/Backspace or B cancels. When the device is stopped or in a supported
Paused state and the required readbacks are verified, confirmation can explicitly
replace the device's RAM baseline and working copy with the retained work.
If a previous replacement has an uncertain outcome, the action retries readback
only. Recovery does not request a session save, resume playback or start it.
Fresh BTX adopts actual device state. Matching cells cannot establish playback
phase or continuity.

## Validation scope

Automated coverage is in the storage, startup/storage, host preview/publication,
shared controls and Windows/ArkOS input suites. It covers validated replacement,
missing/corrupt/interrupted files, retained unpublished content, normal startup
with a valid session, powered running reconnect without writes, and exit/save
coordination. The observations below include previous implementations. Their
exit behavior, shortcut bindings and startup observations apply to the builds
tested at the time.

## Normal-session-launch recovery gate correction (2026-10-29)

A subsequent physical failure was captured in the running deployed Windows BTX
before restart or session changes. Process path, package/build SHA256 and in-memory
PE/COFF headers matched the package from the prior fix (SHA256 prefix CC2CA3E1).
The startup log's compile date belongs to an unchanged translation unit and is not
sufficient whole-executable identity. The captured working draft was reconstructed
from verified readback and edit transactions and matched its logged checksum.

The device returned stopped at row/tick zero and acknowledged Enter/STOP, but
Space sent no START. BTX logged that automatic recovery had begun, yet sent no
working-preview transfer. A normal configured session launch uses
`initial_sync_ready_`; disconnect clears it. Recovery was still gated by
`StartupPatternReady()`, creating a circular wait: no transfer until ready, no
ready until transfer/readback. The prior physical test explicitly used F3 first,
which selected a different readiness path and masked this case.

Only an already-authorized automatic working recovery may now pass the preview
sending/start-transfer readiness gates. User START remains blocked until full
working readback and normal editor synchronization finish. No START, Publish,
fixture LOAD, draft-file save or relaxed device-authority check is added. STOP can
be acknowledged during the hold but does not substitute for verified recovery.

The exact regression starts BTX with configured test selection but never requests
F3. It resumes a saved unpublished working pattern, starts and advances playback,
edits back to the published content, simulates power loss restoring the older
working session, and verifies automatic recovery. Both preview-capability paths
check stopped transport at sample zero, retained cursor, unlocked editing, STOP
acknowledgment and subsequent user START through the transport coordinator.
Current evidence and build results are under `diagnostics/reconnect-current/`;
these supersede the earlier test's coverage claim for normal session launch.

Windows passed 10/10 tests and Eoan ARM64 passed 23/23 with ABI, offline package
identity and isolated config-preserving installer checks. Production firmware
built with unchanged HEX; no upload was performed. In the actual updated
`deploy/windows/BroTrackerTerminal.exe` (SHA256 prefix 2AD5B33F), BTX launched
normally from a session containing unpublished working edits, without F3. The
playing test edit returned a cell to the published baseline, while the disk
session still held the older unpublished note. After the user's power cycle,
BTX recovered the retained draft automatically at 19:54:27-19:54:29 CET.
Complete readbacks verified all 256 published and 256 working cells, OFF metadata
and tempo. Transport was stopped at row/tick zero before user input; recovery sent
no START, STOP, Publish, fixture LOAD or tune-file Save. Subsequent user Space
received STARTED before any Enter; Enter then received STOPPED and Space started
again. The user explicitly confirmed: Space works without needing Enter.
Test patterns and tune.btdraft were not written. Available original host/session
work was captured before the swap and the reconstructed host draft was checksum
verified and restored through working preview before temporary session testing.

## Playing-edit reconnect lock fix (2026-10-29)

The Windows observation log showed complete baseline/working readbacks, followed
by the old permanent mismatch hold. The baseline checksum was unchanged across
the playing-edit power loss; the volatile working edit differed from the restored
SD state. The old policy required explicit Publish to clear that hold. It also
reset the editor context on matching recovery, losing the cursor. Stale file-action
status could mask the reconnect explanation. These host paths now perform the
verified working-only recovery described above, preserve/clamp the cursor and
prioritize the recovery status. Firmware persistence/audio scheduling is unchanged.

Regression coverage includes playing edits and fresh boot with full/sparse preview
capability; unsent host changes; unpublished baseline separation; no automatic
START, Publish, fixture LOAD or draft-file save; editing and Start/Pause/Continue/
STOP after recovery; matching powered reconnect; cursor retention/clamping;
rejected/incomplete recovery with STOP; and protection of advanced device working
revisions. Current build/package and physical evidence is recorded under
`diagnostics/reconnect-playing/`. Physical and final build results are recorded
there separately from the prior implementation evidence below.

Windows CTest passed 10/10 and ARM64 Eoan CTest passed 23/23, including ABI,
offline/package identity and isolated config-preserving installer checks. An
additional recovery-readback regression also passed the Windows and ARM64 core suites. The
production Teensy build passed with the same HEX
as the installed firmware; no upload was required. The user performed the physical
Windows/PT8211 test with a note edited at row 5/channel 4 while Playing, then
removed/reconnected USB/power with BTX open. At 18:45:16 BTX began working-only
recovery and at 18:45:18 completed verified readback, stopped. Comparison of all
256 published cells and 256 working cells, OFF metadata and tempo confirmed that
the published baseline stayed unchanged and the retained edit was recovered as
unpublished work. The recovery segment sent no Publish, fixture LOAD, draft-file
Save, STOP or START. The user confirmed cursor retention, Space play/pause, then
editing and Enter/STOP without Restore/Publish. Logs independently show subsequent
edits at the retained row/channel, preview ACCEPTED/APPLIED and STOPPED.

The first synthetic follow-up edit was suppressed by normal focus-loss handling
while the user was replying in chat; Windows denied the test process foreground
activation. User testing with BTX focused confirmed editing. This was not a second
recovery lock. Physical failure injection, differing-baseline/dimension recovery,
separately powered physical USB removal, acoustic/peripheral continuity and actual
handheld operation remain unverified. Conservative holds for incompatible or
advanced device state are intentional; automatic recovery does not claim a boot
UUID or overwrite newer working revisions.

## Working-session validation (2026-10-28, CET)

Windows CTest passed **10/10**. ARM64 Eoan CTest passed **23/23**, with ABI,
offline dependency/package identity and isolated config-preserving installation
checks. The final logging adjustment is included in the refreshed deliveries.
Production `teensy41_dev` built and was uploaded to the discovered Teensy. Final
firmware HEX matches the physically tested upload after a comment-only rebuild.
Reported RAM1 variables: 61120 bytes; RAM2 variables: 296480 bytes. No PCM pool or
playing SD write was introduced.

Device protocol tests verified missing-file preservation, complete published and
working readbacks, unpublished Save without Publish, validated draft Load, a frozen
playing Save surviving later edits, powered CDC close/reopen while still Playing,
and Pause/Stop session persistence. PERF telemetry reported zero callback-budget
overruns during the exercise; this is not acoustic or external-peripheral proof.

The packaged Windows BTX was exercised with its real F3/F4/F5 handlers, working
preview, Space and window-close events sent only to the owned test process.
Window close persisted/deferred the session without sending STOP. Fresh BTX read
back the running device without LOAD/STOP/START and preserved its working cells.

The user unplugged/reconnected Teensy while BTX remained open. At 23:34:59 BTX
observed disconnect; at 23:35:05 it received `session-boot ok` and complete baseline
and working readbacks. All **256 published cells**, **256 working cells**, OFF
metadata and both 15500 tempos matched the prior persisted session. First cell
raw note **65** was published and **67** remained unpublished. BTX released its
matching-content hold; transport remained stopped, with no host LOAD/STOP/START.
An independent serial readback after graceful client exit confirmed both copies.
The user's power-cycle action and reset metadata are recorded; electrical power
and uptime were not independently measured.

Finally, an explicit F3 loaded `patern4`, verified baseline/working recovery, and
an explicit F5 saved it to tune.btdraft. BTX was reopened with the final package,
stopped, resuming that session. The unchanged Windows config still selects
`output=pt8211`, `startup_pattern=patern4`. Development `.btdev` files were never
seeded, renamed, replaced or written. The user authorized session/draft test-file
changes without backup or restoration. The draft/session test contents were thus
intentionally replaced; their earlier distinct states remain in local evidence.

Unverified: physical interrupted-write/card-failure injection; separately powered
physical USB cable removal; acoustic continuity; external peripheral delivery;
physical handheld Select/Start mapping, handheld playback and device installation.
Synthetic controller tests cover SDL BACK/START and verified raw bindings, both
press orders, held chords, full-release rearming and consumed Start.

Local evidence: `diagnostics/session-hardware/`, `session-windows-hardware/`,
`session-host-final-tests.log`, `session-arkos-final-verified.log`,
`session-firmware-final-verified.log`, final hashes/report/diff under `diagnostics/`.
Build artifacts: `deploy/windows/BroTrackerTerminal.exe`,
`deploy/arkos/BroTrackerTerminal` and its verified package/manifest,
`.pio/build/teensy41_dev/firmware.hex` and `firmware.elf`.
No stage, commit, push or merge was performed.

## Previous Windows reconnect implementation (2026-10-28, CET)


PT8211 was confirmed attached. The user approved replacing test RAM only; actual
config stayed `output=pt8211`, `startup_pattern=patern4`. No firmware was uploaded.
The existing and patched Windows clients were exercised stopped, with no START.

- 18:38:37: original BTX loaded patern4 once. Both complete readbacks had checksum
  **1585222843**. After user unplug/replug, 18:39:52 readbacks had boot-theme
  checksum **3187457427**, with no second LOAD. The initial read-only pre-BTX
  snapshot also had that boot-theme checksum. Revision/contents returning to boot
  state is consistent with reset/lost RAM; no electrical power/uptime measurement
  establishes the exact reset mechanism.
- Patched client startup at 18:42:47 loaded patern4. The user changed row 0/channel 1
  from note 60 to 61; at 18:43:46 preview 1 was ACCEPTED and APPLIED. This working
  edit remained unpublished before unplug.
- After the second user unplug/replug, at 18:44:57 both device readbacks again
  had checksum **3187457427**. BTX held the old draft/baseline rather than replacing
  the displayed cells. The user confirmed note 61/C#3 was still displayed.
- The user explicitly pressed **F5 Publish**. At 18:46:38 BTX sent the retained
  draft as `BTPUBLISH1 BEGIN 2 1 32 8 256 15500`. At 18:46:39 publication APPLIED;
  published and working readbacks had checksum **180298710**, and at 18:46:40
  recovery was confirmed. Comparing all 256 cells against startup verifies exactly
  the intended change: first cell `(60,2,0)` -> `(61,2,0)`. This published the edit
  to RAM, not an SD/session Restore. No second LOAD, START/CONTINUE, SD save/seed or
  session-restore command was issued. The client was closed cleanly, stopped.

The tested intermediate client offered a special F4 device-adoption option; it
was not exercised. The historical follow-up removed that option and used F4
for local baseline restore and F5 for RAM publication. Those bindings have since
been retired. The tests at that time covered the historical mapping and
uncertain-publication read-only retry. `hardware-tested-binary.txt` identifies the intermediate hardware-tested
executable separately from final package hashes.

Two optional patched launches hit a bounded Windows receive-buffer overflow during
startup while builds were active. It stayed locked behind the existing startup
barrier; no uncertain LOAD or START was replayed. Their logs were archived; a clean restart succeeded for the
edited-pattern hardware test. This task does not fix or characterize that buffer-overflow
condition; it remains a stress/reliability limitation.

No audible playback/phase continuity, separately powered USB-only interruption,
physical failure injection or dArkOS hardware run was verified. Unsaved edits
not yet transmitted and interrupted/rejected recovery are covered by host tests.
Evidence: `diagnostics/reconnect/hardware-before-btx.txt`,
`windows-baseline-reconnect.log`, `windows-fixed-before-unplug.log`,
`windows-fixed-after-unplug.log`, `windows-fixed-recovered.log`,
`hardware-comparison.json`, `windows-fixed-startup-overflow.log` and
`windows-final-startup-overflow.log`.

## Final build and packaging validation

Final native CTest: **7/7**; Windows package CTest: **10/10**; Eoan ARM64 CTest:
**23/23**. Final source hashes were checked unchanged after build. Production
`pio run -e teensy41_dev` passed; firmware sources/build selection are unchanged,
and no upload was needed or performed for this host-only fix. Windows package
matches its build executable. ArkOS ABI/dependency, offline/package identity/hash
and isolated temporary installer/config-preservation checks passed. Existing
Windows/manual-testing user configs retain their original hashes; the missing
ArkOS user config remains absent. Both package examples match the shared source.
No actual console installation was performed.

Final artifacts (repository-relative):

- `deploy/windows/BroTrackerTerminal.exe` and its existing DLL/assets package.
- `deploy/arkos/BroTrackerTerminal`, `BroTrackerAlsaBridge`, `launch.sh`, assets and
  `SHA256SUMS`.
- `.pio/build/teensy41_dev/firmware.hex` / `firmware.elf` (build only).
- Logs: `diagnostics/reconnect/tests-host-final.log`, `windows-package-final.log`,
  `arkos-package-final.log`, `firmware-build.log`; final artifact/source hashes in
  that directory. Full workspace patch: `diagnostics/reconnect/full.diff`.

The subsequent optional final-client startup loaded unedited patern4 into test
RAM before hitting the second receive-buffer overflow. Its later complete
published readback was **1585222843**, and the client exited cleanly stopped.
Thus note 61 was verified during the explicit publication test, but was not saved
to SD or left as the final test RAM pattern. No test client/serial capture remains
open. Changes are uncommitted in the current `master` working tree; no branch,
index or remote mutation was performed.

## Instrument foundation session snapshot (2026-11-09)

BTWS v2 extends the existing working-session snapshot with host edit-frame
row/channel/field/header and acknowledged channel mutes. Legacy music is retained
with default view/unmuted metadata. A fresh host restores saved view, while a
surviving host keeps its context; restored coordinates are clamped without resize.
Only boot applies disk mutes via the authoritative audio-owner coordination.
HELLO/reconnect does not overwrite the live device or alter uncertain working/mute
recovery, and never automatically starts playback. See [format and coordination](FILE_FORMATS.md#instrument-foundation-session-snapshot-2026-11-09).
Physical validation remains pending for this extension.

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

Private snapshot acquisition now shares bounded collision skipping with boot/edit
snapshots: at most 256 positive occupied names, one probe/create action per LOAD
foreground turn. A failed exclusive create remains I/O; no unknown failure is
replayed. The accepted retention policy now retires obsolete generated private
files after validated recovery, under stopped/settled guards. Current working BTT
and at most one selected backup survive; named user files and the independent
current session remain. Existing immutable
export pins, accepted tune and original Save destination survive failed acquisition.
See `build/btt-load-snapshot-collision/REPORT.md` for the separated native fault
injection and physical protocol/file preservation evidence.
See also `build/btt-private-file-retirement/REPORT.md` for bounded retirement,
explicit pending/error status, before/after inventories and current-file count.

## Complete retained-BTT context recovery (2026-12-02)

A fresh capable BTX reads the current accepted document through the existing
stopped binary `current` download, rather than LOAD of its original filename.
`BTBTT1 CONTEXTCAP 1` advertises the read-only `BTBTT1 CONTEXT 1` query. Its reply
is `BTBTT1 CONTEXT 1 <musical-generation> <selected-stable-pattern> <destination>`.
Destination uses the existing @hex path token, or `-` when unknown; it is never
inferred from a fixture, title or prior terminal cache.

BTX checks context before map/download and again after validated working-pattern
readback. Map and download generations must agree. Changed final context permits
two fresh attempts within the existing 60-second transaction deadline; persistent
change, corruption, interruption or cancellation preserves prior host work and
blocks publication/checkpoint. Full-document validation/adoption stays on BTX.
The existing device lease/snapshot coordinator is reused; no firmware pattern bank,
tune buffer or second persistent session is introduced.

All patterns/order/instrument definitions/settings and stable IDs rehydrate into
the shared host model. The selected working pattern is checked independently of
the playback baseline. Session-owned cursor/view and acknowledged mute remain
separate. The original destination supplies the shared tune title where known.
While playing/paused, restoration visibly waits for user STOP; it never sends
LOAD, START, STOP or SAVE merely to recover context. STOP retains control priority.

A surviving dirty host model/editor is held for explicit reconciliation, with an
admission guard inside the serial service burst as well as the editor frame.
There is no automatic dirty-draft replacement/replay. Clean reconnect may recover
current context. Legacy/no-session startup remains capability-gated and unchanged.
Normal acknowledged session checkpoint remains separate from BTT original Save;
Save/As, definition mutation and arrangement playback remain outside this change.
Verification and physical limits: `build/btx-btt-context-restore/REPORT.md`.

### Startup readiness discovery correction (2026-12-03)

Production HELLO advertises retained STATE, but neither HELLO nor ordinary
BTTEST1 STATUS supplies PRIVATE. BTX explicitly polls the existing BTBTT1 STATUS
route at most once per second while stopped, with one serial owner and no overlap
with an initial pattern read. Only a valid authoritative PRIVATE response can
release cleanup/recovery admission guards. A rejected initial pattern read releases
its assembler; the admitted restoration obtains a fresh baseline and working
readback, without requiring manual STOP on an already stopped device.

The complete restoration budget now includes pre-admission discovery: at most
60 seconds of stopped/handshake/transfer time. Deliberate pre-transfer Playing/
Paused deferral does not consume that budget; explicit STOP retains priority.
Missing/nonready discovery times out; rejection/I/O failures fail closed. Exit
waits at most15 seconds for restoration after STOP before using the existing
NOT-saved failure/close path. It must not write an incomplete session or claim SAVE.
The failed physical run under build/btx-btt-context-restore/physical remains valid
failure evidence. This correction is host-only and requires new GUI approval for
physical qualification; no later GUI pass is implied by native fixture results.

### Session-derived audit BTT regression (2026-12-03)

The exact4472-byte audit-current-session.btt is now a pinned native LOAD fixture,
not regenerated music. It exercises production-style current-context discovery
followed by explicit GUI-controls LOAD through the real stopped-loader/bulk/adoption
code. Complete cells/sections, stable map, MIDI channels, Sample paths/Root/Fine,
controls and acknowledged checkpoint are compared. Invalid input/source I/O retain
the prior host/document and remain failure outcomes. The approved FAT32 GUI run
accepted/downloaded the golden document but lost readback cells 233..246; host
adoption then waited until the 60-second cancellation. BTX now retries this
read-only baseline at most twice with fresh IDs, ignores stale transfer tails,
and fails adoption explicitly on exhaustion. The LOAD deadline, validation and
SAVE guards remain intact. No firmware or transport-buffer change. Physical
qualification on2026-12-04 exhausted both retries (all three attempts lost cells).
The later raw-capture repair identifies Windows worker receive starvation from
unconditional5ms waits between queued read batches. With the original4KiB ring,
bounded immediate draining plus wake-on-consume passes three before/after hardware
regressions and headless full audit adoption. No firmware/buffer change. The lower
USB/driver discard site remains unobserved, and explicit GUI qualification of this
new repair now passes on the installed card: explicit LOAD/adoption505ms with zero
retries, acknowledged mute, Instrument Escape/Backspace, STOP and exit SAVE.
The reversible note check was60->59->60 under descending PgUp preference; an
ascending increment was not exercised. Post-exit export is exact golden. The earlier
exFAT btt-validation-or-io remains a separate unresolved device-stage observation;
FAT32/native results cannot establish its resolution. See
build/btt-audit-load-fix/REPORT.md for evidence and current physical status.

### BTX contextual Pattern recovery

With BTTARGET1 capability and a valid boot nonce, BTX opens the context and
reads authoritative state and the retained commit and receipt. When a target
outcome was uncertain at disconnect, the same BTX process also queries that
request on the same boot. A fresh process can query a known request ID. UNKNOWN
or an unanswered query leaves the historical outcome unknown. Pending target
state remains authoritative even if the corresponding receipt has been evicted.
BTX does not replay a target, an uncertain contextual edit request, START or
CONTINUE during reconnect. Before a transition, the single-Pattern editor can
recover its retained draft as a new contextual full preview after a verified
new boot on the same board. The matching published baseline, zero working
revisions, verified readback and IDLE checks above still apply. BTX authorizes
one automatic recovery attempt per verified boot while retaining that draft.
A same-boot reconnect reads back the result and keeps a differing draft on hold.
For an adopted Tune before any transition, BTX also verifies the retained Tune
identity, selected stable Pattern and instrument-slot map through the existing
read-only Tune recovery workflow. The live host Tune is preserved during this
check. Once verified, the same stopped retained-draft recovery checks apply.

The internal activation key combines the boot nonce and Teensy's context ID.
BTX validates that key for target preparation, edits and working readback.
A newly observed activation invalidates the old preview transaction and view.
The contextual READ label and unique snapshot transfer ID identify the frozen
working or pending data. Delayed frames from a previous read cannot update the
current activation. A surviving BTX can rebind the working Tune on the same
boot by matching the original activation or a retained full occurrence for a
submitted target, plus verified contextual readback. The outgoing editor draft
is recorded under its stable Pattern ID before rebinding. Acknowledged outgoing
edits and uncertain preview identities remain distinct from the latest local
draft. After a transition, a different boot or missing occurrence leaves the
host Tune and editor on hold.

When a retained occurrence proves the incoming activation and its verified
working image still has revision zero, a newer local Pattern revision can be
submitted once as a full contextual preview. It uses a fresh edit identity
in the incoming context. This works while playing and after STOP. BTX releases
handoff protection after the device reports that edit as working and complete
readback matches the retained local revision. If delivery or application is
uncertain, reconnect checks device state and readback. A differing or ambiguous
result keeps protection in place without retransmission. A PAT handoff issues
no boundary write.

The owning BTX process can checkpoint a complete Tune once transport is
stopped. BTX requires a matched boot and activation, a verified working
Pattern matching the retained stable Pattern, and settled target, edit and
recovery state. It freezes the complete working Tune, including outgoing and
incoming Pattern edits, and records the active stable Pattern in the session.
Protected contexts still reject named Tune and legacy storage writes.
Unreleased live Tunes remain unavailable to a fresh process. Cold restart
still uses the saved canonical session and the existing previous-session fallback.

Firmware advertises `BTBULK1 CONTEXTSESSION 1` for this session-only upload.
In the boot-bound direct upload, the 329-byte descriptor path contains
`C`, a little-endian 32-bit activation ID, the existing 320-byte BTSC header,
and a little-endian 32-bit working edit ID. The header carries the selected
stable Pattern and mute mask. Firmware matches these fields to the stopped
activation, including the absence of pending targets and edits, at admission
and again before commit. This is a consistency check on a trusted BTX client.
BTX establishes complete Tune ownership through its retained document and
verified handoff.

The upload streams through the existing rollback rotation and validates
the full BTT before it reports the body verified. The session header stays
invalid until the checked commit. If the upload ends early, the previous
valid session remains available to recovery. BTX confirms save and normal
close only after the commit result. An uncertain reply is never replayed
automatically.

### Same-boot restart after normal close

The device advertises `BTBTT1 RESTARTCAP 1`. On the framed link, the owning
process sends `BTBTT1 RESTART RELEASE 1 <context> <working-edit> <BTT-CRC>`
after confirmed checkpointing and after input has been frozen for exit.
The device binds the release to the writer's framed connection and its
verified canonical checkpoint. A repeated RELEASE from that writer is
idempotent. A lost release reply does not erase the recorded release.
An automatic checkpoint without RELEASE does not transfer ownership.

A fresh connection requests `BTBTT1 RESTART GET 1`. An eligible reply
`BTBTT1 RESTART READY 1` supplies the proof sequence, activation, stable
Pattern, working edit, retained generation, length, raw CRC, BTT CRC, BPM
and mute mask in that order. The proof lives only on that Teensy boot. The
reader uses the existing CONTEXT, MAP, framed current download and contextual
working readback. The download reads the verified canonical backing. It
does not snapshot the live document or rotate storage. BTX validates the
complete BTT and compares the mapped active Pattern against readback.

BTX sends `BTBTT1 RESTART CLAIM 1 <sequence>` after validation. The device
rechecks the stopped activation and requires a complete verified download on
the claiming connection. Interrupted downloads leave the release available
on a new connection. Successful claim consumes the release and binds the
checkpoint to the new owner. The same framed connection can repeat the
same CLAIM after a missing reply. The device acknowledges the existing
claim only while the same proof still matches. BTX reuses the already verified active Pattern and
instrument map after CLAIM, rechecks the live scope, and validates the copied
Tune bytes against the checkpoint wire CRC. BTX sends at most three
attempts, 250 ms apart, and holds the editor if it cannot confirm the
outcome. Playback, a new checkpoint attempt, and re-release end claim
replay eligibility. A normal unchanged close can release the same
checkpoint again. Context protection remains active throughout; adoption
does not load a Tune, replay an edit, change transport, or start playback.

A newer checkpoint attempt invalidates the proof. A playback request after
release revokes it. At admission and claim the device compares the retained
generation, activation, working and published edits, applied tempo and mute
identities, and canonical checkpoint identity. A mutation that returns a
visible setting to its prior value still changes its operation identity.
Pending targets, unsettled state and a changed canonical backing block claim.

While startup discovery or verified adoption is in progress, the Pattern
header shows `Loading...`. It shows `Tune unavailable` after a failed restore
or when the protected live context remains unresolved. The title returns to
the accepted Tune name after adoption. Existing readiness and verification
checks determine when the status changes.

### Explicit saved checkpoint recovery

[D0064](ARCHITECTURE_DECISIONS.md#d0064---session-persistence-and-explicit-recovery)
sets the durability and resource priorities. After a fresh BTX is held for
lack of release, the recovery menu can read the canonical checkpoint and show
the saved Tune and PAT. The device validates the checkpoint before presenting
the offer. Cancel leaves the protected live context unchanged. OK explicitly
accepts possible loss of uncheckpointed work. The device checks the same
framed connection, stopped activation and saved checkpoint again before
using the stopped loader. Canonical and rollback files are kept in place.
BTX verifies the restored BTT and working Pattern before enabling editing.

STOP requests the primary checkpoint. Normal close waits for device settlement
and reconciles canceled targets before its secondary checkpoint. It reuses an
unchanged valid checkpoint. Neither trigger puts storage work on the audio path.

The [binary session fixture](USB_APPLICATION_PROTOCOL.md#session-ownership-and-recovery)
uses the same restart lease, contextual checkpoint guard and canonical loader.
The handshake verifies the full Boot ID and the 64-bit Connection Session ID.
Ordinary frames carry only the connection identity in their header. A successful
binary RESTART returns the released checkpoint proof and persisted lineage in
one response. The reader still needs a verified download on its own connection
and verified context before CLAIM. A fresh process obtains the data required to
open a valid working Tune. A changed checkpoint or replacement of protected live
context follows the existing explicitly confirmed recovery path. Coordinated cutover will connect the binary messages to the
production CDC service.
