# Binary USB application wire contract

Production BTX and Teensy use the binary application link over CDC. Version
2.1 adds deferred application refusal for priority STOP under device TX
backpressure. Deploy matching Teensy, Windows BTX and dArkOS BTX artifacts.
USB MIDI, USB audio and native file formats have their own contracts.
See [file formats](FILE_FORMATS.md) and [reconnect continuity](RECONNECT_CONTINUITY.md).

## Framing

Each zero-delimited COBS record decodes to one little-endian envelope.

| Offset | Size | Field |
| --- | ---: | --- |
| 0 | 1 | Message ID |
| 1 | 1 | Flags, zero |
| 2 | 4 | Request ID |
| 6 | 2 | Payload size |
| 8 | 8 | Connection Session ID |
| 16 | 0–552 | Message-specific payload |
| 16 + payload size | 4 | CRC32 over header and payload |

CRC32 uses the same reflected CRC as the bulk link, initialized and finalized
with XOR `0xffffffff`. An empty payload is valid for selected records. The envelope permits
572 decoded bytes and 576 wire bytes, including the delimiter and worst-case
COBS code bytes. Existing bulk RX and TX arrays each hold 576 bytes. The decoder
keeps only incremental state and writes to caller-owned storage. The encoder
writes directly to the wire buffer. Keep TX and source storage disjoint.

Reject malformed COBS, bad CRC, reserved flags, unknown IDs, incorrect lengths
and disallowed request/connection ID combinations before dispatch. Drop an oversized or
broken record through its delimiter. A missing delimiter can consume the next
record as part of the damaged record. The following delimiter restores framing.
Empty delimiters are legal synchronization boundaries. Frame views borrow the
receive buffer and must be dispatched or copied into bounded command ownership
before reuse. Integration must retain foreground byte, time and backend work
budgets from the existing transport.

## Message IDs and payloads

| ID | Name | Sender | Request | Connection Session ID | Payload in wire order |
| --- | --- | --- | --- | --- | --- |
| 01 | HELLO | Host | 0 | 0 | major u16, minor u16, nonce u64 |
| 02 | HELLO_REPLY | Device | 0 | Assigned or 0 on mismatch | major u16, minor u16, echoed nonce u64, boot ID 16 bytes, result u8 |
| 03 | STATE_PROBE | Host | 0 | Assigned | boot ID 16 bytes |
| 04 | STATE_CONFIRMED | Device | 0 | Assigned | boot ID 16 bytes, echoed nonce u64 |
| 10 | STOP | Host | Nonzero | Assigned | Empty |
| 50 | TRANSPORT_COMMAND | Host | Nonzero | Assigned | operation u8, typed argument |
| 69 | TRANSPORT_REPLY | Device | Echoed | Assigned | operation u8, typed terminal result |
| 91 | TELEMETRY | Device | 0 | Assigned | kind u8, typed values |
| 92 | TRANSPORT_EVENT | Device | 0 | Assigned | fault and MIDI output state |
| 93 | STARTUP_REPORT | Device | 0 | Assigned | kind u8, typed SD/WAV results |
| 60 | RESULT | Device | Echoed | Assigned | result u8 |
| 6A | APPLICATION_BUSY | Device | First rejected ID | Assigned | last rejected ID u32, inclusive |
| C0 | TRANSFER_DATA | Transfer sender | Nonzero | Assigned | offset u32 and 1-512 object bytes |

