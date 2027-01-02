#include "bringup/binary_pattern_notice_queue.h"
#include "bringup/variable_rate_player_adapter.h"
#include "bringup/binary_pattern.h"
#include "bringup/binary_transport.h"
#include "test_framework.h"
#include "bulk/binary_btt.h"
#include "bringup/pattern_control.h"
#include "bringup/variable_rate_player_adapter.h"
#include "btt_pattern_layout.h"
#include "foundation.h"
#include "bringup/mod_source_download.h"
#include "ui/mod_download.h"
#include "workflow.h"
#include "staging_client.h"
#include "bringup/mod_import_staging.h"
#include <map>

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iterator>
#include <random>
#include <chrono>
#include <stdexcept>

namespace {
using namespace BroTracker;
using namespace Bulk;
namespace Usb = BinaryUsb;

void RequireAt(bool condition, const char* text) {
    CHECK(condition);
    if (!condition) throw std::runtime_error(text);
}
#define REQUIRE(condition) RequireAt((condition), #condition)

uint32_t FullCrc(const std::vector<uint8_t>& bytes) {
    return Crc(0xffffffffu, bytes.data(), unsigned(bytes.size())) ^ 0xffffffffu;
}

struct Memory final : btt::Reader, btt::Writer {
    std::vector<uint8_t> bytes;
    const void* identity() const override { return this; }
    uint32_t size() const override { return uint32_t(bytes.size()); }
    bool resize(uint32_t length) override { bytes.resize(length); return true; }
    unsigned read(uint32_t at, void* dst, unsigned count) const override {
        if (at > size() || count > size() - at) return 0;
        std::memcpy(dst, bytes.data() + at, count);
        return count;
    }
    unsigned write(uint32_t at, const void* src, unsigned count) override {
        if (at > size() || count > size() - at) return 0;
        std::memcpy(bytes.data() + at, src, count);
        return count;
    }
};

std::shared_ptr<Memory> Native() {
    auto backing = std::make_shared<Memory>();
    btt::Workspace work;
    const uint8_t uuid[16]{1};
    REQUIRE(btt::WriteEmptyTune(*backing, work, 32, uuid, 12000) == btt::Result::Ok);
    return backing;
}

std::shared_ptr<Memory> Legacy() {
    namespace Layout = btt_layout;
    std::vector<Layout::Section> sections{{"TUNE", 0, {}}, {"ORDR", 0, {}}, {"PATT", 1, {}}};
    auto& tune = sections[0].bytes;
    Layout::Tlv(tune, 1, 4, std::vector<uint8_t>(16, 1));
    Layout::Tlv(tune, 2, 5, {'T', 'u', 'n', 'e'});
    Layout::Scalar(tune, 3, 4, 12000);
    Layout::Scalar(tune, 4, 1, 8);
    Layout::Scalar(tune, 5, 4, 1);
    Layout::Scalar(tune, 6, 4, 2);
    Layout::Tlv(sections[1].bytes, 1, 6, {1, 0, 0, 0});
    Layout::Pattern pattern;
    pattern.Clear(16);
    REQUIRE(Layout::Encode(pattern, 4, sections[2].bytes));
    auto backing = std::make_shared<Memory>();
    backing->bytes = Layout::Envelope(sections);
    return backing;
}

struct SinkSource final : Endpoint {
    std::shared_ptr<Memory> source, sink;
    Descriptor facts;
    std::array<uint8_t, 329> path{};
    unsigned written = 0, stops = 0, cancels = 0, commits = 0, abandonments = 0, opens = 0, major = 0;
    uint32_t* sink_clock = nullptr;
    bool blocked = false, validate_btt = false, commit_allowed = true;
    Outcome finished = Outcome::Pending;

    void Save(Descriptor value) {
        facts = value;
        if (value.path.size) std::copy_n(value.path.data, value.path.size, path.begin());
        facts.path.data = path.data();
    }
    bool Open(const Descriptor& descriptor, bool sender) override {
        ++opens;
        finished = Outcome::Pending;
        Save(descriptor);
        written = 0;
        if (sender) {
            REQUIRE(source != nullptr);
            if (!facts.total) facts.total = source->size();
        } else sink = std::make_shared<Memory>();
        return true;
    }
    Descriptor Describe() const override { return facts; }
    bool Accepted(const Descriptor& descriptor) override { Save(descriptor); return true; }
    int Source(uint32_t offset, uint8_t* dst, unsigned count) override {
        return int(source->read(offset, dst, std::min(count, 307u)));
    }
    int Sink(uint32_t offset, const uint8_t* src, unsigned count) override {
        if (sink_clock) *sink_clock += 100;
        if (blocked) return 0;
        REQUIRE(offset == written && offset + count <= facts.total);
        count = std::min(count, 337u);
        sink->bytes.insert(sink->bytes.end(), src, src + count);
        written += count;
        return int(count);
    }
    Outcome Verify(uint32_t total, uint32_t crc) override {
        if (written != total || FullCrc(sink->bytes) != crc) return Outcome::Failed;
        if (validate_btt) {
            btt::Document document;
            btt::Workspace work;
            if (btt::Validate(sink, document, work) != btt::Result::Ok ||
                document.whole_crc != facts.btt_crc) return Outcome::Failed;
            major = document.major;
        }
        return Outcome::Ok;
    }
    bool CommitSupported() const override { return commit_allowed; }
    Outcome Commit() override { ++commits; return Outcome::Ok; }
    Outcome Cancel() override { ++cancels; sink.reset(); return Outcome::Ok; }
    void Stop() override { ++stops; }
    void Text(Bytes) override { CHECK(false); }
    void Finished(Outcome outcome) override { finished = outcome; }
    void Abandoned() override { ++abandonments; sink.reset(); }
};

struct Pipe {
    std::deque<uint8_t> bytes;
    std::vector<uint8_t> log;
};
struct Port final : Transport {
    Pipe& rx;
    Pipe& tx;
    unsigned quantum = 97;
    bool stalled = false, partial = false;
    Port(Pipe& in, Pipe& out) : rx(in), tx(out) {}
    int Read(uint8_t* dst, unsigned count) override {
        const auto size = std::min<unsigned>(count, unsigned(rx.bytes.size()));
        for (unsigned i = 0; i < size; ++i) {
            dst[i] = rx.bytes.front();
            rx.bytes.pop_front();
        }
        return int(size);
    }
    int Write(const uint8_t* src, unsigned count) override {
        if (stalled) return 0;
        const auto size = std::min(quantum, count);
        partial |= size < count;
        tx.bytes.insert(tx.bytes.end(), src, src + size);
        tx.log.insert(tx.log.end(), src, src + size);
        return int(size);
    }
};
struct Time final : Clock {
    uint32_t elapsed = 0;
    uint32_t Micros() override { return elapsed; }
};

struct Pair {
    Buffers hbuf, dbuf;
    Usb::BootId boot{1};
    Usb::Host host;
    Usb::Device device{boot};
    BinaryBtt::Link a, b;
    SinkSource he, de;
    Endpoint* host_endpoint=&he;
    Endpoint* device_endpoint=&de;
    Pipe ab, ba;
    Port hp{ba, ab}, dp{ab, ba};
    Time clock;
    uint32_t now = 0;
    Descriptor desc;
    Id operation{9};

    Pair(BinaryBtt::Link::Application* host_app = nullptr,
         BinaryBtt::Link::Application* device_app = nullptr)
        : a(host, hbuf, host_app), b(device, dbuf, device_app) { Connect(10); }

