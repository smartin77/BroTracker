# Retained BTT pattern/BPM persistence checks

Evidence: `build/btt-pattern-edit-persistence/REPORT.md`. This extends the existing
[dedicated-card workflow](../sd_session/README.md). No benchmark or generic
storage command interface is introduced. Run with PlatformIO Python (pyserial),
UCRT64 g++ and the normal Windows BTX build dependencies.

The expected board is USB serial `17681760`, dedicated CID
`6f0303534441424310aa001504018b00`, 61076480 sectors, FAT32/64-sector clusters.
Never use the owner's original card. Every action exclusively creates its own
evidence directory. Uncertain mutations/uploads are not automatically retried.

1. Run `run.py prepare`, build the generated helper with
   `pio run -c build/btt-pattern-edit-persistence/helper.ini -e teensy41`, and build
   normal `teensy41_dev`. The independent fixture generator reuses the established
   two-pattern fixture (stable IDs 17/503, 701/29/900/901, repeated order, all three
   FX lanes, unavailable/unsupported unused definitions and unknown optional data).
   Expected edits are patched in fixture encoding independently of the overlay.
2. Run `preflight-connected`. Require verified board/card and IDLE before
   `upload-helper`. Run `stage`: recovery/invalid/draft siblings prohibit staging;
   a nonempty canonical session is copied, synced and compared byte-for-byte into
   the new private fixture directory before replacement is permitted. Staging
   never deletes that prior session or historical private backings.
3. Run `upload-normal`, `exercise-initial`. This uses the existing real delivered
   Windows BTX export mode. LOAD retries require positively inventoried collisions.
4. Compile `client.cpp` against the current shared BTX libraries and normal
   `ui/windows/serial_transport.cpp` (command in the task report). Run
   `edit-confirmed-idle`. It uses the actual LocalPatternEditor/BringUpSerial path,
   waits for verified working readback between edits, changes note/assignment/OFF
   timing and BPM, then exports the complete edited document. It uses confirmed
   IDLE, without sending a redundant STOP. Board identity is checked again before
   edits; the driver verifies the exact complete edited bytes.
5. Run `checkpoint`, `upload-normal-reboot`, `reboot-export`. Fresh boot must report
   session success and the checkpoint lineage; no LOAD/import is sent. The
   delivered BTX must export the independent complete edited fixture.
6. Run `postboot-save`, `upload-helper-readback`, `verify-saved-file`: the original
   BTT destination must equal the complete edited fixture, without recovery
   siblings. Then always run `upload-normal-final`, `final`, confirming normal
   firmware, IDLE and serial closed. Never leave a helper installed.

Host fault tests separately cover delayed/rejected/lost acknowledgements,
reconnect, repeated snapshots, Playing edits without persistence IO, failed
snapshot writes/quarantines, explicit recovery, session failure preserving prior
recoverable bytes and selected FX/TLV preservation. Run isolated Debug and
explicit `-O3 -DNDEBUG` Release roots. The report distinguishes those automated
tests from physical protocol/file evidence and listening (not performed).

The initial `edit` evidence folder records a diagnostic predicate error before
any musical write: `Stopped()` means acknowledged STOP, whereas this workflow
requires confirmed IDLE (`MidiRecoveryStopped()`). The corrected action has a new
folder. It is not a retry of an uncertain musical submission. Reset tests use
normal firmware re-upload, not electrical power interruption. No FAT atomicity,
physical fault injection, ArkOS hardware or listening claim follows.