IDs are hexadecimal. Allocation reserves `01–0f` for link control, `10–5f`
for commands, `60–8f` for responses, `90–bf` for events and `c0–ef` for transfer
records, with `00` and `f0–ff` reserved. This leaves 80 command IDs for families
such as Pattern, transport, BTT, session, storage, instrument and diagnostics.
Allocate records by meaning and direction when migrating each family.
The [BTT transfer](#btt-transfer-messages) and [Pattern](#pattern-messages)
tables define the application records. The decoder accepts defined IDs only.
Request zero is reserved for uncorrelated control and unsolicited events.

Result codes are `1 Accepted` (nonterminal), `2 Completed`, `3 Busy` (unadmitted),
`4 Stale`, `5 OutcomeUnknown` and `6 Incompatible` (HELLO_REPLY only).
HELLO_REPLY uses Completed on a successful version match. A lost link or an
unconfirmed execution may leave the caller with an unknown outcome. Reconcile
using existing operation-specific identities and queries before any new attempt.

## Connection and request lifecycle

The shared BTT link can service the initial exchange and the ready
application stream using the same RX and TX workspaces. A physical open
starts a two-second handshake deadline. The host prefixes HELLO with an
empty delimiter to end any incomplete record. A short write retains the
unsent suffix. The device completes the confirmation write before admitting
application traffic. The foreground adapter resets its application ownership
on disconnect, and clock SET is fenced by the epoch of its accepted GET.
During a transfer the shared TX owner gives priority STOP precedence and
leaves bulk traffic an opportunity between ordinary application frames.
The Teensy CDC owner observes DTR edges, reset, suspend and configuration
changes through a CDC generation counter. A close and reopen between
foreground turns still invalidates the previous RTC query.

The device yields after decoding one application frame. A busy foreground
reply slot leaves that frame in the existing RX workspace while it can be
retained. When TX cannot make room and further input is waiting, the device
can retire unprocessed application frames to reach STOP. A retained-frame
turn with no TX progress can probe for one following byte even when a BTT
backend step consumed the pump's normal time budget. The request owner
may cancel a staged Pattern whose continuation is refused or whose commit
has yet to be processed at STOP admission. Submitted work keeps its existing
application and completion path. An active BTT transfer keeps its handle,
credits and commit barrier.

APPLICATION_BUSY is a deferred terminal refusal. Its inclusive ID interval
covers previously unsubmitted application requests retired in wire order.
An older staged multipart Pattern is reported with its own single-ID
receipt. The host checks the Connection Session ID and settles only its
outstanding application requests in the interval. The active BTT transfer
uses its own response family. STOP and any blocked reply retain their
original request identities until completion or connection loss.

An admitted STOP yields RX for foreground submission. Its matched audio
acknowledgement can be collected while the ordinary notice queue is occupied.
The production Pattern notice FIFO holds 51 typed records and retains the
44-entry admission reservation. See the [Step 7 queue case study](TEENSY_RESOURCE_OPTIMIZATION_REPORT.md#usb-tx--typed-pattern-notices-o2) for the linked comparison and backpressure coverage.
A terminal STOP result can still wait for TX and any partially transmitted
record. The device-side guarantee starts when the valid STOP bytes are
already available in device CDC input. It does not bound physical delivery
to that input or host receipt during a write stall.

1. On a confirmed physical open, flush old RX and TX queues and partial frames.
   Create the device endpoint once per boot with the platform's fresh nonzero
   128-bit Boot ID. The device starts its connection sequence from the XOR of
   the two little-endian 64-bit halves of that ID. It advances on each physical
   open and skips zero. The host supplies a fresh nonzero 64-bit nonce on each
   attempt. On timeout, close, flush and reopen before retrying.
2. HELLO_REPLY echoes the nonce and carries the full Boot ID and assigned
   Connection Session ID. Version 2.1 requires an exact version match. A peer
   using this envelope receives Incompatible with ID zero on version mismatch.
3. The host checks the version, nonce and nonzero Boot ID and sends STATE_PROBE
   for that boot and connection. STATE_CONFIRMED returns the same Boot ID and
   Connection Session ID and echoes the nonce. Only then may the host issue
   application requests. The device ignores HELLO while confirming or ready.
   Duplicate matching probes can repeat confirmation.
4. Ordinary applications check the complete 64-bit Connection Session ID
   before admitting work or accepting results. Disconnect retires pending TX,
   decoder state and connection-local requests. Asynchronous operations retain
   their original connection and request IDs. The full Boot ID remains
   available to recovery and ownership checks. The connection ID is a stale
   frame fence for the trusted CDC link. A collision between two specified
   openings on independently seeded boots has probability approximately
   1 in 2^64.

The device assigns the connection ID independently of the host nonce. Reusing
the nonce directly would allow a recorded HELLO followed by its matching
STATE_PROBE to reestablish the old identity on a same-boot reopen. The
recorded probe would still carry the current full Boot ID. The device's
sequence gives such a HELLO a new challenge and rejects its old probe and
application frames. A replayed HELLO can still occupy the confirming phase
until the adapter closes and reopens. This handshake is a freshness check
on a trusted transport.

Request IDs increase from 1 through 4,294,967,295 within a connection. Submit new
requests in wire order. A priority STOP may bypass queued application work after admission.
A scheduler that moves STOP ahead of unsent requests must assign IDs in final
wire order or retire those skipped IDs. The tracker allows four outstanding
normal requests and one independent priority request. An accepted ID occupies
its slot until a terminal result. A new ordered ID consumed by Busy stays
retired. The device rejects older or duplicate IDs as stale without executing
them. The host ignores results for retired IDs and does not retransmit requests.
On exhaustion, settle outstanding work or record uncertainty and establish a new
connection before issuing new IDs. Pass the original connection ID to result production
and retirement so a delayed callback cannot settle a new connection's request.

STOP admission tests the identity and ordering checks and owns the dedicated
priority slot. Ignore out-of-scope STOP frames, including a stale connection ID.
A device adapter must separately preserve priority dispatch, cancellation of
deferred transport work, checkpoint sequencing and completion semantics. The
foundation changes neither playback nor storage state.

## Pattern messages

The table lists the Pattern payload fields in wire order. Integers are unsigned and little-endian.
A context stamp contains the activation, stable Pattern ID and applied edit
revision, each u32. Pattern zero denotes the baseline when the target owner has
no contextual Pattern. Application IDs retain the existing boot-scoped
high-water marks.

| ID | Name | Sender | Additional payload |
| --- | --- | --- | --- |
| 11 | PATTERN_BEGIN | Host | kind u8, rows u8, channels u8, entry u8, application ID u32, context stamp, tempo, sparse count or target mode u32, target stable ID u32 |
| 12 | PATTERN_COMMIT | Host | complete-object hash u32 |
| 13 | PATTERN_READ | Host | expected context stamp, view u8 |
| 14 | PATTERN_QUERY | Host | application target ID u32, zero for coherent current state |
| 61 | PATTERN_STATUS | Device | application ID u32, result u8, publication status u8 |
| 62 | PATTERN_READ_BEGIN | Device | context stamp, rows u8, channels u8, tempo in hundredths u32, echoed view u8 |
| 63 | PATTERN_READ_END | Device | complete snapshot hash u32 |
| 64 | PATTERN_STATE | Device | context stamp, published ID u32, pending edit ID u32, pending target ID u32, pending stable Pattern ID u32, next publication ID u32, next preview ID u32, pending entry row u8, contextual-only u8 |
| 65 | PATTERN_RECEIPT | Device | same fields as PATTERN_EVENT, or the compact historical DONE layout below |
| 90 | PATTERN_EVENT | Device | phase u8, player status u8, application ID u32, stable Pattern ID u32, activation u32, replacement ID u32, outgoing edit ID u32, absolute tick u64, sample position u64, entry row u8 |
| C1 | PATTERN_BLOCK | Host | first ordinal u16, packed cells |
| C2 | PATTERN_READ_BLOCK | Device | first ordinal u16, packed full cells |

The transfer begins with one admitted normal request. Its blocks and COMMIT
carry that request ID and connection ID. One read/query owns one normal request through
its terminal reply. A command STATUS with Completed and publication status
Ready reports that the transfer was queued for the audio owner. The application
ID correlates audio notices. Unsolicited EVENT uses request zero. A RECEIPT
echoes the query ID and carries the existing target outcome. A query of the
currently accepted target returns ACCEPTED from the live target lease even
after its original receipt leaves the bounded history. FIFO event
delivery preserves outgoing edit before transition commitment. A state query
returns Busy during unsettled reconciliation.

Kind values are 0 publication, 1 full preview, 2 sparse preview and 3 prepared
target. Publication, full preview, prepared target and full readback use
exactly 32 rows, 1–8 channels and implicit count rows × channels. Only
publication may carry a tempo. Target uses the same word for activation
intent. Zero selects the existing Playing/Paused workflow. One explicitly
requests activation while Stopped. All other Target values are rejected.
Targets carry a nonzero stable ID from the retained working Tune and entry
zero. BTX validates the ID against its Tune and projects the complete draft
with the current instrument map. Both Target modes use the dimension and
cell hash without a tempo field.

Stopped activation requires a retained Tune, settled editor data, an idle
handoff and the exact activation, Pattern and edit base at BEGIN and
COMMIT. The receiver rejects a transport-mode mismatch. A late zero-mode
request cannot activate after STOP. COMMIT readiness means queued work.
Phase 7 confirms activation with tick, sample and entry all zero because
there is no playback occurrence. The next explicit START uses row zero.
The existing occurrence, state query and contextual readback reconcile
editor ownership. Activation leaves POS and the saved checkpoint intact.

This is an opt-in extension of the existing USB 2.1 Target layout. Existing
hosts send zero and retain their existing behavior. Earlier firmware
rejects mode one at BEGIN with Dimensions. The updated host retains the
old active editor context on that rejection. No negotiation or retry using
a different mode is required.
Other kinds set target stable ID and entry to zero. Sparse preview uses zero
rows/channels, a u16 count in the low half of the tempo field and zero upper
half. The sparse base revision must still match at COMMIT. A prepared target
can coexist with outgoing edits and is revalidated by the production prepared
plan and audio-owner handoff.

Each block has at most 64 cells. Full triples are note, instrument and note-off
timing, all u8, in row-major order. Sparse records are row and channel u8
followed by the same triple. Sparse coordinates strictly increase. Ordinals
start at zero and each block must continue exactly at the next ordinal.
Full blocks use up to 210 payload bytes. Sparse blocks use up to 338.
Existing validators enforce cell bounds, dimensions, coverage, timeouts and
FNV-1a32 object integrity. Publication hashes the existing dimension header
(and tempo where supplied) then cell triples. Sparse hashes the application
ID, base revision and count then sparse records. Readback uses the existing
version-2 snapshot hash including tempo.

Event phases are 0 publication applied/rejected, 1 preview accepted/rejected,
2 preview applied, 3 preview superseded, 4 outgoing preview, 5 target
accepted/rejected, 6 target canceled/replaced and 7 transition committed.
Player and publication statuses retain their existing numeric definitions.
For a query, phase 7 (COMMITTED) reports the latest confirmed transition with
its complete occurrence, including the resulting activation. Phase 8 (DONE)
is a historical PATTERN_RECEIPT only. Its 14-byte payload consists of phase u8, success status u8, application ID u32, stable Pattern ID u32 and
originating activation u32. It carries no occurrence fields. The host records
DONE as feedback and leaves the active context, retained occurrence and editor
handoff state unchanged. A query for an outcome outside the retained history
and live leases uses OutcomeUnknown.

Only transition commitment changes the target activation. The context stamp
in authoritative state and verified readback remains required for editor owner
reconciliation.

The device borrows existing publication or preview staging for uploads.
Readback takes the existing frozen copy into idle preview staging and holds
its lease through the last block and hash. View 0 selects applied working
cells and view 1 selects an existing pending preview. The stamp identifies
the selected edit. Only applied readback qualifies for handoff verification.
An activation or selected edit change during
readback rejects the request. The host assembler promotes only a complete
verified image. Existing application ownership checks govern handoff. The
adapter invalidates verification on link loss and retires requests on terminal
replies, timeout or disconnect. Disconnect and STOP discard unsubmitted work.
Audio acknowledgements retire submitted storage and accepted target leases.
The adapter supplies existing foreground admission and STOP dispatch and
advances sender cursors only when it owns space for a frame. Serialization
uses the 576-byte RX/TX areas and a borrowed transfer slot.

The Pattern path is exercised through native devices and host fixtures.
Production CDC dispatch and physical timing qualification follow the
coordinated cutover.

## BTT transfer messages

A binary BTT link attaches after STATE_CONFIRMED. The existing bulk pump owns
the four receive slots, cumulative credit, source/sink scheduling, partial
writes, integrity verification and commit barrier. The byte stream carries one
object at a time. OPEN consumes a normal request ID. That ID serves as the
connection-local transfer handle for every subsequent record in either
direction. Every record validates the current nonzero connection ID. OPEN alone carries the separate 16-byte application
operation ID. A competing OPEN can receive a bounded Busy status on its own
handle. It cannot rebind the active transfer. Retired
handles and frames from a previous connection are ignored.

| ID | Name | Payload |
| --- | --- | --- |
| C0 | TRANSFER_DATA | offset u32 and 1-512 object bytes |
| C3 | TRANSFER_OPEN | direction u8, application operation ID 16 bytes, descriptor |
| C4 | TRANSFER_ACCEPT | initial cumulative credit u32, descriptor |
| C5 | TRANSFER_WINDOW | accepted u32, grant u32, staged u32 |
| C6 | TRANSFER_END | total u32, raw CRC32 u32 |
| C7 | TRANSFER_VERIFIED | total u32, raw CRC32 u32 |
| C8 | TRANSFER_COMMIT | empty |
| C9 | TRANSFER_RESULT | result u32, outcome record |
| CA | TRANSFER_CANCEL | empty |
| CB | TRANSFER_CANCELLED | empty |
| CC | TRANSFER_ERROR | fault u32, outcome record |
| CD | TRANSFER_STATUS | status u32, outcome record |
| CE | TRANSFER_KEEPALIVE | staged u32, phase u8 |

Fields are little-endian. Direction 0 downloads to the host and direction 1
uploads to the device. Descriptors reuse the existing transfer descriptor
encoding. It contains object and reserved u16, revision u64, total, raw CRC,
BTT CRC, base-present, base length and base CRC u32, path length and reserved
u16, and the bounded path bytes. Reserved fields are zero. The outcome record
reuses accepted, staged, total, raw CRC and flags u32, object and path length
u16, and revision u64. The binary fixture uses the fixed empty-path outcome
record. Adapter-specific file paths and commit authorization retain their
existing validation.

DATA payload capacity is 512 native bytes and maximum credit is 2,048 bytes.
DATA has consecutive byte offsets and uses 512 bytes per slot except the final
short block. Credit advances after staging complete slots. WINDOW provides
separate received and staged positions. Source and sink calls remain subject
to the existing foreground step and byte budgets. Keepalive does not extend
the progress deadline. The START/STOP transport workflow remains separate.
STOP has the foundation priority slot, can pass stalled transfer credit and
waits for an already-owned frame suffix or an earlier queued OPEN.

END and VERIFIED bind the exact length and raw CRC. The sink independently
validates native BTT and its stored CRC at the existing verification point.
VERIFIED leaves uploads in private staging. An explicit commit request crosses
the existing pump barrier only through an application adapter that permits
commit. The wire confirmation confers no playback, ownership or persistence
authority. Download finishes after VERIFIED. Unfinished transfer cleanup
uses the existing Cancel/Abandoned callbacks. Failure can leave retained or
unknown work, especially after commit has been sent. Recovery uses the
durable application identity and its owner, with no automatic mutation replay.

The binary adapter is used by native fixtures. Production retains its deployed
CDC application path until coordinated cutover. Session ownership, checkpoint
commands, storage admission and durable outcome queries are separate migration
work.

## Read-only MOD download

USB 2.1 retains its existing handshake. A host that needs MOD download probes
Storage operation 23 after STATE_CONFIRMED. The request uses the normal
seven-byte Storage prefix with zero cursor, flags and path length. A peer
without this operation may ignore it. The host retires the probe after two
seconds, keeps normal native operations available and negotiates again on a
new connection.

The Storage reply is 32 bytes, with the usual echoed request and connection IDs.

| Offset | Field | Step 9C.2 value |
| ---: | --- | --- |
| 0 | Operations, layout, status, reserved (four u8) | 23, 1, 0, 0 |
| 4 | Feature mask u32 | 1, read-only download |
| 8 | Max MOD bytes u32 | 8,388,608 |
| 12 | Max BTT, WAV, report and total publication bytes (four u32) | All zero |
| 28 | Max WAV slots and destination basename bytes (two u8) | Both zero |
| 30 | Max source path bytes u16 | 255 |

After negotiation, object 4 uses direction 0 and descriptor selector
`scope u8, SD-relative source path bytes`. Scope is 0 for this standalone
download. The path has conservative FAT syntax and a case-insensitive
`.mod` extension, with no NUL or leading slash. Reserved and private
components and directory entries are rejected. OPEN has zero revision,
length, CRCs and base fields. ACCEPT echoes the exact selector and returns
the opened regular file's length from 1 to 8,388,608 bytes, with zero
revision, CRCs, base fields and initial device credit. Maximum OPEN and
ACCEPT payload sizes for this selector are 313 and 300 bytes.

Step 9C.2.2 found that the original descriptor decoder allowed only 245
selector bytes for object 4, including the scope byte. A 244-byte source path
reached the device's file admission check, while 245- and 255-byte source
paths received no correlated OPEN reply. Step 9C.2.3 corrects the shared
OPEN and ACCEPT decoder to admit the full 256-byte selector. Native wire
tests cover a complete download and a correlated missing-file error at the
255-byte source path boundary. On Teensy 4.1 with FAT32, Step 9C.2.4
confirmed correlated missing-file errors at 244, 245 and 255 bytes and
rejection at 256 bytes. The same run verified repeat Joes04 downloads,
active cancellation, CDC disconnect recovery and priority STOP with
transfer credit exhausted. exFAT and a full 8 MiB physical transfer
remain deferred.

The endpoint is read-only and requires Stopped transport and settled storage.
A checked SD lease prevents competing writes, and the foreground admission
gates reject restart and conflicting work while the file is owned. DATA,
WINDOW, END and VERIFIED use the existing transfer records and 512-byte
blocks. The device reads through one handle sequentially into the existing
send slot and checks the length and media identity, with no preliminary
whole-file SD CRC pass. The host closes, reopens and verifies its private
temporary file against the END byte count and raw CRC before sending VERIFIED.
The transfer then releases ownership. Cancel or disconnect retires the
candidate and releases the handle when close succeeds. An uncertain device
close fences ownership until reset. A retry is an explicit new transfer from
offset zero. STOP retains its existing priority slot.

### Private MOD import staging

Step 9C.3a implements private staging for the SD-sourced MOD profile. The
production CAPS reply still advertises bit 0 (read-only download). The
staging transaction requires a validated bit 0 and bit 1 CAPS reply on
the current connection. Native harnesses exercise that contract with
synthetic media and capabilities. Production bit 1 remains disabled
pending directory publication and reconciliation in Step 9C.3b.

The staging profile uses the existing seven-byte StorageCommand prefix.
The cursor and flags are zero. Only BEGIN uses the name field, which is an
ASCII Tune basename of 1–63 bytes matching `[A-Za-z0-9][A-Za-z0-9_-]{0,62}`.

| Selector | Body after the prefix and any name | Request bytes |
|---|---|---:|
| 24 BEGIN | Import ID[16], mode u8 (0), card CID[16] | 40 + name length |
| 25 DECLARE | Import ID[16], 33 entries of length u32 and raw CRC u32, embedded BTT CRC u32 | 291 |
| 27 ABORT | Import ID[16] | 23 |
| 28 STATUS | Import ID[16] | 23 |

Replies use selector u8, layout u8 (1), state u8, error u8, flags u8,
failing entry u8 (255 if absent), reserved u16, echoed import ID[16],
completed and expected masks (u64 each), declaration CRC u32 and zero
detail u32. The declaration CRC covers the 268 bytes after the import ID.
Flags report known and present facts for the private and final directories
in bits 1–4. The rename-attempted bit remains zero in 9C.3a. Staging uses
states None (0), Declaring (1), Receiving (2), Ready (3), Aborted (6) and
Failed (7).

| Error | Meaning |
|---:|---|
| 0–3 | OK, Busy, transport not Stopped, invalid or reserved path |
| 4–9 | Malformed manifest, collision, capacity, unknown or stale scope, wrong asset, missing asset |
| 10–13 | Storage I/O, length or CRC mismatch, typed validation, BTT reference mismatch |
| 14–18 | Too late, uncertain storage outcome, unsupported, timeout, media change |

One reservation pins stopped admission, connection identity and current
media through the source and asset transfers. STATUS uses fresh request
IDs and has no effect on the 30-second idle expiry. Bulk CANCEL settles
any current file transfer before the reservation is released. The current
boot can report the latest retained outcome for the matching ID and CID.
Failures, cancellation and expiry retain private files for inspection.
Priority STOP uses its independent lane.

Object 4 scope 1 inserts the 16-byte import ID after the scope byte.
The path limit is still 255 bytes. Maximum selector, OPEN and ACCEPT
lengths are 272, 329 and 316 bytes. The device requires the same live
BEGIN and successful source VERIFIED settlement before DECLARE.

Object 5 uses direction 1 and the 18-byte selector `kind, slot, import
ID[16]`. The fixed pairs are BTT (0,0), WAV (1,1–31) and report (2,0).
OPEN and ACCEPT carry 75 and 62 payload bytes. OPEN supplies declared
length and raw CRC, plus the embedded BTT CRC for BTT only. Revision and
base fields are zero. The same 512-byte DATA blocks, 2,048-byte credit
window and 36-byte RESULT, ERROR and STATUS records apply. Each file
undergoes checked close, reopen, stored-byte CRC and typed validation
before VERIFIED. Per-file COMMIT and RESULT record the completed bit.
Ready means every declared file completed in the private directory.
The staged files and limits are specified in the [file format
reference](FILE_FORMATS.md#private-mod-import-assets).

The host staging client records completion separately from its latest
Ready observation. It refreshes the observation with STATUS on the
admitting connection. A non-Ready, failed or unconfirmed reply retires
that observation. Connection loss and a device reset also retire it.
Same-boot reconnect can inspect retained facts. A different boot cannot
confirm those facts. The device retires a Ready reservation when a status
request observes the idle deadline or a changed media identity, including
between foreground media polls. The device remains the authority for
admitting any future directory mutation.

## Session ownership and recovery

Session commands use ID 20 and replies use ID 66. Both carry a nonzero request ID and the current Connection Session ID in the envelope.
A command then carries an operation u8 and the fields below. A reply echoes the
operation as u8 followed by status u8, then any completed detail. Status values
are 0 Rejected, 1 Completed, 2 Pending, 3 Busy, 4 OutcomeUnknown and 5 Diverged.
Numeric fields are little-endian. The session codec uses the normal request
window.

| Operation | Command fields | Completed detail after reply status |
| --- | --- | --- |
| 0 STATE | Empty | checkpoint summary, lineage 16 bytes, persisted u8 |
| 1 RESTART | Empty | checkpoint summary, lineage 16 bytes, persisted u8 |
| 2 RELEASE | activation, edit, checkpoint BTT CRC (u32 each) | Empty |
| 3 CLAIM | proof sequence u32 | Empty |
| 4 RECOVERY_INFO | Empty | activation, offer stamp, stable Pattern, ordinal, bytes, BTT CRC (u32 each), then 0–255 raw destination bytes |
| 5 RECOVERY_APPLY | activation, offer stamp (u32 each) | Empty. Successful admission returns Pending. |
| 6 RECOVERY_STATUS | APPLY request ID u32 | Empty |
| 7 CHECK_CURRENT | generation, stable Pattern (u32 each) | digest, published revision, working revision, published tempo, working tempo (u32 each) |
| 8 CHECK_BOOT | generation, stable Pattern (u32 each) | same as CHECK_CURRENT |
| 9 STARTUP_METADATA | Empty | native session boot result, view row, channel, field and header (u8 each) |
| 10 ESTABLISH_LINEAGE | Nonzero proposed identity (16 bytes) | retained identity (16 bytes), persisted u8 |

STARTUP_METADATA reports the existing boot session result and saved editor
view. A valid saved session reports OK. Missing, invalid and unsupported
results keep their existing startup selection semantics. The operation
does not load a Tune or change session ownership.

ESTABLISH_LINEAGE uses the existing foreground lineage admission policy.
It fills an empty ephemeral lineage and never replaces an established
identity or writes to storage. A protected context or an ephemeral-only
admission returns an all-zero identity and a clear persisted flag without
changing the retained lineage.

The checkpoint summary contains activation, stable Pattern, working edit,
release proof sequence, published revision, generation, BTT byte length,
raw CRC and native BTT CRC (all u32), followed by tempo in hundredths u16 and
mute mask u8. STATE reports the live identity. A zero sequence indicates no
current restart proof. The persisted lineage flag is independent of the
release proof. Lineage bytes represent the same existing 32 hexadecimal
digits used by BTSC. RECOVERY_STATUS is correlated to the submitted APPLY on
its original connection. A later connection reconciles authoritative state.

Contextual checkpoint preparation and commit reuse BTT transfer OPEN and
COMMIT for object 3 and the existing 329-byte contextual descriptor. The
descriptor contains C, activation u32, the exact 320-byte BTSC header, and
working edit u32. The BTT body is native file data. The existing contextual
guard validates stopped transport, active Pattern and edit, mute, and the
absence of pending Pattern work. The storage adapter rechecks at commit.
VERIFIED alone leaves private staging. A successful RESULT follows the
existing checked commit and supplies the facts for a writer-bound restart
lease. An unchanged verified checkpoint may be released without a new
transfer or rotating rollback files. STOP remains the primary checkpoint
trigger, and normal close the secondary trigger.

RESTART opens the read lease and supplies the current released proof and persisted
lineage from one checked state view. A separate STATE request is unnecessary
for a successful same-boot adoption. A successful CLAIM needs a
checkpoint-bound download completed and verified on that reader's connection,
and the existing device checks for the stopped activation and canonical
checkpoint. BTX also verifies the native BTT and contextual Pattern readback
before granting editor ownership. The original CLAIM and at most two retries
are spaced by 250 ms. A binary retry uses a fresh envelope request ID on the
same connection and the same proof sequence. The existing lease replays a
successful identical claim without transferring ownership again. Connection
loss or an unconfirmed outcome requires rechecking application state.

RECOVERY_INFO prepares a checked offer for a stopped protected context.
Cancel is a host decision with no mutation command. APPLY requires the same
connection, activation, working edit and offer stamp, then enters the checked
stopped loader. Recovery admission is distinct from authoritative completion.
The loader reopens the canonical checkpoint and checks its stamp before
activation. The existing recovery path preserves canonical and rollback data.

Binary session exchanges use native fixtures. The existing production path
uses the shared typed checkpoint, release and recovery checks through its
deployed dispatcher. Binary CDC hookup and physical verification follow
coordinated cutover.

## Storage browsing fixture

Storage commands use message ID 30 and storage replies use ID 67 (hex).
Both use the shared Connection Session ID,
ordered request admission, and priority STOP slot.

The command then carries operation (u8), FAT cursor (u32), flags (u8), path
length (u8), and exactly that many path bytes. Operations 0 through 3 are
Pattern list, Tune list, fixed Sample list, and Sample browse. The first
three require empty paths and zero flags. The fixed Sample list reads
the SD root directory `/Samples` and returns filenames relative to that
directory. It does not create the directory or fall back to another path.
Sample browse uses the existing
absolute FAT path validator, up to 255 bytes, without escaping or a NUL
terminator. Flag bit 0 requests parent fallback at cursor zero. Bit 1
selects Sample filtering and WAV metadata. The cursor is an opaque byte
position and must be 32-byte aligned.

A reply then carries operation (u8), status (u8), next cursor (u32),
scanned count (u8), fallback reason (u8), flags (u8), first record index
(u8), directory length (u8), directory bytes, and packed records. Status
values 0 through 5 mean OK, busy, missing, I/O error, not a directory,
and invalid path. Flag bits 0 through 2 mark first frame, last frame, and
end of directory, respectively. The resolved directory appears only in
the first fragment of a Sample browse page. The caller treats a page as
complete after its last fragment and may use that page's next cursor for
a new request even when the page contains zero records.

Each record carries kind (u8), name length (u8), and basename bytes.
Kinds 0, 1, and 2 mean file, directory, and file with WAV facts. WAV
facts occupy 11 bytes in order: validator status (u8), sample rate (u32),
format (u16), channel count (u16), and bits per sample (u16). Names use
the existing directory-entry validation. Integer fields are little-endian.
A page contains at most eight entries and uses the existing bounded
scanners. A frame groups contiguous records until another would exceed
the 512-byte payload. There is no separate per-entry request.

The browser sender retains the existing completed page while a fragment is
blocked. Only an accepted fragment advances the record index. The host
assembles fragments into its staging page and publishes after the terminal
fragment. Each fragment must echo the original page cursor, scan count,
fallback and end-of-directory facts. A different request or connection ID cannot
complete the staged page.

Operation 23 is the [read-only MOD capability query](#read-only-mod-download).

Operations 4 and 5 are SD status and a readiness wait. Both use a zero
cursor, no path and no command flags. A reply is a single empty page with
first and last set. Additional statuses 6 and 7 mean SD unavailable and
readiness timeout. The wait uses the existing five-second readiness timer.
A decision remains fixed while transmitting the reply.

Operation 6 inspects a named Tune. The path is relative and must pass the
existing named Tune target validator. The reply contains the opcode, native target status (u8), size (u32), raw CRC (u32) and BTT CRC
(u32). Only a validated target carries nonzero integrity facts.

Operation 7 binds a named Tune on the checked staged-upload path. The
command appends the transfer operation ID (16 bytes), size, raw CRC and
BTT CRC (u32 each), expected-present (u8), and expected base size, raw CRC
and BTT CRC (u32 each) after the relative target path. Its bind identity
is the envelope request ID. Binding does not commit the upload.

Operation 8 queries a retained staged-upload outcome by transfer operation
ID (16 bytes). It has a zero cursor and no path or flags. Replies to
operations 7 and 8 contain the opcode, native commit state (u8),
operation ID (16 bytes), original bind ID, size, raw CRC, BTT CRC, storage
outcome and artifact mask (u32 each). An unknown outcome carries the
queried operation ID and zero numeric facts. The codec and checked
staged-upload adapter do not add reset-safe save receipts or replace the
production direct writer.

Operations 9 and 10 are stopped named Tune Load and Load cancellation.
Load carries a valid relative Tune path. Cancel carries the nonzero
original Load request in the command cursor field and has no path or flags.
The reply carries the opcode (u8), load result (u8), target Load
request (u32), and generation and selected Pattern (u32 each). Result
values 0 through 4 are complete, rejected, failed, cancelled and outcome
unknown. Only terminal Load completion carries the generation and Pattern.
A successful cancellation acknowledgement means cancellation was admitted.
The original Load reports cancellation after stopped-loader cleanup.

Operation 13 creates an unnamed native 32-row Tune. The storage prefix has
zero cursor, flags and path length and is followed by the new 16-byte Tune
identity. The all-zero identity is invalid. The existing admission and prior
checkpoint rules apply. Completion uses the same reply layout as named
Tune Load, with operation 13 and the New Tune request ID as the target.
Success is reported after the existing stopped loader and its New Tune
checkpoint step finish. BTX reconciles an unconfirmed replacement before
sending further edits or attempting another New Tune.

Operation 14 reads the settled Tune's stable Instrument map in pages of up
to eight slots. Its cursor is a zero-based slot from 0 to 98. Path and flags
are empty. The reply contains the opcode and storage status u8, generation
and selected stable Pattern u32, echoed cursor u8, count u8, then count
stable Instrument IDs u32. A zero stable ID denotes an undefined slot. A
Busy reply has zero generation, Pattern and count. During verified restart
adoption the device reports the Pattern selected by the restart proof.

Operation 15 reads the retained Tune context. Cursor, flags and path are
empty. Its reply contains the opcode and storage status u8, generation and
selected stable Pattern u32, destination byte count u8, and raw relative
destination bytes. An unnamed Tune has a zero-length destination. A Busy
reply has zero generation, Pattern and destination length. As with the map,
a verified restart read reports the restart proof's selected Pattern.

Operations 16 and 17 read private cleanup state and request a cleanup
retry. Both use zero cursor, flags and path length. Their replies contain
the operation u8, storage status u8, existing cleanup code u8, pending
flag u8, retained count u32 and three zero reserved bytes. A retry status
of OK confirms admission through the existing storage owner. It does not
confirm that cleanup has finished.

Operations 18 through 21 apply the existing runtime Pattern operations.
Operation 18 takes a validated development Pattern selector. Operation
19 takes 32 rows in the cursor, or zero for the default 32-row blank
development Pattern. Operation 20 takes a relative standalone Pattern
path. Operation 21 restores the existing runtime Pattern session file.
Flags are zero for all four. Operation 19 and 21 have no path, and only
operation 19 can have a nonzero cursor. The reply contains the opcode,
state and native Pattern file result u8, the device publication ID u32
and four zero reserved bytes. State 0 is Submitted, 1 is Applied and 2
is Rejected. Only the matching audio acknowledgement permits an Applied
reply.

Operation 22 reads the mounted SD media facts through the existing
stopped diagnostic gate, with zero cursor, flags and path length. The
reply contains the opcode and storage status u8, the raw 16-byte CID,
sector count u32, FAT type u8 and sectors per cluster u32. Busy and I/O
failure replies contain zero media fields.

Operation 11 reads a standalone Pattern through the checked storage
adapter. It carries a relative Pattern path, zero cursor and zero flags.
Success streams the existing binary Pattern readback family under the
same request and selected context. A storage failure uses an 11-byte
StorageReply payload with the opcode, native Pattern file result
(u8) and nine zero bytes. Operation 12 cancels an active Pattern file read.
Its cursor carries the original read request and the path and flags are
empty. Its reply uses the Load cancellation layout with zero generation and
selected Pattern. A cancellation must match the running read and its connection ID.
The host can discard a prepared import before publication. Once submitted,
the original Tune stays installed until a new current-connection readback
request confirms the exact activation, Pattern, applied revision, cells,
and destination Tune tempo. A lost or expired application result is unknown.

The primary direct-write flow uses object-3 BTT destinations with selector
T for named Tune Save and Save As and P for standalone Pattern export.
The selector is followed by the stopped context generation (u32) and the
NUL-terminated relative destination. T retains the checked base fields and
the single previous named BTT backup. P has zero base fields and no
automatic backup. Transfer completion is correlated by the existing binary
BTT handle and operation identifier. The host checks ACCEPT against the
frozen descriptor and updates the named baseline and destination only after
a checked successful completion for the original document lifetime.
A checked error reports failure. Cancellation acknowledgment closes the
transfer and does not imply that any already written bytes were restored.
A missing result is unconfirmed and does not authorize replay. The named
backup is a recovery artifact and does not establish a reset-safe receipt.

## Instrument fixture messages

Instrument commands (0x40) use an ordinary request slot. Replies (0x68)
echo the request and connection ID. Both payloads start with a one-byte operation. Readback, waveform and audition replies then
carry a status byte. Status values
are 0 for OK, 1 for busy, 2 for stale, 3 for unavailable, and 4 for failed.
Multi-byte fields are little-endian. The resource and WAV paths are raw
validated relative path bytes whose length is given by the payload size.

| Op | Command fields | Successful reply fields |
| --- | --- | --- |
| 0 Identity | slot u8 | slot u8, type u8, availability u8, resource path or a single hyphen |
| 1 WaveOpen | slot u8, WAV path | transfer u32, token u32, frames u32, rate u32, channels u8, bits u8, file bytes u64, prefix digest u64, PCM offset u32, prefix bytes u32 |
| 2 WaveNext | transfer u32, offset u32 | transfer u32, token u32, offset u32, PCM bytes |
| 3 WaveResume | transfer u32, offset u32 | same as WaveNext |
| 4 WaveRange | transfer u32, offset u32, byte limit u16 | same as WaveNext |
| 5 WaveCancel | transfer u32 | transfer u32 |
| 6 Parameters | slot u8 | slot u8, type u8, MIDI channel u8, Sample root u8, Sample fine tune u8 |
| 7 AuditionStart | WAV path | target u32, detail u8 |
| 8 AuditionCancel | target u32 | target u32, detail u8 |
| 9 VisitBegin | visit fields below | visit fields, result u8 |
| 10 VisitKeep | visit fields | visit fields, result u8 |
| 11 VisitRestore | visit fields | visit fields, result u8 |
| 12 VisitTune | visit fields | visit fields, result u8 |
| 13 VisitReplace | visit fields and optional WAV path | visit fields, optional WAV path, result u8 |
| 14 Collection | zeroed visit fields | zeroed visit fields, count u8 |
| 15 Define | slot, type, optional WAV path in visit layout | echoed fields, result u8, count u8 |
| 16 Relink | slot, Sample type, WAV path in visit layout | echoed fields, result u8, count u8 |
| 17 Replace | slot, type, optional WAV path in visit layout | echoed fields, result u8, count u8 |

Waveform errors include the transfer ID without PCM or metadata. The
WaveOpen request ID names the transfer. Each credit and cancellation uses a
fresh envelope request ID and carries the original transfer ID. The
receiver matches the request, transfer, source token, byte offset and
connection ID before using a block. PCM blocks borrow the frame buffer.
Stopped playback allows up to 496 native PCM bytes per block. The
staged SD read writes directly to the existing packet scratch and clips
the last block to complete PCM frames. Playback allows 64 bytes per 25 ms.
Cancellation
invalidates the pull state for the matching transfer and connection ID. The
independent STOP slot remains available during waveform credits.

The AuditionStart request ID names the audition. A newer start retires
the previous start when applied on the device. The host abandons the
previous result when building its replacement command. AuditionCancel
retires the named start on the device only when it matches the current
start and connection ID. The matching successful cancel response retires the
host's start slot. Disconnect clears request ownership and cancels the
device audition job.

The fixed visit fields after the operation are Tune generation u32,
visit ID u32, stable Instrument ID u32, four process identity u32 words,
slot u8, Sample root u8, cents u8, Instrument type u8, and MIDI channel
u8. Begin and Keep leave slot-specific fields zero. Restore, Tune and
Replace require a stable ID for the slot. Replace carries a validated path
for Sample. The reply echoes the original context and ends with the
existing Instrument operation result code. The receiver checks the
frozen command and the current Tune and stable ID before accepting it.


The stopped mutations use the existing Instrument collection, WAV
preparation and binding installation. Define requires the current trailing
slot, and Relink requires an existing Sample definition. The owner
supplies the stopped storage admission gate. Collection and stopped
mutation replies use a count from 0 to 99.

Retained visit operations use the stopped loader's accepted musical
generation and stable Instrument map. The retained live replacement
policy applies to an existing Sample with a Sample candidate. Escape
restores the original binding and metadata before ending the visit.
Connection loss rolls back unconfirmed changes before a new visit is admitted.
A lost result retires the request and leaves the outcome unknown. A
later reply for that request cannot retroactively settle the operation.

The binary waveform fixture uses BTX's existing overview/refinement
scheduler, fingerprint hydration and PCM cache updates. One outstanding
foreground credit waits for the caller's refill, control and TX gates.
The waveform cursor advances after acceptance into TX.

## Transport and telemetry fixtures

The transport fixtures call the existing audio-owner controller in the
foreground. The production CDC dispatcher continues using its current
exchanges until the coordinated cutover. Wire integers are unsigned
little-endian.

| Operation | Value | Command argument |
| --- | ---: | --- |
| Query | 0 | Empty |
| Start, Pause, Continue | 1, 2, 3 | Empty |
| Tempo | 4 | u16 in hundredths of BPM |
| Mute | 5 | u8 channel mask |
| Volume | 6 | u8 percent |
| Gains | 7 | Eight u24 Q16 values, including unity 65536 |
| Diagnostics | 8 | Empty |
| Device facts | 9 | Empty |
| Audio selection | 10 | u8 route in bits 0 and 1, channel swap in bit 2 |
| MIDI delay read, set | 11, 12 | Empty for read, u8 milliseconds for set |
| Clock GET | 13 | Empty |
| Clock SET | 14 | GET request ID u32, UTC seconds u32, quality u8, offset code u16 |

Clock replies carry the operation u8, status u8, current UTC seconds u32
and current quality u8. Status values are STATE (0), APPLIED (1), KEPT (2),
STALE (3), INVALID (4) and BUSY (5). GET returns STATE or STALE.
SET uses a fresh request ID and references its GET on the same connection.
It consumes that GET once, within 5,000 monotonic milliseconds. A BUSY
reply leaves the GET available within that deadline. A new accepted GET
supersedes the previous GET. Disconnect clears the pending GET.

The existing RTC service accepts dates from 2020 through 2099 and terminal
offsets from −840 to +840 minutes, encoded as offset minutes plus 840.
Quality values are unknown (0), plausible retained RTC (1), host-supplied (2)
and host-supplied with observed OS synchronization (3). SET accepts quality
2 or 3. KEPT preserves the higher-quality UTC clock and updates the valid
terminal offset. Clock service runs in the foreground and FAT timestamps
continue using the terminal offset. The clock does not drive playback timing.

Operations 0 through 7 return the operation, u8 controller admission, u8 player
result, position, u16 applied tempo, u16 published tempo, u32 current Q16
volume, u8 mute mask, u8 volume percent and eight u24 channel gains. A
foreground completion waits for the audio acknowledgement or the existing
tempo/mute settlement snapshot. BTX can query confirmed state after a missing
result. A late reply cannot complete a retired host request or reverse a
newer acknowledged STOP.

STOP remains 0x10 with the foundation's independent priority slot. It can
be admitted with all normal slots occupied. The foreground retries a full
controller FIFO and sends the terminal RESULT after consuming the audio
acknowledgement. TX refusal retains the pending result. The driver routes
Pattern cancellation/commit notices through the existing ownership flow
and continues using the existing STOP checkpoint policy. The fixture
exercises the original playback controller and audio acknowledgement path.
The binary adapter correlates the audio acknowledgement with a boot-scoped
controller ID. The shared link validates the epoch and retires the priority
slot, then reports its terminal result to the BTX owner. BTX consumes that
completion once to apply stopped transport state and schedule its normal
checkpoint. An Accepted response alone leaves both steps pending.

Device facts and audio/MIDI delay replies contain the operation, ten
NUL-padded board serial bytes, route, initialization, swap flag, packed MIDI
output, requested delay in milliseconds, effective delay in milliseconds and
an operation-specific condition (all u8 after the board serial).
Diagnostics returns a correlated snapshot of the existing streaming, path,
download, job, audio-memory and MIDI GET counters (u32), the packed MIDI
output state (u8) and nine voice records (eight playback channels and audition).
Each record has u32 position, underrun, EOF, minimum-readiness and hash fields
and a u8 sample flag. The optional debug TX metrics append six u32 fields in
BTSTREAM1 TX order when enabled. The confirmed handshake supplies the Boot ID.

| Telemetry kind | Values after kind | Production cadence |
| --- | --- | --- |
| 0 | Position | 50 ms, also offered after state and lifecycle changes |
| 1 | Eight u16 peaks and a u8 MIDI note activity mask | 40 ms with foreground headroom |
| 2 | Six u32 cycle/callback counters in PERF order | 1 s, skip congested intervals |

Position contains u32 activation, u8 transport, u8 fault, u8 validity, u64
absolute tick, u64 loop index, u8 row, u8 rows and u8 channels. BTX checks
the activation and the position relative to the origin and entry row
from the existing Pattern lifecycle receipt. Outgoing activation samples
cannot update the newly active Pattern. D0054 row replay still comes from
the audio owner, including the loop identity. D0063 Pattern transitions
and D0064 checkpoint priorities remain the controller and session owner's
responsibility.

Transport events carry u32 failures and allocation failures, u8 current
and last fault, u8 player error, u8 packed MIDI output and a zero reserved
byte. A producer advances its reported-state watermark when reliable TX
owns the event. The periodic producer can sample again when admission
opens. The caller grants the borrowed packet buffer and available TX
capacity after servicing reliable control and Pattern/session ownership.


### Startup diagnostics

The device queues these records from retained boot results after link
confirmation. Each record owns a complete frame. Transport results and
lifecycle/ownership traffic have priority over unstarted reports. The
foreground cursor advances only when TX owns the frame and starts over on
a new confirmed connection. The producer uses the existing preparation and
inspection result objects. It needs no additional PCM, SD read or report
buffer. The host can format readable diagnostics from the decoded fields.

| Kind | Fields following the kind byte |
| --- | --- |
| 0 preparation and checksum | Flags u8 (attempted, SD ready, checksum valid in bits 0 through 2), SD result u8, WAV result u8, frames u64, sample rate u32, capacity u64, address u64, PCM checksum u32, optional validated sample path in the remaining bytes |
| 1 inspection | Flags u8 (file size, format, data and duration known in bits 0 through 3, SD ready in bit 4), open result u8, WAV result u8, format u16, channels u16, bits u16, rate u32, file bytes u64, data bytes u64, frames u64, duration us u64, required PCM bytes u64, sample path in the remaining bytes |
| 2 total | Valid u8, total required PCM bytes u64 |

Two preparation records replace the paired WAVPREP/WAVHASH lines for the
two development samples. Three inspection records and a total replace
WAVMETA and WAVTOTAL. Invalid and partial WAV metadata preserve the same
status and known-field flags. The records contain only diagnostic metadata
and the existing PCM checksum.
