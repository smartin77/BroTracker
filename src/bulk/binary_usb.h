#pragma once

#include "bulk.h"
#include "cobs.h"

namespace BroTracker::BinaryUsb {

constexpr uint16_t kMajor = 2, kMinor = 1;
constexpr unsigned kHeader = 16, kCrc = 4;
constexpr unsigned kMaxPayload = 552;
constexpr unsigned kBttDataPayload = 4 + Bulk::kPayload;
constexpr unsigned kDecoded = kHeader + kMaxPayload + kCrc;
constexpr unsigned kWire = Bulk::Cobs::WireCapacity(kDecoded);
static_assert(kDecoded <= Bulk::Buffers{}.rx.size() && kWire <= Bulk::Buffers{}.tx.size());

using BootId = Bulk::Id;
using RequestId = uint32_t;
using ConnectionSessionId = uint64_t;
enum class Message : uint8_t {
    Invalid = 0, Hello = 1, HelloReply = 2, StateProbe = 3, StateConfirmed = 4,
    Stop = 0x10, PatternBegin = 0x11, PatternCommit = 0x12, PatternRead = 0x13, PatternQuery = 0x14,
    SessionCommand = 0x20, SessionReply = 0x66,
    StorageCommand = 0x30, StorageReply = 0x67,
    InstrumentCommand = 0x40, InstrumentReply = 0x68,
    TransportCommand = 0x50, TransportReply = 0x69, Telemetry = 0x91, TransportEvent = 0x92, StartupReport = 0x93,
    Result = 0x60, PatternStatus = 0x61, PatternReadBegin = 0x62, PatternReadEnd = 0x63,
    ApplicationBusy = 0x6a,
    PatternState = 0x64, PatternReceipt = 0x65,
    PatternEvent = 0x90, TransferData = 0xc0, PatternBlock = 0xc1, PatternReadBlock = 0xc2,
    TransferOpen = 0xc3, TransferAccept = 0xc4, TransferWindow = 0xc5,
    TransferEnd = 0xc6, TransferVerified = 0xc7, TransferCommit = 0xc8,
    TransferResult = 0xc9, TransferCancel = 0xca, TransferCancelled = 0xcb,
    TransferError = 0xcc, TransferStatus = 0xcd, TransferKeepalive = 0xce
};
enum class Result : uint8_t {
    Ignored = 0, Accepted, Completed, Busy, Stale, OutcomeUnknown, Incompatible
};

struct Frame {
    Message message = Message::Invalid;
    uint8_t flags = 0;
    RequestId request = 0;
    ConnectionSessionId epoch = 0;
    Bulk::Bytes body{};
};

unsigned Encode(const Frame&, uint8_t* wire, unsigned capacity) noexcept;
unsigned EncodeTransfer(Message, RequestId, ConnectionSessionId epoch, Bulk::Payload,
                        uint8_t* wire, unsigned capacity) noexcept;
bool IsTransfer(Message) noexcept;

// Use caller-owned storage of at least kDecoded bytes consistently until Reset
// or a delimiter. A returned Frame borrows it until the next input byte.
struct Decoder {
    using Event = Bulk::Decoder::Event;
    Event Feed(uint8_t byte, uint8_t* decoded, Frame& frame) noexcept;
    void Reset() noexcept { *this = {}; }

private:
    uint32_t crc_ = 0xffffffffu;
    uint16_t used_ = 0, encoded_ = 0;
    uint8_t remaining_ = 0, zero_ = 0, started_ = 0;
    bool dropping_ = false;
};

// One caller-owned control reply. View() borrows this object's bytes.
struct Control {
    Message message = Message::Invalid;
    RequestId request = 0;
    ConnectionSessionId epoch = 0;
    uint16_t size = 0;
    std::array<uint8_t, 29> body{};
    Frame View() const noexcept {
        return size <= body.size() ? Frame{message, 0, request, epoch, {body.data(), size}} : Frame{};
    }
};

enum class Phase : uint8_t { Closed, Hello, Confirming, Ready, Incompatible };

// Both peers track ordered, never-reused IDs. The independent priority slot
// remains available when all normal slots are owned.
class Requests {
public:
    static constexpr unsigned kNormal = 4;
    RequestId Issue(bool priority) noexcept;
    Result Admit(RequestId id, bool priority) noexcept;
    bool Observe(RequestId id, Result result) noexcept;
    bool Owns(RequestId id) const noexcept;
    bool OwnsPriority(RequestId id) const noexcept { return id && priority_ == id; }
    const auto& Normal() const noexcept { return normal_; }
    void Reset() noexcept { *this = {}; }

private:
    RequestId* Slot(bool priority) noexcept;
    RequestId last_ = 0;
    std::array<RequestId, kNormal> normal_{};
    RequestId priority_ = 0;
};

class Host {
public:
    using StopObserver = void (*)(void*, ConnectionSessionId, RequestId, Result) noexcept;
    // The adapter supplies a fresh nonzero nonce for every physical attempt.
    bool Start(uint64_t nonce, Control& hello) noexcept;
    bool Receive(const Frame&, Control& reply) noexcept;
    // The observer runs once for a validated terminal result, in foreground RX.
    bool Stop(Control&, StopObserver observer = nullptr, void* context = nullptr) noexcept;
    bool FinishStop(RequestId id) noexcept;
    bool StampTransport(Frame&) const noexcept;
    bool MatchTransport(const Frame&) const noexcept;
    RequestId IssuePattern() noexcept;
    bool StampPattern(Frame&) const noexcept;
    bool MatchPattern(const Frame&) const noexcept;
    bool FinishPattern(RequestId id) noexcept;
    auto PendingRequests() const noexcept { return requests_.Normal(); }
    RequestId IssueTransfer() noexcept { return IssuePattern(); }
    bool FinishTransfer(RequestId id) noexcept { return FinishPattern(id); }
    RequestId IssueSession() noexcept { return IssuePattern(); }
    bool FinishSession(RequestId id) noexcept { return FinishPattern(id); }
    bool StampSession(Frame&) const noexcept;
    bool MatchSession(const Frame&) const noexcept;
    bool StampStorage(Frame&) const noexcept;
    bool StampInstrument(Frame&) const noexcept;
    bool MatchStorage(const Frame&) const noexcept;
    bool MatchInstrument(const Frame&) const noexcept;
    RequestId IssueInstrument() noexcept { return IssuePattern(); }
    bool FinishInstrument(RequestId id) noexcept { return FinishPattern(id); }
    RequestId IssueStorage() noexcept { return IssuePattern(); }
    bool FinishStorage(RequestId id) noexcept { return FinishPattern(id); }
    ConnectionSessionId ReadyEpoch() const noexcept { return phase_ == Phase::Ready ? epoch_ : 0; }
    const BootId& Boot() const noexcept { return boot_; }
    void Disconnect() noexcept;
    Phase phase() const noexcept { return phase_; }

private:
    uint64_t nonce_ = 0;
    BootId boot_{};
    ConnectionSessionId epoch_ = 0;
    Phase phase_ = Phase::Closed;
    Requests requests_{};
    StopObserver stop_observer_ = nullptr;
    void* stop_context_ = nullptr;
};

class Device {
public:
    // Construct exactly once per real boot. The platform supplies its existing
    // fresh boot identity and signals physical link transitions out of band.
    explicit Device(const BootId& boot) noexcept;
    void Connect() noexcept;
    void Disconnect() noexcept;
    bool Receive(const Frame&, Control& reply) noexcept;
    // Ignored means no reply. Execute only an Accepted STOP, from the priority lane.
    Result AdmitStop(const Frame&) noexcept;
    bool RetireUnprocessed(const Frame&) noexcept;
    Result AdmitTransport(const Frame&) noexcept;
    bool StampTransport(Frame&) const noexcept;
    // Called after the result is owned by TX (or the adapter declares loss).
    bool ObserveStop(ConnectionSessionId epoch, RequestId id, Result result) noexcept;
    bool StopResult(ConnectionSessionId epoch, RequestId id, Result result, Control&) const noexcept;
    bool MatchPattern(const Frame&) const noexcept;
    Result AdmitPattern(const Frame&) noexcept;
    bool OwnsPattern(const Frame&) const noexcept;
    bool FinishPattern(ConnectionSessionId epoch, RequestId id) noexcept;
    bool StampPattern(Frame&) const noexcept;
    Result AdmitTransfer(const Frame&) noexcept;
    bool FinishTransfer(ConnectionSessionId epoch, RequestId id) noexcept { return FinishPattern(epoch, id); }
    Result AdmitSession(const Frame&) noexcept;
    Result AdmitStorage(const Frame&) noexcept;
    Result AdmitInstrument(const Frame&) noexcept;
    bool FinishInstrument(ConnectionSessionId epoch, RequestId id) noexcept { return FinishPattern(epoch, id); }
    bool FinishStorage(ConnectionSessionId epoch, RequestId id) noexcept { return FinishPattern(epoch, id); }
    bool FinishSession(ConnectionSessionId epoch, RequestId id) noexcept { return FinishPattern(epoch, id); }
    bool StampSession(Frame&) const noexcept;
    bool StampStorage(Frame&) const noexcept;
    bool StampInstrument(Frame&) const noexcept;
    ConnectionSessionId ReadyEpoch() const noexcept { return phase_ == Phase::Ready ? epoch_ : 0; }
    const BootId& Boot() const noexcept { return boot_; }
    Phase phase() const noexcept { return phase_; }

private:
    BootId boot_;
    uint64_t nonce_ = 0;
    ConnectionSessionId epoch_ = 0;
    Phase phase_ = Phase::Closed;
    Requests requests_{};
};

}
