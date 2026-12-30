#include "binary_usb.h"

#include <algorithm>
#include <limits>

#ifndef BROTRACKER_BULK_FLASH
#define BROTRACKER_BULK_FLASH
#endif

namespace BroTracker::BinaryUsb {
namespace {

constexpr unsigned kRequestOffset = 2, kLengthOffset = 6, kEpochOffset = 8;

uint64_t Read(const uint8_t* p, unsigned size) {
    uint64_t value = 0;
    for (unsigned i = 0; i < size; ++i) value |= uint64_t(p[i]) << (8 * i);
    return value;
}

void Write(uint8_t* p, uint64_t value, unsigned size) {
    for (unsigned i = 0; i < size; ++i) p[i] = uint8_t(value >> (8 * i));
}

bool HasBoot(const BootId& boot) {
    return std::any_of(boot.begin(), boot.end(), [](uint8_t b) { return b != 0; });
}

bool MatchesBoot(const Frame& frame, const BootId& boot) {
    return std::equal(boot.begin(), boot.end(), frame.body.data);
}

bool ApplicationResult(Result result) {
    return result >= Result::Accepted && result <= Result::OutcomeUnknown;
}

bool PatternCommand(Message message) {
    return message == Message::PatternBegin || message == Message::PatternBlock ||
        message == Message::PatternCommit || message == Message::PatternRead || message == Message::PatternQuery;
}

bool PatternReply(Message message) {
    return message == Message::PatternStatus || message == Message::PatternReadBegin ||
        message == Message::PatternReadBlock || message == Message::PatternReadEnd ||
        message == Message::PatternEvent || message == Message::PatternState || message == Message::PatternReceipt;
}

bool TransferSize(Message message, unsigned size) {
    switch (message) {
    case Message::TransferOpen: return size >= 57 && size <= 386;
    case Message::TransferAccept: return size >= 44 && size <= 373;
    case Message::TransferData: return size >= 5 && size <= kBttDataPayload;
    case Message::TransferWindow: return size == 12;
    case Message::TransferEnd:
    case Message::TransferVerified: return size == 8;
    case Message::TransferCommit:
    case Message::TransferCancel:
    case Message::TransferCancelled: return size == 0;
    case Message::TransferResult:
    case Message::TransferError:
    case Message::TransferStatus: return size == 36;
    case Message::TransferKeepalive: return size == 5;
    default: return false;
    }
}

bool Valid(const Frame& frame) {
    const auto size = frame.body.size;
    if (frame.flags || (size && !frame.body.data) || size > kMaxPayload) return false;
    switch (frame.message) {
    case Message::Hello:
        return !frame.request && !frame.epoch && size == 12 && Read(frame.body.data + 4, 8);
    case Message::HelloReply:
        if (frame.request || size != 29 || !Read(frame.body.data + 4, 8)) return false;
        if (frame.body.data[28] == uint8_t(Result::Completed)) return frame.epoch != 0;
        return frame.body.data[28] == uint8_t(Result::Incompatible) && !frame.epoch;
    case Message::StateProbe:
        return !frame.request && frame.epoch && size == 16;
    case Message::StateConfirmed:
        return !frame.request && frame.epoch && size == 24;
    case Message::Stop:
        return frame.request && frame.epoch && size == 0;
    case Message::Result:
        return frame.request && frame.epoch && size == 1 &&
            ApplicationResult(Result(frame.body.data[0]));
    case Message::ApplicationBusy:
        return frame.request && frame.epoch && size == 4 && Read(frame.body.data, 4) >= frame.request;
    case Message::PatternBegin: return frame.request && frame.epoch && size == 28;
    case Message::PatternRead: return frame.request && frame.epoch && size == 13 && frame.body.data[12] <= 1;
    case Message::PatternCommit:
    case Message::PatternQuery:
    case Message::PatternReadEnd: return frame.request && frame.epoch && size == 4;
    case Message::PatternBlock:
    case Message::PatternReadBlock:
        return frame.request && frame.epoch && size >= 5 &&
            ((size - 2 <= 3 * 64 && (size - 2) % 3 == 0) ||
             (frame.message == Message::PatternBlock && size - 2 <= 5 * 64 && (size - 2) % 5 == 0));
    case Message::PatternStatus: return frame.request && frame.epoch && size == 6;
    case Message::PatternReadBegin: return frame.request && frame.epoch && size == 19 && frame.body.data[18] <= 1;
    case Message::PatternEvent: return !frame.request && frame.epoch && size == 39;
    case Message::PatternReceipt: return frame.request && frame.epoch && (size == 14 || size == 39);
    case Message::PatternState: return frame.request && frame.epoch && size == 38;
    case Message::SessionCommand: return frame.request && frame.epoch && size >= 1 && size <= 17;
    case Message::SessionReply: return frame.request && frame.epoch && size >= 2 && size <= 281;
    case Message::InstrumentCommand: return frame.request && frame.epoch && size >= 1;
    case Message::InstrumentReply: return frame.request && frame.epoch && size >= 2;
    case Message::TransportCommand: return frame.request && frame.epoch && size >= 1 && size <= 25;
    case Message::TransportReply: return frame.request && frame.epoch && size >= 2;
    case Message::Telemetry: return !frame.request && frame.epoch && size >= 1;
    case Message::StartupReport: return !frame.request && frame.epoch && size >= 10;
    case Message::TransportEvent: return !frame.request && frame.epoch && size == 13;
    case Message::StorageCommand: return frame.request && frame.epoch && size >= 7 && size <= 293;
    case Message::StorageReply: return frame.request && frame.epoch && size >= 11;
    default:
        return frame.request && frame.epoch && TransferSize(frame.message, size);
    }
}

void Init(Control& control, Message message, ConnectionSessionId epoch, uint16_t size,
          RequestId request = 0) {
    control.message = message;
    control.epoch = epoch;
    control.size = size;
    control.request = request;
}

void VersionNonce(Control& control, uint64_t nonce) {
    Write(control.body.data(), kMajor, 2);
    Write(control.body.data() + 2, kMinor, 2);
    Write(control.body.data() + 4, nonce, 8);
}

bool VersionMatches(const Frame& frame) {
    return Read(frame.body.data, 2) == kMajor && Read(frame.body.data + 2, 2) == kMinor;
}

}

unsigned Encode(const Frame& frame, uint8_t* wire, unsigned capacity) noexcept {
    if (!wire || capacity < 2 || !Valid(frame)) return 0;
    uint8_t header[kHeader];
    header[0] = uint8_t(frame.message);
    header[1] = frame.flags;
    Write(header + kRequestOffset, frame.request, 4);
    Write(header + kLengthOffset, frame.body.size, 2);
    Write(header + kEpochOffset, frame.epoch, 8);
    Bulk::Cobs::Writer writer(wire, capacity);
    uint32_t crc = Bulk::Crc(0xffffffffu, header, kHeader);
    crc = Bulk::Crc(crc, frame.body.data, frame.body.size) ^ 0xffffffffu;
    for (uint8_t byte : header) if (!writer.Put(byte)) return 0;
    for (unsigned i = 0; i < frame.body.size; ++i)
        if (!writer.Put(frame.body.data[i])) return 0;
    for (unsigned i = 0; i < kCrc; ++i)
        if (!writer.Put(uint8_t(crc >> (8 * i)))) return 0;
    return writer.Finish();
}

bool IsTransfer(Message message) noexcept {
    return message == Message::TransferData ||
        (message >= Message::TransferOpen && message <= Message::TransferKeepalive);
}

BROTRACKER_BULK_FLASH unsigned EncodeTransfer(Message message, RequestId request, ConnectionSessionId epoch, Bulk::Payload body,
                        uint8_t* wire, unsigned capacity) noexcept {
    if (!request || !epoch || !TransferSize(message, body.size) || !body.context || !body.byte ||
        !wire || capacity < 2) return 0;
    uint8_t header[kHeader]{uint8_t(message)};
    Write(header + kRequestOffset, request, 4);
    Write(header + kLengthOffset, body.size, 2);
    Write(header + kEpochOffset, epoch, 8);
    Bulk::Cobs::Writer writer(wire, capacity);
    auto crc = Bulk::Crc(0xffffffffu, header, kHeader);
    for (auto byte : header) if (!writer.Put(byte)) return 0;
    for (unsigned i = 0; i < body.size; ++i) {
        const auto byte = body.byte(body.context, i);
        crc = Bulk::Crc(crc, &byte, 1);
        if (!writer.Put(byte)) return 0;
    }
    crc ^= 0xffffffffu;
    for (unsigned i = 0; i < kCrc; ++i)
        if (!writer.Put(uint8_t(crc >> (8 * i)))) return 0;
    return writer.Finish();
}

Decoder::Event Decoder::Feed(uint8_t byte, uint8_t* raw, Frame& frame) noexcept {
    if (byte) {
        if (dropping_ || ++encoded_ >= kWire) {
            dropping_ = true;
            return Event::More;
        }
        Bulk::Cobs::FeedNonzero(byte, remaining_, zero_, started_, [&](uint8_t value) {
            if (used_ == kDecoded) {
                dropping_ = true;
                return;
            }
            raw[used_] = value;
            if (used_ < kHeader || used_ < kHeader + Read(raw + kLengthOffset, 2))
                crc_ = Bulk::Crc(crc_, &value, 1);
            ++used_;
        });
        return Event::More;
    }

    auto event = Event::Invalid;
    if (!started_ && !dropping_) event = Event::Empty;
    else if (!dropping_ && !remaining_ && used_ >= kHeader + kCrc) {
        const auto size = uint16_t(Read(raw + kLengthOffset, 2));
        if (used_ == kHeader + size + kCrc &&
            (crc_ ^ 0xffffffffu) == Read(raw + used_ - kCrc, kCrc)) {
            const Frame candidate{Message(raw[0]), raw[1], RequestId(Read(raw + kRequestOffset, 4)),
                                  Read(raw + kEpochOffset, 8), {raw + kHeader, size}};
            if (Valid(candidate)) {
                frame = candidate;
                event = Event::Frame;
            }
        }
    }
    Reset();
    return event;
}

RequestId* Requests::Slot(bool priority) noexcept {
    if (priority) return priority_ ? nullptr : &priority_;
    const auto slot = std::find(normal_.begin(), normal_.end(), 0);
    return slot == normal_.end() ? nullptr : slot;
}

RequestId Requests::Issue(bool priority) noexcept {
    auto* slot = Slot(priority);
    if (!slot || last_ == std::numeric_limits<RequestId>::max()) return 0;
    return *slot = ++last_;
}

Result Requests::Admit(RequestId id, bool priority) noexcept {
    if (id <= last_) return Result::Stale;
    last_ = id;
    auto* slot = Slot(priority);
    if (!slot) return Result::Busy;
    *slot = id;
    return Result::Accepted;
}

bool Requests::Observe(RequestId id, Result result) noexcept {
    if (!id || !ApplicationResult(result)) return false;
    auto* slot = &priority_;
    if (priority_ != id) {
        const auto normal = std::find(normal_.begin(), normal_.end(), id);
        if (normal == normal_.end()) return false;
        slot = normal;
    }
    if (result != Result::Accepted) *slot = 0;
    return true;
}

bool Requests::Owns(RequestId id) const noexcept {
    return id && std::find(normal_.begin(), normal_.end(), id) != normal_.end();
}

RequestId Host::IssuePattern() noexcept {
    return phase_ == Phase::Ready ? requests_.Issue(false) : 0;
}

bool Host::StampPattern(Frame& frame) const noexcept {
    if (phase_ != Phase::Ready || !PatternCommand(frame.message) || !requests_.Owns(frame.request))
        return false;
    frame.epoch = epoch_;
    return Valid(frame);
}

bool Host::MatchPattern(const Frame& frame) const noexcept {
    return phase_ == Phase::Ready && frame.epoch == epoch_ && PatternReply(frame.message) &&
        Valid(frame) &&
        (frame.message == Message::PatternEvent || requests_.Owns(frame.request));
}

bool Host::FinishPattern(RequestId id) noexcept {
    return requests_.Owns(id) && requests_.Observe(id, Result::Completed);
}

bool Host::Start(uint64_t nonce, Control& hello) noexcept {
    if (phase_ != Phase::Closed || !nonce || nonce == nonce_) return false;
    nonce_ = nonce;
    phase_ = Phase::Hello;
    Init(hello, Message::Hello, 0, 12);
    VersionNonce(hello, nonce);
    return true;
}

bool Host::Receive(const Frame& frame, Control& reply) noexcept {
    reply.message = Message::Invalid;
    if (!Valid(frame)) return false;
    if (phase_ == Phase::Hello && frame.message == Message::HelloReply &&
        Read(frame.body.data + 4, 8) == nonce_) {
        if (frame.body.data[28] == uint8_t(Result::Incompatible)) {
            phase_ = Phase::Incompatible;
            return true;
        }
        if (!VersionMatches(frame)) return false;
        std::copy_n(frame.body.data + 12, boot_.size(), boot_.begin());
        if (!HasBoot(boot_)) return false;
        epoch_ = frame.epoch;
        phase_ = Phase::Confirming;
        Init(reply, Message::StateProbe, epoch_, 16);
        std::copy(boot_.begin(), boot_.end(), reply.body.begin());
        return true;
    }
    if (phase_ == Phase::Confirming && frame.message == Message::StateConfirmed &&
        frame.epoch == epoch_ && MatchesBoot(frame, boot_) &&
        Read(frame.body.data + 16, 8) == nonce_) {
        phase_ = Phase::Ready;
        return true;
    }
    if (phase_ != Phase::Ready || frame.message != Message::Result || frame.epoch != epoch_ ||
        !requests_.OwnsPriority(frame.request)) return false;
    const auto result = Result(frame.body.data[0]);
    if (!requests_.Observe(frame.request, result)) return false;
    if (result != Result::Accepted) {
        const auto observer = stop_observer_;
        void* const context = stop_context_;
        stop_observer_ = nullptr;
        stop_context_ = nullptr;
        if (observer) observer(context, frame.epoch, frame.request, result);
    }
    return true;
}

bool Host::Stop(Control& stop, StopObserver observer, void* context) noexcept {
    if (phase_ != Phase::Ready) return false;
    const RequestId request = requests_.Issue(true);
    if (!request) return false;
    stop_observer_ = observer;
    stop_context_ = context;
    Init(stop, Message::Stop, epoch_, 0, request);
    return true;
}

bool Host::FinishStop(RequestId id) noexcept {
    if (!requests_.OwnsPriority(id) || !requests_.Observe(id, Result::OutcomeUnknown)) return false;
    stop_observer_ = nullptr;
    stop_context_ = nullptr;
    return true;
}

bool Host::StampTransport(Frame& frame) const noexcept {
    if (!ReadyEpoch() || frame.message != Message::TransportCommand ||
        !requests_.Owns(frame.request) || requests_.OwnsPriority(frame.request)) return false;
    frame.epoch = epoch_;
    return Valid(frame);
}

bool Host::MatchTransport(const Frame& frame) const noexcept {
    if (!ReadyEpoch() || frame.epoch != epoch_ || !Valid(frame)) return false;
    if (frame.message != Message::Telemetry && frame.message != Message::TransportEvent &&
        frame.message != Message::StartupReport && (frame.message != Message::TransportReply ||
        !requests_.Owns(frame.request) || requests_.OwnsPriority(frame.request))) return false;
    return true;
}

Result Device::AdmitTransport(const Frame& frame) noexcept {
    if (!ReadyEpoch() || frame.epoch != epoch_ || frame.message != Message::TransportCommand ||
        !Valid(frame)) return Result::Ignored;
    return requests_.Admit(frame.request, false);
}

bool Device::RetireUnprocessed(const Frame& frame) noexcept {
    if (!ReadyEpoch() || frame.epoch != epoch_ || !Valid(frame)) return false;
    const auto result = requests_.Admit(frame.request, false);
    if (result == Result::Accepted) requests_.Observe(frame.request, Result::Busy);
    return result == Result::Accepted || result == Result::Busy;
}

bool Device::StampTransport(Frame& frame) const noexcept {
    if (!ReadyEpoch()) return false;
    if (frame.message != Message::Telemetry && frame.message != Message::TransportEvent &&
        frame.message != Message::StartupReport && (frame.message != Message::TransportReply ||
        !requests_.Owns(frame.request) || requests_.OwnsPriority(frame.request))) return false;
    frame.epoch = epoch_;
    return Valid(frame);
}

void Host::Disconnect() noexcept {
    // Retain the last nonce to catch immediate reuse by the adapter.
    epoch_ = 0;
    phase_ = Phase::Closed;
    requests_.Reset();
    stop_observer_ = nullptr;
    stop_context_ = nullptr;
}

// The platform supplies fresh 128-bit hardware entropy once per Teensy boot.
Device::Device(const BootId& boot) noexcept
    : boot_(boot), epoch_(Read(boot.data(), 8) ^ Read(boot.data() + 8, 8)) {}

void Device::Connect() noexcept {
    if (phase_ != Phase::Closed || !HasBoot(boot_)) return;
    if (++epoch_ == 0) ++epoch_;
    phase_ = Phase::Hello;
}

void Device::Disconnect() noexcept {
    nonce_ = 0;
    phase_ = Phase::Closed;
    requests_.Reset();
}

bool Device::Receive(const Frame& frame, Control& reply) noexcept {
    reply.message = Message::Invalid;
    if (!Valid(frame)) return false;
    if (frame.message == Message::Hello && phase_ == Phase::Hello) {
        const auto nonce = Read(frame.body.data + 4, 8);
        const bool compatible = VersionMatches(frame);
        Init(reply, Message::HelloReply, compatible ? epoch_ : 0, 29);
        VersionNonce(reply, nonce);
        std::copy(boot_.begin(), boot_.end(), reply.body.begin() + 12);
        reply.body[28] = uint8_t(compatible ? Result::Completed : Result::Incompatible);
        if (compatible) {
            nonce_ = nonce;
            phase_ = Phase::Confirming;
        }
        return true;
    }
    if (frame.message == Message::StateProbe &&
        (phase_ == Phase::Confirming || phase_ == Phase::Ready) &&
        frame.epoch == epoch_ && MatchesBoot(frame, boot_)) {
        Init(reply, Message::StateConfirmed, epoch_, 24);
        std::copy(boot_.begin(), boot_.end(), reply.body.begin());
        Write(reply.body.data() + 16, nonce_, 8);
        phase_ = Phase::Ready;
        return true;
    }
    return false;
}

Result Device::AdmitStop(const Frame& frame) noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::Stop || !Valid(frame) ||
        frame.epoch != epoch_) return Result::Ignored;
    return requests_.Admit(frame.request, true);
}

