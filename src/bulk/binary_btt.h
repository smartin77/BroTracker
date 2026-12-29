#pragma once

#include "binary_usb.h"

namespace BroTracker::BinaryBtt {

// The envelope request is the connection-local transfer handle. DATA carries
// a byte offset and object bytes.
constexpr unsigned kData = Bulk::kPayload;
constexpr unsigned kCredit = 4 * kData;

class Link final : private Bulk::Framing {
public:
    Link(BinaryUsb::Host& host, Bulk::Buffers& buffers) noexcept
        : pump_(Bulk::Role::Host, buffers), host_(&host) {}
    Link(BinaryUsb::Device& device, Bulk::Buffers& buffers) noexcept
        : pump_(Bulk::Role::Device, buffers), device_(&device) {}

    // Called after the existing binary handshake reaches Ready.
    bool Attach() noexcept;
    bool Open(const Bulk::Id&, Bulk::Direction, const Bulk::Descriptor&, Bulk::Endpoint&, uint32_t now);
    void Tick(Bulk::Transport&, Bulk::Endpoint&, Bulk::Clock&, uint32_t now, Bulk::Budget = {});
    void Disconnect(Bulk::Endpoint&);
    bool Cancel() { return Current() && pump_.Cancel(); }
    // This advances the existing adapter commit barrier. The sink still owns
    // all application authorization and may reject persistent commitment.
    bool Commit() { return Current() && pump_.Commit(); }
    bool Stop();
    struct StopToken {
        uint64_t epoch;
        BinaryUsb::RequestId request;
    };
    StopToken PendingStop() const noexcept { return {epoch_, stop_}; }
    bool CompleteStop(StopToken, BinaryUsb::Result);
    BinaryUsb::RequestId Handle() const noexcept { return handle_; }
    const Bulk::Pump& Transfer() const noexcept { return pump_; }

private:
    uint64_t Epoch() const noexcept;
    const BinaryUsb::BootId& Boot() const noexcept;
    bool Current() const noexcept;
    void Retire() noexcept;
    unsigned EncodeFrame(const Bulk::Header&, Bulk::Payload, uint8_t*, unsigned) override;
    Bulk::Decoder::Event Feed(uint8_t, uint8_t*) override;
    bool Received(Bulk::Header&, Bulk::Bytes&) const override;
    unsigned Priority(uint8_t*, unsigned) override;

    Bulk::Pump pump_;
    BinaryUsb::Host* host_ = nullptr;
    BinaryUsb::Device* device_ = nullptr;
    BinaryUsb::Decoder decoder_;
    BinaryUsb::Frame received_;
    BinaryUsb::Control priority_;
    Bulk::Id operation_{};
    BinaryUsb::RequestId handle_ = 0, stop_ = 0, busy_ = 0;
    uint64_t epoch_ = 0;
    uint16_t direction_ = 0;
    bool open_encoded_ = false;
};

}