    void Connect(uint64_t nonce) {
        REQUIRE(b.StartDevice(now));
        REQUIRE(a.StartHost(nonce, now));
        Until([&]{return a.Ready() && b.Ready();});
        ab.log.clear();
        ba.log.clear();
    }
    void Tick() {
        a.Tick(hp, *host_endpoint, clock, now);
        b.Tick(dp, *device_endpoint, clock, now++);
    }
    template<class Predicate> void Until(Predicate predicate) {
        for (unsigned i = 0; i < 12000 && !predicate(); ++i) Tick();
        REQUIRE(predicate());
    }
    void Start(std::shared_ptr<Memory> data, Direction direction, bool validate = false,
               uint32_t advertised_crc = 0, bool override_crc = false) {
        static constexpr uint8_t path[]{'T', 'u', 'n', 'e'};
        desc = {};
        desc.path = {path, sizeof(path)};
        desc.revision = 8;
        desc.total = data->size();
        desc.raw_crc = override_crc ? advertised_crc : FullCrc(data->bytes);
        if (validate && data->size() >= 24) {
            for (unsigned i = 0; i < 4; ++i) desc.btt_crc |= uint32_t(data->bytes[20 + i]) << (8 * i);
        }
        he.validate_btt = de.validate_btt = validate;
        auto requested = desc;
        if (direction == Direction::Download) {
            de.source = data;
            requested.total = 0;
        } else he.source = data;
        REQUIRE(a.Open(operation, direction, requested, he, now));
    }
    void Complete(Direction direction) {
        if (direction == Direction::Upload) {
            Until([&]{return a.Transfer().OperationPhase() == Phase::Verified;});
            CHECK_EQ(de.commits, 0u);
            REQUIRE(a.Commit());
        }
        Until([&]{return !a.Handle() && !b.Handle();});
        CHECK_EQ(he.finished, Outcome::Ok);
        CHECK_EQ(de.finished, Outcome::Ok);
    }
    void Inject(Usb::Message kind, Usb::RequestId handle, uint64_t epoch, const std::vector<uint8_t>& body,
                bool corrupt = false) {
        std::array<uint8_t, 576> wire{};
        const auto size = Usb::Encode({kind, 0, handle, epoch, {body.data(), uint16_t(body.size())}},
                                      wire.data(), wire.size());
        REQUIRE(size > 2);
        if (corrupt) wire[size - 2] ^= 0x80;
        ab.bytes.insert(ab.bytes.end(), wire.begin(), wire.begin() + size);
    }
};

TEST_CASE(BinaryBttHandshakeUsesSharedBuffersAcrossBackpressureAndReopen) {
    Pair pair;
    const auto old_epoch = pair.host.ReadyEpoch();
    pair.a.Disconnect(pair.he);
    pair.b.Disconnect(pair.de);
    pair.hp.stalled = true;
    REQUIRE(pair.b.StartDevice(pair.now));
    REQUIRE(pair.a.StartHost(11, pair.now));
    pair.Until([&]{return pair.host.phase() == Usb::Phase::Closed &&
                           pair.device.phase() == Usb::Phase::Closed;});
    CHECK(pair.ab.log.empty());
    CHECK(!pair.a.Ready() && !pair.b.Ready());

    pair.hp.stalled = false;
    pair.hp.quantum = 1;
    pair.dp.quantum = 2;
    // The host's leading delimiter ends an incomplete frame from a prior open.
    pair.ab.bytes.insert(pair.ab.bytes.end(), {8, 1, 2});
    REQUIRE(pair.b.StartDevice(pair.now));
    REQUIRE(pair.a.StartHost(12, pair.now));
    pair.Until([&]{return pair.a.Ready() && pair.b.Ready();});
    CHECK(pair.hp.partial && pair.dp.partial);
    CHECK(pair.host.ReadyEpoch() != old_epoch);
    CHECK_EQ(pair.host.ReadyEpoch(), pair.device.ReadyEpoch());
    CHECK(pair.host.Boot() == pair.boot);
}

std::shared_ptr<Memory> RawObject(unsigned size) {
    auto data = std::make_shared<Memory>();
    data->resize(size);
    for (unsigned i = 0; i < size; ++i) data->bytes[i] = uint8_t(i * 73 + i / 31);
    return data;
}

TEST_CASE(BinaryBttSharesWireWithApplicationsAndPriorityStop) {
    struct Application final : BinaryBtt::Link::Application {
        Usb::Frame pending{};
        Usb::RequestId received = 0;
        unsigned queued = 0, disconnected = 0;
        bool Receive(const Usb::Frame& frame) override {
            CHECK(frame.message == Usb::Message::TransportCommand);
            CHECK_EQ(frame.body.size, 1u);
            received = frame.request;
            return true;
        }
        bool Next(Usb::Frame& out) override {
            out = pending;
            return pending.message != Usb::Message::Invalid;
        }
        void Queued(const Usb::Frame&) override { ++queued; pending = {}; }
        void Disconnected() override { ++disconnected; pending = {}; received = 0; }
    } host_app, device_app;

    Pair pair(&host_app, &device_app);
    pair.hp.quantum = 11;
    pair.Start(RawObject(2048), Direction::Upload);
    pair.Until([&]{return pair.b.Transfer().Active();});
    const uint8_t query = 0;
    const auto request = pair.host.IssuePattern();
    host_app.pending = {Usb::Message::TransportCommand, 0, request, 0, {&query, 1}};
    REQUIRE(pair.host.StampTransport(host_app.pending));
    pair.Until([&]{return device_app.received == request;});
    CHECK_EQ(host_app.queued, 1u);
    CHECK(pair.b.Transfer().Active());
    REQUIRE(pair.a.Stop());
    pair.Until([&]{return pair.de.stops == 1;});
    REQUIRE(pair.b.CompleteStop(pair.b.PendingStop(), Usb::Result::Completed));
    pair.Complete(Direction::Upload);
    pair.a.Disconnect(pair.he);
    pair.b.Disconnect(pair.de);
    CHECK_EQ(host_app.disconnected, 1u);
    CHECK_EQ(device_app.disconnected, 1u);
}

TEST_CASE(BinaryBttStopsDuringBlockedWritesAndRetiresUnsubmittedRequests) {
    using namespace BroTracker;
    namespace Pattern = BinaryPattern;
    for (const unsigned quantum : {1024u, 7u}) {
        for (const unsigned stall_ms : {50u, 500u}) {
            struct DeviceApplication final : BinaryBtt::Link::Application {
                Usb::Device* device = nullptr;
                std::array<uint8_t, Usb::kMaxPayload> payload{};
                Pattern::Packet packet{payload.data()};
                PatternPublication publication, preview;
                Pattern::Receiver receiver{publication, preview};
                RealtimePattern working{};
                std::vector<Usb::RequestId> queries;
                unsigned blocked = 0, submitted = 0;

                bool Receive(const Usb::Frame& frame) override {
                    if (packet.frame.message != Usb::Message::Invalid) {
                        ++blocked;
                        return false;
                    }
                    if (frame.message == Usb::Message::TransportCommand) {
                        BinaryTransport::Command query;
                        REQUIRE(BinaryTransport::Admit(*device, frame, query) == Usb::Result::Accepted);
                        queries.push_back(frame.request);
                        BinaryTransport::Reply reply;
                        reply.tempo = reply.published_tempo = kDefaultTempo;
                        REQUIRE(BinaryTransport::WriteReply(*device, packet, frame.request, query.operation, reply));
                        REQUIRE(device->FinishPattern(frame.epoch, frame.request));
                        return true;
                    }
                    if (frame.message == Usb::Message::PatternBegin)
                        REQUIRE(device->AdmitPattern(frame) == Usb::Result::Accepted);
                    const auto submit = [](void* owner, const PatternPublication&, const Pattern::Begin&) {
                        ++static_cast<DeviceApplication*>(owner)->submitted;
                        return PatternRequestStatus::Accepted;
                    };
                    const auto status = receiver.Receive(*device, frame, {}, PatternTransportState::Stopped,
                                                         working, false, 1, submit, this);
                    if (frame.message == Usb::Message::PatternCommit) {
                        CHECK_EQ(status, PublicationStatus::Ready);
                        Pattern::WriteStatus(packet, frame.request, 1, Usb::Result::Completed, status);
                        packet.frame.epoch = frame.epoch;
                        REQUIRE(device->FinishPattern(frame.epoch, frame.request));
                    } else CHECK_EQ(status, PublicationStatus::Receiving);
                    return true;
                }

                bool RejectContinuation(const Usb::Frame& frame) override {
                    if (!receiver.Owns(frame)) return false;
                    receiver.Cancel();
                    return device->FinishPattern(frame.epoch, frame.request);
                }

                bool Next(Usb::Frame& frame) override {
                    frame = packet.frame;
                    return frame.message != Usb::Message::Invalid;
                }
                void Queued(const Usb::Frame&) override { packet.frame = {}; }
                void Disconnected() override { packet.frame = {}; receiver.Cancel(); }
            } app;

            Pair pair(nullptr, &app);
            app.device = &pair.device;
            const auto id = pair.host.IssuePattern();
            REQUIRE(id);
            std::array<uint8_t, Usb::kMaxPayload> payload{};
            Pattern::Packet packet{payload.data()};
            const auto inject = [&] {
                pair.Inject(packet.frame.message, packet.frame.request, pair.host.ReadyEpoch(),
                            {packet.frame.body.data, packet.frame.body.data + packet.frame.body.size});
            };
            RealtimePattern pattern{};
            pattern.active_rows = 32;
            pattern.active_channels = 8;
            Pattern::Begin begin;
            begin.kind = Pattern::Kind::Publication;
            begin.identity = 1;
            begin.rows = pattern.active_rows;
            begin.channels = pattern.active_channels;
            Pattern::WriteBegin(packet, id, begin);
            inject();
            pair.Until([&]{return app.receiver.request() == id;});
            pair.Until([&]{return app.packet.frame.message == Usb::Message::Invalid && pair.b.Transfer().WireIdle();});
            std::vector<Usb::RequestId> queries;
            for (unsigned i = 0; i < 3; ++i) {
                const auto id = pair.host.IssuePattern();
                REQUIRE(id);
                queries.push_back(id);
                pair.Inject(Usb::Message::TransportCommand, id, pair.host.ReadyEpoch(), {0});
            }
            auto hash = Pattern::BeginHash(begin);
            for (unsigned first = 0; first < pattern.active_rows * pattern.active_channels;) {
                const auto count = Pattern::WriteBlock(packet, id, pattern, first, Usb::Message::PatternBlock, hash);
                REQUIRE(count);
                first += count;
                inject();
            }
            Pattern::WriteCommit(packet, id, hash);
            inject();
            using Control = BasicPatternBringUpControl<VariableRateBringUpPlayer, VariableRateSampleBindings, true>;
            Control control;
            REQUIRE(control.InitializeAudio(kDefaultTempo, 44100, pattern, {}) == PatternPlayerStatus::Success);
            REQUIRE(control.Submit(PatternRequest::Start) == PatternRequestStatus::Accepted);
            int16_t output[128]{};
            control.AudioBlock(output, 128, true);
            PatternAppliedRequest applied;
            REQUIRE(control.TakeApplied(applied));
            REQUIRE(applied.request == PatternRequest::Start);
            REQUIRE(control.Snapshot().transport == PatternTransportState::Playing);

            pair.dp.stalled = true;
            pair.Until([&]{return app.blocked > 0;});
            struct Completion {
                Usb::Result result = Usb::Result::Ignored;
                unsigned deliveries = 0;
            } completion;
            BinaryBtt::Link::StopToken host_stop;
            REQUIRE(pair.a.Stop(&host_stop, [](void* result, uint64_t, Usb::RequestId, Usb::Result code) noexcept {
                auto& complete = *static_cast<Completion*>(result);
                complete.result = code;
                ++complete.deliveries;
            }, &completion));
            const auto sent_before = pair.ab.log.size();
            pair.a.Tick(pair.hp, pair.he, pair.clock, pair.now);
            REQUIRE(pair.ab.log.size() > sent_before);
            const auto available_at = pair.now;
            REQUIRE(!pair.ab.bytes.empty());
            pair.Until([&]{return pair.de.stops == 1;});
            REQUIRE(pair.dp.stalled);
            const auto admitted_at = pair.now;
            const auto stop = pair.b.PendingStop();
            BinaryTransport::StopCompletion audio;
            REQUIRE(audio.Track(stop.epoch, stop.request));
            REQUIRE(control.Submit(PatternRequest::Pause) == PatternRequestStatus::Accepted);
            audio.Submit(pair.device, control);
            CHECK(!audio.SendLinkResult(pair.b));
            CHECK_EQ(completion.deliveries, 0u);

            // One 128-frame callback period, rounded up to the fixture's 1 ms turns.
            for (unsigned tick = 0; tick < 3; ++tick) pair.Tick();
            control.AudioBlock(output, 128, true);
            // The foreground notice queue is full. Collect the audio receipt
            // without consuming an unrelated applied record behind that queue.
            Pattern::NoticeQueue notices;
            for (unsigned i = 0; i < Pattern::NoticeQueue::kCapacity; ++i) REQUIRE(notices.Push({}));
            REQUIRE(!notices.Room(1));
            REQUIRE(!notices.CanAdmit());
            REQUIRE(audio.TakeApplied(control, applied));
            REQUIRE(applied.request == PatternRequest::Stop);
            REQUIRE(applied.result == PatternPlayerStatus::Success);
            const auto applied_at = pair.now;
            REQUIRE(control.Snapshot().transport == PatternTransportState::Stopped);
            REQUIRE(audio.SendLinkResult(pair.b));
            CHECK(!audio.SendLinkResult(pair.b));
            while (pair.now - available_at < stall_ms) pair.Tick();
            REQUIRE(pair.dp.stalled);
            CHECK_EQ(completion.deliveries, 0u);
            const auto writable_at = pair.now;
            pair.dp.stalled = false;
            pair.dp.quantum = quantum;
            pair.Until([&]{return completion.result == Usb::Result::Completed;});
            const auto confirmed_at = pair.now;
            for (unsigned i = 0; i < 50; ++i) pair.Tick();

            Usb::Decoder decoder;
            std::array<uint8_t, 576> raw{};
            std::vector<Usb::RequestId> rejected;
            for (const auto byte : pair.ba.log) {
                Usb::Frame frame;
                if (decoder.Feed(byte, raw.data(), frame) == Decoder::Event::Frame &&
                    frame.message == Usb::Message::ApplicationBusy) rejected.push_back(frame.request);
            }
            CHECK((app.queries == std::vector<Usb::RequestId>{queries[0], queries[1]}));
            CHECK((rejected == std::vector<Usb::RequestId>{id, queries[2]}));
            CHECK_EQ(app.submitted, 0u);
            CHECK_EQ(app.receiver.request(), 0u);
            CHECK_EQ(pair.de.stops, 1u);
            CHECK_EQ(completion.deliveries, 1u);
            CHECK_EQ(applied_at - admitted_at, 3u);
            CHECK(admitted_at - available_at < stall_ms);
            REQUIRE(control.TakeApplied(applied));
            CHECK_EQ(applied.request, PatternRequest::Pause);
            CHECK(!control.TakeApplied(applied));
            Pattern::Notice notice;
            while (!notices.CanAdmit()) REQUIRE(notices.Pop(notice));
            CHECK_EQ(notices.Count(), 7u);
            for (const auto retired : queries) REQUIRE(pair.host.FinishPattern(retired));
            REQUIRE(pair.host.FinishPattern(id));
            const auto follow_up = pair.host.IssuePattern();
            REQUIRE(follow_up);
            pair.Inject(Usb::Message::TransportCommand, follow_up, pair.host.ReadyEpoch(), {0});
            pair.Until([&]{return app.queries.back() == follow_up;});
            const auto retry = pair.host.IssuePattern();
            REQUIRE(retry);
            begin.identity = 2;
            Pattern::WriteBegin(packet, retry, begin);
            inject();
            pair.Until([&]{return app.receiver.request() == retry;});
            hash = Pattern::BeginHash(begin);
            for (unsigned first = 0; first < pattern.active_rows * pattern.active_channels;) {
                const auto count = Pattern::WriteBlock(packet, retry, pattern, first, Usb::Message::PatternBlock, hash);
                REQUIRE(count);
                first += count;
                inject();
            }
            Pattern::WriteCommit(packet, retry, hash);
            inject();
            pair.Until([&]{return app.submitted == 1;});
            std::cout << "STOP fixture ms: write quantum=" << quantum
                      << ", input available=" << available_at << ", admitted=" << admitted_at
                      << ", audio applied=" << applied_at << ", TX resumed=" << writable_at
                      << ", host received=" << confirmed_at << '\n';
        }
    }
}

TEST_CASE(BinaryBttStopCanWriteWhileRxBudgetIsSaturated) {
    Pair pair;
    for (unsigned i = 0; i < Usb::Requests::kNormal; ++i)
        REQUIRE(pair.host.IssuePattern() != 0);
    pair.ba.bytes.resize(4096, 0); // Delimiters keep RX continuously readable.
    REQUIRE(pair.a.Stop());
    pair.Tick();
    CHECK_EQ(pair.de.stops, 1u);
    CHECK(!pair.ba.bytes.empty());
    REQUIRE(pair.b.CompleteStop(pair.b.PendingStop(), Usb::Result::Completed));
    pair.ab.bytes.resize(4096, 0);
    pair.Tick();
    CHECK(!pair.ba.log.empty()); // The reply got a TX turn before draining RX.
    CHECK(!pair.ab.bytes.empty());
}

std::vector<uint8_t> DataBody(unsigned count, uint32_t offset = 0) {
    std::vector<uint8_t> bytes;
    for (unsigned i = 0; i < 4; ++i) bytes.push_back(uint8_t(offset >> (8 * i)));
    bytes.resize(4 + count, 0xa5);
    return bytes;
}

struct Counts { unsigned frames, data, bytes; };
Counts Measure(const Pipe& pipe, bool binary) {
    Usb::Decoder modern;
    Decoder old;
    std::array<uint8_t, 576> raw{};
    Counts counts{0, 0, unsigned(pipe.log.size())};
    for (const auto byte : pipe.log) {
        if (binary) {
            Usb::Frame frame;
            if (modern.Feed(byte, raw.data(), frame) == Decoder::Event::Frame) {
                ++counts.frames;
                counts.data += frame.message == Usb::Message::TransferData;
            }
        } else if (old.Feed(byte, raw.data()) == Decoder::Event::Frame) {
            ++counts.frames;
            counts.data += ReadHeader(raw.data()).kind == Kind::Data;
        }
    }
    return counts;
}
}