bool Device::ObserveStop(ConnectionSessionId epoch, RequestId id, Result result) noexcept {
    return phase_ == Phase::Ready && epoch == epoch_ && requests_.OwnsPriority(id) &&
        requests_.Observe(id, result);
}

bool Device::StopResult(ConnectionSessionId epoch, RequestId id, Result result, Control& reply) const noexcept {
    if (phase_ != Phase::Ready || epoch != epoch_ || !id || !ApplicationResult(result)) return false;
    Init(reply, Message::Result, epoch_, 1, id);
    reply.body[0] = uint8_t(result);
    return true;
}

bool Device::MatchPattern(const Frame& frame) const noexcept {
    return phase_ == Phase::Ready && frame.epoch == epoch_ && PatternCommand(frame.message) &&
        Valid(frame);
}

Result Device::AdmitPattern(const Frame& frame) noexcept {
    if ((frame.message != Message::PatternBegin && frame.message != Message::PatternRead &&
         frame.message != Message::PatternQuery) ||
        !MatchPattern(frame)) return Result::Ignored;
    return requests_.Admit(frame.request, false);
}

Result Device::AdmitTransfer(const Frame& frame) noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::TransferOpen || frame.epoch != epoch_ ||
        !Valid(frame)) return Result::Ignored;
    return requests_.Admit(frame.request, false);
}

