#include "test_framework.h"
#include "bulk/binary_usb.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace {
using namespace BroTracker::BinaryUsb;
using Event = Decoder::Event;

void Require(bool condition) {
    CHECK(condition);
    if (!condition) throw std::runtime_error("Binary USB fixture precondition");
}

BootId Boot(uint8_t tag) {
    BootId boot{};
    boot.back() = tag;
    return boot;
}

struct Wire {
    Decoder decoder;
    std::array<uint8_t, kDecoded> raw{};
    Frame frame{};

    Event Feed(const uint8_t* bytes, unsigned size) {
        Event result = Event::More;
        for (unsigned i = 0; i < size; ++i) result = decoder.Feed(bytes[i], raw.data(), frame);
        return result;
    }

    const Frame& Send(const Control& control) {
        std::array<uint8_t, kWire> bytes{};
        const auto size = Encode(control.View(), bytes.data(), bytes.size());
        Require(size && Feed(bytes.data(), size) == Event::Frame);
        return frame;
    }
};

struct Exchange {
    Host host;
    Wire to_host, to_device;

    void Handshake(Device& device, uint64_t nonce) {
        Control hello, response, probe, confirmed, unused;
        device.Connect();
        Require(host.Start(nonce, hello));
        Require(device.Receive(to_device.Send(hello), response));
        Require(host.Receive(to_host.Send(response), probe));
        CHECK(host.phase() == Phase::Confirming);
        CHECK(!host.Stop(unused));
        Require(device.Receive(to_device.Send(probe), confirmed));
        Require(host.Receive(to_host.Send(confirmed), unused));
        CHECK(host.phase() == Phase::Ready);
        CHECK(device.phase() == Phase::Ready);
    }
};

// Reframe deliberately invalid raw bytes with an independently recomputed CRC.
Event Raw(Wire& wire, std::array<uint8_t, kDecoded> raw, unsigned size, bool repair_crc) {
    if (repair_crc) {
        const auto crc = BroTracker::Bulk::Crc(0xffffffffu, raw.data(), size - kCrc) ^ 0xffffffffu;
        for (unsigned i = 0; i < kCrc; ++i) raw[size - kCrc + i] = uint8_t(crc >> (8 * i));
    }
    std::array<uint8_t, kWire> bytes{};
    BroTracker::Bulk::Cobs::Writer writer(bytes.data(), bytes.size());
    for (unsigned i = 0; i < size; ++i) Require(writer.Put(raw[i]));
    return wire.Feed(bytes.data(), writer.Finish());
}
}

TEST_CASE(BinaryUsbFrameSizes) {
    Host host;
    Control hello;
    Require(host.Start(0x0807060504030201ull, hello));
    Wire wire;
    auto frame = wire.Send(hello);
    CHECK(frame.message == Message::Hello);
    CHECK_EQ(frame.body.size, 12);
    const std::array<uint8_t, 24> expected{
        1, 0, 0, 0, 0, 0, 12, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8
    };
    CHECK(std::equal(expected.begin(), expected.end(), wire.raw.begin()));

    std::array<uint8_t, 512> body{};
    body.fill(0x55);
    frame = {Message::TransferData, 0, 0x44332211u, 0x78563412u, {body.data(), 512}};
    std::array<uint8_t, kWire + 1> bytes{};
    bytes.back() = 0xab;
    const auto size = Encode(frame, bytes.data(), kWire);
    CHECK_EQ(size, kWire);
    CHECK_EQ(bytes.back(), 0xab);
    Require(size && wire.Feed(bytes.data(), size) == Event::Frame);
    CHECK_EQ(wire.frame.request, 0x44332211u);
    CHECK_EQ(wire.frame.epoch, 0x78563412u);
    CHECK_EQ(wire.frame.body.size, 512);
    const std::array<uint8_t, 12> max_header{0xc0, 0, 0x11, 0x22, 0x33, 0x44,
                                             0, 2, 0x12, 0x34, 0x56, 0x78};
    CHECK(std::equal(max_header.begin(), max_header.end(), wire.raw.begin()));
    CHECK_EQ(kDecoded, 528u);
    CHECK_EQ(kWire, 532u);
    CHECK(std::equal(body.begin(), body.end(), wire.frame.body.data));
    CHECK_EQ(Encode(frame, bytes.data(), kWire - 1), 0u);
    frame.body.size = 513;
    CHECK_EQ(Encode(frame, bytes.data(), kWire), 0u);
    frame.body.size = 16;
    CHECK_EQ(Encode(frame, bytes.data(), kWire), 0u);
}