TEST_CASE(BinaryBttExactUploadAndDownloadWithSharedV1V2Validation) {
    for (auto object : {Legacy(), Native()}) {
        for (const auto direction : {Direction::Upload, Direction::Download}) {
            Pair pair;
            pair.Start(object, direction, true);
            pair.Complete(direction);
            const auto& sink = direction == Direction::Upload ? pair.de : pair.he;
            REQUIRE(sink.sink && sink.sink->bytes == object->bytes);
            CHECK_EQ(sink.major, unsigned(object->bytes[4]));
            CHECK(pair.hp.partial || pair.dp.partial);
        }
    }
}

TEST_CASE(BinaryBttAdmitsExactSessionDescriptorShapes) {
    for (const bool contextual : {false, true}) {
        Pair pair;
        std::array<uint8_t, 329> path{};
        path[0] = contextual ? 'C' : 'S';
        Descriptor descriptor;
        descriptor.object = 3;
        descriptor.revision = 2;
        descriptor.total = 955;
        pair.he.source = RawObject(descriptor.total);
        descriptor.path = {path.data(), uint16_t(contextual ? 325 : 329)};
        CHECK(!pair.a.Open(pair.operation, Direction::Upload, descriptor, pair.he, pair.now));
        CHECK_EQ(pair.he.opens, 0u);
        descriptor.path.size = contextual ? 329 : 325;
        CHECK(pair.a.Open(pair.operation, Direction::Upload, descriptor, pair.he, pair.now));
        CHECK_EQ(pair.he.opens, 1u);
        pair.a.Disconnect(pair.he);
    }
}

TEST_CASE(BinaryBttQuantumAndFourSlotBackpressureKeepStopIndependent) {
    for (const auto size : {24u, BinaryBtt::kData, BinaryBtt::kData + 1}) {
        Pair pair;
        auto data = RawObject(size);
        pair.Start(data, Direction::Upload);
        pair.Complete(Direction::Upload);
        CHECK(pair.de.sink->bytes == data->bytes);
        CHECK_EQ(Measure(pair.ab, true).data, (size + BinaryBtt::kData - 1) / BinaryBtt::kData);
    }

    struct RetainsApplication final : BinaryBtt::Link::Application {
        unsigned refusals = 0;
        bool Receive(const Usb::Frame&) override { ++refusals; return false; }
        bool Next(Usb::Frame&) override { return false; }
        void Queued(const Usb::Frame&) override {}
        void Disconnected() override {}
    } app;
    Pair pair(nullptr, &app);
    const auto data = RawObject(3 * BinaryBtt::kCredit + 17);
    pair.de.blocked = true;
    pair.Start(data, Direction::Upload);
    pair.Until([&]{return pair.b.Transfer().Occupied() == 4;});
    for (unsigned i = 0; i < 10; ++i) pair.Tick();
    CHECK_EQ(pair.a.Transfer().Sent(), BinaryBtt::kCredit);
    CHECK_EQ(pair.b.Transfer().Grant(), BinaryBtt::kCredit);
    CHECK_EQ(pair.b.Transfer().Staged(), 0u);

    const auto competing = pair.host.IssueTransfer();
    REQUIRE(competing != 0);
    std::vector<uint8_t> open;
    open.push_back(uint8_t(Direction::Upload));
    auto other_operation = pair.operation;
    ++other_operation[0];
    open.insert(open.end(), other_operation.begin(), other_operation.end());
    const auto descriptor = DescribePayload(pair.desc);
    for (unsigned i = 0; i < descriptor.size; ++i) open.push_back(descriptor.byte(descriptor.context, i));
    pair.Inject(Usb::Message::TransferOpen, competing, pair.host.ReadyEpoch(), open);
    for (unsigned i = 0; i < 10; ++i) pair.Tick();
    Usb::Decoder status_decoder;
    std::array<uint8_t, 576> raw{};
    bool busy = false;
    for (auto byte : pair.ba.log) {
        Usb::Frame status;
        if (status_decoder.Feed(byte, raw.data(), status) == Decoder::Event::Frame &&
            status.message == Usb::Message::TransferStatus && status.request == competing)
            busy = status.body.data[0] == 9;
    }
    CHECK(busy);
    CHECK_EQ(pair.de.opens, 1u);
    CHECK_EQ(pair.b.Transfer().Occupied(), 4u);
    REQUIRE(pair.host.FinishTransfer(competing));

    BasicPatternBringUpControl<VariableRateBringUpPlayer, VariableRateSampleBindings, true> control;
    RealtimePattern pattern;
    VariableRateSampleBindings bindings;
    REQUIRE(control.InitializeAudio(12500, 44100, pattern, bindings) == PatternPlayerStatus::Success);
    REQUIRE(control.Submit(PatternRequest::Start) == PatternRequestStatus::Accepted);
    int16_t samples[32]{};
    control.AudioBlock(samples, 32, true);
    PatternAppliedRequest applied;
    REQUIRE(control.TakeApplied(applied));
    REQUIRE(control.Snapshot().running);

    pair.dp.stalled = true;
    const auto queued_open = pair.host.IssueTransfer();
    REQUIRE(queued_open);
    pair.Inject(Usb::Message::TransferOpen, queued_open, pair.host.ReadyEpoch(), open);
    pair.Until([&]{return !pair.b.Transfer().WireIdle();});
    // The transfer sink can spend the entire foreground turn before a write
    // is attempted. A retained request must still yield to STOP in that case.
    pair.de.sink_clock = &pair.clock.elapsed;
    const auto query = pair.host.IssuePattern();
    REQUIRE(query);
    pair.Inject(Usb::Message::TransportCommand, query, pair.host.ReadyEpoch(), {0});
    pair.Until([&]{return app.refusals != 0;});
    REQUIRE(pair.a.Stop());
    pair.Until([&]{return pair.de.stops == 1;});
    REQUIRE(control.Submit(PatternRequest::Stop) == PatternRequestStatus::Accepted);
    control.AudioBlock(samples, 32, true);
    REQUIRE(control.TakeApplied(applied));
    CHECK_EQ(applied.request, PatternRequest::Stop);
    REQUIRE(applied.result == PatternPlayerStatus::Success);
    CHECK_EQ(control.Snapshot().transport, PatternTransportState::Stopped);
    const auto stop = pair.b.PendingStop();
    CHECK(!pair.b.CompleteStop({stop.epoch ^ (uint64_t{1} << 32), stop.request}, Usb::Result::Completed));
    REQUIRE(pair.b.CompleteStop(stop, Usb::Result::Completed));
    CHECK_EQ(pair.b.Transfer().Occupied(), 4u);
    for (unsigned i = 0; i < 50; ++i) pair.Tick();
    pair.dp.stalled = false;
    pair.de.sink_clock = nullptr;
    pair.de.blocked = false;
    pair.Complete(Direction::Upload);
    CHECK(pair.de.sink->bytes == data->bytes);
}

