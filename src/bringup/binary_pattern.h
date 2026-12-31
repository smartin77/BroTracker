#pragma once

#include "bulk/binary_usb.h"
#include "bringup/pattern_target_usb.h"

namespace BroTracker { class HostPatternTarget; }

namespace BroTracker::BinaryPattern {

using BinaryUsb::Frame;
using BinaryUsb::Message;
using BinaryUsb::RequestId;
constexpr unsigned kCellsPerBlock = 64;
constexpr unsigned kBlockStorage = 18 + 5 * kCellsPerBlock;
static_assert(kBlockStorage <= Bulk::kPayload);

enum class Kind : uint8_t { Publication, Preview, Sparse, Target };
// Explicit opt-in in the Target variant's otherwise zero mode word.
constexpr uint32_t kActivateStopped = 1;

struct Context {
    uint32_t activation = 0, pattern = 0, revision = 0;
    bool operator==(const Context& other) const noexcept {
        return activation == other.activation && pattern == other.pattern &&
            revision == other.revision;
    }
};

struct Begin {
    Context base;
    uint32_t identity = 0, tempo = 0, target_pattern = 0;
    Kind kind = Kind::Publication;
    uint16_t count = 0; // Sparse count. Full transfers derive count from geometry.
    uint8_t rows = 0, channels = 0, entry = 0;
    bool ActivatesStopped() const noexcept { return kind == Kind::Target && tempo == kActivateStopped; }
};

// Payload scratch is borrowed from an existing transfer slot. The frame view
// remains valid until that slot is reused. Encode into the separate TX buffer.
struct Packet {
    uint8_t* data;
    Frame frame{};
    uint8_t* Init(Message, RequestId, unsigned size) noexcept;
};

void WriteBegin(Packet&, RequestId, const Begin&) noexcept;
bool ReadBegin(const Frame&, Begin&) noexcept;
void WriteRead(Packet&, RequestId, Context, bool pending = false) noexcept;
void WriteCommit(Packet&, RequestId, uint32_t hash) noexcept;
void WriteStatus(Packet&, RequestId, uint32_t identity,
                 BinaryUsb::Result, PublicationStatus) noexcept;
bool ReadStatus(const BinaryUsb::Host&, const Frame&, uint32_t identity,
                BinaryUsb::Result&, PublicationStatus&) noexcept;
unsigned WriteBlock(Packet&, RequestId, const RealtimePattern&,
                    unsigned first, Message, uint32_t& hash) noexcept;
bool WriteSparse(Packet&, RequestId, const SparsePreviewCell*,
                 unsigned first, unsigned count, uint32_t& hash) noexcept;
uint32_t BeginHash(const Begin&) noexcept;

struct Notice {
    PatternRequest phase = PatternRequest::Stop;
    PatternPlayerStatus result = PatternPlayerStatus::Success;
    uint32_t identity = 0, pattern = 0, activation = 0, replacement = 0, outgoing = 0;
    VariableRatePatternTransition occurrence{};
    bool historical_done = false;
};
void WriteNotice(Packet&, const Notice&) noexcept;
bool ReadNotice(const BinaryUsb::Host&, const Frame&, Notice&) noexcept;
struct State {
    Context active;
    uint32_t published = 0, pending_edit = 0, pending_target = 0, pending_pattern = 0;
    uint32_t next_publication = 0, next_preview = 0;
    uint8_t entry = 0;
    bool contextual = false;
};
void WriteQuery(Packet&, RequestId, uint32_t target) noexcept;
bool AnswerQuery(const BinaryUsb::Device&, const Frame&, Packet&,
                 const PatternBringUpStatus&, const UsbPatternTargetState&, const PatternPreviewReadback&,
                 const PatternPublication&, const PatternPublication&) noexcept;
bool ReadState(const BinaryUsb::Host&, const Frame&, State&) noexcept;
bool ReconcileTarget(HostPatternTarget&, const Notice&);
bool ReconcileState(HostPatternTarget&, const State&);

class Reader {
public:
    explicit Reader(PatternSnapshotAssembler& snapshots) : snapshots_(snapshots) {}
    bool BeginRead(const BinaryUsb::Host&, RequestId, Context, uint32_t now, bool pending = false) noexcept;
    SnapshotAssemblyStatus Receive(const BinaryUsb::Host&, const Frame&, uint32_t now) noexcept;
    bool TimedOut(uint32_t now) noexcept { return snapshots_.Tick(now) == SnapshotAssemblyStatus::Timeout; }
    void Cancel() noexcept { request_ = 0; snapshots_.Cancel(); }
    void Disconnect() noexcept { Cancel(); verified_ = false; }
    const DevicePatternSnapshot* VerifiedFor(Context current) const noexcept {
        return verified_ && current == verified_context_ ? snapshots_.Snapshot() : nullptr;
    }
    const DevicePatternSnapshot* VerifiedFor(const BinaryUsb::Host& host, Context current) const noexcept {
        return host.ReadyEpoch() == verified_epoch_ && host.Boot() == verified_boot_ ?
            VerifiedFor(current) : nullptr;
    }
private:
    PatternSnapshotAssembler& snapshots_;
    RequestId request_ = 0;
    Context expected_{};
    Context verified_context_{};
    BinaryUsb::BootId verified_boot_{};
    uint64_t verified_epoch_ = 0;
    uint16_t count_ = 0;
    bool verified_ = false, pending_ = false;
};

// Called by the foreground owner. The adapter supplies the existing admission
// gates and prepares/submits the frozen pattern through its normal controller.
class Receiver {
public:
    using Submit = PatternRequestStatus (*)(void*, const PatternPublication&, const Begin&);
    Receiver(PatternPublication& publication, PatternPublication& preview)
        : publication_(publication), preview_(preview) {}
    PublicationStatus Receive(const BinaryUsb::Device&, const Frame&, Context current, PatternTransportState,
        const RealtimePattern& working, bool blocked, uint32_t now, Submit, void*) noexcept;
    void Cancel() noexcept;
    bool Tick(uint32_t now) noexcept;
    RequestId request() const noexcept { return request_; }
    uint32_t identity() const noexcept { return begin_.identity; }
    Kind kind() const noexcept { return begin_.kind; }
    bool ActivatesStopped() const noexcept { return begin_.ActivatesStopped(); }
    bool Owns(const Frame& frame) const noexcept {
        return request_ && frame.request == request_ && frame.epoch == epoch_;
    }
private:
    PatternPublication& Store() const noexcept {
        return begin_.kind == Kind::Preview || begin_.kind == Kind::Sparse ? preview_ : publication_;
    }
    PatternPublication& publication_;
    PatternPublication& preview_;
    Begin begin_{};
    RequestId request_ = 0;
    uint64_t epoch_ = 0;
};

class Readback {
public:
    explicit Readback(PatternPublication& storage) : storage_(storage) {}
    PublicationStatus Open(const BinaryUsb::Device&, const Frame&, Context current, const PatternPreviewReadback&, uint32_t tempo,
                           uint32_t now, bool blocked) noexcept;
    PublicationStatus Stage(RequestId, uint64_t epoch, Context, const RealtimePattern&, uint32_t tempo, uint32_t now,
                            bool blocked, bool pending = false) noexcept;
    // Produce at most one frame on a free TX turn. The owner calls only after
    // securing TX ownership, so backpressure cannot advance this cursor.
    bool Next(Packet&, const BinaryUsb::Device&, Context current, uint32_t pending_revision, uint32_t now) noexcept;
    bool Active() const noexcept { return request_ != 0; }
    void Cancel() noexcept { request_ = 0; }
    RequestId request() const noexcept { return request_; }
private:
    PatternPublication& storage_;
    Context stamp_{};
    uint64_t epoch_ = 0;
    RequestId request_ = 0;
    uint32_t tempo_ = 0, started_ = 0, hash_ = 0;
    uint16_t first_ = 0;
    bool header_ = false, pending_ = false;
};

}