TEST_CASE(BinaryUsbStreamRecovery) {
    Host host;
    Control hello;
    Require(host.Start(42, hello));
    std::array<uint8_t, 2 * kWire> bytes{};
    const auto size = Encode(hello.View(), bytes.data(), kWire);
    Require(size > 4);
    std::copy_n(bytes.begin(), size, bytes.begin() + size);
    Wire wire;
    CHECK(wire.Feed(bytes.data(), size - 2) == Event::More);
    unsigned frames = 0;
    for (unsigned i = size - 2; i < 2 * size; ++i)
        if (wire.decoder.Feed(bytes[i], wire.raw.data(), wire.frame) == Event::Frame) ++frames;
    CHECK_EQ(frames, 2u);
    CHECK(wire.Feed(bytes.data(), size - 2) == Event::More);
    CHECK(wire.decoder.Feed(0, wire.raw.data(), wire.frame) == Event::Invalid);
    CHECK(wire.Feed(bytes.data(), size) == Event::Frame);
    CHECK(wire.Feed(bytes.data(), size - 2) == Event::More);
    CHECK(wire.Feed(bytes.data(), size) == Event::Invalid);
    CHECK(wire.Feed(bytes.data(), size) == Event::Frame);

    for (unsigned i = 0; i < 70000; ++i)
        wire.decoder.Feed(0xff, wire.raw.data(), wire.frame);
    CHECK(wire.decoder.Feed(0, wire.raw.data(), wire.frame) == Event::Invalid);
    CHECK(wire.decoder.Feed(0, wire.raw.data(), wire.frame) == Event::Empty);
    CHECK(wire.Feed(bytes.data(), size) == Event::Frame);
}

TEST_CASE(BinaryUsbFrameValidation) {
    Host host;
    Control hello;
    Require(host.Start(42, hello));
    Wire wire;
    wire.Send(hello);
    const auto original = wire.raw;
    constexpr unsigned size = kHeader + 12 + kCrc;
    for (const unsigned offset : {0u, 1u, 2u, 5u, 6u, 8u}) {
        auto malformed = original;
        malformed[offset] = 0x7f;
        CHECK(Raw(wire, malformed, size, true) == Event::Invalid);
    }
    auto corrupted = original;
    corrupted[size - 1] ^= 0x80;
    CHECK(Raw(wire, corrupted, size, false) == Event::Invalid);
    CHECK(Raw(wire, original, size + 1, true) == Event::Invalid);
    CHECK(Raw(wire, original, size, false) == Event::Frame);
}

TEST_CASE(BinaryUsbVersionAndNonceValidation) {
    Device device(Boot(1));
    device.Connect();
    Exchange link;
    Control hello, response, probe;
    Require(link.host.Start(1, hello));
    hello.body[0] = 2;
    Require(device.Receive(link.to_device.Send(hello), response));
    CHECK_EQ(response.epoch, 0u);
    auto stale = response;
    stale.body[4] = 2;
    CHECK(!link.host.Receive(link.to_host.Send(stale), probe));
    Require(link.host.Receive(link.to_host.Send(response), probe));
    CHECK(link.host.phase() == Phase::Incompatible);
    CHECK(device.phase() == Phase::Hello);

    link.host.Disconnect();
    CHECK(!link.host.Start(1, hello));
    Require(link.host.Start(2, hello));
    Require(device.Receive(link.to_device.Send(hello), response));
    auto old_success = response;
    old_success.body[4] = 1;
    CHECK(!link.host.Receive(link.to_host.Send(old_success), probe));
    Require(link.host.Receive(link.to_host.Send(response), probe));
    auto premature_stop = probe;
    premature_stop.message = Message::Stop;
    premature_stop.request = 1;
    CHECK(device.AdmitStop(link.to_device.Send(premature_stop)) == Result::Ignored);
    auto wrong_probe = probe;
    wrong_probe.body[15] = 2;
    CHECK(!device.Receive(link.to_device.Send(wrong_probe), response));
    Require(device.Receive(link.to_device.Send(probe), response));
    auto wrong_confirmation = response;
    wrong_confirmation.body[16] = 1;
    CHECK(!link.host.Receive(link.to_host.Send(wrong_confirmation), hello));
    CHECK(link.host.Receive(link.to_host.Send(response), hello));
}

