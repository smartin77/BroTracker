#include "binary_btt.h"
#include "../bringup/mod_import_protocol.h"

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

bool ApplicationMessage(Message message) noexcept {
    return message != Message::Invalid && message != Message::Hello &&
        message != Message::HelloReply && message != Message::StateProbe &&
        message != Message::StateConfirmed && message != Message::Stop && message != Message::Result &&
        !BinaryUsb::IsTransfer(message);
}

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

uint64_t Link::Epoch() const noexcept {
    return host_ ? host_->ReadyEpoch() : device_->ReadyEpoch();
}

const BinaryUsb::BootId& Link::Boot() const noexcept {
    return host_ ? host_->Boot() : device_->Boot();
}

bool Link::Current() const noexcept {
    return epoch_ && epoch_ == Epoch() && pump_.LinkIdentity() == Boot();
}

bool Link::QueueHandshake(const BinaryUsb::Control& control, bool boundary) noexcept {
    auto& wire = buffers_.tx;
    if (boundary) wire[0] = 0;
    const auto size = BinaryUsb::Encode(control.View(), wire.data() + boundary,
                                        unsigned(wire.size()) - boundary);
    opening_sent_ = 0;
    opening_size_ = size ? uint16_t(size + boundary) : 0;
    return opening_size_ != 0;
}

bool Link::StartHost(uint64_t nonce, uint32_t now) noexcept {
    if (!host_ || epoch_ || opening_) return false;
    BinaryUsb::Control hello;
    if (!host_->Start(nonce, hello)) return false;
    if (!QueueHandshake(hello, true)) {
        host_->Disconnect();
        return false;
    }
    opening_ = true;
    opening_at_ = now;
    return true;
}

bool Link::StartDevice(uint32_t now) noexcept {
    if (!device_ || epoch_ || opening_ || device_->phase() != BinaryUsb::Phase::Closed)
        return false;
    device_->Connect();
    if (device_->phase() != BinaryUsb::Phase::Hello) return false;
    opening_ = true;
    opening_at_ = now;
    return true;
}

void Link::OpeningTick(Bulk::Transport& transport, Bulk::Endpoint& endpoint, Bulk::Clock& clock,
                       uint32_t now, Bulk::Budget budget) {
    if (now - opening_at_ >= 2000) {
        Disconnect(endpoint);
        return;
    }
    const auto start = clock.Micros();
    const auto max_wire = std::min(budget.wire, 1024u);
    const auto max_us = std::min(budget.micros, uint32_t(100));
    if (!max_wire || !max_us) return;
    if (opening_size_) {
        const auto count = std::min(max_wire, unsigned(opening_size_ - opening_sent_));
        const auto written = transport.Write(buffers_.tx.data() + opening_sent_, count);
        if (written < 0 || unsigned(written) > count) {
            Disconnect(endpoint);
            return;
        }
        opening_sent_ += uint16_t(written);
        if (opening_sent_ != opening_size_) return;
        opening_size_ = opening_sent_ = 0;
    } else {
        for (unsigned i = 0; i < max_wire && clock.Micros() - start < max_us; ++i) {
            uint8_t byte;
            const auto read = transport.Read(&byte, 1);
            if (read < 0 || read > 1) {
                Disconnect(endpoint);
                return;
            }
            if (!read) return;
            if (decoder_.Feed(byte, buffers_.rx.data(), received_) != Bulk::Decoder::Event::Frame)
                continue;
            BinaryUsb::Control reply;
            const auto handled = host_ ? host_->Receive(received_, reply) :
                device_->Receive(received_, reply);
            if (!handled) continue;
            if (reply.message != Message::Invalid && !QueueHandshake(reply)) {
                Disconnect(endpoint);
                return;
            }
            break;
        }
    }
    if (!opening_size_ && Epoch()) {
        if (!Attach()) Disconnect(endpoint);
        else opening_ = false;
    }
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
        (descriptor.object != 1 && descriptor.object != 3 &&
         !(descriptor.object == ModSource::kObject && direction == Bulk::Direction::Download) &&
         !(descriptor.object == ModImport::kAssetObject && direction == Bulk::Direction::Upload))) return false;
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
    if (opening_) {
        OpeningTick(transport, endpoint, clock, now, budget);
        return;
    }
    if (!epoch_) return;
    if (!Current()) {
        Disconnect(endpoint);
        return;
    }
    yield_input_ = false;
    const bool retained = application_pending_;
    pump_.Tick(transport, endpoint, clock, now, budget, this);
    if (pump_.LinkMode() == Bulk::Mode::Lost) Disconnect(endpoint);
    else {
        if (!pump_.Active() && pump_.WireIdle()) Retire();
        // Device dispatch can call foreground owners. Run it outside the
        // codec budget and leave the borrowed frame intact until accepted.
        if (application_pending_) {
            if (device_) {
                if (rejected_first_ || rejected_pattern_ || !app_->Receive(received_)) {
                    if (!retained || !budget.wire || !budget.micros || pump_.WriteProgress()) return;
                    uint8_t byte;
                    const auto read = transport.Read(&byte, 1);
                    if (!read) return;
                    if (read != 1) {
                        Disconnect(endpoint);
                        return;
                    }
                    if (received_.message == Message::PatternBlock || received_.message == Message::PatternCommit) {
                        if (app_->RejectContinuation(received_)) rejected_pattern_ = received_.request;
                    } else if (device_->RetireUnprocessed(received_)) {
                        if (!rejected_first_) rejected_first_ = received_.request;
                        rejected_last_ = received_.request;
                    }
                    application_pending_ = false;
                    // This is the first byte after the retained delimiter.
                    Feed(byte, buffers_.rx.data());
                }
                application_pending_ = false;
            } else if (app_->Receive(received_)) {
                application_pending_ = false;
            }
        }
    }
}

