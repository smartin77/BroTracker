#include "test_framework.h"
#include "bulk/binary_usb.h"
#include "bringup/binary_storage.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace {
using namespace BroTracker::BinaryUsb;
using WireEvent = Decoder::Event;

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
    Require(size && wire.Feed(bytes.data(), size) == WireEvent::Frame);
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
    CHECK_EQ(packet.frame.body.size, 278);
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
    CHECK_EQ(count, 297u);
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
        CHECK_EQ(size, got.frames == 0 ? 301u : 326u);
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
