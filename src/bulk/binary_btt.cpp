#include "binary_btt.h"

#include <algorithm>

namespace BroTracker::BinaryBtt {
namespace {
using Bulk::Kind;
using BinaryUsb::Message;

struct Record { Kind kind; Message message; };
constexpr Record kRecords[]{
    {Kind::Open, Message::TransferOpen}, {Kind::Accept, Message::TransferAccept},
    {Kind::Data, Message::TransferData}, {Kind::Window, Message::TransferWindow},
    {Kind::End, Message::TransferEnd}, {Kind::Verified, Message::TransferVerified},
    {Kind::Commit, Message::TransferCommit}, {Kind::Result, Message::TransferResult},
    {Kind::Cancel, Message::TransferCancel}, {Kind::Cancelled, Message::TransferCancelled},
    {Kind::Error, Message::TransferError}, {Kind::Status, Message::TransferStatus},
    {Kind::Keepalive, Message::TransferKeepalive}
};

uint32_t Read32(const uint8_t* src) noexcept {
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) value |= uint32_t(src[i]) << (8 * i);
    return value;
}

void Write32(uint8_t* dest, uint32_t value) noexcept {
    for (unsigned i = 0; i < 4; ++i) dest[i] = uint8_t(value >> (8 * i));
}

struct Joined {
    const uint8_t* prefix;
    unsigned size;
    Bulk::Payload suffix;

    static uint8_t Byte(const void* context, unsigned i) noexcept {
        const auto& input = *static_cast<const Joined*>(context);
        return i < input.size ? input.prefix[i] :
            input.suffix.byte(input.suffix.context, i - input.size);
    }
};
}

uint32_t Link::Epoch() const noexcept {
    return host_ ? host_->ReadyEpoch() : device_->ReadyEpoch();
}

const BinaryUsb::BootId& Link::Boot() const noexcept {
    return host_ ? host_->Boot() : device_->Boot();
}

bool Link::Current() const noexcept {
    return epoch_ && epoch_ == Epoch() && pump_.LinkIdentity() == Boot();
}

bool Link::Attach() noexcept {
    const auto epoch = Epoch();
    if (!epoch || !pump_.BindBinary(Boot(), kData)) return false;
    epoch_ = epoch;
    return true;
}

bool Link::Open(const Bulk::Id& id, Bulk::Direction direction, const Bulk::Descriptor& descriptor,
                Bulk::Endpoint& endpoint, uint32_t now) {
    if (!host_ || !Current() || handle_ || !pump_.WireIdle() ||
        (descriptor.object != 1 && descriptor.object != 3)) return false;
    handle_ = host_->IssueTransfer();
    if (!handle_) return false;
    if (!pump_.Open(id, direction, descriptor, endpoint, now)) {
        Retire();
        return false;
    }
    operation_ = id;
    direction_ = uint16_t(direction);
    return true;
}

void Link::Retire() noexcept {
    if (!handle_) return;
    if (Current()) {
        if (host_) host_->FinishTransfer(handle_);
        else device_->FinishTransfer(epoch_, handle_);
    }
    handle_ = 0;
    operation_ = {};
    open_encoded_ = false;
}

void Link::Tick(Bulk::Transport& transport, Bulk::Endpoint& endpoint, Bulk::Clock& clock,
                uint32_t now, Bulk::Budget budget) {
    if (!epoch_) return;
    if (!Current()) {
        Disconnect(endpoint);
        return;
    }
    pump_.Tick(transport, endpoint, clock, now, budget, this);
    if (pump_.LinkMode() == Bulk::Mode::Lost) Disconnect(endpoint);
    else if (!pump_.Active() && pump_.WireIdle()) Retire();
}

void Link::Disconnect(Bulk::Endpoint& endpoint) {
    const auto current = Current();
    Retire();
    pump_.Reset(true, endpoint);
    decoder_.Reset();
    received_ = {};
    priority_ = {};
    stop_ = busy_ = 0;
    epoch_ = 0;
    if (current) {
        if (host_) host_->Disconnect();
        else device_->Disconnect();
    }
}

bool Link::Stop() {
    return host_ && Current() && priority_.message == Message::Invalid &&
        host_->Stop(priority_);
}

bool Link::CompleteStop(BinaryUsb::Result result) {
    if (!device_ || !Current() || !stop_ ||
        priority_.message != Message::Invalid ||
        !device_->StopResult(epoch_, stop_, result, priority_)) return false;
    if (!device_->ObserveStop(epoch_, stop_, result)) {
        priority_ = {};
        return false;
    }
    if (result != BinaryUsb::Result::Accepted) stop_ = 0;
    return true;
}

unsigned Link::Priority(uint8_t* wire, unsigned capacity) {
    if (priority_.message == Message::Invalid) {
        if (!busy_) return 0;
        uint8_t body[52]{};
        std::copy(Boot().begin(), Boot().end(), body);
        Write32(body + 16, 9); // Existing bulk Busy status.
        const auto size = BinaryUsb::Encode({Message::TransferStatus, 0, busy_, epoch_,
            {body, sizeof(body)}}, wire, capacity);
        if (size) busy_ = 0;
        return size;
    }
    // A queued OPEN owns an earlier request ID. Finish its wire frame first so
    // the device observes new requests in order.
    if (host_ && pump_.OperationPhase() == Bulk::Phase::Opening && !open_encoded_) return 0;
    const auto size = BinaryUsb::Encode(priority_.View(), wire, capacity);
    if (size) priority_ = {};
    return size;
}