TEST_CASE(BinaryBttOpeningStopPreservesAdmissionOrderAndRetiredHandles) {
    Pair pair;
    pair.hp.quantum = 11;
    auto bytes = RawObject(1500);
    pair.Start(bytes, Direction::Upload);
    REQUIRE(pair.a.Stop());
    const auto retired = pair.a.Handle();
    pair.Until([&]{return pair.de.stops == 1;});
    CHECK_EQ(pair.de.opens, 1u);
    const auto stop = pair.b.PendingStop();
    CHECK(!pair.b.CompleteStop({stop.epoch ^ (uint64_t{1} << 32), stop.request}, Usb::Result::Completed));
    REQUIRE(pair.b.CompleteStop(stop, Usb::Result::Completed));
    pair.Complete(Direction::Upload);

    pair.de.commits = 0;
    pair.Start(bytes, Direction::Upload);
    CHECK(pair.a.Handle() > retired);
    pair.Until([&]{return pair.b.Transfer().OperationPhase() == Phase::Receiving;});
    const auto discarded = DataBody(BinaryBtt::kData, 1);
    pair.Inject(Usb::Message::TransferData, retired, pair.host.ReadyEpoch(), discarded);
    pair.Complete(Direction::Upload);
    CHECK(pair.de.sink->bytes == bytes->bytes);
}

TEST_CASE(BinaryBttRejectsStaleScopeAndMalformedData) {
    for (unsigned fault = 0; fault < 4; ++fault) {
        Pair pair;
        pair.Start(RawObject(BinaryBtt::kData + 3), Direction::Upload);
        pair.Until([&]{return pair.b.Transfer().OperationPhase() == Phase::Receiving;});
        pair.hp.stalled = true;
        const auto handle = pair.a.Handle();
        const auto epoch = pair.host.ReadyEpoch();
        auto body = DataBody(BinaryBtt::kData);
        pair.Inject(Usb::Message::TransferData, handle, epoch ^ (uint64_t{1} << 32), body);
        pair.Inject(Usb::Message::TransferData, handle + 1, epoch, body);
        for (unsigned i = 0; i < 8; ++i) pair.Tick();
        CHECK_EQ(pair.b.Transfer().Accepted(), 0u);
        CHECK_EQ(pair.b.Transfer().OperationPhase(), Phase::Receiving);
        if (fault == 0) body[0] = 1; // Missing first ordinal.
        if (fault == 1) body.pop_back(); // Valid CRC, invalid block length.
        pair.Inject(Usb::Message::TransferData, handle, epoch, body, fault == 2);
        if (fault == 3) pair.Inject(Usb::Message::TransferData, handle, epoch, body); // Duplicate.
        pair.Until([&]{return pair.b.Transfer().OperationPhase() == Phase::Retained;});
        CHECK(pair.b.Transfer().Accepted() <= BinaryBtt::kData);
        pair.b.Disconnect(pair.de);
        CHECK(!pair.de.sink);
        CHECK_EQ(pair.de.abandonments, 1u);
    }
}

TEST_CASE(BinaryBttIntegrityCancellationAndUnknownCompletion) {
    for (const bool alter_bytes : {false, true}) {
        Pair pair;
        auto object = Native();
        const auto original_crc = FullCrc(object->bytes);
        if (alter_bytes) object->bytes[0] ^= 0x80;
        pair.Start(object, Direction::Upload, true, original_crc ^ 1, !alter_bytes);
        pair.Until([&]{return pair.b.Transfer().OperationPhase() == Phase::Retained;});
        CHECK_EQ(pair.de.commits, 0u);
        CHECK(!pair.a.Commit());
    }
    Pair pair;
    pair.de.blocked = true;
    pair.Start(RawObject(4096), Direction::Upload);
    pair.Until([&]{return pair.b.Transfer().Occupied() == 4;});
    REQUIRE(pair.a.Cancel());
    pair.Until([&]{return !pair.a.Handle() && !pair.b.Handle();});
    CHECK_EQ(pair.de.cancels, 1u);
    CHECK_EQ(pair.he.finished, Outcome::Failed);

    Pair lost;
    lost.Start(RawObject(2048), Direction::Upload);
    lost.Until([&]{return lost.a.Transfer().OperationPhase() == Phase::Verified;});
    REQUIRE(lost.a.Commit());
    lost.dp.stalled = true;
    lost.Until([&]{return lost.de.commits == 1;});
    lost.a.Disconnect(lost.he);
    lost.b.Disconnect(lost.de);
    CHECK_EQ(lost.he.finished, Outcome::Pending);
    CHECK_EQ(lost.he.abandonments, 1u);
    CHECK_EQ(lost.de.abandonments, 1u);
}

TEST_CASE(BinaryBttMeasuresBulkWireUsingReferenceSizedObject) {
    auto object = RawObject(95381);
    bool actual = false;
    if (const auto* path = std::getenv("BROTRACKER_BTT_REFERENCE")) {
        std::ifstream file(path, std::ios::binary);
        REQUIRE(file.good());
        object->bytes.assign(std::istreambuf_iterator<char>(file), {});
        REQUIRE(object->size() == 95381);
        actual = true;
    }
    Pair binary;
    binary.Start(object, Direction::Download, actual);
    binary.Complete(Direction::Download);
    REQUIRE(binary.he.sink->bytes == object->bytes);

    Buffers hb, db;
    TextStorage ht, dt;
    Pump host(Role::Host, hb, ht), device(Role::Device, db, dt);
    SinkSource hs, ds;
    ds.source = object;
    Pipe ab, ba;
    Port hp(ba, ab), dp(ab, ba);
    Time clock;
    const Id nonce{3}, boot{4};
    REQUIRE(host.BeginEntry(nonce, 0) && device.Enter(nonce, boot, 0, true, true));
    REQUIRE(host.Ready(nonce, boot, 0, true));
    uint32_t now = 0;
    while (now < 20 && host.LinkMode() != Mode::Framed) {
        host.Tick(hp, hs, clock, now);
        device.Tick(dp, ds, clock, now++);
    }
    REQUIRE(host.LinkMode() == Mode::Framed);
    ab.log.clear(); ba.log.clear();
    auto request = binary.desc;
    request.total = 0;
    REQUIRE(host.Open(binary.operation, Direction::Download, request, hs, now));
    while (now < 12000 && (hs.finished == Outcome::Pending || ds.finished == Outcome::Pending)) {
        host.Tick(hp, hs, clock, now);
        device.Tick(dp, ds, clock, now++);
    }
    REQUIRE(hs.finished == Outcome::Ok && ds.finished == Outcome::Ok && hs.sink->bytes == object->bytes);
    const auto old_host = Measure(ab, false), old_device = Measure(ba, false);
    const auto new_host = Measure(binary.ab, true), new_device = Measure(binary.ba, true);
    CHECK_EQ(old_device.data, 187u);
    CHECK_EQ(new_device.data, old_device.data);
    std::printf("95381-byte %s download, old: %u frames (%u DATA), %u bytes; binary: %u frames (%u DATA), %u bytes\n",
        actual ? "JOES04" : "synthetic",
        old_host.frames + old_device.frames, old_device.data, old_host.bytes + old_device.bytes,
        new_host.frames + new_device.frames, new_device.data, new_host.bytes + new_device.bytes);
}


namespace {
struct ModFixtureBackend {
    std::vector<uint8_t> bytes=std::vector<uint8_t>(1084+1024+4);
    std::string expected_path="/Songs/Fixture.MOD";
    uint64_t size_override=0;
    unsigned reads=0, opens=0, closes=0, position=0;
    PatternTransportState transport=PatternTransportState::Stopped;
    bool held=false, storage_ready=true, advertised=false;
    bool directory=false, missing=false, fail_read=false, fail_close=false;
    ModFixtureBackend() {
        bytes[43]=2;
        bytes[45]=64;
        bytes[950]=1;
        std::memcpy(bytes.data()+1080,"M.K.",4);
        bytes.back()=127;
    }
    bool Ready() const {return advertised && transport==PatternTransportState::Stopped && storage_ready;}
    bool Owned() const {return held;}
    Fault Open(const char* path,uint64_t& size) {
        ++opens;
        CHECK_EQ(std::string_view(path),expected_path);
        held=true;
        position=0;
        size=size_override?size_override:bytes.size();
        if(missing)return Fault::Io;
        return directory?Fault::Bounds:Fault{};
    }
    bool Read(uint8_t* out,unsigned n,uint32_t length,bool last) {
        ++reads;
        CHECK_EQ(length,bytes.size());
        CHECK_EQ(last,position+n==length);
        if(fail_read || position+n>bytes.size())return false;
        std::memcpy(out,bytes.data()+position,n);
        position+=n;
        return true;
    }
    bool Close() {
        ++closes;
        if(fail_close)return false;
        held=false;
        return true;
    }
};

struct ModTestIo : BttCandidateIo {
    enum class Failure { None, Create, Write, Close, Reopen, Length, Crc } fail=Failure::None;
    FILE* CreateExclusive(const std::filesystem::path& path) noexcept override {
        return fail==Failure::Create?nullptr:BttCandidateIo::CreateExclusive(path);
    }
    unsigned Write(FILE* file,const void* bytes,unsigned n) noexcept override {
        if(fail==Failure::Write)return 0;
        if(fail==Failure::Length)
            return BttCandidateIo::Write(file,bytes,n-1)==n-1?n:0;
        if(fail==Failure::Crc) {
            uint8_t altered[Bulk::kPayload];
            std::memcpy(altered,bytes,n);
            altered[0]^=1;
            return BttCandidateIo::Write(file,altered,n);
        }
        return BttCandidateIo::Write(file,bytes,n);
    }
    bool Close(FILE* file) noexcept override {
        const auto closed=BttCandidateIo::Close(file);
        return closed && fail!=Failure::Close;
    }
    FILE* OpenRead(const std::filesystem::path& path) noexcept override {
        return fail==Failure::Reopen?nullptr:BttCandidateIo::OpenRead(path);
    }
};

struct ModLinkFixture {
    struct Side final : BinaryBtt::Link::Application {
        ModLinkFixture& owner;
        bool device;
        uint8_t scratch[Usb::kMaxPayload]{};
        BinaryPattern::Packet packet{scratch};
        Side(ModLinkFixture& parent,bool is_device):owner(parent),device(is_device){}
        bool Receive(const Usb::Frame& frame) override {
            if(!device){owner.sink.Receive(owner.pair.host,frame);return true;}
            if(!owner.supported)return true;
            if(packet.frame.message!=Usb::Message::Invalid)return false;
            BinaryStorage::Query query;
            if(BinaryStorage::Admit(owner.pair.device,frame,query)==Usb::Result::Accepted) {
                if(query.operation==BinaryStorage::Operation::ModCaps)
                    owner.storage.advertised=BinaryStorage::WriteModCaps(owner.pair.device,packet,frame.request,frame.epoch);
                owner.pair.device.FinishStorage(frame.epoch,frame.request);
            }
            return true;
        }
        bool Next(Usb::Frame& frame) override {frame=packet.frame;return frame.message!=Usb::Message::Invalid;}
        void Queued(const Usb::Frame&) override {packet.frame={};}
        void Disconnected() override {
            packet.frame={};
            if(device)owner.storage.advertised=false;
            else owner.sink.Disconnected();
        }
    };
    ModFixtureBackend storage;
    bool supported;
    std::shared_ptr<ModTestIo> io=std::make_shared<ModTestIo>();
    ModDownload sink{io};
    ModSource::Download<ModFixtureBackend> source{storage};
    Side host_app{*this,false}, device_app{*this,true};
    Pair pair{&host_app,&device_app};
    std::filesystem::path root;
    std::vector<std::filesystem::path> successful;
    uint8_t operation=1;
    explicit ModLinkFixture(bool caps=true):supported(caps) {
        pair.host_endpoint=&sink;
        pair.device_endpoint=&source;
        root=std::filesystem::temp_directory_path()/("bt-mod-wire-"+std::to_string(std::random_device{}()));
        REQUIRE(std::filesystem::create_directory(root));
    }
    ~ModLinkFixture(){
        pair.a.Disconnect(sink);
        pair.b.Disconnect(source);
        for(const auto& file:successful){
            std::error_code ec;
            std::filesystem::remove(file,ec);
            std::filesystem::remove(file.parent_path(),ec);
        }
        std::error_code ec;
        std::filesystem::remove(root,ec);
    }
    void Tick() {
        pair.Tick();
        sink.Poll(pair.host,pair.a,host_app.packet,pair.now);
    }
    template<class Predicate> void Until(Predicate predicate) {
        for(unsigned i=0;i<12000 && !predicate();++i)Tick();
        REQUIRE(predicate());
    }
    void Probe() {
        REQUIRE(sink.Probe(pair.host,host_app.packet,pair.now));
        if(supported)Until([&]{return sink.Supported(pair.host);});
    }
    bool Start(std::string_view path="Songs/Fixture.MOD") {
        return sink.Begin(pair.host,pair.a,Id{operation++},path,root,pair.now,sink);
    }
    void Finish() {Until([&]{return !sink.Active() && !pair.a.Handle() && !pair.b.Handle();});}
    void Download() {
        if(!Start())throw std::runtime_error(sink.Error());
        Finish();
        REQUIRE(sink.Error().empty());
        successful.push_back(sink.Candidate().file);
    }
};

namespace Import = ModImport;
struct StageScratch {
    btt::Workspace workspace;
    btt::Document document;
    bool held=false;
    bool Acquire(bool) {if(held)return false;held=true;return true;}
    void Release() {REQUIRE(held);held=false;}
    btt::Workspace& Work() {return workspace;}
    btt::Document& Candidate() {return document;}
};

struct StageStorage {
    enum class Fault { None, Collision, Create, Write, Sync, CloseWrite, Reopen, Read, Length, Crc, CloseRead };
    std::map<std::string,std::shared_ptr<Memory>> private_files;
    std::shared_ptr<Memory> file;
    Id media{9};
    uint64_t epoch=0;
    uint32_t now=0;
    unsigned creates=0, reads=0, writes=0, files_closed=0;
    bool directory=false, writer=false, fenced=false, storage_pending=false, create_collision=false;
    std::string path;
    Fault fault=Fault::None;