TEST_CASE(BinaryUsbStopAndConnectionLifecycle) {
    Exchange link;
    Device device(Boot(1));
    link.Handshake(device, 10);
    Control stop, reply, other;
    Require(link.host.Stop(stop));
    CHECK(device.AdmitStop(link.to_device.Send(stop)) == Result::Accepted);

    Host other_host;
    Require(other_host.Start(99, other));
    CHECK(!device.Receive(link.to_device.Send(other), reply));
    device.Connect(); // Duplicate open notification must not replace the identity.
    CHECK(device.phase() == Phase::Ready);
    CHECK(device.AdmitStop(link.to_device.Send(stop)) == Result::Stale);
    Require(device.StopResult(stop.epoch, stop.request, Result::Accepted, reply));
    auto other_request = reply;
    other_request.request += 65536;
    CHECK(!link.host.Receive(link.to_host.Send(other_request), other));
    CHECK(link.host.Receive(link.to_host.Send(reply), other));
    CHECK(!link.host.Stop(other));
    Require(device.StopResult(stop.epoch, stop.request, Result::Completed, reply));
    CHECK(device.ObserveStop(stop.epoch, stop.request, Result::Completed));
    CHECK(link.host.Receive(link.to_host.Send(reply), other));
    CHECK(!link.host.Receive(link.to_host.Send(reply), other));

    device.Disconnect();
    link.host.Disconnect();
    CHECK(device.AdmitStop(link.to_device.Send(stop)) == Result::Ignored);
    link.Handshake(device, 11);
    Require(link.host.Stop(other));
    CHECK(other.epoch != stop.epoch);
    CHECK_EQ(other.request, stop.request);
    CHECK(device.AdmitStop(link.to_device.Send(stop)) == Result::Ignored);
    CHECK(!link.host.Receive(link.to_host.Send(reply), other));
    CHECK(!device.ObserveStop(stop.epoch, stop.request, Result::Completed));

    device.Disconnect();
    link.host.Disconnect();
    Device rebooted(Boot(2));
    link.Handshake(rebooted, 12);
    Require(link.host.Stop(other));
    CHECK_EQ(other.epoch, stop.epoch); // Boot identity closes this collision.
    CHECK_EQ(other.request, stop.request);
    CHECK(rebooted.AdmitStop(link.to_device.Send(stop)) == Result::Ignored);
    Control unused;
    CHECK(!link.host.Receive(link.to_host.Send(reply), unused));
    CHECK(rebooted.AdmitStop(link.to_device.Send(other)) == Result::Accepted);
}

TEST_CASE(BinaryUsbRequestWindowAndWrap) {
    Requests host, device;
    RequestId normal = 0;
    for (unsigned i = 0; i < Requests::kNormal; ++i) {
        normal = host.Issue(false);
        CHECK(device.Admit(normal, false) == Result::Accepted);
    }
    CHECK_EQ(host.Issue(false), 0);
    const auto stop = host.Issue(true);
    CHECK(device.Admit(stop, true) == Result::Accepted);
    CHECK_EQ(host.Issue(true), 0);
    CHECK(host.Observe(stop, Result::Accepted));
    CHECK_EQ(host.Issue(true), 0);
    CHECK(host.Observe(stop, Result::OutcomeUnknown));
    CHECK(!host.Observe(stop, Result::Completed));
    CHECK(device.Admit(stop + 1, false) == Result::Busy);
    CHECK(device.Observe(normal, Result::Completed));
    CHECK(device.Admit(stop + 1, false) == Result::Stale);
    CHECK(device.Admit(0, true) == Result::Stale);

    CHECK(device.Admit(65536, false) == Result::Accepted);
    CHECK(device.Admit(65535, false) == Result::Stale);
}

TEST_CASE(BinaryUsbRequestIdsCross16BitBoundaryAndExhaustAt32Bits) {
    Requests requests;
    for (RequestId id = 1; id <= 65535; ++id) {
        if (requests.Issue(false) != id || !requests.Observe(id, Result::Completed))
            throw std::runtime_error("Request sequence failed before the 16-bit boundary");
    }
    CHECK_EQ(requests.Issue(true), 65536u);
    const auto normal = requests.Issue(false);
    CHECK_EQ(normal, 65537u);
    CHECK(!requests.Observe(1, Result::Completed)); // Same low 16 bits.
    CHECK(requests.Observe(normal, Result::Completed));
    CHECK(requests.Observe(65536, Result::Completed));

    constexpr auto last = std::numeric_limits<RequestId>::max();
    // Admission shares the high-water mark with issuance. Advance it directly
    // through the public API without issuing billions of requests.
    Require(requests.Admit(last - 1, false) == Result::Accepted);
    Require(requests.Observe(last - 1, Result::Completed));
    CHECK_EQ(requests.Issue(true), last);
    CHECK(requests.Observe(last, Result::Completed));
    CHECK_EQ(requests.Issue(false), 0u);
    CHECK_EQ(requests.Issue(true), 0u);
    CHECK(requests.Admit(last, false) == Result::Stale);
    CHECK(requests.Admit(1, true) == Result::Stale);
    requests.Reset();
    CHECK_EQ(requests.Issue(false), 1u);
}