bool Host::StampSession(Frame& frame) const noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::SessionCommand || !requests_.Owns(frame.request))
        return false;
    frame.epoch = epoch_;
    return Valid(frame);
}

bool Host::MatchSession(const Frame& frame) const noexcept {
    return phase_ == Phase::Ready && frame.message == Message::SessionReply &&
        frame.epoch == epoch_ && requests_.Owns(frame.request) && Valid(frame);
}

Result Device::AdmitSession(const Frame& frame) noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::SessionCommand ||
        frame.epoch != epoch_ || !Valid(frame)) return Result::Ignored;
    return requests_.Admit(frame.request, false);
}

bool Device::StampSession(Frame& frame) const noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::SessionReply || frame.epoch != epoch_) return false;
    return Valid(frame);
}

bool Host::StampStorage(Frame& frame) const noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::StorageCommand || !requests_.Owns(frame.request))
        return false;
    frame.epoch = epoch_;
    return Valid(frame);
}

bool Host::MatchStorage(const Frame& frame) const noexcept {
    return phase_ == Phase::Ready && frame.message == Message::StorageReply &&
        frame.epoch == epoch_ && requests_.Owns(frame.request) && Valid(frame);
}

Result Device::AdmitStorage(const Frame& frame) noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::StorageCommand ||
        frame.epoch != epoch_ || !Valid(frame)) return Result::Ignored;
    return requests_.Admit(frame.request, false);
}