    uint64_t Epoch() const {return epoch;}
    uint32_t Now() const {return now;}
    Id Media() const {return media;}
    void BindMedia(const Id&) {}
    bool Fenced() const {return fenced;}
    bool CreateCollision() const {return create_collision;}
    void BeginStage(std::string_view,const Id&) {storage_pending=true;}
    bool StageStep(uint8_t& flags,Import::Error& result) {
        REQUIRE(storage_pending);
        storage_pending=false;
        if(fault==Fault::Collision || directory) {
            flags=24;
            result=Import::Error::Collision;
        } else {
            directory=true;
            flags=14;
            result=Import::Error::Ok;
        }
        return true;
    }
    void CancelStage() {storage_pending=false;}
    void AssetPath(std::string_view name,unsigned index) {
        if(!index)path=std::string(name)+".btt";
        else if(index==Import::kReport)path="IMPORT.md";
        else path="sample"+std::to_string(index)+".wav";
    }
    const char* Path() const {return path.c_str();}
    bool Create(const char* name) {
        ++creates;
        REQUIRE(directory && !file && !fenced);
        create_collision=private_files.count(name)!=0;
        if(fault==Fault::Create || create_collision)return false;
        file=private_files[name]=std::make_shared<Memory>();
        writer=true;
        return true;
    }
    bool Write(uint32_t at,const void* bytes,unsigned n) {
        REQUIRE(file && writer && file->size()==at && n<=Bulk::kPayload);
        ++writes;
        const auto count=fault==Fault::Write?n-1:n;
        file->resize(at+count);
        REQUIRE(file->write(at,bytes,count)==count);
        return count==n;
    }
    bool Sync() {return fault!=Fault::Sync;}
    bool Close() {
        if(fenced)return false;
        if(file && fault==(writer?Fault::CloseWrite:Fault::CloseRead)) {
            fenced=true;
            return false;
        }
        if(file)++files_closed;
        file.reset();
        return true;
    }
    bool Reopen(const char* name,uint32_t& size) {
        REQUIRE(!file);
        if(fault==Fault::Reopen)return false;
        file=private_files.at(name);
        writer=false;
        size=file->size()+(fault==Fault::Length);
        return true;
    }
    bool Read(uint32_t at,void* out,unsigned n) {
        REQUIRE(file && !writer && n<=Bulk::kPayload);
        ++reads;
        if(fault==Fault::Read || file->read(at,out,n)!=n)return false;
        if(fault==Fault::Crc)static_cast<uint8_t*>(out)[n-1]^=1;
        return true;
    }
    btt::ReaderOwner Pin() {return btt::ReaderOwner(file);}
};

struct StageLinkFixture {
    struct Side final : BinaryBtt::Link::Application {
        StageLinkFixture& owner;
        bool device;
        uint8_t scratch[Usb::kMaxPayload]{};
        BinaryPattern::Packet packet{scratch};
        Side(StageLinkFixture& parent,bool is_device):owner(parent),device(is_device){}
        bool Receive(const Usb::Frame& frame) override {
            if(!device){owner.client.Receive(owner.pair.host,frame);return true;}
            if(packet.frame.message!=Usb::Message::Invalid)return false;
            auto& peer=owner.pair.device;
            BinaryStorage::Query query;
            Import::Command command;
            if(BinaryStorage::Admit(peer,frame,query)==Usb::Result::Accepted) {
                if(query.operation==BinaryStorage::Operation::ModCaps && owner.features) {
                    if(BinaryStorage::WriteModCaps(peer,packet,frame.request,frame.epoch,owner.features)) {
                        owner.staging.Grant(frame.epoch,owner.features);
                        owner.download_storage.advertised=true;
                    }
                }
                peer.FinishStorage(frame.epoch,frame.request);
            } else if(Import::ParseCommand(frame,command) && peer.AdmitStorage(frame)==Usb::Result::Accepted) {
                auto status=owner.staging.Dispatch(command,frame.epoch,owner.storage.media,
                    owner.admission,owner.pair.now);
                if(command.operation==Import::kStatus) {
                    ++owner.status_queries;
                    if(owner.report_receiving && status.state==Import::State::Ready)
                        status.state=Import::State::Receiving;
                }
                if(command.operation!=Import::kStatus || !owner.drop_status)
                    REQUIRE(Import::WriteReply(peer,packet,frame.request,frame.epoch,command,status));
                peer.FinishStorage(frame.epoch,frame.request);
            }
            return true;
        }
        bool Next(Usb::Frame& frame) override {frame=packet.frame;return frame.message!=Usb::Message::Invalid;}
        void Queued(const Usb::Frame&) override {packet.frame={};}
        void Disconnected() override {
            packet.frame={};
            if(device)owner.staging.Abort(Import::Error::Scope);
        }
    };

    struct Router final : Endpoint {
        StageLinkFixture& owner;
        Endpoint* active=nullptr;
        explicit Router(StageLinkFixture& fixture):owner(fixture){}
        bool Open(const Descriptor& d,bool sender) override {
            if(d.object==ModSource::kObject) {
                auto& reservation=owner.staging.Owner();
                if(!owner.staging.Granted(owner.storage.epoch) ||
                   reservation.CheckSource(ModSource::ImportId(d.path),owner.storage.epoch,owner.storage.media)!=Import::Error::Ok)
                    return false;
                if(!owner.download.Open(d,sender))return false;
                reservation.OpenSource();
                active=&owner.download;
                return true;
            }
            active=&owner.staging;
            return active->Open(d,sender);
        }
        Descriptor Describe() const override {return active->Describe();}
        bool Accepted(const Descriptor&) override {return false;}
        int Source(uint32_t at,uint8_t* out,unsigned n) override {return active->Source(at,out,n);}
        int Sink(uint32_t at,const uint8_t* in,unsigned n) override {return active->Sink(at,in,n);}
        Outcome Verify(uint32_t n,uint32_t crc) override {return active->Verify(n,crc);}
        bool CommitSupported() const override {return active->CommitSupported();}
        Outcome Commit() override {return active->Commit();}
        Outcome Cancel() override {
            if(active!=&owner.download)return active->Cancel();
            const auto outcome=active->Cancel();
            owner.staging.Abort(Import::Error::Ok);
            return outcome;
        }
        void Stop() override {++owner.stops;}
        void Text(Bytes) override {}
        void Finished(Outcome result) override {
            if(active==&owner.download)
                owner.staging.Owner().SourceFinished(owner.download.FinishRead() && result==Outcome::Ok,owner.pair.now);
            else active->Finished(result);
        }
        void Abandoned() override {
            if(active)active->Abandoned();
            owner.staging.Abort(Import::Error::Scope);
        }
    };

    uint32_t features=ModSource::kDownload|Import::kPublication;
    Import::Error admission=Import::Error::Ok;
    uint8_t next_id=1;
    unsigned stops=0,status_queries=0;
    bool drop_status=false,report_receiving=false;
    StageStorage storage;
    StageScratch scratch;
    Import::Staging<StageStorage,StageScratch> staging{storage,scratch};
    ModFixtureBackend download_storage;
    ModSource::ImportDownload<ModFixtureBackend> download{download_storage};
    mod_import::StagingClient client{[this]{return Id{next_id++};}};
    Side host_app{*this,false}, device_app{*this,true};
    Router router{*this};
    Pair pair{&host_app,&device_app};
    std::filesystem::path root=std::filesystem::temp_directory_path()/
        ("bt-import-staging-"+std::to_string(std::random_device{}()));
    Id import_id{92};

    StageLinkFixture() {
        pair.host_endpoint=&client;
        pair.device_endpoint=&router;
        storage.epoch=pair.device.ReadyEpoch();
    }
    ~StageLinkFixture(){
        pair.a.Disconnect(client);
        pair.b.Disconnect(router);
        std::error_code error;
        const auto& file=client.SourceFacts().file;
        if(!file.empty()) {
            std::filesystem::remove(file,error);
            std::filesystem::remove(file.parent_path(),error);
        }
        std::filesystem::remove(root,error);
    }
    void Tick() {
        storage.now=pair.now;
        storage.epoch=pair.device.ReadyEpoch();
        pair.Tick();
        const auto stop=pair.b.PendingStop();
        if(stop.request)pair.b.CompleteStop(stop,Usb::Result::Completed);
        if(pair.b.Transfer().OperationPhase()==Phase::Retained)
            staging.TransferFault(pair.b.Transfer().Failure());
        staging.Service(storage.epoch,storage.media,pair.now,pair.b.Transfer().Active());
        if(staging.CancelRequested() && pair.b.Cancel())staging.CancelSent();
        client.Poll(pair.host,pair.a,host_app.packet,pair.now);
    }
    template<class Predicate> void Until(Predicate predicate) {
        for(unsigned i=0;i<12000 && !predicate();++i)Tick();
        REQUIRE(predicate());
    }
    bool Begin(std::string path) {
        bool began=false;
        for(unsigned i=0;i<2400 && !began;++i) {
            Tick();
            began=client.Begin(import_id,storage.media,"Fixture",path,root,pair.host);
        }
        return began;
    }
    void Ready() {
        REQUIRE(Begin("Songs/Fixture.MOD"));
        Until([&]{return client.Progress()==mod_import::StagingClient::Phase::ReadyObserved;});
        CHECK(client.CompletedStaging());
    }
    Import::Status State() const {return const_cast<StageLinkFixture*>(this)->staging.Owner().Inspect(import_id,storage.media);}
};

std::string ModPath(unsigned length) {
    const std::string suffix="/Fixture.MOD";
    return std::string(length-suffix.size(),'D')+suffix;
}

std::vector<uint8_t> DescriptorBytes(uint16_t object, const std::string& selector) {
    Descriptor descriptor;
    descriptor.object=object;
    descriptor.path={reinterpret_cast<const uint8_t*>(selector.data()),uint16_t(selector.size())};
    const auto payload=DescribePayload(descriptor);
    std::vector<uint8_t> result(payload.size);
    for(unsigned i=0;i<payload.size;++i)result[i]=payload.byte(payload.context,i);
    return result;
}
}