unsigned Link::EncodeFrame(const Bulk::Header& header, Bulk::Payload payload,
                           uint8_t* wire, unsigned capacity) {
    const auto record = std::find_if(std::begin(kRecords), std::end(kRecords),
        [&](Record item) { return item.kind == header.kind; });
    if (!handle_ || record == std::end(kRecords) || header.operation != operation_) return 0;
    uint8_t prefix[33];
    std::copy(Boot().begin(), Boot().end(), prefix);
    unsigned size = 16;
    switch (header.kind) {
    case Kind::Open:
        prefix[size++] = uint8_t(header.flags);
        std::copy(header.operation.begin(), header.operation.end(), prefix + size);
        size += header.operation.size();
        break;
    case Kind::Data: Write32(prefix + size, header.offset); size += 4; break;
    case Kind::Window: Write32(prefix + size, header.offset); size += 4; [[fallthrough]];
    case Kind::Accept:
    case Kind::Status:
    case Kind::Result:
    case Kind::Error: Write32(prefix + size, header.value); size += 4; break;
    case Kind::Keepalive:
        Write32(prefix + size, header.offset);
        size += 4;
        prefix[size++] = uint8_t(header.value);
        break;
    default: break;
    }
    const Joined joined{prefix, size, payload};
    const auto encoded = BinaryUsb::EncodeTransfer(record->message, handle_, epoch_,
        {&joined, Joined::Byte, uint16_t(size + payload.size)}, wire, capacity);
    if (encoded && header.kind == Kind::Open) open_encoded_ = true;
    return encoded;
}

Bulk::Decoder::Event Link::Feed(uint8_t byte, uint8_t* raw) {
    using Event = Bulk::Decoder::Event;
    const auto event = decoder_.Feed(byte, raw, received_);
    if (event != Event::Frame) return event;
    if (received_.epoch != epoch_ || received_.body.size < 16 ||
        !std::equal(Boot().begin(), Boot().end(), received_.body.data)) return Event::Empty;

    if (received_.message == Message::Stop) {
        if (!device_ || device_->AdmitStop(received_) != BinaryUsb::Result::Accepted) return Event::Empty;
        stop_ = received_.request;
        return Event::Frame;
    }
    if (received_.message == Message::Result && host_) {
        BinaryUsb::Control unused;
        host_->Receive(received_, unused);
        return Event::Empty;
    }
    if (!BinaryUsb::IsTransfer(received_.message)) return Event::Empty;
    if (received_.message == Message::TransferOpen) {
        // The existing pump owns one BTT object at a time. A second OPEN
        // cannot replace its binding, even if its handle is higher.
        if (!device_ || received_.request == handle_) return Event::Empty;
        const auto* p = received_.body.data + 16;
        Bulk::Descriptor descriptor;
        if (p[0] > 1 || !Bulk::ParseDescriptor({p + 17, uint16_t(received_.body.size - 33)}, descriptor) ||
            (descriptor.object != 1 && descriptor.object != 3) ||
            std::all_of(p + 1, p + 17, [](uint8_t b) { return b == 0; }))
            return Event::Empty;
        if (handle_ || pump_.Active()) {
            if (busy_) return Event::Empty;
            const auto admitted = device_->AdmitTransfer(received_);
            if (admitted == BinaryUsb::Result::Accepted)
                device_->FinishTransfer(epoch_, received_.request);
            if (admitted == BinaryUsb::Result::Accepted || admitted == BinaryUsb::Result::Busy)
                busy_ = received_.request;
            return Event::Empty;
        }
        if (device_->AdmitTransfer(received_) != BinaryUsb::Result::Accepted) return Event::Empty;
        handle_ = received_.request;
        std::copy_n(p + 1, operation_.size(), operation_.begin());
        direction_ = p[0];
    }
    return handle_ && received_.request == handle_ ? Event::Frame : Event::Empty;
}

bool Link::Received(Bulk::Header& header, Bulk::Bytes& body) const {
    header.link = Boot();
    if (received_.message == Message::Stop) {
        header.kind = Kind::Stop;
        return true;
    }
    const auto record = std::find_if(std::begin(kRecords), std::end(kRecords),
        [&](Record item) { return item.message == received_.message; });
    if (record == std::end(kRecords)) return false;
    header.kind = record->kind;
    header.operation = operation_;
    header.flags = direction_;
    const auto* p = received_.body.data + 16;
    switch (header.kind) {
    case Kind::Open: p += 17; break;
    case Kind::Data: header.offset = Read32(p); p += 4; break;
    case Kind::Window: header.offset = Read32(p); p += 4; [[fallthrough]];
    case Kind::Accept:
    case Kind::Status:
    case Kind::Result:
    case Kind::Error: header.value = Read32(p); p += 4; break;
    case Kind::Keepalive: header.offset = Read32(p); header.value = p[4]; p += 5; break;
    default: break;
    }
    header.length = uint16_t(received_.body.data + received_.body.size - p);
    body = {p, header.length};
    return true;
}

}