void Link::Disconnect(Bulk::Endpoint& endpoint) {
    const auto current = Current() || opening_;
    Retire();
    pump_.Reset(true, endpoint);
    decoder_.Reset();
    received_ = {};
    priority_ = {};
    stop_ = busy_ = 0;
    rejected_first_ = rejected_last_ = rejected_pattern_ = 0;
    epoch_ = 0;
    opening_size_ = opening_sent_ = 0;
    opening_ = false;
    application_turn_ = true;
    application_pending_ = false;
    if (current) {
        if (host_) host_->Disconnect();
        else device_->Disconnect();
    }
    if (app_) app_->Disconnected();
}

bool Link::Stop(StopToken* queued, BinaryUsb::Host::StopObserver observer, void* context) {
    if (!host_ || !Current() || priority_.message != Message::Invalid ||
        !host_->Stop(priority_, observer, context)) return false;
    if (queued) *queued = {priority_.epoch, priority_.request};
    return true;
}

bool Link::CompleteStop(StopToken token, BinaryUsb::Result result) {
    if (!device_ || !Current() || !stop_ || token.epoch != epoch_ || token.request != stop_ ||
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
    // Let an earlier OPEN reach the peer before records with newer request IDs.
    if (host_ && pump_.OperationPhase() == Bulk::Phase::Opening && !open_encoded_) return 0;
    if (priority_.message == Message::Invalid) {
        const bool active = pump_.Active();
        if ((rejected_pattern_ || rejected_first_) && (!active || application_turn_)) {
            const auto first = rejected_pattern_ ? rejected_pattern_ : rejected_first_;
            const auto last = rejected_pattern_ ? rejected_pattern_ : rejected_last_;
            uint8_t body[4];
            Write32(body, last);
            const auto size = BinaryUsb::Encode({Message::ApplicationBusy, 0, first, epoch_,
                {body, sizeof(body)}}, wire, capacity);
            if (size) {
                application_turn_ = !active;
                if (rejected_pattern_) rejected_pattern_ = 0;
                else rejected_first_ = rejected_last_ = 0;
            }
            return size;
        }
        if (busy_) {
            uint8_t body[36]{};
            Write32(body, 9); // Existing bulk Busy status.
            const auto size = BinaryUsb::Encode({Message::TransferStatus, 0, busy_, epoch_,
                {body, sizeof(body)}}, wire, capacity);
            if (size) busy_ = 0;
            return size;
        }
        if (!app_) return 0;
        if (active && !application_turn_) {
            application_turn_ = true;
            return 0;
        }
        BinaryUsb::Frame frame;
        if (!app_->Next(frame) || frame.epoch != epoch_ || !ApplicationMessage(frame.message))
            return 0;
        const auto size = BinaryUsb::Encode(frame, wire, capacity);
        if (size) {
            application_turn_ = !active;
            app_->Queued(frame);
        }
        return size;
    }
    const auto size = BinaryUsb::Encode(priority_.View(), wire, capacity);
    if (size) priority_ = {};
    return size;
}

unsigned Link::EncodeFrame(const Bulk::Header& header, Bulk::Payload payload,
                           uint8_t* wire, unsigned capacity) {
    const auto record = std::find_if(std::begin(kRecords), std::end(kRecords),
        [&](Record item) { return item.kind == header.kind; });
    if (!handle_ || record == std::end(kRecords) || header.operation != operation_) return 0;
    uint8_t prefix[17];
    unsigned size = 0;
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
    if (received_.epoch != epoch_) return Event::Empty;

    if (received_.message == Message::Stop) {
        if (!device_ || device_->AdmitStop(received_) != BinaryUsb::Result::Accepted) return Event::Empty;
        stop_ = received_.request;
        yield_input_ = true;
        return Event::Frame;
    }
    if (received_.message == Message::Result && host_) {
        BinaryUsb::Control unused;
        host_->Receive(received_, unused);
        return Event::Empty;
    }
    if (!BinaryUsb::IsTransfer(received_.message)) {
        if (app_ && ApplicationMessage(received_.message))
            application_pending_ = device_ || !app_->Receive(received_);
        return Event::Empty;
    }
    if (received_.message == Message::TransferOpen) {
        // The existing pump owns one BTT object at a time. A second OPEN
        // cannot replace its binding, even if its handle is higher.
        if (!device_ || received_.request == handle_) return Event::Empty;
        const auto* p = received_.body.data;
        Bulk::Descriptor descriptor;
        if (p[0] > 1 || !Bulk::ParseDescriptor({p + 17, uint16_t(received_.body.size - 17)}, descriptor) ||
            (descriptor.object != 1 && descriptor.object != 3 &&
             !(descriptor.object == ModSource::kObject && p[0] == 0) &&
             !(descriptor.object == ModImport::kAssetObject && p[0] == 1)) ||
            std::all_of(p + 1, p + 17, [](uint8_t b) { return b == 0; }))
            return Event::Empty;
        if (handle_ || pump_.Active() || !pump_.ControlRoom()) {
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
    const auto* p = received_.body.data;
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