TEST_CASE(ModImportStagingUsesScopedMaximumPathAndVerifiedSerialFiles) {
    StageLinkFixture f;
    const auto path=ModPath(255);
    f.download_storage.expected_path="/"+path;
    REQUIRE(f.Begin(path));
    f.Until([&]{return f.pair.b.Transfer().Active() && f.storage.creates==1;});
    f.pair.dp.stalled=true;
    REQUIRE(f.pair.a.Stop());
    f.Until([&]{return f.stops==1;});
    CHECK(f.staging.Owner().Active());
    CHECK_EQ(f.State().completed,0u);
    f.pair.dp.stalled=false;
    f.Until([&]{return f.client.Progress()==mod_import::StagingClient::Phase::ReadyObserved;});
    CHECK(f.client.Error().empty());
    CHECK_EQ(f.State().state,Import::State::Ready);
    CHECK_EQ(f.State().completed,(uint64_t{1}<<32)|3);
    CHECK_EQ(f.State().completed,f.State().expected);
    CHECK_EQ(f.download_storage.closes,1u);
    CHECK_EQ(f.client.SourceFacts().source,path);
    CHECK_EQ(f.client.SourceFacts().raw_crc,FullCrc(f.download_storage.bytes));
    CHECK_EQ(f.storage.private_files.size(),3u);
    CHECK_EQ(f.storage.files_closed,6u);
    CHECK_EQ(FullCrc(f.storage.private_files.at("Fixture.btt")->bytes),f.client.Declared().entries[0].crc);
    CHECK_EQ(FullCrc(f.storage.private_files.at("sample1.wav")->bytes),f.client.Declared().entries[1].crc);
    CHECK_EQ(FullCrc(f.storage.private_files.at("IMPORT.md")->bytes),f.client.Declared().entries[32].crc);
    CHECK(!f.scratch.held);
    CHECK(!f.storage.file);
    f.client.RequestCancel();
    f.Until([&]{return f.client.Progress()==mod_import::StagingClient::Phase::Aborted;});
    CHECK_EQ(f.State().state,Import::State::Aborted);
    CHECK_EQ(f.State().completed,f.State().expected);
    CHECK_EQ(f.storage.private_files.size(),3u);
    CHECK(f.client.CompletedStaging());
}

TEST_CASE(ModImportReadyObservationExpiresDespiteStatusPolling) {
    using Client=mod_import::StagingClient;
    StageLinkFixture f;
    f.Ready();
    const auto queries=f.status_queries;
    for(unsigned i=0;i<32000 && f.client.Progress()==Client::Phase::ReadyObserved;++i)f.Tick();
    CHECK_EQ(f.client.Progress(),Client::Phase::Failed);
    CHECK_EQ(f.client.Status().state,Import::State::Aborted);
    CHECK_EQ(f.client.Status().error,Import::Error::Timeout);
    CHECK(f.status_queries>queries+1);
    CHECK(f.client.CompletedStaging());
}

TEST_CASE(ModImportReadyObservationRevokedOnDisconnectAndSameBootReconnect) {
    using Client=mod_import::StagingClient;
    StageLinkFixture f;
    f.Ready();
    f.pair.a.Disconnect(f.client);
    f.pair.b.Disconnect(f.router);
    f.Tick();
    CHECK_EQ(f.client.Progress(),Client::Phase::Failed);
    CHECK_EQ(f.client.Status().state,Import::State::None);
    CHECK(f.client.CompletedStaging());
    f.pair.Connect(11);
    f.client.RequestStatus();
    f.Until([&]{return f.client.Status().state==Import::State::Aborted;});
    CHECK_EQ(f.client.Progress(),Client::Phase::Failed);
    CHECK_EQ(f.client.Status().completed,f.client.Status().expected);
}

TEST_CASE(ModImportReadyObservationRevokedOnDeviceResetBeforeNextClientPoll) {
    using Client=mod_import::StagingClient;
    StageLinkFixture f;
    f.Ready();
    f.pair.a.Disconnect(f.client);
    f.pair.b.Disconnect(f.router);
    f.pair.device=Usb::Device(Usb::BootId{2});
    f.staging.Owner()=Import::Reservation{};
    f.pair.Connect(12);
    const auto queries=f.status_queries;
    f.client.RequestStatus();
    for(unsigned i=0;i<3000;++i)f.Tick();
    CHECK_EQ(f.status_queries,queries);
    CHECK_EQ(f.client.Progress(),Client::Phase::Failed);
    CHECK_EQ(f.client.Status().state,Import::State::None);
    CHECK(f.client.CompletedStaging());
}

TEST_CASE(ModImportReadyObservationRevokedByMediaChangeBetweenPolls) {
    using Client=mod_import::StagingClient;
    StageLinkFixture f;
    f.Ready();
    const auto previous=f.storage.media;
    Import::Command query{Import::kStatus,0,f.import_id};
    const auto reply=f.staging.Dispatch(query,f.storage.epoch,Id{10},Import::Error::Ok,f.pair.now);
    CHECK_EQ(reply.state,Import::State::None);
    CHECK_EQ(f.staging.Owner().Inspect(f.import_id,previous).error,Import::Error::Media);
    CHECK_EQ(f.State().state,Import::State::Aborted);
    f.client.RequestStatus();
    f.Until([&]{return f.client.Progress()==Client::Phase::Failed;});
    CHECK(f.client.CompletedStaging());
}

TEST_CASE(ModImportReadyObservationRevokedByNonReadyOrMissingStatus) {
    using Client=mod_import::StagingClient;
    for(bool drop:{false,true}) {
        StageLinkFixture f;
        f.Ready();
        f.drop_status=drop;
        f.report_receiving=!drop;
        f.Until([&]{return f.client.Progress()==Client::Phase::Failed;});
        CHECK_EQ(f.client.Status().state,drop?Import::State::None:Import::State::Receiving);
        CHECK(f.client.CompletedStaging());
        CHECK_EQ(f.State().state,Import::State::Ready);
    }
}

TEST_CASE(ModImportStagingPreservesDownloadOnlyAndUnknownPeers) {
    for(const auto features:{0u,ModSource::kDownload}) {
        StageLinkFixture f;
        f.features=features;
        CHECK(!f.Begin("Songs/Fixture.MOD"));
        CHECK_EQ(f.State().state,Import::State::None);
        CHECK(!f.storage.directory);
    }
    StageLinkFixture f;
    CHECK(!f.Begin(ModPath(256)));
}

TEST_CASE(ModImportReservationFencesSourceAndExpiryAndKeepsManifestImmutable) {
    Import::Reservation owner;
    const Id id{1}, other{2}, media{3};
    constexpr uint64_t epoch=4;
    CHECK_EQ(owner.Begin(id,media,"Mix_1",epoch,10),Import::Error::Ok);
    CHECK_EQ(owner.Begin(other,media,"Mix_2",epoch,10),Import::Error::Busy);
    uint8_t bytes[Import::kManifestBytes]{};
    Import::Put(bytes,32,4);
    Import::Put(bytes+Import::kReport*8,1,4);
    CHECK_EQ(owner.Declare(id,epoch,media,{bytes,sizeof(bytes)},11),Import::Error::Scope);
    CHECK_EQ(owner.CheckSource(other,epoch,media),Import::Error::Scope);
    CHECK_EQ(owner.CheckSource(id,epoch+1,media),Import::Error::Scope);
    CHECK_EQ(owner.CheckSource(id,epoch,other),Import::Error::Media);
    CHECK_EQ(owner.CheckSource(id,epoch,media),Import::Error::Ok);
    owner.OpenSource();
    CHECK_EQ(owner.Declare(id,epoch,media,{bytes,sizeof(bytes)},11),Import::Error::Busy);
    owner.SourceFinished(true,20);
    CHECK_EQ(owner.CheckSource(id,epoch,media),Import::Error::Scope);
    CHECK_EQ(owner.Declare(id,epoch,media,{bytes,sizeof(bytes)},21),Import::Error::Ok);
    const auto crc=owner.Inspect(id,media).declaration_crc;
    owner.Staged(Import::Error::Ok,14,30);
    bytes[0]=33;
    CHECK_EQ(owner.Declare(id,epoch,media,{bytes,sizeof(bytes)},31),Import::Error::Manifest);
    CHECK_EQ(owner.Inspect(id,media).declaration_crc,crc);
    CHECK_EQ(owner.Declared().entries[0].length,32u);
    uint8_t selector[Import::kSelectorBytes]{1,1,1};
    Descriptor asset;
    asset.object=Import::kAssetObject;
    asset.path={selector,sizeof(selector)};
    asset.total=46;
    CHECK_EQ(owner.CheckAsset(asset,epoch,media),Import::Error::Asset);
    selector[0]=selector[1]=0;
    asset.total=32;
    CHECK_EQ(owner.CheckAsset(asset,epoch,media),Import::Error::Ok);
    owner.OpenAsset(0);
    owner.AssetFinished(30);
    CHECK_EQ(owner.CheckAsset(asset,epoch,media),Import::Error::Asset);
    CHECK_EQ(owner.Inspect(id,other).state,Import::State::None);
    CHECK_EQ(owner.Fence(epoch,other,31),Import::Error::Media);
    CHECK_EQ(owner.Fence(epoch+1,media,31),Import::Error::Scope);
    CHECK_EQ(owner.Fence(epoch,media,30029),Import::Error::Ok);
    CHECK_EQ(owner.Inspect(id,media).state,Import::State::Receiving);
    CHECK_EQ(owner.Fence(epoch,media,30030),Import::Error::Timeout);
    owner.Abort(Import::Error::Timeout);
    CHECK_EQ(owner.Inspect(id,media).state,Import::State::Aborted);
    CHECK_EQ(owner.Inspect(id,media).error,Import::Error::Timeout);
}

