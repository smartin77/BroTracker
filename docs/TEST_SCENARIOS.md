# BTX regression scenarios

Use this catalogue with the [execution and ownership rules](TESTING.md#autonomous-execution-contract).
IDs are permanent. Add variants under the same ID when the assertion is the same.
Every row below describes implemented behavior. The **coverage** column points
to existing checks where known and identifies remaining work. An existing CTest
target covers the indicated portions. A catalogue ID is a specification for
future selection and reporting. Full autonomous desktop scenario scripts are
planned.

## Layers and fixtures

| Layer | Platform and purpose |
| --- | --- |
| Native automated | Host CTest with the relevant targets built. Exercise input, editor, framebuffer, codec and scheduler logic using deterministic fixtures. |
| Simulated device | Host CTest with fake CDC/framing and SD, using the production host code where available. Inject timing, rejection, disconnect and identity cases. |
| Physical device | Teensy 4.1 and isolated SD test data. Verify actual firmware, acknowledgements, storage, voices and transport. |
| Desktop UI | Owned Windows BTX on the coordinated desktop. Drive the real controls and correlate visible state with logs. Use the actual ArkOS handheld for its controller mappings and presentation checks. |
| Manual listening | Operator on the declared output route and test fixture. Record what was heard separately from protocol, waveform or render results. |

Use the [existing CTest commands](TESTING.md#option-b--integrated-terminal). For
a single existing executable, use a name filter such as
`ctest --test-dir build -R '^BroTrackerBttSessionRamTests$' --output-on-failure`
with that target built. CTest selects targets; the catalogue does not add a
per-scenario command. Apply the evidence and cleanup requirements to every run.

- **P32/P64** are deterministic Patterns with distinct cells on each page, a
  known tempo, and sentinel note, instrument and OFF-timing values. Use the
  [paging fixture](../tests/test_pattern_paging.cpp) for native checks and an
  isolated equivalent for device/UI cases. For the steps below, use one-based
  row labels. With alternate numbering, compare the same absolute indices.
- **J64** is a test copy of imported JOES04, Pattern 1, 64 rows. Use the cell
  resolving to display slot 02 and its original
  `BroTracker/Mod/Joes04/sample5.wav`. A known replacement is `sample1.wav`
  in the same directory.
- **T32** is a test copy of native `btx-theme-tune.btt`, Pattern 1, 32 rows.
  Use row 1/channel 4, display slot 06, originally
  `Samples/Wav-LQ/Acid/303-02_a.wav`. A known replacement is
  `303-01_b.wav` in the same directory.
- Supply approved local copies plus their SD resources for physical cases.
  Existing tests accept `BROTRACKER_TEST_JOES04` and
  `BROTRACKER_TEST_THEME` with local file paths. Record which files were used.
  A generated fallback can qualify the generic simulated case; a run without
  the required owner fixture cannot qualify the named fixture variant.
- For retained Instrument variants, use settled native BTT context and
  matching BTX/Teensy capabilities. Start each variant from the named original
  binding unless the row calls for a kept replacement. Use a disposable
  cache/profile and an isolated session checkpoint for fault tests.

## Pattern screen

The [Pattern controls](BTX_CONTROLS.md#pattern) and [implemented navigation
contract](UI_SCREEN_MAP.md#current-implementation-differences) apply throughout.
Native Pattern checks use `BroTrackerTests`; input targets below apply when built.
UI/device checks are planned as reusable scenario scripts. Physical handheld
checks use the actual controller mapping and record input edges.

| ID and purpose | Platform and starting fixture | Action and expected result | Evidence and coverage |
| --- | --- | --- | --- |
| PAT-01 Fixed paging | Native and Windows/ArkOS UI, P32/P64 stopped | Inspect the viewport and edit a sentinel on each available page. P32 displays rows 1–32 on one page. P64 displays 1–32 and 33–64, with absolute labels and cell targets. An edit on page two changes its absolute cell. | Framebuffer or captures, cursor and before/after cells. Native paging tests exist. |
| PAT-02 Stopped and Paused boundary arrows | Native and Windows/ArkOS UI, P64, row 32 | In each state step Down, then Up. Row 33 opens page two and row 32 reopens page one, preserving channel and field. Down at row 64 stays within the Pattern. | Input, cursor tuple and transport state. Native paging tests exist. |
| PAT-03 PgUp/PgDn | Windows input/UI, P32/P64, Stopped and Paused | Start at row 16 on P64 with Instrument selected. PgDn selects row 48, PgUp returns to 16. Bounds clamp the action; P32 stays on page one. While Playing, these keys leave the current Pattern and editor values alone. | Inputs, page/cursor tuples, before/after cells and transport requests. Native paging coverage exists; qualify desktop routing separately. |
| PAT-04 Playing arrow wrap | Native and Windows/ArkOS UI, P32 and each P64 page with fresh Playing position | From first visible row press Up, then Down. Cursor wraps to the last row of the same page and back, preserving channel and field. Actions leave the device playhead independent. | Position telemetry and cursor trace. Native paging tests exist. |
| PAT-05 Ribbon, automatic following and editor preservation | Native/simulated and Windows/ArkOS UI with Teensy, P64, editor row 16/channel 2/Instrument | Cross 32→33 and loop 64→1 with fresh valid Playing telemetry. Display follows and editor maps 16→48→16 with channel/field intact. Stale or mismatched telemetry cannot switch pages. Ribbon is drawn for matching Playing data on the displayed page and disappears in Paused/Stopped. | Position/loop records, page/cursor and ribbon frames. Native paging/telemetry checks exist. |
| PAT-06 Header entry and return | Native and Windows/ArkOS UI, P64 Playing on both pages; stopped control case | From first visible row use Previous Beat or the current header chord. Confirm header selection; Down/Next Beat returns to the first row of the current page. Leave header selected through a playback page change and repeat the return. In Stopped/Paused the header route uses absolute row 1. | Input and cursor/header trace on both pages. Native paging checks exist. |
| PAT-07 Beat navigation | Native and Windows/ArkOS UI, P32/P64 with four-row beats | Use Shift+Up/Down on Windows or R1+D-pad on ArkOS. Step to beat rows within the current page; at the first visible row while Playing, Previous Beat enters the header. Check bounds and unchanged Pattern cells. | Input edges, row/page, before/after cells. Native editor and ArkOS input checks exist. |
| PAT-08 Held-edit cancellation | Native and Windows/ArkOS UI with Teensy, P64 near page boundary | Hold a value step as playback crosses 32→33. Captured edit stays on its original absolute cell; repeat never retargets the new page. Release physically and press afresh; the new cell may then change. | Key/button edges, repeat trace and cell indices. Native paging and ArkOS input checks exist. |
| PAT-09 Pause and Continue | Native/simulated and physical, P64 with row events near page two | Pause within a row, browse the opposite page, then Continue. The same row starts again at its beginning with the same loop index; row commands execute once and notes retrigger. Before the first tick resume at zero. The UI returns to the reported playback page and Pause has no ribbon. | Row/tick/loop, event counts and viewport trace. Native timing/paging checks exist. Listen for row retrigger on the declared route when qualifying sound. [D0054](ARCHITECTURE_DECISIONS.md#d0054---paused-pattern-row-replay) |
| PAT-10 Value chord routing | Windows input/UI, P32 with known values and both value directions | Apply Alt+Up/Down to Note and Instrument fields with known in-range values. Steps follow the configured direction and retain the cursor; the chord never falls through to row movement. Exercise OFF timing separately as its documented toggle. | Input, config, cursor and field deltas. Existing Windows input and core editor checks cover routing and editing. |
| PAT-11 Consumed handheld input and Exit | Native ArkOS input and physical handheld, P32 and an open modal variant | Try both Select/Start press and release orders. Activate twice within 400 ms from first activation with both buttons released between activations; exactly one Exit is requested. Single/held/late/duplicate activations and focus loss or controller change produce no exit from the old pair. Consumed Start/Select and held D-pad/shoulder inputs generate no transport, navigation, BPM or value repeats; a fresh edge works after release. | Monotonic edges, action counts and close outcome. ArkOS input checks exist; qualify physical mapping manually. [Handheld exit](BTX_CONTROLS.md#handheld-exit-implemented) |
| PAT-12 Mode indicator | Native framebuffer and Windows/ArkOS UI, P32 with long Tune title | Compare Stopped, Playing and Paused frames. PAT stays at the right of BPM/PAT/POS header information, remains visible and inverts only while Playing. Long names clip before fixed fields. Home/End and indicator clicks have no implemented mode-selection effect. | Framebuffer/capture and acknowledged transport states. Existing header rendering coverage is partial; dedicated state/layout scenario automation is planned. |

## Instrument screen

See [Instrument controls](BTX_CONTROLS.md#instrument), [Instrument
Foundation](INSTRUMENT_FOUNDATION.md), and the [visit ownership
contract](RECONNECT_CONTINUITY.md#retained-tune-instrument-visits). Run J64 and
T32 variants where indicated. Existing tests listed below cover portions of the
scenarios; physical or desktop runs require their own evidence.

| ID and purpose | Platform and starting fixture | Action and expected result | Evidence and coverage |
| --- | --- | --- | --- |
| INS-01 Live entry and slot resolution | Simulated device and Windows/ArkOS UI with Teensy, J64/T32 in each transport state | Open Instrument from the known cell while Stopped, Paused and Playing. Confirm the correct visit and Sample slot/path with transport preserved. In a separate generated fixture check explicit slot, prior explicit slot in the same channel, and fallback 01. | Original cell, slot facts, visit READY and unchanged transport. Startup storage and editor checks exist. |
| INS-02 Cold-cache waveform and Sample identity | Simulated framed CDC and Windows/ArkOS UI with Teensy, J64/T32 isolated cache | Open each known Sample on a cold cache. Accept only current request identity and matching source geometry; receive the waveform over framed CDC and show its extrema. A partial, wrong-source or superseded reply cannot publish a complete waveform. Run the BTX-054 fixture variants at mono PCM8 3,796 frames/16 kHz and 1,010 frames/8,363 Hz. | Slot/path, request ID, metadata/fingerprint where available, block coverage and rendered result. Existing `ProductionFramedHostReceivesColdCacheWaveformBlocks` and waveform tests cover transfer behavior. [BTX-054](https://github.com/smartin77/BroTracker/issues/54) |
| INS-03 Browser navigation and audition | Simulated SD and Windows/ArkOS UI with Teensy, J64/T32 and supported/unsupported WAVs | Open Load WAV; navigate directories and progressive pages without sounding audio. Press P or X on a supported WAV in each transport state. Correlated result 0 confirms voice start; selection, binding, Pattern and transport stay intact. | Directory/page/selection, admission/result and before/after state. SD WAV and startup storage checks exist. Listen for silent navigation and original pitch/duration. |
| INS-04 Audition restart, rejection and cancellation | Simulated device and Windows/ArkOS UI with Teensy, J64/T32 and a long WAV | Retrigger with a new P/X edge; obsolete preparation cannot start and the new voice starts at frame zero. Holding does not retrigger. Try an unsupported row and a busy admission. Then cancel by changing directory or leaving; no late request may start a voice or change bindings. | Request IDs, voice offsets, correlated rejection/cancel and source release. SD WAV, serial policy and framed-link checks exist. Listen for restart and cancellation where applicable. |
| INS-05 Audition timeout | Simulated device, J64/T32 with controlled refill pressure or withheld result | Hold preparation or its result for the 12-second deadline. Device preparation reports timeout when it expires; host expiry requests cancellation if no result arrived. Late replies cannot start or confirm cancelled work and preparation remains owned until cleanup. | Monotonic deadlines, result/CANCEL, ownership and refill trace. Production RAM session fixture covers cancellation and timeout. |
| INS-06 Retained Type rejection and waveform restoration | Simulated device and Windows/ArkOS UI with Teensy, settled J64/T32 Sample | Attempt a retained Sample Type change outside the supported resource path. Verify local refusal or correlated rejection before application, select Sample again and check the original waveform. Escape waits for visit completion. Inject a rejected RESTORE on an altered visit, then explicitly retry Escape. | Type/draft, original source, rejection and visit acknowledgement. Startup storage checks cover rejected edits/RESTORE; desktop qualification remains separate. [BTX-049](https://github.com/smartin77/BroTracker/issues/49) |
| INS-07 Replace and Keep | Simulated device and Windows/ArkOS UI with Teensy, J64/T32 and alternate WAV | Choose and confirm the replacement in Stopped, Paused and Playing variants. Observe correlated application and the new waveform, then Keep and wait for ENDED. Stable ID/slot, tuning, unaffected instruments, Patterns, order, metadata and opaque sections stay intact. Subsequent triggers use the new source; active voices retain their trigger-time source. | Applied ID/path, waveform, binding and Tune comparison. Production RAM session, working Tune and streaming checks exist. Listen for uninterrupted active voice and changed next trigger. [BTX-049](https://github.com/smartin77/BroTracker/issues/49) |
| INS-08 Escape, rejected WAV and uncertain edit | Simulated device and Windows/ArkOS UI with Teensy, J64/T32 | Decline the browser confirmation; repeat with rejected preparation or cancellation while pending. Apply a valid replacement and Escape. Require acknowledged restoration of original binding and waveform before visit END. Withhold an application or restore receipt; no unresolved change can enter Save/checkpoint, and ownership remains for explicit reconciliation. | Original and applied identity, pending/rejection/RESTORE/ENDED, no persistence before settlement. Startup storage and RAM session checks cover rejection and rollback. [BTX-049](https://github.com/smartin77/BroTracker/issues/49) |
| INS-09 Save As, reload and session restoration | Simulated SD and Windows/ArkOS UI with Teensy, kept J64/T32 replacement | Save As to fresh test names in root and nested destinations. Reload each and compare stable IDs and unaffected content plus replacement identity/waveform. Checkpoint the working Tune, close and reopen BTX; verify the checkpoint restores the replacement and recorded context. Compare original Tune bytes before and after. | Save/verify and checkpoint receipts, named/session bytes, restore identity and context. RAM session and working Tune checks exist; named fixture and desktop variants qualify separately. |
| INS-10 Normal shutdown | Simulated and Windows/ArkOS UI with Teensy, J64/T32 after an unchanged, rejected, restored or kept visit | Close from the settled states and an open untouched visit. Observe STOP when required, visit completion before checkpoint readiness, confirmed checkpoint and process exit within the documented 5-second overall limit. Inject uncertainty separately; close reports the unresolved outcome without labelling it saved. | Monotonic input/STOP/readiness/ACK/exit timestamps, session readback and released CDC handle. Startup storage and RAM session checks exist. [Close contract](RECONNECT_CONTINUITY.md#current-two-sessiondirect-save-review-corrections-2026-12-21) |
| INS-11 Same-boot reconnect | Simulated or physical device, surviving BTX and J64/T32 with active edited visit | Interrupt CDC and reconnect the same BTX process to the original board/boot. Resume the same visit identity; explicitly restore and end it. Reconnect alone leaves transport and edits intact. | Process/board/boot/visit identity, command trace and restoration acknowledgement. Production RAM session reconnect regression exists. |
| INS-12 Reject takeover and recover abandoned visit | Simulated or physical device with two BTX processes, J64/T32 and an abandoned edited visit | Reconnect a new process with a reused numeric visit ID; the original process identity still owns the unresolved visit. Verify no automatic rollback. Explicitly confirm abandoned-visit rollback through Pattern recovery; restore touched bindings while preserving unrelated Tune work. Inject a restore failure and verify ownership remains for retry. | Both process identities, visit/ticket, rejection and recovery receipt, before/after binding and unrelated data. Live visit recovery tests exist; cross-process hardware qualification remains separate. |
| INS-13 Verified reboot in a surviving BTX | Simulated or physical device, J64/T32 with acknowledged unsaved work and an unresolved visit | Reboot the same board while BTX stays alive. Wait for valid facts with a new boot ID. Retire the obsolete visit, return to Pattern, retain host work and report rollback unconfirmed. Guard saves for explicit reconciliation and verify zero automatic edit replay, STOP, restart or Tune Load. | Same board and different boot IDs, retained revision/data, status, command trace and absence of checkpoint. Production RAM session reboot regression exists; physical repetition requires coordination. |
| INS-14 Unknown device identity | Simulated device, J64/T32 with unresolved visit and surviving BTX | Reconnect with unavailable or invalid boot facts, or a different board. Inject stale READY/ENDED replies. The visit remains unresolved; stale acknowledgements cannot establish readiness or release ownership. Supply valid facts and exercise INS-11 or INS-13 as applicable. | Facts, command/reply IDs, active/ready flags and retained work. Production RAM session regression covers unavailable boot and stale replies; extend variants as needed. |

## Prepared Pattern transition regression

The native `BroTrackerTests` suite covers 16-, 32- and 64-row lengths, both
64-row entries, consecutive transitions and local looping. It checks pending
replacement and rejection, preview overlap, STOP, Pause and exactly-once
replay, and stereo retry after a failed boundary render. Audio is compared with
equivalent uninterrupted Sample/Synth playback using aligned and unaligned
render blocks. Exported MIDI commands check continuation, inherited
selections and OFF-before-trigger ordering. Tests also cover gain, pending
tempo, changes to mute while a target is pending, and rejection of an invalid
inherited note that first becomes reachable in the second full loop after
page-two entry.

Working-edit cases cover 32-to-32, 32-to-64, 64-to-32 and 64-to-64 activation,
including row-32 entry, edits on both sides of the first local wrap and after
consecutive activations. They check inherited instrument selections, rejected
edits, pending-target exclusion, and paused replay at the same local row and
loop. An uninterrupted reference checks Sample/Synth audio across an edit.
Exported commands check MIDI continuation and the exact sample of the edited
row's trigger.

Concurrent preparation cases cover keeping or canceling a target after a valid
edit, replacing either candidate, transactional rejection, paused editing and
replay, STOP adoption, and consecutive slot reuse. The coincident case checks
both target entries, stereo render rollback and retry, inherited selections,
due OFF ordering and the outgoing edit disposition. An uninterrupted audio
reference also covers a coincident edit with sounding Sample, Synth and MIDI
voices.

The production controller suite captures and prepares plans without USB. It
checks stale rejection after transport, row and binding changes, with a new
preparation after Pause. It exercises rapid preview and target supersession,
rejected target retention and incompatible-target cancellation. At entry rows
0 and 32 it checks the accepted preview, outgoing edit and committed transition
as distinct events in order. A failed boundary render must emit no transition,
stop playback and report the remaining edit and target dispositions.

The final handoff regressions seed a full ACK FIFO at the boundary to verify
that older ACKs precede deferred edit and transition events. They cover a
failed boundary render and a render fault with notices already deferred,
including cancellation queued behind an earlier edit application. Host
serial tests cover `handoff-error` recovery for full and sparse previews.
Readback retains the draft and keeps playback running without issuing a
transport command or replaying the rejected attempt.

## Future playback scope

Prepared USB targets have native coverage for fragmented transfer, timeout,
duplicate and stale context rejection, replacement, disconnect and delayed
STOP disposition. Tests pair the wire parser and publication assembler with
the production controller and shared mirror. A 64-row source stays active
at its internal page boundary. Entry 0 and entry 32, repeated activation,
legacy preview gating and a coincident edit with a full ACK FIFO verify that
the foreground sees the original context and releases scratch in order.

BTX multi-Pattern delivery, Tune sequencing/POS selection, mode
transitions, Play Page and LIVE remain integration work. Physical audio/MIDI
timing, callback headroom and streaming during concurrent preparation require
hardware qualification. See [D0056](ARCHITECTURE_DECISIONS.md#d0056--pattern-length-and-playback-flow).
