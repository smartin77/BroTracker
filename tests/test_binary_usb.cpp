#include "test_framework.h"
#include "bulk/binary_usb.h"
#include "bringup/binary_storage.h"
#include "bringup/binary_instrument.h"
#include "bringup/binary_transport.h"
#include "ui/host_wall_clock.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace {
using namespace BroTracker::BinaryUsb;
using WireEvent = Decoder::Event;

void Require(bool condition, int line) {
    CHECK(condition);
    if (!condition) throw std::runtime_error("Binary USB fixture precondition at line " + std::to_string(line));
}

#define Require(condition) Require((condition), __LINE__)

BootId Boot(uint8_t tag) {
    BootId boot{};
    boot.back() = tag;
    return boot;
}

struct Wire {
    Decoder decoder;
    std::array<uint8_t, kDecoded> raw{};
    Frame frame{};

    WireEvent Feed(const uint8_t* bytes, unsigned size) {
        WireEvent result = WireEvent::More;
        for (unsigned i = 0; i < size; ++i) result = decoder.Feed(bytes[i], raw.data(), frame);
        return result;
    }

    const Frame& Send(const Control& control) {
        std::array<uint8_t, kWire> bytes{};
        const auto size = Encode(control.View(), bytes.data(), bytes.size());
        Require(size && Feed(bytes.data(), size) == WireEvent::Frame);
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
WireEvent Raw(Wire& wire, std::array<uint8_t, kDecoded> raw, unsigned size, bool repair_crc) {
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

TEST_CASE(BinaryUsbWallClockExchange) {
    using namespace BroTracker;
    using namespace BroTracker::BinaryTransport;
    Exchange exchange;
    Device endpoint(Boot(5));
    WallClockDevice clock;
    exchange.Handshake(endpoint, 100);
    uint32_t utc = 1700000000;

    const auto request = [&](const Command& command, uint32_t now, bool can_write = true) {
        const auto id = exchange.host.IssuePattern();
        std::array<uint8_t, kMaxPayload> payload{};
        Packet packet{payload.data()};
        std::array<uint8_t, kWire> bytes{};
        Require(WriteCommand(exchange.host, packet, id, command));
        CHECK(packet.frame.body.size == (command.operation == Operation::ClockGet ? 1u : 12u));
        const auto size = Encode(packet.frame, bytes.data(), bytes.size());
        Require(size && exchange.to_device.Feed(bytes.data(), size) == WireEvent::Frame);
        Command received;
        const auto& frame = exchange.to_device.frame;
        Require(Admit(endpoint, frame, received) == Result::Accepted);
        CHECK(Admit(endpoint, frame, received) != Result::Accepted);
        const auto result = ApplyClock(endpoint, clock, frame, received, now, can_write);
        if (result == ClockResult::Applied) utc = received.clock.utc;
        Require(WriteClockReply(endpoint, packet, id, received.operation,
                               {result, utc, clock.Quality(utc)}));
        CHECK(packet.frame.body.size == 7);
        const auto response_size = Encode(packet.frame, bytes.data(), bytes.size());
        Require(response_size && exchange.to_host.Feed(bytes.data(), response_size) == WireEvent::Frame);
        const auto& response = exchange.to_host.frame;
        auto stale_response = response;
        ++stale_response.epoch;
        ClockReply reply;
        CHECK(!ReadClockReply(exchange.host, stale_response, id, command.operation, reply));
        Require(ReadClockReply(exchange.host, response, id, command.operation, reply));
        CHECK(!ReadClockReply(exchange.host, response, id, command.operation, reply));
        Require(endpoint.FinishPattern(frame.epoch, id));
        CHECK(reply.utc == utc);
        CHECK(reply.quality == clock.Quality(utc));
        return std::pair{id, reply.result};
    };

    const Command get{Operation::ClockGet};
    Command set{Operation::ClockSet};
    const auto [query, state] = request(get, 10);
    CHECK(state == ClockResult::State);
    set.clock = {query, utc + 1, ClockQuality::Synchronized, 900};
    CHECK(request(set, 11, false).second == ClockResult::Busy);
    CHECK(request(set, 5009).second == ClockResult::Applied);
    CHECK(clock.Offset() == 60);
    CHECK(request(set, 5010).second == ClockResult::Stale);
    set.clock = {request(get, 5011).first, utc + 1, ClockQuality::Host, 780};
    CHECK(request(set, 5012).second == ClockResult::Kept);
    CHECK(utc == 1700000001u);
    CHECK(clock.Offset() == -60);
    set.clock.query = request(get, 5013).first;
    CHECK(request(set, 10013).second == ClockResult::Stale);
    set.clock.query = request(get, 10014).first;
    set.clock.utc = kClockMaximum + 1;
    CHECK(request(set, 10015).second == ClockResult::Invalid);

    set.clock.query = request(get, 10016).first;
    set.clock.utc = utc + 1;
    const Frame delayed{Message::TransportCommand, 0, set.clock.query + 1, endpoint.ReadyEpoch(), {}};
    set.clock.quality = ClockQuality::Synchronized;
    endpoint.Disconnect();
    exchange.host.Disconnect();
    exchange.Handshake(endpoint, 101);
    CHECK(ApplyClock(endpoint, clock, delayed, set, 10017, true) == ClockResult::Stale);
    CHECK(request(set, 10017).second == ClockResult::Stale);
    CHECK(clock.Offset() == -60);
    set.clock.query = request(get, 10018).first;
    set.clock.quality = ClockQuality::Host;
    CHECK(request(set, 10019).second == ClockResult::Kept);
}

TEST_CASE(BinaryUsbHostWallClockRefresh) {
    using namespace BroTracker;
    using namespace BroTracker::BinaryTransport;
    Exchange exchange;
    Device endpoint(Boot(6));
    exchange.Handshake(endpoint, 100);
    HostWallClock clock;
    OsClockSample sample{1700000000000LL, 60, ClockQuality::Host, true};
    const auto read = [&] { return sample; };
    std::array<uint8_t, kMaxPayload> payload{};
    Packet packet{payload.data()};
    Command received;

    Require(clock.BinaryCommand(exchange.host, packet, 0, read));
    const auto query = packet.frame.request;
    Require(Admit(endpoint, packet.frame, received) == Result::Accepted);
    CHECK(received.operation == Operation::ClockGet);
    CHECK(!clock.BinaryCommand(exchange.host, packet, 1, read));
    Require(WriteClockReply(endpoint, packet, query, Operation::ClockGet,
                            {ClockResult::State, 0, ClockQuality::Unknown}));
    Require(clock.BinaryResponse(exchange.host, packet.frame));
    Require(endpoint.FinishPattern(endpoint.ReadyEpoch(), query));

    sample.milliseconds += 1000;
    Require(clock.BinaryCommand(exchange.host, packet, 10, read));
    const auto update = packet.frame.request;
    CHECK(update > query);
    Require(Admit(endpoint, packet.frame, received) == Result::Accepted);
    CHECK(received.operation == Operation::ClockSet);
    CHECK(received.clock.query == query);
    CHECK(received.clock.utc == 1700000001u);
    CHECK(received.clock.offset_code == 900);
    Require(WriteClockReply(endpoint, packet, update, Operation::ClockSet,
                            {ClockResult::Applied, received.clock.utc, ClockQuality::Host}));
    Require(clock.BinaryResponse(exchange.host, packet.frame));
    Require(endpoint.FinishPattern(endpoint.ReadyEpoch(), update));

    sample.milliseconds += 2000;
    CHECK(!clock.BinaryCommand(exchange.host, packet, 2010, read));
    sample.milliseconds += 2000;
    sample.offset = 120;
    Require(clock.BinaryCommand(exchange.host, packet, 4010, read));
    const auto lost = packet.frame.request;
    CHECK(!clock.BinaryCommand(exchange.host, packet, 9010, read) || packet.frame.request > lost);
    CHECK(!exchange.host.FinishPattern(lost));
}

TEST_CASE(BinaryUsbFrameSizes) {
    Host host;
    Control hello;
    Require(host.Start(0x0807060504030201ull, hello));
    Wire wire;
    auto frame = wire.Send(hello);
    CHECK(frame.message == Message::Hello);
    CHECK_EQ(frame.body.size, 12);
    const std::array<uint8_t, 28> expected{
        1, 0, 0, 0, 0, 0, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 1, 2, 3, 4, 5, 6, 7, 8
    };
    CHECK(std::equal(expected.begin(), expected.end(), wire.raw.begin()));

    std::array<uint8_t, 516> body{};
    body.fill(0x55);
    frame = {Message::TransferData, 0, 0x44332211u, 0xabcd123478563412ull, {body.data(), 516}};
    std::array<uint8_t, kWire + 1> bytes{};
    bytes.back() = 0xab;
    const auto size = Encode(frame, bytes.data(), kWire);
    CHECK_EQ(size, 540u);
    CHECK_EQ(bytes.back(), 0xab);
    Require(size && wire.Feed(bytes.data(), size) == WireEvent::Frame);
    CHECK_EQ(wire.frame.request, 0x44332211u);
    CHECK_EQ(wire.frame.epoch, 0xabcd123478563412ull);
    CHECK_EQ(wire.frame.body.size, 516);
    const std::array<uint8_t, 16> max_header{0xc0, 0, 0x11, 0x22, 0x33, 0x44,
                                             4, 2, 0x12, 0x34, 0x56, 0x78, 0x34, 0x12, 0xcd, 0xab};
    CHECK(std::equal(max_header.begin(), max_header.end(), wire.raw.begin()));
    CHECK_EQ(kDecoded, 572u);
    CHECK_EQ(kWire, 576u);
    CHECK(std::equal(body.begin(), body.end(), wire.frame.body.data));
    CHECK_EQ(Encode(frame, bytes.data(), size - 1), 0u);
    frame.body.size = 517;
    CHECK_EQ(Encode(frame, bytes.data(), kWire), 0u);
    frame.body.size = 4;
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
    CHECK(wire.Feed(bytes.data(), size - 2) == WireEvent::More);
    unsigned frames = 0;
    for (unsigned i = size - 2; i < 2 * size; ++i)
        if (wire.decoder.Feed(bytes[i], wire.raw.data(), wire.frame) == WireEvent::Frame) ++frames;
    CHECK_EQ(frames, 2u);
    CHECK(wire.Feed(bytes.data(), size - 2) == WireEvent::More);
    CHECK(wire.decoder.Feed(0, wire.raw.data(), wire.frame) == WireEvent::Invalid);
    CHECK(wire.Feed(bytes.data(), size) == WireEvent::Frame);
    CHECK(wire.Feed(bytes.data(), size - 2) == WireEvent::More);
    CHECK(wire.Feed(bytes.data(), size) == WireEvent::Invalid);
    CHECK(wire.Feed(bytes.data(), size) == WireEvent::Frame);

    for (unsigned i = 0; i < 70000; ++i)
        wire.decoder.Feed(0xff, wire.raw.data(), wire.frame);
    CHECK(wire.decoder.Feed(0, wire.raw.data(), wire.frame) == WireEvent::Invalid);
    CHECK(wire.decoder.Feed(0, wire.raw.data(), wire.frame) == WireEvent::Empty);
    CHECK(wire.Feed(bytes.data(), size) == WireEvent::Frame);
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
        CHECK(Raw(wire, malformed, size, true) == WireEvent::Invalid);
    }
    auto corrupted = original;
    corrupted[size - 1] ^= 0x80;
    CHECK(Raw(wire, corrupted, size, false) == WireEvent::Invalid);
    CHECK(Raw(wire, original, size + 1, true) == WireEvent::Invalid);
    CHECK(Raw(wire, original, size, false) == WireEvent::Frame);
}

TEST_CASE(BinaryUsbVersionAndNonceValidation) {
    Device device(Boot(1));
    device.Connect();
    Exchange link;
    Control hello, response, probe;
    Require(link.host.Start(1, hello));
    hello.body[2] = 0; // A deployed 2.0 peer cannot interpret deferred application refusal.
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
    premature_stop.size = 0;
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
    CHECK(other.epoch != stop.epoch);
    CHECK_EQ(uint32_t(other.epoch), uint32_t(stop.epoch));
    CHECK_EQ(other.request, stop.request);
    CHECK(rebooted.AdmitStop(link.to_device.Send(stop)) == Result::Ignored);
    Control unused;
    CHECK(!link.host.Receive(link.to_host.Send(reply), unused));
    CHECK(rebooted.AdmitStop(link.to_device.Send(other)) == Result::Accepted);

    rebooted.Disconnect();
    Exchange fresh_process;
    fresh_process.Handshake(rebooted, 0xabcdef0000000013ull);
    Control fresh_stop;
    Require(fresh_process.host.Stop(fresh_stop));
    CHECK(fresh_stop.epoch != other.epoch);
    CHECK_EQ(fresh_stop.request, other.request);
    CHECK(rebooted.AdmitStop(fresh_process.to_device.Send(other)) == Result::Ignored);
    CHECK(rebooted.AdmitStop(fresh_process.to_device.Send(fresh_stop)) == Result::Accepted);
}

TEST_CASE(BinaryUsbReplayedHandshakeCannotReadyReopenedDevice) {
    Exchange previous;
    Device device(Boot(1));
    previous.Handshake(device, 120);
    const auto old_probe = previous.to_device.frame;
    const auto old_confirmation = previous.to_host.frame;
    Control old_hello, stop, reply;
    Host original;
    Require(original.Start(120, old_hello));
    Require(previous.host.Stop(stop));

    device.Disconnect();
    device.Connect();
    // A replayed HELLO can elicit a reply, but cannot replay the device challenge.
    Wire replay;
    Require(device.Receive(replay.Send(old_hello), reply));
    CHECK(reply.epoch != stop.epoch);
    Control new_probe;
    Require(original.Receive(reply.View(), new_probe));
    CHECK(!original.Receive(old_confirmation, reply));
    CHECK(original.phase() == Phase::Confirming);
    CHECK(!device.Receive(old_probe, reply));
    CHECK(device.phase() == Phase::Confirming);
    CHECK(device.AdmitStop(replay.Send(stop)) == Result::Ignored);
    Require(device.Receive(new_probe.View(), reply));
    Require(original.Receive(reply.View(), new_probe));

    device.Disconnect();
    Exchange fresh;
    fresh.Handshake(device, 121);
    CHECK(!fresh.host.Receive(old_confirmation, reply));
    CHECK(device.AdmitStop(previous.to_device.Send(stop)) == Result::Ignored);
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

TEST_CASE(BinaryUsbStorageRuntimePatternRequiresMatchingScope) {
    namespace Storage = BroTracker::BinaryStorage;
    Exchange exchange;
    Device device(Boot(4));
    exchange.Handshake(device, 101);
    std::array<uint8_t, kMaxPayload> payload{};
    Storage::Packet packet{payload.data()};
    const auto request = exchange.host.IssueStorage();
    CHECK(!Storage::WriteQuery(exchange.host, packet, request,
                              {Storage::Operation::BlankRuntimePattern, 31}));
    CHECK(!Storage::WriteQuery(exchange.host, packet, request,
                              {Storage::Operation::LoadDevelopmentPattern, 0, false, false, "../x"}));
    Require(Storage::WriteQuery(exchange.host, packet, request,
                               {Storage::Operation::BlankRuntimePattern, 64}));
    Storage::Query decoded;
    Require(Storage::Admit(device, packet.frame, decoded) == Result::Accepted);
    CHECK(decoded.operation == Storage::Operation::BlankRuntimePattern);
    CHECK_EQ(decoded.offset, 64u);

    using State = Storage::RuntimePatternState;
    using FileResult = BroTracker::PatternFileResult;
    CHECK(!Storage::WriteRuntimePatternReply(device, packet, request, device.ReadyEpoch(),
        decoded.operation, {State::Applied, FileResult::Ok, 0}));
    Require(Storage::WriteRuntimePatternReply(device, packet, request, device.ReadyEpoch(),
        decoded.operation, {State::Submitted, FileResult::Ok, 17}));
    Storage::RuntimePatternReply reply;
    auto stale = packet.frame;
    ++stale.epoch;
    CHECK(!Storage::ReadRuntimePatternReply(exchange.host, stale, request, decoded.operation, reply));
    CHECK(!Storage::ReadRuntimePatternReply(exchange.host, packet.frame, request,
                                           Storage::Operation::ApplyPatternFile, reply));
    Require(Storage::ReadRuntimePatternReply(exchange.host, packet.frame, request, decoded.operation, reply));
    CHECK(reply.state == State::Submitted);
    CHECK_EQ(reply.publication, 17u);
    Require(Storage::WriteRuntimePatternReply(device, packet, request, device.ReadyEpoch(),
        decoded.operation, {State::Applied, FileResult::Ok, 17}));
    Require(Storage::ReadRuntimePatternReply(exchange.host, packet.frame, request, decoded.operation, reply));
    CHECK(reply.state == State::Applied);
    CHECK(device.FinishStorage(device.ReadyEpoch(), request));
    CHECK(exchange.host.FinishStorage(request));
}

TEST_CASE(BinaryUsbStorageMediaKeepsTheCardIdentityInRawBytes) {
    namespace Storage = BroTracker::BinaryStorage;
    Exchange exchange;
    Device device(Boot(4));
    exchange.Handshake(device, 101);
    std::array<uint8_t, kMaxPayload> payload{};
    Storage::Packet packet{payload.data()};
    const auto request = exchange.host.IssueStorage();
    Require(Storage::WriteQuery(exchange.host, packet, request, {Storage::Operation::Media}));
    Storage::Query decoded;
    Require(Storage::Admit(device, packet.frame, decoded) == Result::Accepted);
    CHECK(decoded.operation == Storage::Operation::Media);

    Storage::MediaFacts facts;
    facts.cid.front() = 0xff;
    facts.cid.back() = 0x9a;
    facts.fat_type = 32;
    facts.sectors = 62000000;
    facts.sectors_per_cluster = 64;
    CHECK(!Storage::WriteMedia(device, packet, request, device.ReadyEpoch(), facts));
    facts.status = Storage::Status::Ok;
    Require(Storage::WriteMedia(device, packet, request, device.ReadyEpoch(), facts));
    Storage::MediaFacts received;
    Require(Storage::ReadMedia(exchange.host, packet.frame, request, received));
    CHECK(received.status == Storage::Status::Ok);
    CHECK(received.cid == facts.cid);
    CHECK_EQ(received.fat_type, facts.fat_type);
    CHECK_EQ(received.sectors, facts.sectors);
    CHECK_EQ(received.sectors_per_cluster, facts.sectors_per_cluster);
}

TEST_CASE(BinaryUsbStorageBrowseWireAndPriorityStop) {
    namespace Storage = BroTracker::BinaryStorage;
    Exchange link;
    Device device(Boot(1));
    link.Handshake(device, 23);
    std::array<uint8_t, 512> scratch{};
    std::array<uint8_t, kWire> bytes{};
    Storage::Packet packet{scratch.data()};
    const auto request = link.host.IssueStorage();
    Require(request != 0);
    const auto path = "/" + std::string(254, 'a');
    Storage::Query query{Storage::Operation::SampleBrowse, 32, false, false, path};
    Require(Storage::WriteQuery(link.host, packet, request, query));
    CHECK_EQ(packet.frame.body.size, 262);
    auto malformed = packet.frame;
    --malformed.body.size;
    Storage::Query decoded;
    CHECK(Storage::Admit(device, malformed, decoded) == Result::Ignored);
    ++malformed.epoch;
    ++malformed.body.size;
    CHECK(Storage::Admit(device, malformed, decoded) == Result::Ignored);
    scratch[0] ^= 1;
    CHECK(Storage::Admit(device, packet.frame, decoded) == Result::Ignored);
    scratch[0] ^= 1;
    const auto count = Encode(packet.frame, bytes.data(), bytes.size());
    CHECK_EQ(count, 285u);
    Require(count && link.to_device.Feed(bytes.data(), count) == WireEvent::Frame);
    Require(Storage::Admit(device, link.to_device.frame, decoded) == Result::Accepted);
    CHECK(decoded.directory == path);
    CHECK_EQ(decoded.offset, 32u);

    Control stop;
    Require(link.host.Stop(stop));
    CHECK(device.AdmitStop(link.to_device.Send(stop)) == Result::Accepted);

    struct Receipt {
        Exchange& link;
        RequestId id;
        std::string_view directory;
        unsigned entries = 0, frames = 0;
    } receipt{link, request, path};
    BroTracker::WavBrowsePage page{};
    std::strcpy(page.directory, path.c_str());
    page.count = 3;
    page.scanned = 64;
    page.next = 2080;
    std::memset(page.entries[0].name, 'x', 255);
    page.entries[0].kind = BroTracker::WavEntryKind::Directory;
    std::strcpy(page.entries[1].name, "First.wav");
    std::strcpy(page.entries[2].name, "Second.wav");
    const auto deliver = [](void* context, const Frame& frame) {
        auto& got = *static_cast<Receipt*>(context);
        std::array<uint8_t, kWire> wire{};
        const auto size = Encode(frame, wire.data(), wire.size());
        CHECK_EQ(size, got.frames == 0 ? 289u : 314u);
        Storage::PageReader reader;
        if (!size || got.link.to_host.Feed(wire.data(), size) != WireEvent::Frame ||
            !reader.Open(got.link.host, got.link.to_host.frame, got.id, Storage::Operation::SampleBrowse))
            return false;
        CHECK_EQ(reader.index, got.entries);
        CHECK_EQ(reader.page.next, 2080u);
        CHECK_EQ(reader.page.scanned, 64);
        CHECK(reader.first == (got.frames == 0));
        CHECK(reader.last == (got.frames == 1));
        CHECK(reader.page.directory == (reader.first ? got.directory : std::string_view{}));
        Storage::Entry entry;
        while (reader.Next(entry)) {
            if (!got.entries) {
                CHECK(entry.directory);
                CHECK_EQ(entry.name.size(), 255u);
            }
            ++got.entries;
        }
        ++got.frames;
        return true;
    };
    Storage::PageCursor cursor;
    CHECK(cursor.Step(device, packet, request, device.ReadyEpoch(), query.operation,
                      {}, nullptr, &page, deliver, &receipt) == Storage::SendResult::Pending);
    Require(cursor.Step(device, packet, request, device.ReadyEpoch(), query.operation,
                        {}, nullptr, &page, deliver, &receipt) == Storage::SendResult::Complete);
    CHECK_EQ(receipt.frames, 2u);
    CHECK_EQ(receipt.entries, 3u);
    Require(link.host.FinishStorage(request));
    Storage::PageReader stale;
    CHECK(!stale.Open(link.host, link.to_host.frame, request, query.operation));
    query.directory = "/../hidden";
    CHECK(!Storage::WriteQuery(link.host, packet, link.host.IssueStorage(), query));
}

TEST_CASE(BinaryUsbStorageUsesBoundedDirectoryScanner) {
    namespace Storage = BroTracker::BinaryStorage;
    struct Directory {
        unsigned entries = 0, reads = 0;
        bool busy = false;
        bool Acquire(bool) { return !busy; }
        void Release(bool) {}
        BroTracker::WavDirectoryResult ReadDirectoryStatus(const char*) {
            return BroTracker::WavDirectoryResult::Ok;
        }
        bool NextDirectoryEntry(const char*, uint32_t& offset, char* name, unsigned,
                                bool& end, bool& directory) {
            ++reads;
            const auto entry = offset / 32;
            end = entry >= entries;
            directory = false;
            if (!end) {
                std::strcpy(name, entry < 64 ? "ignored.txt" : "Sample.wav");
                offset += 32;
            }
            return true;
        }
        BroTracker::WavFileFacts ReadWavFacts(const char*, const char*) {
            return {BroTracker::WavBufferStatus::Success, 44100, 1, 1, 16, true};
        }
    } directory;
    Storage::Query request{Storage::Operation::SampleBrowse, 0, false, true, "/Samples"};
    BroTracker::WavBrowsePage page{};
    Require(Storage::ReadBrowse(directory, request, 1, page) == Storage::Status::Ok);
    CHECK(page.done);
    CHECK_EQ(page.count, 0u);
    directory.entries = 5000;
    directory.reads = 0;
    Require(Storage::ReadBrowse(directory, request, 2, page) == Storage::Status::Ok);
    CHECK(!page.done);
    CHECK_EQ(page.count, 0u);
    CHECK_EQ(directory.reads, 64u);
    CHECK_EQ(page.next, 2048u);
    request.offset = page.next;
    Require(Storage::ReadBrowse(directory, request, 3, page) == Storage::Status::Ok);
    CHECK_EQ(page.count, 1u);
    CHECK(page.entries[0].facts.known);
    CHECK_EQ(page.next, 2080u);
    directory.busy = true;
    CHECK(Storage::ReadBrowse(directory, request, 4, page) == Storage::Status::Busy);
}

TEST_CASE(BinaryUsbStorageReadinessReplySurvivesBackpressure) {
    namespace Storage = BroTracker::BinaryStorage;
    Exchange link;
    Device device(Boot(1));
    link.Handshake(device, 77);
    std::array<uint8_t, 512> scratch{};
    Storage::Packet packet{scratch.data()};
    const auto request = link.host.IssueStorage();
    const auto operation = Storage::Operation::WaitReady;
    Require(Storage::WriteQuery(link.host, packet, request, {operation}));
    Storage::Query decoded;
    Require(Storage::Admit(device, packet.frame, decoded) == Result::Accepted);

    BroTracker::StorageReadyWait timer;
    Storage::Readiness readiness(timer);
    Require(readiness.Begin(operation, request, device.ReadyEpoch(), 100));
    struct Output {
        Host& host;
        RequestId request;
        bool room = false;
        Storage::Status status = Storage::Status::Io;
    } output{link.host, request};
    const auto send = [](void* context, const Frame& frame) {
        auto& output = *static_cast<Output*>(context);
        if (!output.room) return false;
        Storage::PageReader reader;
        if (!reader.Open(output.host, frame, output.request, Storage::Operation::WaitReady)) return false;
        output.status = reader.page.status;
        return true;
    };
    CHECK(readiness.Step(device, packet, 101, true, false, send, &output) == Storage::SendResult::Pending);
    CHECK(readiness.Step(device, packet, 102, true, true, send, &output) == Storage::SendResult::Pending);
    CHECK(timer.Active());
    output.room = true;
    CHECK(readiness.Step(device, packet, 5300, false, false, send, &output) == Storage::SendResult::Complete);
    CHECK(output.status == Storage::Status::Ok);
    CHECK(!timer.Active());
    Require(link.host.FinishStorage(request));
}

TEST_CASE(BinaryUsbStorageNamedBindAndUnknownOutcomeFields) {
    namespace Storage = BroTracker::BinaryStorage;
    Exchange link;
    Device device(Boot(1));
    link.Handshake(device, 78);
    std::array<uint8_t, 512> scratch{};
    Storage::Packet packet{scratch.data()};
    auto request = link.host.IssueStorage();
    Storage::Query query{Storage::Operation::BindTune, 0, false, false, "Named_Tune.btt"};
    query.named.operation.back() = 9;
    query.named.length = 128;
    query.named.raw = 17;
    query.named.btt = 29;
    query.named.present = true;
    query.named.base_length = 96;
    query.named.base_raw = 7;
    query.named.base_btt = 8;
    Require(Storage::WriteQuery(link.host, packet, request, query));
    Storage::Query decoded;
    Require(Storage::Admit(device, packet.frame, decoded) == Result::Accepted);
    CHECK(decoded.directory == query.directory);
    CHECK(decoded.named.operation == query.named.operation);
    CHECK_EQ(decoded.named.id, request);
    CHECK_EQ(decoded.named.base_length, 96u);
    CHECK_EQ(decoded.named.base_raw, 7u);
    CHECK_EQ(decoded.named.base_btt, 8u);
    auto facts = decoded.named;
    facts.state = BroTracker::BttCommitState::Bound;
    Require(Storage::WriteNamedReply(device, packet, request, device.ReadyEpoch(), query.operation, facts));
    BroTracker::BttCommitFacts received;
    Require(Storage::ReadNamedReply(link.host, packet.frame, request, query.operation, facts.operation, received));
    CHECK(received.state == BroTracker::BttCommitState::Bound);
    CHECK_EQ(received.btt, 29u);
    Require(device.FinishStorage(device.ReadyEpoch(), request));
    Require(link.host.FinishStorage(request));

    request = link.host.IssueStorage();
    query.operation = Storage::Operation::TuneOutcome;
    query.directory = {};
    Require(Storage::WriteQuery(link.host, packet, request, query));
    Require(Storage::Admit(device, packet.frame, decoded) == Result::Accepted);
    BroTracker::BttCommitFacts unknown;
    unknown.operation = decoded.named.operation;
    unknown.state = BroTracker::BttCommitState::Unconfirmed;
    Require(Storage::WriteNamedReply(device, packet, request, device.ReadyEpoch(), query.operation, unknown));
    Require(Storage::ReadNamedReply(link.host, packet.frame, request, query.operation, unknown.operation, received));
    CHECK(received.state == BroTracker::BttCommitState::Unconfirmed);
    CHECK_EQ(received.id, 0u);
}

TEST_CASE(BinaryUsbStorageFixedListReconcilesACompletePage) {
    namespace Storage = BroTracker::BinaryStorage;
    Exchange link;
    Device device(Boot(1));
    link.Handshake(device, 79);
    std::array<uint8_t, 512> scratch{};
    Storage::Packet packet{scratch.data()};
    const auto request = link.host.IssueStorage();
    Require(Storage::WriteQuery(link.host, packet, request, {Storage::Operation::TuneList, 32}));
    Storage::Query query;
    Require(Storage::Admit(device, packet.frame, query) == Result::Accepted);

    struct Client {
        Host& host;
        Storage::ListReceiver receiver;
        BroTracker::PatternDirectoryPage staging{};
        Storage::Status status = Storage::Status::Io;
    } client{link.host};
    client.receiver.Begin(link.host, request, query.operation);
    BroTracker::PatternDirectoryPage page{};
    page.next = 160;
    page.count = 2;
    std::strcpy(page.names[0], "One.btt");
    std::strcpy(page.names[1], "Two.btt");
    const auto send = [](void* context, const Frame& frame) {
        auto& got = *static_cast<Client*>(context);
        return got.receiver.Receive(got.host, frame, got.staging, got.status) == Storage::ReceiveResult::Complete;
    };
    Storage::PageCursor cursor;
    Require(cursor.Step(device, packet, request, device.ReadyEpoch(), query.operation,
                        {}, &page, nullptr, send, &client) == Storage::SendResult::Complete);
    CHECK(client.status == Storage::Status::Ok);
    CHECK_EQ(client.staging.next, 160u);
    CHECK_EQ(client.staging.count, 2u);
    CHECK_EQ(std::string_view(client.staging.names[1]), std::string_view("Two.btt"));
}

TEST_CASE(BinaryInstrumentIdentityAndWaveform) {
    namespace Instrument = BroTracker::BinaryInstrument;
    using Instrument::Operation;
    Device device(Boot(7));
    Exchange exchange;
    exchange.Handshake(device, 77);
    auto& host = exchange.host;
    const auto epoch = host.ReadyEpoch();
    std::array<uint8_t, BroTracker::Bulk::kPayload> payload{};
    Instrument::Packet packet{payload.data()};
    Instrument::Command parsed;
    std::array<uint8_t, kWire> bytes{};
    auto transmit = [&](Wire& wire) {
        const auto size = Encode(packet.frame, bytes.data(), bytes.size());
        Require(size && wire.Feed(bytes.data(), size) == WireEvent::Frame);
        return size;
    };
    unsigned command_bytes = 0;
    auto command = [&](Instrument::Command value) {
        const auto id = host.IssueInstrument();
        Require(Instrument::WriteCommand(host, packet, id, value));
        command_bytes = transmit(exchange.to_device);
        Require(Instrument::Admit(device, exchange.to_device.frame, parsed) == Result::Accepted);
        return id;
    };
    auto finish = [&](RequestId id) {
        Require(device.FinishInstrument(epoch, id));
        Require(host.FinishInstrument(id));
    };

    auto id = command({Operation::Identity, 2});
    CHECK_EQ(command_bytes, 24u);
    BroTracker::InstrumentDefinitions definitions(false);
    Require(definitions.Append(0, 3, nullptr));
    Require(definitions.Append(1, 2, nullptr, 12));
    Require(definitions.Append(2, 1, "Samples/Kick 1.wav", 0, {60, 23}));
    const auto facts = BroTracker::InstrumentDefinitionFacts(2, definitions.At(2),
        BroTracker::InstrumentAvailability::Ready);
    Require(Instrument::WriteIdentity(device, packet, id, epoch, facts));
    CHECK_EQ(transmit(exchange.to_host), 45u);
    BroTracker::InstrumentFacts identity;
    CHECK(!Instrument::ReadIdentity(host, exchange.to_host.frame, id, 3, identity));
    Require(Instrument::ReadIdentity(host, exchange.to_host.frame, id, 2, identity));
    CHECK(std::string_view(identity.resource) == facts.resource);
    finish(id);

    id = command({Operation::Parameters, 2});
    CHECK_EQ(command_bytes, 24u);
    const auto parameters = Instrument::ReadParameters(definitions, parsed.slot);
    Require(Instrument::WriteParameters(device, packet, id, epoch, parameters));
    CHECK_EQ(transmit(exchange.to_host), 29u);
    Instrument::Parameters received;
    Require(Instrument::ReadParameters(host, exchange.to_host.frame, id, 2, received));
    CHECK(received.tuning == (BroTracker::SampleTuning{60, 23}));
    finish(id);

    id = command({Operation::Parameters, 1});
    Require(Instrument::WriteParameters(device, packet, id, epoch,
                                        Instrument::ReadParameters(definitions, parsed.slot)));
    CHECK_EQ(transmit(exchange.to_host), 29u);
    Require(Instrument::ReadParameters(host, exchange.to_host.frame, id, 1, received));
    CHECK_EQ(received.midi_channel, 12u);
    finish(id);

    const auto transfer = command({Operation::WaveOpen, 2, 0, 0, 0, "Samples/Kick 1.wav"});
    CHECK_EQ(command_bytes, 42u);
    Instrument::WaveTransfer wave;
    const BroTracker::WaveformSource source{42, 4096, 44100, 2, 16};
    wave.Open(epoch, transfer, parsed.slot, source);
    Instrument::WaveReply meta{Instrument::Status::Ok, transfer, source, {16428, 0x1122334455667788ull, 44, 4096}};
    Require(Instrument::WriteWave(device, packet, transfer, epoch, Operation::WaveOpen, meta));
    CHECK_EQ(transmit(exchange.to_host), 66u);
    Instrument::WaveReply reply;
    Require(Instrument::ReadWave(host, exchange.to_host.frame, transfer, Operation::WaveOpen,
                                 transfer, {}, 0, 0, reply));
    CHECK_EQ(reply.fingerprint.prefix_digest, meta.fingerprint.prefix_digest);
    CHECK_EQ(reply.fingerprint.prefix_bytes, 4096u);
    wave.Sent();
    finish(transfer);

    id = command({Operation::WaveRange, 0, transfer, 1024, Instrument::kBlockBytes});
    CHECK_EQ(command_bytes, 33u);
    CHECK(!wave.Credit(epoch + 1, parsed, source));
    Require(wave.Credit(epoch, parsed, source));
    CHECK_EQ(wave.ReadSize(epoch, source, true, 24), 0u);
    CHECK_EQ(wave.ReadSize(epoch, source, true, 25), 64u);
    CHECK_EQ(wave.ReadSize(epoch, source, false, 0), Instrument::kBlockBytes);
    for (unsigned i = 1; i < Requests::kNormal; ++i) {
        const auto normal = host.IssueInstrument();
        Require(Instrument::WriteCommand(host, packet, normal, {Operation::Identity, 2}));
        CHECK(Instrument::Admit(device, packet.frame, parsed) == Result::Accepted);
    }
    CHECK_EQ(host.IssueInstrument(), 0u);
    Control stop;
    Require(host.Stop(stop));
    CHECK(device.AdmitStop(exchange.to_device.Send(stop)) == Result::Accepted);

    std::array<uint8_t, Instrument::kBlockBytes> pcm{};
    for (unsigned i = 0; i < pcm.size(); ++i) pcm[i] = uint8_t(i * 13);
    const Instrument::WaveReply block{Instrument::Status::Ok, transfer, source, {}, 1024, {pcm.data(), pcm.size()}};
    Require(Instrument::WriteWave(device, packet, id, epoch, Operation::WaveRange, block));
    const auto wire_size = transmit(exchange.to_host);
    CHECK_EQ(wire_size, 533u);
    CHECK(!Instrument::ReadWave(host, exchange.to_host.frame, id, Operation::WaveRange,
                                transfer, source, 1028, 480, reply));
    Require(Instrument::ReadWave(host, exchange.to_host.frame, id, Operation::WaveRange,
                                 transfer, source, 1024, Instrument::kBlockBytes, reply));
    CHECK(std::equal(pcm.begin(), pcm.end(), reply.pcm.data));
    const auto stale = exchange.to_host.frame;
    finish(id);
    CHECK(!Instrument::ReadWave(host, stale, id, Operation::WaveRange, transfer, source, 1024, Instrument::kBlockBytes, reply));
    bytes[10] ^= 1;
    CHECK(exchange.to_host.Feed(bytes.data(), wire_size) != WireEvent::Frame);
    wave.Sent(Instrument::kBlockBytes);
    constexpr unsigned tail_bytes = 12;
    const auto tail_offset = uint32_t(source.Bytes()) - tail_bytes;
    id = command({Operation::WaveRange, 0, transfer, tail_offset, tail_bytes});
    Require(wave.Credit(epoch, parsed, source));
    CHECK_EQ(wave.ReadSize(epoch, source, false, 0), tail_bytes);
    auto tail = block;
    tail.offset = tail_offset;
    tail.pcm.size = tail_bytes - 1;
    CHECK(!Instrument::WriteWave(device, packet, id, epoch, Operation::WaveRange, tail));
    tail.pcm.size = tail_bytes;
    Require(Instrument::WriteWave(device, packet, id, epoch, Operation::WaveRange, tail));
    CHECK_EQ(transmit(exchange.to_host), 48u);
    Require(Instrument::ReadWave(host, exchange.to_host.frame, id, Operation::WaveRange,
                                 transfer, source, tail_offset, Instrument::kBlockBytes, reply));
    CHECK_EQ(reply.pcm.size, tail_bytes);
    CHECK(std::equal(pcm.begin(), pcm.begin() + tail_bytes, reply.pcm.data));
    wave.Sent(tail_bytes);
    finish(id);
    id = command({Operation::WaveCancel, 0, transfer});
    CHECK_EQ(command_bytes, 27u);
    CHECK(wave.Cancel(epoch, parsed.transfer));
    const Instrument::WaveReply cancelled{Instrument::Status::Ok, transfer};
    Require(Instrument::WriteWave(device, packet, id, epoch, Operation::WaveCancel, cancelled));
    CHECK_EQ(transmit(exchange.to_host), 28u);
    Require(Instrument::ReadWave(host, exchange.to_host.frame, id, Operation::WaveCancel,
                                 transfer, {}, 0, 0, reply));
    CHECK_EQ(wave.ReadSize(epoch, source, false, 0), 0u);
    finish(id);
    host.Disconnect();
    CHECK(!Instrument::ReadWave(host, stale, id, Operation::WaveRange, transfer, source, 1024, Instrument::kBlockBytes, reply));
}

TEST_CASE(BinaryAuditionRetiresReplacedCancelledAndDisconnectedRequests) {
    namespace Instrument = BroTracker::BinaryInstrument;
    using Instrument::Operation;
    struct Audition {
        RequestId active = 0, completed = 0;
        bool Request(RequestId id, const char*, uint32_t) { active = id; return true; }
        void CancelThrough(RequestId id) { if (active == id) Cancel(); }
        void Cancel() { active = completed = 0; }
        RequestId TakeResult(unsigned& result) {
            result = 0;
            const auto id = completed;
            completed = 0;
            return id;
        }
    } audition;
    Device device(Boot(8));
    Exchange exchange;
    exchange.Handshake(device, 88);
    auto& host = exchange.host;
    Instrument::AuditionClient client;
    Instrument::AuditionScope scope;
    std::array<uint8_t, BroTracker::Bulk::kPayload> payload{};
    Instrument::Packet packet{payload.data()};
    Instrument::Command admitted;
    auto start = [&] {
        const auto id = host.IssueInstrument();
        Require(client.Start(host, packet, id, {Operation::AuditionStart, 0, 0, 0, 0, "Samples/tone.wav"}));
        Require(Instrument::Admit(device, packet.frame, admitted) == Result::Accepted);
        Require(scope.Start(device, audition, host.ReadyEpoch(), id, admitted, 0) == Instrument::Status::Ok);
        return id;
    };
    for (unsigned repeat = 0; repeat < 2 * Requests::kNormal; ++repeat) {
        const auto previous = start();
        const auto epoch = host.ReadyEpoch();
        Require(Instrument::WriteAuditionResult(device, packet, previous, epoch, Operation::AuditionStart,
                                                {Instrument::Status::Ok, previous}));
        const auto saved = payload;
        auto delayed = packet.frame;
        delayed.body.data = saved.data();

        const auto current = start();
        CHECK(!device.FinishInstrument(epoch, previous));
        CHECK(!host.FinishInstrument(previous));
        Instrument::AuditionResult result;
        CHECK(!client.Receive(host, delayed, previous, Operation::AuditionStart, previous, result));
        CHECK_EQ(scope.Cancel(device, audition, epoch, previous), Instrument::Status::Stale);
        CHECK_EQ(audition.active, current);

        const auto cancel = host.IssueInstrument();
        Require(Instrument::WriteCommand(host, packet, cancel, {Operation::AuditionCancel, 0, current}));
        Require(Instrument::Admit(device, packet.frame, admitted) == Result::Accepted);
        const auto status = scope.Cancel(device, audition, epoch, admitted.transfer);
        CHECK_EQ(status, Instrument::Status::Ok);
        Require(Instrument::WriteAuditionResult(device, packet, cancel, epoch, Operation::AuditionCancel,
                                                {status, current}));
        Require(client.Receive(host, packet.frame, cancel, Operation::AuditionCancel, current, result));
        CHECK(device.FinishInstrument(epoch, cancel));
        CHECK(!host.FinishInstrument(current));
        CHECK(!device.FinishInstrument(epoch, current));
        CHECK(!audition.active);
    }
    const auto old_target = start();
    const auto epoch = host.ReadyEpoch();
    const auto pending_cancel = host.IssueInstrument();
    Require(Instrument::WriteCommand(host, packet, pending_cancel,
                                     {Operation::AuditionCancel, 0, old_target}));
    Require(Instrument::Admit(device, packet.frame, admitted) == Result::Accepted);
    Require(scope.Cancel(device, audition, epoch, admitted.transfer) == Instrument::Status::Ok);
    Require(Instrument::WriteAuditionResult(device, packet, pending_cancel, epoch,
        Operation::AuditionCancel, {Instrument::Status::Ok, old_target}));
    const auto saved_cancel = payload;
    auto delayed_cancel = packet.frame;
    delayed_cancel.body.data = saved_cancel.data();
    CHECK(device.FinishInstrument(epoch, pending_cancel));
    const auto next = start();
    Instrument::AuditionResult ignored;
    CHECK(!client.Receive(host, delayed_cancel, pending_cancel, Operation::AuditionCancel,
                           old_target, ignored));
    CHECK(!host.FinishInstrument(pending_cancel));
    CHECK_EQ(audition.active, next);
    const auto old_epoch = host.ReadyEpoch();
    scope.Disconnect(audition);
    client.Disconnect();
    device.Disconnect();
    host.Disconnect();
    CHECK(!audition.active);
    exchange.Handshake(device, 89);
    const auto current = start();
    CHECK_EQ(current, 1u);
    CHECK(!scope.Matches(old_epoch, current));
    CHECK(!device.FinishInstrument(old_epoch, current));
}

TEST_CASE(BinaryInstrumentVisitFencesStableSlotAndUsesExistingRollback) {
    namespace Instrument = BroTracker::BinaryInstrument;
    using Instrument::Operation;
    using BroTracker::LiveInstrumentVisit;
    struct Owner {
        BroTracker::InstrumentDefinitions definitions{false};
        BroTracker::VariableRateSampleBindings bindings{};
        unsigned commits = 0;
        const auto& Definitions() const { return definitions; }
        const auto& Bindings() const { return bindings; }
        void VisitReady(const LiveInstrumentVisit&) {}
        void VisitKept(bool changed) { commits += changed; }
        unsigned EditTuning(LiveInstrumentVisit& visit, unsigned slot, BroTracker::SampleTuning tuning) {
            const auto result = BroTracker::EditSampleTuning(definitions, bindings, slot, tuning,
                [](unsigned, BroTracker::SampleTuning) { return true; });
            if (!result) visit.MarkEdited(slot, false);
            return result;
        }
        unsigned Replace(LiveInstrumentVisit& visit, const BroTracker::InstrumentDefineRequest& request) {
            const auto outcome = BroTracker::ReplaceInstrumentDefinition(definitions, bindings, request,
                {}, true, [](const auto&) { return true; });
            if (!outcome) visit.MarkEdited(request.expected);
            return outcome;
        }
        unsigned Restore(LiveInstrumentVisit& visit, unsigned slot) {
            return visit.Restore(slot, definitions, bindings, [](unsigned, const auto*) { return true; });
        }
    } owner;
    Require(owner.definitions.Append(0, 1, "Samples/tone.wav", 0, {60, 0}));
    Device device(Boot(9));
    Exchange exchange;
    exchange.Handshake(device, 90);
    auto& host = exchange.host;
    const auto epoch = host.ReadyEpoch();
    LiveInstrumentVisit visit;
    Instrument::VisitScope scope;
    std::array<uint8_t, BroTracker::Bulk::kPayload> payload{};
    Instrument::Packet packet{payload.data()};
    auto exchange_visit = [&](const Instrument::VisitRequest& command, unsigned current_tune,
                              unsigned current_stable) {
        const auto id = host.IssueInstrument();
        Require(Instrument::WriteVisit(host, packet, id, command));
        Instrument::VisitRequest admitted;
        Require(Instrument::AdmitVisit(device, packet.frame, admitted) == Result::Accepted);
        const auto outcome = scope.Apply(admitted, current_tune, current_stable, true, visit, owner);
        Require(Instrument::WriteVisitResult(device, packet, id, epoch, admitted, outcome));
        unsigned result = 255;
        CHECK(!Instrument::ReadVisitResult(host, packet.frame, id, command, command.tune + 1,
                                           command.stable, result));
        if (command.stable) {
            CHECK(!Instrument::ReadVisitResult(host, packet.frame, id, command, command.tune,
                                               command.stable + 1, result));
        }
        Require(Instrument::ReadVisitResult(host, packet.frame, id, command, command.tune,
                                            command.stable, result));
        CHECK(device.FinishInstrument(epoch, id));
        CHECK(host.FinishInstrument(id));
        CHECK(!Instrument::ReadVisitResult(host, packet.frame, id, command, command.tune,
                                           command.stable, result));
        return result;
    };
    const LiveInstrumentVisit::ProcessIdentity process{1, 2, 3, 4};
    CHECK_EQ(exchange_visit({Operation::VisitBegin, 7, 11, 0, process}, 7, 0), 0u);
    Instrument::VisitRequest edit{Operation::VisitTune, 7, 11, 100, process, 0, {62, 12}};
    CHECK_EQ(exchange_visit(edit, 8, 100), 2u);
    CHECK_EQ(exchange_visit(edit, 7, 101), 2u);
    auto foreign = edit;
    ++foreign.process.back();
    CHECK_EQ(exchange_visit(foreign, 7, 100), 2u);
    CHECK_EQ(owner.definitions.At(0)->tuning.root, 60u);
    CHECK_EQ(exchange_visit(edit, 7, 100), 0u);
    CHECK_EQ(owner.definitions.At(0)->tuning.root, 62u);
    CHECK_EQ(exchange_visit({Operation::VisitRestore, 7, 11, 100, process}, 7, 100), 0u);
    CHECK_EQ(owner.definitions.At(0)->tuning.root, 60u);
    CHECK_EQ(exchange_visit({Operation::VisitKeep, 7, 11, 0, process}, 7, 0), 0u);
    CHECK_EQ(owner.commits, 0u);

    CHECK_EQ(exchange_visit({Operation::VisitBegin, 8, 11, 0, process}, 8, 0), 0u);
    edit.tune = 8;
    edit.stable = 101;
    CHECK_EQ(exchange_visit(edit, 8, 101), 0u);
    CHECK_EQ(exchange_visit({Operation::VisitKeep, 8, 11, 0, process}, 8, 0), 0u);
    CHECK_EQ(owner.definitions.At(0)->tuning.root, 62u);
    CHECK_EQ(owner.commits, 1u);
    CHECK_EQ(exchange_visit({Operation::VisitBegin, 8, 12, 0, process}, 8, 0), 0u);
    Instrument::VisitRequest replace{Operation::VisitReplace, 8, 12, 101, process};
    replace.type = 2;
    CHECK_EQ(exchange_visit(replace, 8, 101), 0u);
    CHECK_EQ(owner.definitions.At(0)->type, BroTracker::InstrumentType::MIDI);
    CHECK_EQ(exchange_visit({Operation::VisitRestore, 8, 12, 101, process}, 8, 101), 0u);
    CHECK_EQ(owner.definitions.At(0)->type, BroTracker::InstrumentType::Sample);
}

TEST_CASE(BinaryUsbStepFiveEnvelopeFitsExistingCobsBuffers) {
    constexpr unsigned header = kHeader, payload = kMaxPayload;
    constexpr unsigned decoded = header + payload + kCrc;
    constexpr auto capacity = BroTracker::Bulk::Buffers{}.tx.size();
    static_assert(decoded <= BroTracker::Bulk::Buffers{}.rx.size());
    static_assert(BroTracker::Bulk::Cobs::WireCapacity(decoded) == capacity);
    static_assert(BroTracker::Bulk::Cobs::WireCapacity(decoded + 1) == capacity + 1);
    static_assert(payload - 4 == 548);
    static_assert((payload - (BroTracker::BinaryInstrument::kWaveBlockPrefix)) / 4 * 4 == 536);
    static_assert(4 * (payload - 4) > BroTracker::Bulk::kWindow);
    std::array<uint8_t, capacity> wire{};
    std::array<uint8_t, payload + 1> body;
    body.fill(1);
    Frame frame{Message::InstrumentReply, 0, 0x01010101u, 0x0101010101010101ull, {body.data(), payload}};
    CHECK_EQ(Encode(frame, wire.data(), capacity), capacity);
    CHECK_EQ(Encode(frame, wire.data(), capacity - 1), 0u);
    Require(Encode(frame, wire.data(), capacity) == capacity);
    Wire receiver;
    Require(receiver.Feed(wire.data(), capacity) == WireEvent::Frame);
    CHECK_EQ(receiver.frame.body.size, payload);
    frame.body.size++;
    CHECK_EQ(Encode(frame, wire.data(), capacity), 0u);
    const auto encode_nonzero = [&](unsigned count) {
        BroTracker::Bulk::Cobs::Writer writer(wire.data(), wire.size());
        for (unsigned i = 0; i < count; ++i)
            if (!writer.Put(1)) return 0u;
        return writer.Finish();
    };
    CHECK_EQ(encode_nonzero(decoded), capacity);
    CHECK_EQ(wire.back(), 0u);
    CHECK_EQ(encode_nonzero(decoded + 1), 0u);

    // Nonzero runs in the header and payload alone are sufficient to
    // reach the bound, irrespective of zeros in the computed CRC.
    std::array<uint8_t, header + payload> covered;
    covered.fill(1);
    const auto crc = BroTracker::Bulk::Crc(0xffffffffu, covered.data(), covered.size()) ^ 0xffffffffu;
    BroTracker::Bulk::Cobs::Writer writer(wire.data(), wire.size());
    for (auto byte : covered) CHECK(writer.Put(byte));
    for (unsigned i = 0; i < kCrc; ++i) CHECK(writer.Put(uint8_t(crc >> (8 * i))));
    CHECK_EQ(writer.Finish(), capacity);
    CHECK_EQ(wire.back(), 0u);
}