TEST_CASE(ModImportManifestLimitsAndPrivateNamespace) {
    Import::Manifest manifest;
    uint64_t mask=0;
    manifest.entries[0].length=Import::kMaxBtt;
    manifest.entries[32].length=Import::kMaxReport;
    for(unsigned i=1;i<32;++i)manifest.entries[i].length=Import::kMaxWav;
    CHECK_EQ(manifest.Check(mask),Import::Error::Ok);
    CHECK_EQ(mask,Import::kEntryMask);
    manifest.entries[31].length++;
    CHECK_EQ(manifest.Check(mask),Import::Error::Capacity);
    manifest.entries[31]={0,1};
    CHECK_EQ(manifest.Check(mask),Import::Error::Manifest);
    manifest.entries[31]={};
    manifest.entries[32]={};
    CHECK_EQ(manifest.Check(mask),Import::Error::Missing);
    for(const auto invalid:{"BTIMPORT","bTImport","CON","com6","_Name","A/B","A..B","FoO~1","Name "})
        CHECK(!Import::DestinationValid(invalid));
    CHECK(Import::DestinationValid(std::string(63,'A')));
    CHECK(!Import::DestinationValid(std::string(64,'A')));
    CHECK(!ValidSamplePath("BROTRACKER/btimport/id/sample1.wav"));
    CHECK(!ValidWavDirectory("/brotracker/BTIMPORT"));
    CHECK(!ValidSamplePath("BROTRA~1/BTIMPORT/id/sample1.wav"));
    CHECK(!ValidBttTarget("BroTracker/BTIMPORT/id/tune.btt"));
    CHECK(PrivateImportEntry("/BROTRACKER","btimport"));
    CHECK(ValidSamplePath("Samples/BTIMPORT/sample1.wav"));
}

TEST_CASE(ModImportStorageFailuresRetainPrivateEvidenceWithoutCompletion) {
    using F=StageStorage::Fault;
    const std::pair<F,Import::Error> cases[]{
        {F::Collision,Import::Error::Collision},{F::Create,Import::Error::Io},{F::Write,Import::Error::Io},
        {F::Sync,Import::Error::Io},{F::CloseWrite,Import::Error::Uncertain},{F::Reopen,Import::Error::Io},
        {F::Read,Import::Error::Io},{F::Length,Import::Error::Integrity},{F::Crc,Import::Error::Integrity},
        {F::CloseRead,Import::Error::Uncertain}
    };
    for(const auto& failure:cases) {
        StageLinkFixture f;
        f.storage.fault=failure.first;
        REQUIRE(f.Begin("Songs/Fixture.MOD"));
        f.Until([&]{return f.State().state==Import::State::Failed;});
        CHECK_EQ(f.State().error,failure.second);
        CHECK_EQ(f.State().completed,0u);
        CHECK_EQ(f.storage.fenced,failure.second==Import::Error::Uncertain);
        CHECK(!f.scratch.held);
        if(failure.first==F::Collision)CHECK(!f.storage.directory);
        else CHECK(f.storage.directory);
        if(failure.first!=F::Collision && failure.first!=F::Create)CHECK_EQ(f.storage.private_files.size(),1u);
    }
}

TEST_CASE(ModImportActiveFileCancelAndDisconnectNeverReplay) {
    for(bool disconnect:{false,true}) {
        StageLinkFixture f;
        REQUIRE(f.Begin("Songs/Fixture.MOD"));
        f.Until([&]{return f.storage.writes>0 && f.pair.b.Transfer().Active();});
        if(disconnect) {
            f.pair.a.Disconnect(f.client);
            f.pair.b.Disconnect(f.router);
        } else f.client.RequestCancel();
        f.Until([&]{return f.State().state==Import::State::Aborted;});
        CHECK_EQ(f.State().completed,0u);
        CHECK_EQ(f.storage.creates,1u);
        CHECK_EQ(f.storage.private_files.size(),1u);
        CHECK(!f.storage.file);
        CHECK(!f.scratch.held);
    }
}

TEST_CASE(ModImportLostFileResultIsQueryableAndNeverReplayed) {
    StageLinkFixture f;
    REQUIRE(f.Begin("Songs/Fixture.MOD"));
    f.Until([&]{return f.State().completed==1;});
    REQUIRE(f.pair.a.Transfer().OperationPhase()==Phase::AwaitResult);
    REQUIRE(!f.pair.ba.bytes.empty());
    f.pair.ba.bytes.clear();
    f.client.RequestStatus();
    f.Until([&]{return f.client.Status().completed==1;});
    CHECK_EQ(f.client.Status().state,Import::State::Receiving);
    f.pair.now+=15100;
    f.Until([&]{return f.client.Progress()==mod_import::StagingClient::Phase::Failed;});
    CHECK_EQ(f.storage.creates,1u);
    CHECK_EQ(f.State().completed,1u);
    CHECK(f.storage.directory);
    CHECK(f.State().state!=Import::State::Ready);
}

TEST_CASE(ModImportMediaChangeAbortsActiveTransfer) {
    StageLinkFixture f;
    REQUIRE(f.Begin("Songs/Fixture.MOD"));
    f.Until([&]{return f.storage.writes>0 && f.pair.b.Transfer().Active();});
    const auto previous=f.storage.media;
    f.storage.media={10};
    f.Tick();
    const auto retained=f.staging.Owner().Inspect(f.import_id,previous);
    CHECK_EQ(retained.state,Import::State::Aborted);
    CHECK_EQ(retained.error,Import::Error::Media);
    CHECK_EQ(retained.completed,0u);
    CHECK_EQ(f.State().state,Import::State::None);
    CHECK(!f.storage.file);
    CHECK(!f.scratch.held);
}

TEST_CASE(ModImportAbortWaitsForAdmittedFileCommit) {
    StageLinkFixture f;
    REQUIRE(f.Begin("Songs/Fixture.MOD"));
    f.Until([&]{return f.pair.a.Transfer().OperationPhase()==Phase::AwaitResult;});
    f.pair.dp.stalled=true;
    f.Until([&]{return f.pair.b.Transfer().OperationPhase()==Phase::AwaitResult;});
    Import::Command abort{Import::kAbort,0,f.import_id};
    const auto accepted=f.staging.Dispatch(abort,f.storage.epoch,f.storage.media,Import::Error::Ok,f.pair.now);
    CHECK_EQ(accepted.state,Import::State::Receiving);
    CHECK(f.staging.CancelRequested());
    CHECK_EQ(accepted.completed,0u);
    f.pair.dp.stalled=false;
    f.Until([&]{return f.State().state==Import::State::Aborted;});
    CHECK_EQ(f.State().completed,1u);
    CHECK_EQ(f.storage.private_files.size(),1u);
}

TEST_CASE(ModImportAssetRejectsExistingFileAndIncorrectBttReferences) {
    {
        StageLinkFixture f;
        REQUIRE(f.Begin("Songs/Fixture.MOD"));
        f.Until([&]{return f.State().state==Import::State::Receiving;});
        auto prior=RawObject(30);
        f.storage.private_files["Fixture.btt"]=prior;
        f.Until([&]{return f.State().state==Import::State::Failed;});
        CHECK_EQ(f.State().error,Import::Error::Collision);
        CHECK_EQ(f.State().completed,0u);
        CHECK(f.storage.private_files.at("Fixture.btt")==prior);
        CHECK_EQ(prior->size(),30u);
    }

    StageStorage storage;
    StageScratch scratch;
    Import::Staging<StageStorage,StageScratch> staging(storage,scratch);
    storage.epoch=5;
    staging.Grant(storage.epoch,ModSource::kDownload|Import::kPublication);
    Import::Command command{Import::kBegin,0,Id{1},storage.media,"Fixture"};
    CHECK_EQ(staging.Dispatch(command,storage.epoch,storage.media,Import::Error::Ok,0).state,Import::State::Declaring);
    staging.Owner().OpenSource();
    staging.Owner().SourceFinished(true,1);
    auto btt=std::make_shared<Memory>();
    btt::Pattern pattern;
    pattern.Clear(32,8);
    pattern.ready=true;
    const btt::NewPattern definition{1,&pattern};
    const uint32_t order=1;
    const btt::NewSample sample{1,"BroTracker/Elsewhere/sample1.wav"};
    btt::NewTune tune;
    tune.identity[0]=1;
    tune.orders=&order;
    tune.order_count=1;
    tune.patterns=&definition;
    tune.pattern_count=1;
    tune.samples=&sample;
    tune.sample_count=1;
    REQUIRE(btt::WriteTune(*btt,tune)==btt::Result::Ok);
    uint8_t bytes[Import::kManifestBytes]{};
    Import::Put(bytes,btt->size(),4);
    Import::Put(bytes+4,FullCrc(btt->bytes),4);
    Import::Put(bytes+8,46,4);
    Import::Put(bytes+32*8,1,4);
    const auto embedded=Import::Read32(btt->bytes.data()+20);
    Import::Put(bytes+33*8,embedded,4);
    command.operation=Import::kDeclare;
    command.name={};
    command.declaration={bytes,sizeof(bytes)};
    CHECK_EQ(staging.Dispatch(command,storage.epoch,storage.media,Import::Error::Ok,2).error,Import::Error::Ok);
    staging.Service(storage.epoch,storage.media,3,false);
    storage.now=3;
    uint8_t selector[Import::kSelectorBytes]{0,0,1};
    Descriptor descriptor;
    descriptor.object=Import::kAssetObject;
    descriptor.path={selector,sizeof(selector)};
    descriptor.total=btt->size();
    descriptor.raw_crc=FullCrc(btt->bytes);
    descriptor.btt_crc=embedded;
    REQUIRE(staging.Open(descriptor,false));
    for(unsigned at=0;at<descriptor.total;) {
        const auto n=std::min<unsigned>(kPayload,descriptor.total-at);
        REQUIRE(staging.Sink(at,btt->bytes.data()+at,n)==int(n));
        at+=n;
    }
    Outcome result=Outcome::Pending;
    for(unsigned i=0;i<200 && result==Outcome::Pending;++i)
        result=staging.Verify(descriptor.total,descriptor.raw_crc);
    CHECK_EQ(result,Outcome::Failed);
    CHECK_EQ(staging.Owner().Inspect(command.id,storage.media).error,Import::Error::Reference);
    CHECK(!scratch.held);
}

TEST_CASE(ModImportTypedReportAndWaveValidation) {
    const uint8_t prefix[]{'a',0xf4,0x8f};
    const uint8_t suffix[]{0xbf,0xbf,'\n'};
    Import::ReportUtf8 text;
    CHECK(text.Feed(prefix,sizeof(prefix)));
    CHECK(!text.Complete());
    CHECK(text.Feed(suffix,sizeof(suffix)));
    CHECK(text.Complete());
    for(const auto bad:std::vector<std::vector<uint8_t>>{{0},{0x80},{0xc0,0x80},
            {0xe0,0x9f,0xbf},{0xed,0xa0,0x80},{0xf4,0x90,0x80,0x80}}) {
        text={};
        CHECK(!text.Feed(bad.data(),unsigned(bad.size())));
    }
    uint8_t wave[46]{};
    std::memcpy(wave,"RIFF",4);
    Import::Put(wave+4,38,4);
    std::memcpy(wave+8,"WAVEfmt ",8);
    Import::Put(wave+16,16,4);
    Import::Put(wave+20,1,2);
    Import::Put(wave+22,1,2);
    Import::Put(wave+24,8363,4);
    Import::Put(wave+28,8363,4);
    Import::Put(wave+32,1,2);
    Import::Put(wave+34,8,2);
    std::memcpy(wave+36,"data",4);
    Import::Put(wave+40,2,4);
    CHECK(Import::CheckWaveHeader(wave,sizeof(wave),sizeof(wave)));
    CHECK(!Import::CheckWaveHeader(wave,43,sizeof(wave)));
    CHECK(!Import::CheckWaveHeader(wave,sizeof(wave),48));
    ++wave[24];
    CHECK(!Import::CheckWaveHeader(wave,sizeof(wave),sizeof(wave)));
}