bool Device::StampStorage(Frame& frame) const noexcept {
    return phase_ == Phase::Ready && frame.message == Message::StorageReply && frame.epoch == epoch_ &&
        requests_.Owns(frame.request) && Valid(frame);
}

bool Host::StampInstrument(Frame& frame) const noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::InstrumentCommand || (!requests_.Owns(frame.request) || requests_.OwnsPriority(frame.request)))
        return false;
    frame.epoch = epoch_;
    return Valid(frame);
}

bool Host::MatchInstrument(const Frame& frame) const noexcept {
    return phase_ == Phase::Ready && frame.message == Message::InstrumentReply &&
        frame.epoch == epoch_ && requests_.Owns(frame.request) && !requests_.OwnsPriority(frame.request) &&
        Valid(frame);
}

Result Device::AdmitInstrument(const Frame& frame) noexcept {
    if (phase_ != Phase::Ready || frame.message != Message::InstrumentCommand ||
        frame.epoch != epoch_ || !Valid(frame)) return Result::Ignored;
    return requests_.Admit(frame.request, false);
}

bool Device::StampInstrument(Frame& frame) const noexcept {
    return phase_ == Phase::Ready && frame.message == Message::InstrumentReply && frame.epoch == epoch_ &&
        requests_.Owns(frame.request) && !requests_.OwnsPriority(frame.request) &&
        Valid(frame);
}

bool Device::OwnsPattern(const Frame& frame) const noexcept {
    return MatchPattern(frame) && requests_.Owns(frame.request);
}

bool Device::FinishPattern(ConnectionSessionId epoch, RequestId id) noexcept {
    return phase_ == Phase::Ready && epoch == epoch_ && requests_.Owns(id) &&
        requests_.Observe(id, Result::Completed);
}

bool Device::StampPattern(Frame& frame) const noexcept {
    if (phase_ != Phase::Ready || !PatternReply(frame.message) ||
        (frame.epoch && frame.epoch != epoch_)) return false;
    frame.epoch = epoch_;
    return Valid(frame);
}

}
