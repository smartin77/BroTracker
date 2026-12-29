# Binary USB application wire contract

Version 1.0 is implemented in the shared foundation and exercised by native host
and device fixtures. Production BTX and Teensy still use the existing application
link. The coordinated cutover will use the existing CDC interface and bounded
foreground USB service. USB MIDI, USB audio and native file formats have their
own contracts. See [file formats](FILE_FORMATS.md) and
[reconnect continuity](RECONNECT_CONTINUITY.md).

## Framing

Each zero-delimited COBS record decodes to one little-endian envelope.

| Offset | Size | Field |
| --- | ---: | --- |
| 0 | 1 | Message ID |
| 1 | 1 | Flags, zero in 1.0 |
| 2 | 4 | Request ID |
| 6 | 2 | Payload size |
| 8 | 4 | Connection epoch |
| 12 | 0–512 | Message-specific payload |
| 12 + payload size | 4 | CRC32 over header and payload |

CRC32 uses the same reflected CRC as the bulk link, initialized and finalized
with XOR `0xffffffff`. The current minimum payload is 12 bytes. The cap allows
528 decoded bytes and 532 wire bytes, including the delimiter and worst-case
COBS code bytes. Existing bulk RX and TX arrays each hold 576 bytes. The decoder
keeps only incremental state and writes to caller-owned storage. The encoder
writes directly to the wire buffer. Keep TX and source storage disjoint.

Reject malformed COBS, bad CRC, reserved flags, unknown IDs, incorrect lengths
and disallowed request/epoch combinations before dispatch. Drop an oversized or
broken record through its delimiter. A missing delimiter can consume the next
record as part of the damaged record. The following delimiter restores framing.
Empty delimiters are legal synchronization boundaries. Frame views borrow the
receive buffer and must be dispatched or copied into bounded command ownership
before reuse. Integration must retain foreground byte, time and backend work
budgets from the existing transport.

## Message IDs and payloads

| ID | Name | Sender | Request | Epoch | Payload in wire order |
| --- | --- | --- | --- | --- | --- |
| 01 | HELLO | Host | 0 | 0 | major u16, minor u16, nonce u64 |
| 02 | HELLO_REPLY | Device | 0 | Assigned or 0 on mismatch | major u16, minor u16, echoed nonce u64, boot ID 16 bytes, result u8 |
| 03 | STATE_PROBE | Host | 0 | Assigned | boot ID 16 bytes |
| 04 | STATE_CONFIRMED | Device | 0 | Assigned | boot ID 16 bytes, echoed nonce u64 |
| 10 | STOP | Host | Nonzero | Assigned | boot ID 16 bytes |
| 60 | RESULT | Device | Echoed | Assigned | boot ID 16 bytes, result u8 |
| C0 | TRANSFER_DATA | Transfer sender | Nonzero | Assigned | boot ID 16 bytes, 1–496 opaque bytes |

IDs are hexadecimal. Allocation reserves `01–0f` for link control, `10–5f`
for commands, `60–8f` for responses, `90–bf` for events and `c0–ef` for transfer
records, with `00` and `f0–ff` reserved. This leaves 80 command IDs for families
such as Pattern, transport, BTT, session, storage, instrument and diagnostics.
Allocate records by meaning and direction when migrating each family.
TRANSFER_DATA exercises the bounded codec and takes up to 512 payload bytes
including its boot ID. Transfer dispatch, handle/offset, flow control and
application completion belong to migration. The decoder recognizes only IDs in
the table. Request zero is reserved for uncorrelated control and future
unsolicited events.

Result codes are `1 Accepted` (nonterminal), `2 Completed`, `3 Busy` (unadmitted),
`4 Stale`, `5 OutcomeUnknown` and `6 Incompatible` (HELLO_REPLY only).
HELLO_REPLY uses Completed on a successful version match. A lost link or an
unconfirmed execution may leave the caller with an unknown outcome. Reconcile
using existing operation-specific identities and queries before any new attempt.

## Connection and request lifecycle

1. Start directly in binary mode. On an adapter-confirmed physical open, flush
   old RX and TX queues and partial frames. Create the device endpoint once per
   boot with the platform's fresh nonzero boot identity. The endpoint allocates
   a nonzero monotonic epoch on each physical open within that boot. The host
   uses a fresh nonzero 64-bit nonce on each attempt. On timeout, close, flush
   and reopen before retrying.
2. The device replies with its version, echoed nonce, boot identity and epoch.
   Version 1.0 requires an exact major and minor match. A peer using the fixed
   HELLO layout receives Incompatible with epoch zero on mismatch. Future
   additive minor revisions must explicitly define the compatible minor range
   and keep the fixed handshake layout. A foreign or malformed layout receives
   no reply.
3. The host checks the echoed nonce and version and sends STATE_PROBE for the
   reported boot and epoch. The matching STATE_CONFIRMED echoes the nonce and
   enables host request issuance. This confirms link identity. A coherent
   stopped-state snapshot and application ownership authorization are future
   application work. The device ignores HELLO while confirming or ready.
   Duplicate matching probes are read-only and can repeat confirmation.
4. Admitted STOP and correlated RESULT validate both epoch and boot. Future
   mutation-capable messages must also bind both identities before admission.
   A reboot may reuse a numeric epoch. The boot ID prevents that collision from
   authorizing delayed requests. Use physical disconnect/reset, independent of
   packet content, to invalidate the link, reset the decoder and pending TX, and
   retire connection-local requests. Epoch exhaustion refuses further opens
   until a fresh boot identity is available. Link transitions leave live
   ownership, activation, Pattern, checkpoint and durable operation identities
   under their existing application rules.

Request IDs increase from 1 through 4,294,967,295 within an epoch. Submit new
requests in wire order. A priority STOP may bypass queued application work after admission.
A scheduler that moves STOP ahead of unsent requests must assign IDs in final
wire order or retire those skipped IDs. The tracker allows four outstanding
normal requests and one independent priority request. An accepted ID occupies
its slot until a terminal result. A new ordered ID consumed by Busy stays
retired. The device rejects older or duplicate IDs as stale without executing
them. The host ignores results for retired IDs and does not retransmit requests.
On exhaustion, settle outstanding work or record uncertainty and establish a new
connection before issuing new IDs. Pass the original epoch to result production
and retirement so a delayed callback cannot settle a new connection's request.

STOP admission tests the identity and ordering checks and owns the dedicated
priority slot. Ignore out-of-scope STOP frames, including a stale boot or epoch.
A device adapter must separately preserve priority dispatch, cancellation of
deferred transport work, checkpoint sequencing and completion semantics. The
foundation changes neither playback nor storage state.