TEST_CASE(ModDownloadPathBoundariesOnSharedWire) {
    for(const auto length:{244u,245u,255u}) {
        ModLinkFixture f;
        const auto path=ModPath(length);
        f.storage.expected_path="/"+path;
        f.Probe();
        REQUIRE(f.Start(path));
        f.Until([&]{return f.pair.a.Transfer().Accepted();});
        f.Finish();
        const auto& candidate=f.sink.Candidate();
        REQUIRE(!candidate.file.empty());
        f.successful.push_back(candidate.file);
        CHECK_EQ(candidate.source,path);
        CHECK_EQ(candidate.size,f.storage.bytes.size());
        CHECK_EQ(candidate.raw_crc,FullCrc(f.storage.bytes));
        std::ifstream saved(candidate.file,std::ios::binary);
        const std::vector<uint8_t> received{std::istreambuf_iterator<char>(saved),{}};
        CHECK(received==f.storage.bytes);
        CHECK_EQ(Measure(f.pair.ba,true).data,5u);
        CHECK_EQ(f.storage.opens,1u);
        CHECK_EQ(f.storage.closes,1u);
        CHECK(!f.storage.held);
    }
}

TEST_CASE(ModDownloadMaximumMissingPathReturnsCorrelatedIo) {
    ModLinkFixture f;
    const auto path=ModPath(255);
    f.storage.expected_path="/"+path;
    f.storage.missing=true;
    f.Probe();
    REQUIRE(f.Start(path));
    const auto handle=f.pair.a.Handle();
    REQUIRE(handle);
    f.Finish();
    Usb::Decoder decoder;
    std::array<uint8_t,Usb::kDecoded> raw{};
    bool matched=false;
    for(auto byte:f.pair.ba.log) {
        Usb::Frame frame;
        if(decoder.Feed(byte,raw.data(),frame)!=Decoder::Event::Frame ||
           frame.message!=Usb::Message::TransferError)continue;
        CHECK_EQ(frame.request,handle);
        CHECK_EQ(frame.epoch,f.pair.host.ReadyEpoch());
        REQUIRE(frame.body.size==36);
        CHECK_EQ(frame.body.data[0],uint8_t(Fault::Io));
        matched=true;
    }
    CHECK(matched);
    CHECK_EQ(f.storage.opens,1u);
    CHECK_EQ(f.storage.closes,1u);
    CHECK(!f.storage.held);
    CHECK(f.sink.Candidate().file.empty());
}

TEST_CASE(ModDownloadRejectsOversizeAndMalformedSelectorsOnWire) {
    ModLinkFixture f;
    f.Probe();
    CHECK(!f.Start(ModPath(256)));
    const auto selector=std::string(1,'\0')+ModPath(255);
    auto truncated=DescriptorBytes(ModSource::kObject,selector);
    truncated.pop_back();
    auto wrong_length=DescriptorBytes(ModSource::kObject,selector);
    wrong_length[36]=1;
    auto bad_reserved=DescriptorBytes(ModSource::kObject,selector);
    bad_reserved[38]=1;
    auto bad_scope=DescriptorBytes(ModSource::kObject,selector);
    bad_scope[40]=1;
    auto bad_path=DescriptorBytes(ModSource::kObject,selector);
    bad_path[41]='.';
    for(const auto& descriptor:{DescriptorBytes(ModSource::kObject,std::string(1,'\0')+ModPath(256)),
                               truncated,wrong_length,bad_reserved,bad_scope,bad_path}) {
        const auto request=f.pair.host.IssueTransfer();
        REQUIRE(request);
        std::vector<uint8_t> open(17);
        open[1]=1;
        open.insert(open.end(),descriptor.begin(),descriptor.end());
        f.pair.Inject(Usb::Message::TransferOpen,request,f.pair.host.ReadyEpoch(),open);
        for(unsigned i=0;i<20;++i)f.Tick();
        REQUIRE(f.pair.host.FinishTransfer(request));
        CHECK_EQ(f.storage.opens,0u);
        CHECK(!f.storage.held);
        CHECK(!f.pair.b.Handle());
    }
    for(const uint16_t object:{1,2,3}) {
        const unsigned limit=object==3?329u:245u;
        for(const auto length:{limit,limit+1}) {
            const auto body=DescriptorBytes(object,std::string(length,'A'));
            Descriptor decoded;
            CHECK_EQ(ParseDescriptor({body.data(),uint16_t(body.size())},decoded),length==limit);
        }
    }
}

TEST_CASE(ModDownloadCapabilityStoppedWireAndNativeHandoff) {
    ModLinkFixture legacy(false);
    legacy.Probe();
    for(unsigned i=0;i<2010;++i)legacy.Tick();
    CHECK(!legacy.sink.Supported(legacy.pair.host));
    CHECK(!legacy.Start());
    CHECK(legacy.pair.a.Ready());
    REQUIRE(legacy.pair.a.Stop());
    legacy.Until([&]{return legacy.pair.b.PendingStop().request!=0;});
    REQUIRE(legacy.pair.b.CompleteStop(legacy.pair.b.PendingStop(),Usb::Result::Completed));

    ModLinkFixture f;
    REQUIRE(!f.Start());
    f.Probe();
    f.Download();
    const auto& candidate=f.sink.Candidate();
    CHECK_EQ(candidate.file.filename().string(),"Fixture.MOD");
    CHECK_EQ(candidate.source,"Songs/Fixture.MOD");
    CHECK_EQ(candidate.boot,f.pair.boot);
    CHECK_EQ(candidate.size,f.storage.bytes.size());
    CHECK_EQ(candidate.raw_crc,FullCrc(f.storage.bytes));
    CHECK_EQ(f.storage.reads,5u);
    CHECK_EQ(f.storage.closes,1u);
    CHECK(!f.storage.held);
    std::ifstream saved(candidate.file,std::ios::binary);
    const std::vector<uint8_t> received{std::istreambuf_iterator<char>(saved),{}};
    CHECK(received==f.storage.bytes);
    mod_import::PreparedImport imported;
    REQUIRE(bool(mod_import::PrepareImport(candidate.file,"BroTracker/Fixture",imported)));
    CHECK_EQ(imported.Counts().patterns,1u);
    CHECK_EQ(imported.Counts().samples,1u);
}

TEST_CASE(ModDownloadRejectsInvalidInputsAndKeepsPriorCandidate) {
    ModLinkFixture f;
    f.Probe();
    f.Download();
    const auto previous=f.sink.Candidate().file;
    for(const auto* path:{"../Fixture.mod","Songs/Fixture.wav","BroTracker/BTIMPORT/Fixture.mod","Songs/.partial/Fixture.mod"})
        CHECK(!f.sink.Begin(f.pair.host,f.pair.a,Id{100},path,f.root,f.pair.now,f.sink));
    for(auto state:{PatternTransportState::Playing,PatternTransportState::Paused}) {
        f.storage.transport=state;
        REQUIRE(f.Start());
        f.Finish();
        CHECK_EQ(f.storage.opens,1u);
    }
    f.storage.transport=PatternTransportState::Stopped;
    f.storage.storage_ready=false;
    REQUIRE(f.Start());
    f.Finish();
    CHECK_EQ(f.storage.opens,1u);
    f.storage.storage_ready=true;

    uint8_t selector[]{0,'F','.','m','o','d'};
    Descriptor d;
    d.object=ModSource::kObject;
    d.path={selector,sizeof(selector)};
    REQUIRE(!f.pair.a.Open(Id{30},Direction::Upload,d,f.sink,f.pair.now));
    selector[0]=1;
    REQUIRE(!f.pair.a.Open(Id{31},Direction::Download,d,f.sink,f.pair.now));

    f.storage.directory=true;
    REQUIRE(f.Start());f.Finish();
    f.storage.directory=false;
    f.storage.size_override=ModSource::kMaxBytes+1;
    REQUIRE(f.Start());f.Finish();
    f.storage.size_override=ModSource::kMaxBytes;
    REQUIRE(f.Start());
    f.Until([&]{return f.storage.held;});
    CHECK_EQ(f.source.Describe().total,ModSource::kMaxBytes);
    REQUIRE(f.sink.RequestCancel(f.pair.a));
    f.Finish();
    f.storage.size_override=0;
    f.storage.fail_read=true;
    REQUIRE(f.Start());f.Finish();
    f.storage.fail_read=false;
    for(auto fault:{ModTestIo::Failure::Create,ModTestIo::Failure::Write,ModTestIo::Failure::Close,
                    ModTestIo::Failure::Reopen,ModTestIo::Failure::Length,ModTestIo::Failure::Crc}) {
        f.io->fail=fault;
        if(fault==ModTestIo::Failure::Create)CHECK(!f.Start());
        else {REQUIRE(f.Start());f.Finish();}
        CHECK(!f.sink.Error().empty());
        CHECK(!f.storage.held);
        CHECK_EQ(f.sink.Candidate().file,previous);
        CHECK(std::filesystem::is_regular_file(previous));
    }
}

TEST_CASE(ModDownloadPriorityStopAndFreshReconnect) {
    ModLinkFixture f;
    f.Probe();
    const auto epoch=f.pair.host.ReadyEpoch();
    const auto old_source=f.storage.bytes;
    REQUIRE(f.Start());
    f.Until([&]{return f.storage.held && f.storage.reads!=0;});
    f.pair.Inject(Usb::Message::TransferCancel,f.pair.a.Handle(),epoch+1,{});
    f.pair.dp.stalled=true;
    REQUIRE(f.pair.a.Stop());
    f.Until([&]{return f.pair.b.PendingStop().request!=0;});
    REQUIRE(f.pair.b.CompleteStop(f.pair.b.PendingStop(),Usb::Result::Completed));
    CHECK(f.storage.held);
    f.pair.a.Disconnect(f.sink);
    f.pair.b.Disconnect(f.source);
    CHECK(!f.storage.held);
    CHECK(f.sink.Candidate().file.empty());
    f.pair.dp.stalled=false;
    f.pair.ab.bytes.clear();
    f.pair.ba.bytes.clear();
    f.pair.Connect(44);
    REQUIRE(f.pair.host.ReadyEpoch()!=epoch);
    CHECK(!f.Start());
    f.Probe();
    f.Download();
    CHECK(f.storage.bytes==old_source);
    CHECK(!f.storage.held);

    f.storage.fail_close=true;
    f.Download();
    CHECK(f.storage.held);
    const auto opens=f.storage.opens;
    REQUIRE(f.Start());f.Finish();
    CHECK_EQ(f.storage.opens,opens);
    CHECK(f.storage.held);
}
