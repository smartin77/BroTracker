#pragma once

#include "binary_usb.h"

namespace BroTracker::BinaryBtt {

// The envelope request is the connection-local transfer handle. DATA carries
// a byte offset and object bytes.
constexpr unsigned kData = Bulk::kPayload;
constexpr unsigned kCredit = 4 * kData;

class Link final : private Bulk::Framing {
public:
    struct StopToken {
        BinaryUsb::ConnectionSessionId epoch = 0;
        BinaryUsb::RequestId request = 0;
    };
    struct Application {
        // False retains the decoded frame in the wire RX buffer. The callback
        // must leave it untouched and perform no request side effects on refusal.
        virtual bool Receive(const BinaryUsb::Frame&) = 0;
        // Retire a staged multipart request whose continuation was refused.
        // Submitted operations must remain owned by their completion paths.
        virtual bool RejectContinuation(const BinaryUsb::Frame&) { return false; }
        // A pending frame borrows application storage until Queued returns.
        virtual bool Next(BinaryUsb::Frame&) = 0;
        virtual void Queued(const BinaryUsb::Frame&) = 0;
        virtual void Disconnected() = 0;
    protected:
        ~Application() = default;
    };
    Link(BinaryUsb::Host& host, Bulk::Buffers& buffers, Application* app = nullptr) noexcept
        : pump_(Bulk::Role::Host, buffers), buffers_(buffers), app_(app), host_(&host) {}
    Link(BinaryUsb::Device& device, Bulk::Buffers& buffers, Application* app = nullptr) noexcept
        : pump_(Bulk::Role::Device, buffers), buffers_(buffers), app_(app), device_(&device) {}

    // Called on physical open, after the platform has flushed its transport.
    bool StartHost(uint64_t nonce, uint32_t now) noexcept;
    bool StartDevice(uint32_t now) noexcept;
    bool Ready() const noexcept { return Current(); }
    // Called after the existing binary handshake reaches Ready.
    bool Attach() noexcept;
    bool Open(const Bulk::Id&, Bulk::Direction, const Bulk::Descriptor&, Bulk::Endpoint&, uint32_t now);
    void Tick(Bulk::Transport&, Bulk::Endpoint&, Bulk::Clock&, uint32_t now, Bulk::Budget = {});
    void Disconnect(Bulk::Endpoint&);
    bool Cancel() { return Current() && pump_.Cancel(); }
    // This advances the existing adapter commit barrier. The sink still owns
    // all application authorization and may reject persistent commitment.
    bool Commit() { return Current() && pump_.Commit(); }
    bool Stop(StopToken* queued = nullptr, BinaryUsb::Host::StopObserver observer = nullptr,
              void* context = nullptr);
    StopToken PendingStop() const noexcept { return {epoch_, stop_}; }
    bool CompleteStop(StopToken, BinaryUsb::Result);
    // The device owner calls this after retiring a staged Pattern on STOP.
    void ReportRejectedPattern(BinaryUsb::RequestId id) noexcept { rejected_pattern_ = id; }
    BinaryUsb::RequestId Handle() const noexcept { return handle_; }
    const Bulk::Pump& Transfer() const noexcept { return pump_; }

private:
    uint64_t Epoch() const noexcept;
    const BinaryUsb::BootId& Boot() const noexcept;
    bool Current() const noexcept;
    void OpeningTick(Bulk::Transport&, Bulk::Endpoint&, Bulk::Clock&, uint32_t now, Bulk::Budget);
    bool QueueHandshake(const BinaryUsb::Control&, bool boundary = false) noexcept;
    void Retire() noexcept;
    unsigned EncodeFrame(const Bulk::Header&, Bulk::Payload, uint8_t*, unsigned) override;
    Bulk::Decoder::Event Feed(uint8_t, uint8_t*) override;
    bool Received(Bulk::Header&, Bulk::Bytes&) const override;
    bool InputPaused() const noexcept override { return application_pending_ || yield_input_; }
    bool PriorityPending() const noexcept override { return priority_.message != BinaryUsb::Message::Invalid; }
    unsigned Priority(uint8_t*, unsigned) override;

    Bulk::Pump pump_;
    Bulk::Buffers& buffers_;
    Application* app_;
    BinaryUsb::Host* host_ = nullptr;
    BinaryUsb::Device* device_ = nullptr;
    BinaryUsb::Decoder decoder_;
    BinaryUsb::Frame received_;
    BinaryUsb::Control priority_;
    Bulk::Id operation_{};
    BinaryUsb::RequestId handle_ = 0, stop_ = 0, busy_ = 0;
    BinaryUsb::RequestId rejected_first_ = 0, rejected_last_ = 0, rejected_pattern_ = 0;
    uint64_t epoch_ = 0;
    uint16_t direction_ = 0;
    uint32_t opening_at_ = 0;
    uint16_t opening_size_ = 0, opening_sent_ = 0;
    bool opening_ = false;
    bool application_turn_ = true;
    bool open_encoded_ = false;
    bool application_pending_ = false;
    bool yield_input_ = false;
};

}
