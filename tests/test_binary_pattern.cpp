#include "bringup/binary_transport.h"
#include "bringup/binary_storage.h"
#include "bringup/session_save_schedule.h"
#include "bringup/pattern_telemetry.h"
#include "ui/binary_transport_host.h"
#include "test_framework.h"
#include "bringup/binary_pattern.h"
#include "bringup/binary_pattern_notice_queue.h"
#include "bringup/host_pattern_target.h"
#include "bringup/variable_rate_player_adapter.h"
#ifdef BROTRACKER_BTX_BINARY_ONLY
#include "ui/bringup_controls.h"
#endif

#include <stdexcept>

namespace {
using namespace BroTracker;
using namespace BroTracker::BinaryPattern;
namespace Usb = BroTracker::BinaryUsb;

void RequireAt(bool condition, const char* expression) {
    CHECK(condition);
    if (!condition) throw std::runtime_error(expression);
}
#define Require(condition) RequireAt((condition), #condition)

RealtimePattern Pattern(unsigned rows) {
    RealtimePattern pattern{};
    pattern.active_rows = uint8_t(rows);
    pattern.active_channels = 8;
    for (unsigned row = 0; row < rows; ++row)
        for (unsigned channel = 0; channel < 8; ++channel) {
            pattern.cells[row][channel] = {(row + channel) % 3 ? NOTE_EMPTY : NOTE_OFF, kNoInstrumentUpdate};
            pattern.note_off_timing[row][channel] = NoteOffTiming((row + channel) % 2);
        }
    return pattern;
}

void Same(const RealtimePattern& a, const RealtimePattern& b) {
    Require(a.active_rows == b.active_rows && a.active_channels == b.active_channels);
    for (unsigned r = 0; r < a.active_rows; ++r)
        for (unsigned c = 0; c < a.active_channels; ++c) {
            CHECK_EQ(a.cells[r][c].note, b.cells[r][c].note);
            CHECK_EQ(a.cells[r][c].instrument, b.cells[r][c].instrument);
            CHECK_EQ(a.note_off_timing[r][c], b.note_off_timing[r][c]);
        }
}

struct Link {
    Usb::BootId boot{1};
    Usb::Host host;
    Usb::Device device{boot};
    Bulk::Buffers buffers;
    Packet packet{buffers.slots[0].data()};
    Usb::Decoder decoder;
    unsigned wire_bytes = 0, frames = 0;

    Frame Wire(const Frame& input) {
        const auto size = Usb::Encode(input, buffers.tx.data(), buffers.tx.size());
        Require(size != 0);
        wire_bytes += size;
        ++frames;
        Frame result;
        for (unsigned i = 0; i < size; ++i) {
            const auto event = decoder.Feed(buffers.tx[i], buffers.rx.data(), result);
            Require(event == (i + 1 == size ? Usb::Decoder::Event::Frame : Usb::Decoder::Event::More));
        }
        return result;
    }

    void Connect(uint64_t nonce) {
        device.Connect();
        Usb::Control a, b;
        Require(host.Start(nonce, a));
        Require(device.Receive(Wire(a.View()), b));
        Require(host.Receive(Wire(b.View()), a));
        Require(device.Receive(Wire(a.View()), b));
        Require(host.Receive(Wire(b.View()), a));
        wire_bytes = frames = 0;
    }

    Frame Command() {
        Require(host.StampPattern(packet.frame));
        return Wire(packet.frame);
    }

    Frame Reply() {
        Require(device.StampPattern(packet.frame));
        return Wire(packet.frame);
    }
};

unsigned FramedText(Link& link, std::string_view text, Bulk::Kind kind = Bulk::Kind::Text) {
    Bulk::Header header;
    header.kind = kind;
    header.link = link.boot;
    const auto size = Bulk::Encode(header, Bulk::Payload::Span(
        {reinterpret_cast<const uint8_t*>(text.data()), uint16_t(text.size())}),
        link.buffers.tx.data(), link.buffers.tx.size());
    Require(size != 0);
    return size;
}

struct Fixture {
    using Player = VariableRatePatternPlayer;
    using Control = BasicPatternBringUpControl<VariableRateBringUpPlayer, VariableRateSampleBindings, true>;
    Link link;
    RealtimePattern baseline = Pattern(32), target_storage;
    PatternPreviewReadback working;
    PatternPublication publication, preview;
    UsbPatternTargetState targets;
    Receiver receiver{publication, preview};
    Readback readback{preview};
    PatternSnapshotAssembler snapshots;
    Reader reader{snapshots};
    Control control;
    VariableRateSampleBindings bindings{};
    Player::PreparedPattern plan{};
    uint32_t now = 1;

    Fixture() {
        Require(control.InitializeAudio(12000, 100, baseline, bindings) == PatternPlayerStatus::Success);
        working.Published(baseline, 0);
        link.Connect(1);
    }

    Context Stamp() const {
        const auto state = control.Snapshot();
        return {state.pattern_context, targets.active_pattern, state.working_id};
    }

    static PatternRequestStatus Submit(void* context, const PatternPublication& store, const Begin& begin) {
        auto& self = *static_cast<Fixture*>(context);
        using Prep = Player::PreparationKind;
        const auto source = self.control.CapturePreparation();
        const auto kind = begin.ActivatesStopped() ? Prep::StoppedTarget :
            begin.kind == Kind::Publication ? Prep::Publication :
            begin.kind == Kind::Target ? Prep::Target : Prep::Working;
        self.plan = Player::Prepare(source.playback, kind, *store.Frozen(), self.bindings, &self.working.working,
            source.pending ? &self.working.pending : nullptr,
            source.target ? &self.target_storage : nullptr, begin.entry);
        const auto result = self.control.SubmitPrepared(self.plan, begin.identity, store.Tempo());
        if (result == PatternRequestStatus::Accepted && begin.kind == Kind::Target)
            self.targets.incoming = {begin.identity, begin.base.activation, begin.target_pattern, begin.entry};
        return result;
    }

    PublicationStatus Dispatch(const Frame& frame) {
        return receiver.Receive(link.device, frame, Stamp(), control.Snapshot().transport,
                                working.working, readback.Active(), now, Submit, this);
    }

    RequestId Open(const Begin& begin, PublicationStatus expected = PublicationStatus::Receiving) {
        const auto id = link.host.IssuePattern();
        Require(id != 0);
        WriteBegin(link.packet, id, begin);
        const auto command = link.Command();
        Require(link.device.AdmitPattern(command) == Usb::Result::Accepted);
        CHECK_EQ(Dispatch(command), expected);
        if (expected != PublicationStatus::Receiving) Finish(id, command.epoch);
        return id;
    }

    void Finish(RequestId id, uint64_t epoch) {
        Require(link.device.FinishPattern(epoch, id));
        Require(link.host.FinishPattern(id));
    }

    PublicationStatus Commit(RequestId id, uint32_t identity, uint32_t hash) {
        WriteCommit(link.packet, id, hash);
        const auto command = link.Command();
        const auto result = Dispatch(command);
        const auto code = result == PublicationStatus::Ready ? Usb::Result::Completed : Usb::Result::Stale;
        WriteStatus(link.packet, id, identity, code, result);
        Usb::Result received;
        PublicationStatus reason;
        Require(ReadStatus(link.host, link.Reply(), identity, received, reason));
        CHECK_EQ(received, code);
        CHECK_EQ(reason, result);
        Finish(id, command.epoch);
        return result;
    }

    void Transfer(const Begin& begin, const RealtimePattern& pattern) {
        const auto id = Open(begin);
        auto hash = BeginHash(begin);
        unsigned first = 0;
        while (first < unsigned(pattern.active_rows * pattern.active_channels)) {
            const auto count = WriteBlock(link.packet, id, pattern, first, Message::PatternBlock, hash);
            Require(count && Dispatch(link.Command()) == PublicationStatus::Receiving);
            first += count;
        }
        Require(Commit(id, begin.identity, hash) == PublicationStatus::Ready);
    }

    void Audio(unsigned frames = 0) {
        int16_t samples[128]{};
        control.AudioBlock(samples, frames, true);
    }

    void RenderTo(uint64_t sample) {
        while (control.Snapshot().next_sample < sample) {
            const auto prior = control.Snapshot().next_sample;
            Audio(unsigned(std::min<uint64_t>(32, sample - prior)));
            Require(control.Snapshot().next_sample > prior);
        }
    }

    uint64_t Boundary(unsigned row) {
        MusicalTickCursor cursor;
        Require(cursor.Configure(12000, 100) == TickCursorStatus::Success);
        uint64_t sample = 0;
        Require(cursor.SampleAtTick(row * kTicksPerRow, sample) == TickCursorStatus::Success);
        return sample;
    }

    Notice Event(PatternRequest expected) {
        PatternAppliedRequest event;
        Require(control.TakeApplied(event));
        CHECK_EQ(event.request, expected);
        const auto ok = event.result == PatternPlayerStatus::Success;
        auto pattern = targets.active_pattern;
        if (event.request == PatternRequest::Replace) {
            Require(publication.Complete(event.publication_id, ok, baseline));
            if (ok) {
                working.Published(baseline, event.publication_id);
                targets.Baseline(control.Snapshot().pattern_context);
            }
        } else if (event.request == PatternRequest::Preview) {
            Require(working.Accepted(preview, event.publication_id, ok));
        } else if (event.request == PatternRequest::PreviewApplied) {
            Require(working.Applied(event.publication_id));
        } else if (event.request == PatternRequest::PreviewSuperseded) {
            working.Superseded(event.publication_id);
        } else {
            Require(targets.Complete(event, publication, target_storage, working));
            if (targets.latest.target.request == event.publication_id)
                pattern = targets.latest.target.pattern;
        }
        Require(notices.Push({event.request, event.result, event.publication_id, pattern,
            targets.active_context, event.replacement_id, targets.committed_outgoing_edit, event.transition}));
        Notice queued;
        Require(notices.Pop(queued));
        WriteNotice(link.packet, queued);
        Notice notice;
        Require(ReadNotice(link.host, link.Reply(), notice));
        CHECK_EQ(notice.phase, expected);
        return notice;
    }

    NoticeQueue notices;

    void Transport(PatternRequest request) {
        Require(control.Submit(request) == PatternRequestStatus::Accepted);
        Audio();
        PatternAppliedRequest ack;
        Require(control.TakeApplied(ack));
        CHECK_EQ(ack.request, request);
    }

    void BeginRead(bool pending = false) {
        const auto id = link.host.IssuePattern();
        auto stamp = Stamp();
        if (pending) stamp.revision = working.pending_id;
        Require(reader.BeginRead(link.host, id, stamp, now, pending));
        WriteRead(link.packet, id, stamp, pending);
        const auto command = link.Command();
        Require(link.device.AdmitPattern(command) == Usb::Result::Accepted);
        Require(readback.Open(link.device, command, Stamp(), working, 12000, now, false) ==
                PublicationStatus::Receiving);
    }

    void Read(bool stale = false) {
        while (readback.Active()) {
            const auto id = readback.request();
            auto stamp = Stamp();
            if (stale) ++stamp.revision;
            Require(readback.Next(link.packet, link.device, stamp, working.pending_id, now));
            const auto reply = link.Reply();
            CHECK_EQ(reader.Receive(link.host, reply, now), readback.Active() ? SnapshotAssemblyStatus::Receiving :
                stale ? SnapshotAssemblyStatus::Rejected : SnapshotAssemblyStatus::Complete);
            if (!readback.Active()) Finish(id, reply.epoch);
        }
    }

    Begin Full(Kind kind, uint32_t id, const RealtimePattern& p, uint32_t stable = 0) {
        Begin begin;
        begin.identity = id;
        begin.kind = kind;
        begin.base = Stamp();
        begin.rows = p.active_rows;
        begin.channels = p.active_channels;
        begin.target_pattern = stable;
        return begin;
    }

    Frame Query(uint32_t target) {
        const auto id = link.host.IssuePattern();
        WriteQuery(link.packet, id, target);
        const auto command = link.Command();
        Require(link.device.AdmitPattern(command) == Usb::Result::Accepted);
        Require(AnswerQuery(link.device, command, link.packet, control.Snapshot(),
                            targets, working, publication, preview));
        return link.Reply();
    }

    void QueryState(HostPatternTarget& host_target) {
        const auto reply = Query(0);
        State state;
        Require(ReadState(link.host, reply, state));
        Require(ReconcileState(host_target, state));
        Finish(reply.request, reply.epoch);
    }
};
}

TEST_CASE(BinaryPatternPublishesAndReadsFixedGeometry) {
    {
        Fixture f;
        const auto pattern = Pattern(32);
        auto begin = f.Full(Kind::Publication, 10, pattern);
        begin.tempo = 12000;
        HostPatternPublication host_publication;
        DevicePatternSnapshot baseline;
        baseline.version = 2;
        baseline.tempo_hundredths = 12000;
        Require(host_publication.Begin(begin.identity, baseline, pattern, f.now, begin.tempo));
        const auto id = f.Open(begin);
        host_publication.LineComplete();
        auto hash = BeginHash(begin);
        while (!host_publication.CommitLine()) {
            const auto first = host_publication.NextLineIndex() - 1;
            const auto count = WriteBlock(f.link.packet, id, host_publication.Frozen(),
                                          first, Message::PatternBlock, hash);
            Require(count && f.Dispatch(f.link.Command()) == PublicationStatus::Receiving);
            for (unsigned i = 0; i < count; ++i) host_publication.LineComplete();
        }
        host_publication.BeforeWrite();
        Require(f.Commit(id, 10, hash) == PublicationStatus::Ready);
        host_publication.LineComplete();
        Require(host_publication.Submitted(10));
        CHECK_EQ(f.control.Snapshot().published_id, 0u);
        f.Audio();
        Require(host_publication.Applied(f.Event(PatternRequest::Replace).identity, f.now));
        f.BeginRead();
        CHECK(!f.snapshots.Snapshot());
        CHECK(!f.reader.VerifiedFor(f.Stamp()));
        f.Read();
        Require(f.reader.VerifiedFor(f.Stamp()) != nullptr);
        Same(f.reader.VerifiedFor(f.Stamp())->pattern, pattern);
        Require(host_publication.Verify(*f.reader.VerifiedFor(f.Stamp())));
        CHECK(host_publication.TakeConfirmed());
        f.BeginRead();
        f.Read(true);
        CHECK(!f.reader.VerifiedFor(f.Stamp()));
        Same(f.snapshots.Snapshot()->pattern, pattern);
    }
}

TEST_CASE(BinaryPatternRejectsLegacyDimensionsAndNonzeroTargetEntry) {
    Fixture f;
    for (unsigned rows : {16u, 64u}) {
        auto legacy = f.Full(Kind::Publication, 10, f.baseline);
        legacy.rows = rows;
        f.Open(legacy, PublicationStatus::Dimensions);
        legacy.kind = Kind::Preview;
        f.Open(legacy, PublicationStatus::Dimensions);
    }
    f.Transport(PatternRequest::Start);
    auto target = f.Full(Kind::Target, 11, f.baseline, 51);
    target.entry = 1;
    f.Open(target, PublicationStatus::Dimensions);
    target.rows = 64;
    target.entry = 32;
    f.Open(target, PublicationStatus::Dimensions);
    f.BeginRead();
    f.Read();
    Require(f.reader.VerifiedFor(f.Stamp()) != nullptr);
    Same(f.reader.VerifiedFor(f.Stamp())->pattern, f.baseline);
    CHECK_EQ(f.Stamp().pattern, 0u);
}

TEST_CASE(BinaryPatternStoppedActivationConfirmsContentAndStartsAtZero) {
    Fixture f;
    f.targets.active_pattern = 51;
    auto next = Pattern(32);
    next.cells[31][7].note = NOTE_OFF;
    auto target = f.Full(Kind::Target, 12, next, 52);
    f.Open(target, PublicationStatus::Busy); // Legacy intent cannot switch while Stopped.
    target.tempo = kActivateStopped;
    const auto old = f.Stamp();
    f.Transfer(target, next);
    CHECK(f.Stamp() == old);
    Same(f.working.working, f.baseline);
    (void)f.control.OutputPlayer().MidiPlayer().TakeMidiReset();
    f.Audio();
    CHECK(!f.control.OutputPlayer().MidiPlayer().TakeMidiReset());
    CHECK_EQ(f.control.Snapshot().transport, PatternTransportState::Stopped);
    CHECK_EQ(f.Event(PatternRequest::Target).result, PatternPlayerStatus::Success);
    CHECK_EQ(f.targets.active_pattern, 51u);
    const auto confirmed = f.Event(PatternRequest::TransitionCommitted);
    CHECK_EQ(confirmed.pattern, 52u);
    CHECK_EQ(confirmed.activation, old.activation + 1);
    CHECK_EQ(confirmed.occurrence.absolute_tick, 0u);
    CHECK_EQ(confirmed.occurrence.entry_row, 0u);
    f.BeginRead();
    f.Read();
    Require(f.reader.VerifiedFor(f.Stamp()) != nullptr);
    Same(f.reader.VerifiedFor(f.Stamp())->pattern, next);
    f.Transport(PatternRequest::Start);
    f.Audio(1);
    const auto started = f.control.Snapshot();
    CHECK_EQ(started.transport, PatternTransportState::Playing);
    CHECK_EQ(started.position.pattern_row, 0u);
    CHECK_EQ(f.Stamp().pattern, 52u);
}

TEST_CASE(BinaryPatternStoppedActivationRejectsIncompleteStaleAndWrongMode) {
    Fixture f;
    auto target = f.Full(Kind::Target, 20, f.baseline, 91);
    target.tempo = kActivateStopped;
    target.rows = 64;
    f.Open(target, PublicationStatus::Dimensions);
    target.rows = 32;
    target.entry = 1;
    f.Open(target, PublicationStatus::Dimensions);
    target.entry = 0;
    ++target.base.revision;
    f.Open(target, PublicationStatus::StaleBase);
    --target.base.revision;
    auto id = f.Open(target);
    CHECK_EQ(f.Commit(id, target.identity, BeginHash(target)), PublicationStatus::Completion);
    ++target.identity;
    id = f.Open(target);
    f.receiver.Cancel();
    f.Finish(id, f.link.host.ReadyEpoch());
    ++target.identity;
    id = f.Open(target);
    f.Transport(PatternRequest::Start);
    CHECK_EQ(f.Commit(id, target.identity, BeginHash(target)), PublicationStatus::Busy);
    ++target.identity;
    f.Open(target, PublicationStatus::Busy);
    f.Transport(PatternRequest::Pause);
    ++target.identity;
    f.Open(target, PublicationStatus::Busy);
    CHECK_EQ(f.targets.active_pattern, 0u);
    Same(f.working.working, f.baseline);
}

TEST_CASE(BinaryPatternSparseAndFailedTransfersLeaveVerifiedBaseline) {
    Fixture f;
    Begin begin;
    begin.kind = Kind::Sparse;
    begin.identity = 1;
    begin.base = f.Stamp();
    begin.count = 2;
    const SparsePreviewCell edits[]{{0, 1, NOTE_OFF, 255, NoteOffTiming::EndOfPosition},
                                    {3, 5, NOTE_OFF, 255, NoteOffTiming::Arrival}};
    auto hash = BeginHash(begin);
    auto id = f.Open(begin);
    Require(WriteSparse(f.link.packet, id, edits, 0, 2, hash));
    CHECK_EQ(f.Dispatch(f.link.Command()), PublicationStatus::Receiving);
    CHECK_EQ(f.Commit(id, 1, hash), PublicationStatus::Ready);
    f.Audio();
    f.Event(PatternRequest::Preview);
    f.Event(PatternRequest::PreviewApplied);
    CHECK_EQ(f.working.working.cells[3][5].note, NOTE_OFF);
    CHECK_EQ(f.working.working.note_off_timing[0][1], NoteOffTiming::EndOfPosition);
    f.Open(begin, PublicationStatus::StaleBase);

    auto complete = f.Full(Kind::Preview, 2, f.baseline);
    id = f.Open(complete);
    CHECK_EQ(f.Commit(id, 2, BeginHash(complete)), PublicationStatus::Completion);
    complete.identity = 3;
    id = f.Open(complete);
    hash = BeginHash(complete);
    Require(WriteBlock(f.link.packet, id, f.baseline, 64, Message::PatternBlock, hash) == 64);
    const auto out_of_order = f.link.Command();
    CHECK_EQ(f.Dispatch(out_of_order), PublicationStatus::Cell);
    f.Finish(id, out_of_order.epoch);
    CHECK_EQ(f.control.Snapshot().working_id, 1u);
}

TEST_CASE(BinaryPatternNoticeQueueCapacityOrderingAndReuse) {
    NoticeQueue queue;
    Notice output;
    CHECK_EQ(NoticeQueue::kAdmissionReserve, 44u);
    CHECK(!queue.Pop(output));
    const auto push = [&](unsigned id) {
        return queue.Push({PatternRequest::TransitionCommitted, PatternPlayerStatus::StalePreparation,
            id, id + 10, id + 20, id + 30, id + 40,
            {0x100000000ull + id, 0x200000000ull + id, uint8_t(id % 32)}, bool(id % 2)});
    };
    const auto pop = [&](unsigned id) {
        Require(queue.Pop(output));
        CHECK_EQ(output.phase, PatternRequest::TransitionCommitted);
        CHECK_EQ(output.result, PatternPlayerStatus::StalePreparation);
        CHECK_EQ(output.identity, id);
        CHECK_EQ(output.pattern, id + 10);
        CHECK_EQ(output.activation, id + 20);
        CHECK_EQ(output.replacement, id + 30);
        CHECK_EQ(output.outgoing, id + 40);
        CHECK_EQ(output.occurrence.absolute_tick, 0x100000000ull + id);
        CHECK_EQ(output.occurrence.sample_position, 0x200000000ull + id);
        CHECK_EQ(output.occurrence.entry_row, id % 32);
        CHECK_EQ(output.historical_done, bool(id % 2));
    };
    for (unsigned id = 0; id < 51; ++id) {
        CHECK_EQ(queue.CanAdmit(), id <= 7);
        Require(push(id));
    }
    CHECK_EQ(queue.Count(), 51u);
    CHECK(!push(100));
    for (unsigned id = 0; id < 30; ++id) pop(id);
    for (unsigned id = 51; id < 81; ++id) Require(push(id));
    CHECK(!push(100));
    for (unsigned id = 30; id < 81; ++id) {
        CHECK_EQ(queue.CanAdmit(), 81 - id <= 7);
        pop(id);
    }
    CHECK(!queue.Pop(output));
    Require(push(81));
    queue.Clear();
    CHECK_EQ(queue.Count(), 0u);
    CHECK(queue.CanAdmit());
    CHECK(!queue.Pop(output));
    Require(push(82));
    pop(82);
}

TEST_CASE(BinaryPatternTargetReplacementStopAndConnectionGates) {
    Fixture f;
    f.Transport(PatternRequest::Start);
    auto pattern = Pattern(32);
    f.Transfer(f.Full(Kind::Target, 10, pattern, 51), pattern);
    f.Audio();
    CHECK_EQ(f.Event(PatternRequest::Target).pattern, 51u);
    auto invalid = pattern;
    invalid.cells[0][0] = {60, 200};
    f.Transfer(f.Full(Kind::Target, 11, invalid, 52), invalid);
    f.Audio();
    CHECK(f.Event(PatternRequest::Target).result != PatternPlayerStatus::Success);
    CHECK_EQ(f.control.Snapshot().pending_target_id, 10u);
    f.Transfer(f.Full(Kind::Target, 12, pattern, 53), pattern);
    f.Audio();
    CHECK_EQ(f.Event(PatternRequest::TargetCanceled).replacement, 12u);
    CHECK_EQ(f.Event(PatternRequest::Target).pattern, 53u);
    const auto partial = f.Full(Kind::Target, 13, pattern, 54);
    const auto id = f.Open(partial);
    auto hash = BeginHash(partial);
    Require(WriteBlock(f.link.packet, id, pattern, 0, Message::PatternBlock, hash) == 64);
    auto command = f.link.Command();
    auto stale = command;
    stale.epoch ^= uint64_t{1} << 32;
    CHECK_EQ(f.Dispatch(stale), PublicationStatus::NotConnected);
    CHECK_EQ(f.Dispatch(command), PublicationStatus::Receiving);

    const auto encoded_size = Usb::Encode(f.link.packet.frame, f.link.buffers.tx.data(), f.link.buffers.tx.size());
    Require(encoded_size > 4);
    f.link.buffers.tx[encoded_size - 2] ^= 0x80;
    Frame damaged;
    for (unsigned i = 0; i + 1 < encoded_size; ++i)
        f.link.decoder.Feed(f.link.buffers.tx[i], f.link.buffers.rx.data(), damaged);
    CHECK_EQ(f.link.decoder.Feed(0, f.link.buffers.rx.data(), damaged), Usb::Decoder::Event::Invalid);

    namespace Storage = BroTracker::BinaryStorage;
    StorageReadyWait wait;
    Storage::Readiness readiness(wait);
    const auto write_storage = [](void*, const Frame&) { return true; };
    for (unsigned i = 1; i < Usb::Requests::kNormal; ++i) {
        const auto queued = f.link.host.IssuePattern();
        Require(queued != 0);
        if (i == 1) {
            Require(Storage::WriteQuery(f.link.host, f.link.packet, queued, {Storage::Operation::WaitReady}));
            Storage::Query query;
            Require(Storage::Admit(f.link.device, f.link.Wire(f.link.packet.frame), query) == Usb::Result::Accepted);
            CHECK_EQ(query.operation, Storage::Operation::WaitReady);
            Require(readiness.Begin(query.operation, queued, command.epoch, f.now));
            CHECK_EQ(readiness.Step(f.link.device, f.link.packet, f.now, true, false,
                write_storage, nullptr), Storage::SendResult::Pending);
        } else {
            WriteRead(f.link.packet, queued, f.Stamp());
            Require(f.link.device.AdmitPattern(f.link.Command()) == Usb::Result::Accepted);
        }
    }
    CHECK_EQ(f.link.host.IssuePattern(), 0u);
    Usb::Control wrong_lane, ignored;
    Require(f.link.device.StopResult(command.epoch, id, Usb::Result::Completed, wrong_lane));
    CHECK(!f.link.host.Receive(f.link.Wire(wrong_lane.View()), ignored));
    CHECK(!f.link.device.ObserveStop(command.epoch, id, Usb::Result::Completed));
    Usb::Control stop;
    Require(f.link.host.Stop(stop));
    BinaryTransport::StopCompletion completion;
    Require(completion.Admit(f.link.device, f.link.Wire(stop.View())) == Usb::Result::Accepted);
    for (unsigned index = 1; index <= kPatternRequestCapacity; ++index)
        Require(f.control.SubmitVolume(100, index) == PatternRequestStatus::Accepted);
    completion.Submit(f.link.device, f.control);
    f.Audio();
    CHECK_EQ(f.control.Snapshot().transport, PatternTransportState::Playing);
    PatternAppliedRequest earlier;
    while (f.control.TakeApplied(earlier)) CHECK_EQ(earlier.request, PatternRequest::MasterVolume);
    completion.Submit(f.link.device, f.control);
    CHECK(!completion.SendResult(f.link.device, [](const auto&) { return true; }));
    f.Audio();
    PatternAppliedRequest applied;
    do {
        Require(f.control.TakeApplied(applied));
    } while (applied.request == PatternRequest::MasterVolume);
    Require(completion.Applied(applied));
    CHECK_EQ(f.control.Snapshot().transport, PatternTransportState::Stopped);
    SessionSaveSchedule checkpoint;
    checkpoint.Changed();
    CHECK(!checkpoint.CheckpointReady(f.control.StorageReady(), true, false));
    CHECK(!completion.SendResult(f.link.device, [](const auto&) { return false; }));
    CHECK(!f.link.host.Stop(ignored));
    Require(completion.SendResult(f.link.device, [&](const auto& reply) {
        const auto frame = f.link.Wire(reply);
        Require(f.link.host.Receive(frame, ignored));
        CHECK(!f.link.host.Receive(frame, ignored));
        return true;
    }));
    f.receiver.Cancel();
    f.Finish(id, command.epoch);
    f.Event(PatternRequest::TargetCanceled);
    CHECK(wait.Active());
    CHECK_EQ(readiness.Step(f.link.device, f.link.packet, f.now, true,
        f.control.StorageReady(), write_storage, nullptr), Storage::SendResult::Complete);
    CHECK(!wait.Active());
    CHECK(!checkpoint.CheckpointReady(f.control.StorageReady(), true, false));
    CHECK(checkpoint.CheckpointReady(f.control.StorageReady(), true, true));
    CHECK_EQ(f.control.Snapshot().pending_target_id, 0u);
    CHECK(!f.publication.Busy());

    f.Transport(PatternRequest::Start);
    auto pending = f.Full(Kind::Target, 14, pattern, 55);
    const auto old_id = f.Open(pending);
    auto pending_hash = BeginHash(pending);
    Require(WriteBlock(f.link.packet, old_id, pattern, 0, Message::PatternBlock, pending_hash) == 64);
    auto old = f.link.Command();
    f.receiver.Cancel();
    f.link.device.Disconnect();
    f.link.host.Disconnect();
    f.link.Connect(2);
    CHECK_EQ(f.Dispatch(old), PublicationStatus::NotConnected);
    ++pending.base.activation;
    f.Open(pending, PublicationStatus::StaleBase);
}

TEST_CASE(BinaryPatternPendingTargetOrdersOutgoingEditBeforeCommit) {
    Fixture f;
    HostPatternTarget host_target;
    const auto state_id = f.link.host.IssuePattern();
    WriteQuery(f.link.packet, state_id, 0);
    auto query_state = f.link.Command();
    Require(f.link.device.AdmitPattern(query_state) == Usb::Result::Accepted);
    Require(AnswerQuery(f.link.device, query_state, f.link.packet, f.control.Snapshot(),
                        f.targets, f.working, f.publication, f.preview));
    State initial;
    Require(ReadState(f.link.host, f.link.Reply(), initial));
    Require(ReconcileState(host_target, initial));
    f.Finish(state_id, query_state.epoch);
    f.Transport(PatternRequest::Start);
    const auto boundary = f.Boundary(32);
    f.RenderTo(boundary);
    auto next = Pattern(32);
    next.cells[2][1].note = NOTE_OFF;
    f.Transfer(f.Full(Kind::Target, 10, next, 55), next);
    f.Audio();
    Require(ReconcileTarget(host_target, f.Event(PatternRequest::Target)));
    auto edit = f.baseline;
    edit.cells[4][3].note = NOTE_OFF;
    f.Transfer(f.Full(Kind::Preview, 1, edit), edit);
    f.Audio();
    CHECK_EQ(f.Event(PatternRequest::Preview).result, PatternPlayerStatus::Success);
    f.BeginRead(true);
    f.Read();
    Require(f.snapshots.Snapshot() != nullptr);
    Same(f.snapshots.Snapshot()->pattern, edit);
    CHECK(!f.reader.VerifiedFor(f.Stamp()));
    const auto old_activation = f.Stamp().activation;
    namespace Transport = BroTracker::BinaryTransport;
    Require(Transport::WritePosition(f.link.device, f.link.packet, Transport::FromSnapshot(f.control.Snapshot())));
    std::array<uint8_t, Usb::kWire> outgoing_wire{};
    const auto outgoing_size = Usb::Encode(f.link.packet.frame, outgoing_wire.data(), outgoing_wire.size());
    Require(outgoing_size != 0);
    f.Audio(1);
    Require(ReconcileTarget(host_target, f.Event(PatternRequest::PreviewOutgoing)));
    CHECK_EQ(host_target.Outgoing().request, 1u);
    const auto committed = f.Event(PatternRequest::TransitionCommitted);
    CHECK_EQ(committed.pattern, 55u);
    CHECK_EQ(committed.outgoing, 1u);
    CHECK_EQ(committed.occurrence.sample_position, boundary);
    CHECK_EQ(committed.activation, old_activation + 1);
    Require(ReconcileTarget(host_target, committed));
    Frame delayed;
    for (unsigned i = 0; i + 1 < outgoing_size; ++i)
        f.link.decoder.Feed(outgoing_wire[i], f.link.buffers.rx.data(), delayed);
    Require(f.link.decoder.Feed(0, f.link.buffers.rx.data(), delayed) == Usb::Decoder::Event::Frame);
    Transport::Position position;
    CHECK(!Transport::ReadPosition(f.link.host, delayed, committed.activation, committed.occurrence.absolute_tick, committed.occurrence.entry_row, position));
    Require(Transport::WritePosition(f.link.device, f.link.packet, Transport::FromSnapshot(f.control.Snapshot())));
    Require(Transport::ReadPosition(f.link.host, f.link.Wire(f.link.packet.frame),
        committed.activation, committed.occurrence.absolute_tick, committed.occurrence.entry_row, position));
    CHECK_EQ(position.consumed.pattern_row, 0u);
    CHECK_EQ(position.consumed.loop_index, 0u);
    CHECK_EQ(host_target.Occurrence().target.pattern, 55u);
    CHECK(!host_target.Settled());
    CHECK_EQ(f.Stamp().pattern, 55u);
    f.BeginRead();
    CHECK(!f.reader.VerifiedFor(f.Stamp()));
    f.Read();
    Require(f.snapshots.Snapshot() != nullptr);
    Same(f.snapshots.Snapshot()->pattern, next);

    const auto id = f.link.host.IssuePattern();
    WriteQuery(f.link.packet, id, 10);
    const auto query = f.link.Command();
    Require(f.link.device.AdmitPattern(query) == Usb::Result::Accepted);
    Require(AnswerQuery(f.link.device, query, f.link.packet, f.control.Snapshot(),
                        f.targets, f.working, f.publication, f.preview));
    Notice receipt;
    Require(ReadNotice(f.link.host, f.link.Reply(), receipt));
    CHECK_EQ(receipt.phase, PatternRequest::TransitionCommitted);
    CHECK_EQ(receipt.outgoing, 1u);
    f.Finish(id, query.epoch);
}

TEST_CASE(BinaryPatternLateTargetWaitsForFollowingBoundary) {
    Fixture f;
    f.Transport(PatternRequest::Start);
    f.RenderTo(f.Boundary(32) + 1);
    const auto pattern = Pattern(32);
    f.Transfer(f.Full(Kind::Target, 10, pattern, 51), pattern);
    f.Audio();
    CHECK_EQ(f.Event(PatternRequest::Target).result, PatternPlayerStatus::Success);
    f.RenderTo(f.Boundary(64));
    CHECK_EQ(f.Stamp().pattern, 0u);
    f.Audio(1);
    CHECK_EQ(f.Event(PatternRequest::TransitionCommitted).pattern, 51u);
}

TEST_CASE(BinaryPatternHistoricalDoneCannotReconcileAsACommit) {
    Fixture f;
    HostPatternTarget host_target;
    f.QueryState(host_target);
    f.Transport(PatternRequest::Start);
    const auto pattern = Pattern(32);
    for (unsigned index = 0; index < 2; ++index) {
        f.Transfer(f.Full(Kind::Target, 10 + index, pattern, 51 + index), pattern);
        f.Audio();
        f.Event(PatternRequest::Target);
        f.RenderTo(f.Boundary((index + 1) * 32));
        f.Audio(1);
        f.Event(PatternRequest::TransitionCommitted);
    }
    CHECK_EQ(f.Stamp().pattern, 52u);

    // The host still has the first transition's origin. Replaying a fabricated
    // COMMITTED here would move it to the old Pattern and unsettle handoff.
    auto reply = f.Query(10);
    Notice receipt;
    Require(ReadNotice(f.link.host, reply, receipt));
    CHECK_EQ(reply.body.size, 14u);
    CHECK(receipt.historical_done);
    CHECK_EQ(receipt.activation, 0u);
    CHECK_EQ(receipt.occurrence.absolute_tick, UINT64_MAX);
    Require(ReconcileTarget(host_target, receipt));
    CHECK_EQ(host_target.Latest().phase, TargetPhase::Done);
    CHECK_EQ(host_target.Latest().pattern, 51u);
    CHECK(host_target.Settled());
    CHECK_EQ(host_target.State()->context, 0u);
    CHECK_EQ(host_target.State()->pattern, 0u);
    CHECK_EQ(host_target.Occurrence().target.request, 0u);
    f.Finish(reply.request, reply.epoch);

    f.QueryState(host_target);
    reply = f.Query(11);
    Require(ReadNotice(f.link.host, reply, receipt));
    CHECK_EQ(reply.body.size, 39u);
    CHECK(!receipt.historical_done);
    CHECK_EQ(receipt.activation, 2u);
    CHECK_EQ(receipt.occurrence.sample_position, f.Boundary(64));
    Require(ReconcileTarget(host_target, receipt));
    CHECK_EQ(host_target.Latest().phase, TargetPhase::Committed);
    CHECK_EQ(host_target.Occurrence().target.request, 11u);
    f.Finish(reply.request, reply.epoch);

    reply = f.Query(10);
    Require(ReadNotice(f.link.host, reply, receipt));
    Require(ReconcileTarget(host_target, receipt));
    CHECK_EQ(host_target.Latest().phase, TargetPhase::Done);
    CHECK_EQ(host_target.State()->pattern, 52u);
    CHECK_EQ(host_target.Occurrence().target.request, 11u);
    CHECK(host_target.Settled());
    f.Finish(reply.request, reply.epoch);
}

TEST_CASE(BinaryPatternQueriesAcceptedTargetAfterHistoryEviction) {
    Fixture f;
    HostPatternTarget host_target;
    f.Transport(PatternRequest::Start);
    const auto pattern = Pattern(32);
    f.Transfer(f.Full(Kind::Target, 10, pattern, 51), pattern);
    f.Audio();
    f.Event(PatternRequest::Target);
    auto invalid = pattern;
    invalid.cells[0][0] = {60, 200};
    for (unsigned i = 0; i < std::size(f.targets.recent); ++i) {
        f.Transfer(f.Full(Kind::Target, 11 + i, invalid, 52 + i), invalid);
        f.Audio();
        CHECK(f.Event(PatternRequest::Target).result != PatternPlayerStatus::Success);
    }
    CHECK(f.targets.Find(10) == nullptr);
    CHECK_EQ(f.control.Snapshot().pending_target_id, 10u);
    f.QueryState(host_target);

    const auto reply = f.Query(10);
    Notice receipt;
    Require(ReadNotice(f.link.host, reply, receipt));
    CHECK_EQ(receipt.phase, PatternRequest::Target);
    CHECK_EQ(receipt.result, PatternPlayerStatus::Success);
    CHECK_EQ(receipt.pattern, 51u);
    Require(ReconcileTarget(host_target, receipt));
    CHECK_EQ(host_target.Latest().phase, TargetPhase::Accepted);
    CHECK_EQ(host_target.State()->pending, 10u);
    CHECK_EQ(host_target.Occurrence().target.request, 0u);
    CHECK(host_target.Settled());
    f.Finish(reply.request, reply.epoch);
}

TEST_CASE(BinaryPatternPauseContinueKeepsExistingRowReplay) {
    Fixture f;
    f.Transport(PatternRequest::Start);
    f.RenderTo(f.Boundary(2) + 1);
    f.Transport(PatternRequest::Pause);
    const auto row = f.control.Snapshot().position.pattern_row;
    const auto context = f.Stamp();
    auto edit = f.baseline;
    edit.cells[4][3].note = NOTE_OFF;
    f.Transfer(f.Full(Kind::Preview, 1, edit), edit);
    f.Audio();
    f.Event(PatternRequest::Preview);
    f.Event(PatternRequest::PreviewApplied);
    CHECK_EQ(f.Stamp().activation, context.activation);
    f.Transport(PatternRequest::Continue);
    f.Audio(1);
    CHECK_EQ(f.control.Snapshot().position.pattern_row, row);
}

TEST_CASE(BinaryPatternReportsActual256CellFrameCounts) {
    Fixture f;
    const auto pattern = Pattern(32);
    f.Transport(PatternRequest::Start);
    f.Transfer(f.Full(Kind::Target, 10, pattern, 51), pattern);
    // Six upload frames and one correlated command status. For this fixture
    // the status carries 22 payload bytes plus framing and CRC.
    CHECK_EQ(f.link.frames, 7u);
    const auto status_size = Usb::Encode(f.link.packet.frame, f.link.buffers.tx.data(), f.link.buffers.tx.size());
    CHECK(status_size > 0);
    std::printf("256-cell binary target upload: 6 frames, %u wire bytes\n", f.link.wire_bytes - status_size);
    f.Audio();
    f.Event(PatternRequest::Target);
    f.Transport(PatternRequest::Stop);
    f.Event(PatternRequest::TargetCanceled);
    auto publication = f.Full(Kind::Publication, 11, pattern);
    publication.tempo = 12000;
    f.Transfer(publication, pattern);
    f.Audio();
    f.Event(PatternRequest::Replace);
    f.link.frames = f.link.wire_bytes = 0;
    f.BeginRead();
    f.Read();
    CHECK_EQ(f.link.frames, 7u);
    std::printf("256-cell binary readback: 7 frames, %u wire bytes including request\n", f.link.wire_bytes);

    // Controlled reference using the existing text snapshot sender and bulk
    // encoder. Each logical line owns one frame in this measurement.
    unsigned text_frames = 0, text_bytes = 0;
    const auto legacy = [&](const char* line, unsigned size) {
        Bulk::Header header;
        header.kind = Bulk::Kind::Text;
        header.link = f.link.boot;
        const auto bytes = Bulk::Encode(header, Bulk::Payload::Span(
            {reinterpret_cast<const uint8_t*>(line), uint16_t(size)}), f.link.buffers.tx.data(), f.link.buffers.tx.size());
        Require(bytes != 0);
        ++text_frames;
        text_bytes += bytes;
    };
    constexpr char get[] = "BTPREVIEW2 1 GET 1 1 0\n";
    constexpr char label[] = "BTPREVIEW2 1 READ 1 1 0 11 0\n";
    legacy(get, sizeof(get) - 1);
    legacy(label, sizeof(label) - 1);
    PatternSnapshotSender sender(pattern, 12000);
    Require(sender.SetWorkingNamespace(true) && sender.Begin(1, 0, 2));
    while (sender.HasData()) {
        std::size_t count = 0;
        const auto line = sender.Data(count);
        Require(count > 0);
        legacy(line, unsigned(count));
        sender.Consume(count);
    }
    CHECK_EQ(text_frames, 260u);
    std::printf("256-cell framed text readback: %u frames, %u wire bytes including request and label\n",
                text_frames, text_bytes);
}

TEST_CASE(BinaryTransportPositionAndConfirmedControls) {
    namespace Transport = BroTracker::BinaryTransport;
    Fixture f;
    const auto submit = [&](Transport::Command sent, PatternRequest expected) {
        const auto start_bytes = f.link.wire_bytes;
        const auto id = f.link.host.IssuePattern();
        Require(Transport::WriteCommand(f.link.host, f.link.packet, id, sent));
        const auto command = f.link.Wire(f.link.packet.frame);
        Transport::Command received;
        Require(Transport::Admit(f.link.device, command, received) == Usb::Result::Accepted);
        CHECK(Transport::Admit(f.link.device, command, received) != Usb::Result::Accepted);
        Transport::Completion completion;
        Require(completion.Begin(f.control, command.epoch, id, received, true));
        CHECK(!completion.SendResult(f.link.device, f.link.packet, f.control.Snapshot(),
            [](const auto&) { return true; }));
        f.Audio(1);
        PatternAppliedRequest applied;
        Require(f.control.TakeApplied(applied));
        CHECK_EQ(applied.request, expected);
        completion.Applied(applied);
        CHECK(!completion.SendResult(f.link.device, f.link.packet, f.control.Snapshot(),
            [](const auto&) { return false; }));
        Transport::Reply observed;
        Require(completion.SendResult(f.link.device, f.link.packet, f.control.Snapshot(), [&](const auto& reply) {
            const auto frame = f.link.Wire(reply);
            Require(Transport::ReadReply(f.link.host, frame, id, sent.operation, observed));
            CHECK(!Transport::ReadReply(f.link.host, frame, id, sent.operation, observed));
            return true;
        }));
        CHECK_EQ(observed.gains.channels[0], kPcm16UnityGain);
        constexpr std::string_view requests[]{"", "BTTEST1 START\n", "BTTEST1 PAUSE\n", "BTTEST1 CONTINUE\n"};
        constexpr std::string_view replies[]{"", "BTTEST1 STARTED\n", "BTTEST1 PAUSED\n", "BTTEST1 CONTINUED\n"};
        const auto operation = unsigned(sent.operation);
        const auto text_bytes = FramedText(f.link, requests[operation]) + FramedText(f.link, replies[operation]);
        std::printf("Transport %u request and reply: %u binary, %u production framed text wire bytes\n",
            operation, f.link.wire_bytes - start_bytes, text_bytes);
        return observed;
    };

    CHECK_EQ(submit({Transport::Operation::Start}, PatternRequest::Start).position.transport,
        PatternTransportState::Playing);
    f.RenderTo(f.Boundary(f.baseline.active_rows + 2) + 1);
    const auto paused = submit({Transport::Operation::Pause}, PatternRequest::Pause).position;
    CHECK(paused.consumed.valid);
    CHECK_EQ(paused.consumed.loop_index, 1u);
    CHECK_EQ(submit({Transport::Operation::Continue}, PatternRequest::Continue).position.transport,
        PatternTransportState::Playing);
    f.Audio(1);
    const auto position = Transport::FromSnapshot(f.control.Snapshot());
    CHECK(position.consumed.valid);
    CHECK_EQ(position.consumed.pattern_row, paused.consumed.pattern_row);
    CHECK_EQ(position.consumed.loop_index, paused.consumed.loop_index);
    Require(Transport::WritePosition(f.link.device, f.link.packet, position));
    const auto start_bytes = f.link.wire_bytes;
    const auto frame = f.link.Wire(f.link.packet.frame);
    char text[kPatternTelemetryLineCapacity];
    size_t length = 0;
    Require(FormatPatternTelemetry({true, true, position.consumed.absolute_tick,
        position.consumed.pattern_row, position.consumed.loop_index, position.rows, position.channels,
        false, 2}, text, length));
    std::printf("Position: %u binary, %u production framed text wire bytes\n",
        f.link.wire_bytes - start_bytes, FramedText(f.link, {text, length}));
    Transport::Position observed;
    CHECK(!Transport::ReadPosition(f.link.host, frame, position.activation + 1, 0, 0, observed));
    Require(Transport::ReadPosition(f.link.host, frame, position.activation, 0, 0, observed));
    CHECK_EQ(observed.consumed.absolute_tick, position.consumed.absolute_tick);
    const auto id = f.link.host.IssuePattern();
    Require(Transport::WriteCommand(f.link.host, f.link.packet, id, {Transport::Operation::Mute, 129}));
    Transport::Command mute;
    Require(Transport::Admit(f.link.device, f.link.Wire(f.link.packet.frame), mute) == Usb::Result::Accepted);
    uint32_t applied = 0;
    Require(Transport::Submit(f.control, mute, applied) == PatternRequestStatus::Accepted);
    CHECK_EQ(f.control.Snapshot().mute_mask, 0u);
    f.Audio(32);
    CHECK_EQ(f.control.Snapshot().applied_mute_id, applied);
    CHECK_EQ(f.control.Snapshot().mute_mask, 129u);
}

TEST_CASE(BinaryTransportTempoQueryTimeoutAndTelemetryCadence) {
    namespace Transport = BroTracker::BinaryTransport;
    Fixture f;
    Transport::Completion completion;
    const auto request = [&](Transport::Command sent) {
        const auto id = f.link.host.IssuePattern();
        Require(Transport::WriteCommand(f.link.host, f.link.packet, id, sent));
        Transport::Command received;
        const auto frame = f.link.Wire(f.link.packet.frame);
        auto stale = frame;
        stale.epoch ^= uint64_t{1} << 32;
        CHECK_EQ(Transport::Admit(f.link.device, stale, received), Usb::Result::Ignored);
        Require(Transport::Admit(f.link.device, frame, received) == Usb::Result::Accepted);
        Require(completion.Begin(f.control, frame.epoch, id, received, true));
        return id;
    };
    const auto id = request({Transport::Operation::Tempo, 13725});
    CHECK(!completion.SendResult(f.link.device, f.link.packet, f.control.Snapshot(),
        [](const auto&) { return true; }));
    f.Audio(1);
    Require(completion.SendResult(f.link.device, f.link.packet, f.control.Snapshot(), [&](const auto& reply) {
        // A host deadline elapsed while the reliable completion was in flight.
        Require(f.link.host.FinishPattern(id));
        Transport::Reply observed;
        CHECK(!Transport::ReadReply(f.link.host, f.link.Wire(reply), id, Transport::Operation::Tempo, observed));
        return true;
    }));
    const auto query = request({Transport::Operation::Query});
    Require(completion.SendResult(f.link.device, f.link.packet, f.control.Snapshot(), [&](const auto& reply) {
        Transport::Reply observed;
        Require(Transport::ReadReply(f.link.host, f.link.Wire(reply), query, Transport::Operation::Query, observed));
        CHECK_EQ(observed.tempo, 13725u);
        return true;
    }));

    Transport::Cadence cadence;
    CHECK(!cadence.PositionDue(50, false));
    CHECK(cadence.PositionDue(51, true));
    CHECK(!cadence.PositionDue(100, true));
    CHECK(cadence.PositionDue(101, true));
    CHECK(!cadence.MeterDue(40, false));
    CHECK(cadence.MeterDue(41, true));
    CHECK(!cadence.PerformanceDue(1000, false));
    CHECK(!cadence.PerformanceDue(1999, true));
    CHECK(cadence.PerformanceDue(2000, true));

    Transport::Meter meter{{0, 100, 200, 300, 400, 500, 32768, 65535}, 255}, received_meter;
    auto bytes = f.link.wire_bytes;
    Require(Transport::WriteMeter(f.link.device, f.link.packet, meter));
    Require(Transport::ReadMeter(f.link.host, f.link.Wire(f.link.packet.frame), received_meter));
    CHECK(received_meter.peaks == meter.peaks);
    CHECK_EQ(received_meter.midi_activity, 255);
    std::printf("Meter: %u binary, %u production framed text wire bytes\n", f.link.wire_bytes - bytes,
        FramedText(f.link, "BTMETER1 1 0 100 200 300 400 500 32768 65535 255\n"));

    PatternPerformance performance{UINT32_MAX, UINT32_MAX - 1, 2000, 2500, 17, 2900}, observed;
    bytes = f.link.wire_bytes;
    Require(Transport::WritePerformance(f.link.device, f.link.packet, performance));
    const auto frame = f.link.Wire(f.link.packet.frame);
    Require(Transport::ReadPerformance(f.link.host, frame, observed));
    CHECK_EQ(observed.callbacks, UINT32_MAX);
    char text[kPatternPerformanceLineCapacity];
    size_t length = 0;
    Require(FormatPatternPerformance(performance, text, sizeof(text), length));
    std::printf("Performance: %u binary, %u production framed text wire bytes\n",
        f.link.wire_bytes - bytes, FramedText(f.link, {text, length}));
    f.link.device.Disconnect();
    f.link.host.Disconnect();
    f.link.Connect(2);
    CHECK(!Transport::ReadPerformance(f.link.host, frame, observed));
}

TEST_CASE(BinaryTransportHostStopFencesDelayedStartResult) {
    namespace Transport = BroTracker::BinaryTransport;
    Fixture f;
    Transport::HostTransport host;
    Transport::Completion start;
    Transport::StopCompletion stop;
    Require(host.Begin(f.link.host, f.link.packet, {Transport::Operation::Start}));
    const auto frame = f.link.Wire(f.link.packet.frame);
    Transport::Command command;
    Require(Transport::Admit(f.link.device, frame, command) == Usb::Result::Accepted);
    Require(start.Begin(f.control, frame.epoch, frame.request, command, true));
    Usb::Control stop_command;
    Require(host.Stop(f.link.host, stop_command));
    const auto stop_wire_start = f.link.wire_bytes;
    Require(stop.Admit(f.link.device, f.link.Wire(stop_command.View())) == Usb::Result::Accepted);
    stop.Submit(f.link.device, f.control);
    f.Audio(1);
    PatternAppliedRequest applied;
    Require(f.control.TakeApplied(applied));
    CHECK_EQ(applied.request, PatternRequest::Start);
    start.Applied(applied);
    Require(f.control.TakeApplied(applied));
    Require(stop.Applied(applied));
    Require(stop.SendResult(f.link.device, [&](const auto& reply) {
        return host.Receive(f.link.host, f.link.Wire(reply));
    }));
    const auto text_stop = FramedText(f.link, {}, Bulk::Kind::Stop) + FramedText(f.link, "\n") +
        FramedText(f.link, "BTTEST1 STOPPED\n");
    std::printf("Priority STOP: %u binary, %u production framed text wire bytes\n",
        f.link.wire_bytes - stop_wire_start, text_stop);
    Require(start.SendResult(f.link.device, f.link.packet, f.control.Snapshot(), [&](const auto& reply) {
        return host.Receive(f.link.host, f.link.Wire(reply));
    }));
    CHECK_EQ(host.State().position.transport, PatternTransportState::Stopped);

    Require(host.Begin(f.link.host, f.link.packet, {Transport::Operation::Query}));
    host.LoseResult(f.link.host);
    CHECK(host.Uncertain());
    Require(Transport::WritePosition(f.link.device, f.link.packet, Transport::FromSnapshot(f.control.Snapshot())));
    CHECK(!host.PositionFrame(f.link.host, f.link.Wire(f.link.packet.frame), f.Stamp().activation, 0, 0));
}

TEST_CASE(BinaryTransportDeviceAndDiagnosticsReadback) {
    namespace Transport = BroTracker::BinaryTransport;
    Fixture f;
    const auto request = [&](Transport::Operation operation, unsigned value = 0) {
        const auto id = f.link.host.IssuePattern();
        Require(Transport::WriteCommand(f.link.host, f.link.packet, id, {operation, value}));
        Transport::Command received;
        Require(Transport::Admit(f.link.device, f.link.Wire(f.link.packet.frame), received) == Usb::Result::Accepted);
        CHECK_EQ(received.operation, operation);
        CHECK_EQ(received.value, value);
        return id;
    };
    const auto epoch = f.link.host.ReadyEpoch();
    const auto diagnostics_id = request(Transport::Operation::Diagnostics);
    Transport::Diagnostics counters;
    counters.midi_max_lateness_us = UINT32_MAX;
    counters.voices.back() = {UINT32_MAX - 1, 2000, UINT32_MAX, 15, 0xabcdef01u, true};
    Require(Transport::WriteDiagnostics(f.link.device, f.link.packet, diagnostics_id, counters));
    Transport::Diagnostics observed;
    const auto reply = f.link.Wire(f.link.packet.frame);
    CHECK(!Transport::ReadDiagnostics(f.link.host, reply, diagnostics_id + 1, observed));
    Require(Transport::ReadDiagnostics(f.link.host, reply, diagnostics_id, observed));
    CHECK_EQ(observed.midi_max_lateness_us, UINT32_MAX);
    CHECK_EQ(observed.voices.back().position, UINT32_MAX - 1);
    CHECK_EQ(observed.voices.back().eofs, UINT32_MAX);
    CHECK(observed.voices.back().sample);
    Require(f.link.device.FinishPattern(epoch, diagnostics_id));
    const auto status_id = request(Transport::Operation::MidiDelaySet, 160);
    Transport::DeviceStatus status;
    std::memcpy(status.board.data(), "0123456789", 10);
    struct Output {
        AudioOutputChoice Active() const { return AudioOutputChoice::Bridge; }
        AudioInitialization Initialization() const { return AudioInitialization::Initialized; }
    } output;
    MidiOutput midi;
    const Transport::Command set_delay{Transport::Operation::MidiDelaySet, 160};
    Require(Transport::ApplyMidiDelay(set_delay, status_id, true, PatternTransportState::Playing,
        output, midi, status));
    CHECK_EQ(status.condition, uint8_t(MidiOutput::DelaySetting::NotStopped));
    CHECK_EQ(status.midi_delay_effective, 0u);
    Require(Transport::ApplyMidiDelay(set_delay, status_id, true, PatternTransportState::Stopped,
        output, midi, status));
    CHECK_EQ(status.condition, uint8_t(MidiOutput::DelaySetting::Applied));
    Require(Transport::WriteDeviceStatus(f.link.device, f.link.packet, status_id,
        Transport::Operation::MidiDelaySet, status));
    Transport::DeviceStatus facts;
    Require(Transport::ReadDeviceStatus(f.link.host, f.link.Wire(f.link.packet.frame), status_id,
        Transport::Operation::MidiDelaySet, facts));
    CHECK(facts.board == status.board);
    CHECK_EQ(facts.midi_delay_effective, 160u);
    Require(f.link.device.FinishPattern(epoch, status_id));
    const auto audio_id = request(Transport::Operation::AudioSelect, 6);
    AudioOutputSelection selection;
    selection.Commit(AudioOutputChoice::Bridge, AudioOutputChoice::Bridge);
    Require(Transport::ApplyAudioSelection({Transport::Operation::AudioSelect, 6},
        [&](AudioOutputChoice requested, bool swap) -> const char* {
            CHECK_EQ(requested, AudioOutputChoice::Pt8211);
            CHECK(swap);
            return selection.CanSelect(requested, AudioOutputChoice::Bridge) ? nullptr : "restart-required";
        }, [&] { return facts; }, status));
    Require(Transport::WriteDeviceStatus(f.link.device, f.link.packet, audio_id,
        Transport::Operation::AudioSelect, status));
    Require(Transport::ReadDeviceStatus(f.link.host, f.link.Wire(f.link.packet.frame), audio_id,
        Transport::Operation::AudioSelect, facts));
    CHECK_EQ(facts.route, AudioOutputChoice::Bridge);
    CHECK_EQ(facts.condition, uint8_t(Transport::AudioSelectionResult::RestartRequired));
    Require(f.link.device.FinishPattern(epoch, audio_id));
    Require(Transport::WriteEvent(f.link.device, f.link.packet,
        {UINT32_MAX, 200, PatternFault::Allocation, PatternFault::Allocation, PatternPlayerStatus::Success, 1}));
    Transport::Event event;
    Require(Transport::ReadEvent(f.link.host, f.link.Wire(f.link.packet.frame), event));
    CHECK_EQ(event.fault, PatternFault::Allocation);
    CHECK_EQ(event.allocation_failures, 200u);
}

#ifdef BROTRACKER_BTX_BINARY_ONLY

struct BtxBusyRegression {
    struct DownloadEndpoint final : BroTracker::Bulk::Endpoint {
        BroTracker::Bulk::Descriptor descriptor;
        bool Open(const BroTracker::Bulk::Descriptor& request, bool sender) override {
            descriptor = request;
            return !sender;
        }
        BroTracker::Bulk::Descriptor Describe() const override { return descriptor; }
        bool Accepted(const BroTracker::Bulk::Descriptor&) override { return false; }
        int Source(uint32_t, uint8_t*, unsigned) override { return 0; }
        int Sink(uint32_t, const uint8_t*, unsigned) override { return 0; }
        BroTracker::Bulk::Outcome Verify(uint32_t, uint32_t) override { return BroTracker::Bulk::Outcome::Failed; }
        BroTracker::Bulk::Outcome Commit() override { return BroTracker::Bulk::Outcome::Failed; }
        BroTracker::Bulk::Outcome Cancel() override { return BroTracker::Bulk::Outcome::Ok; }
        void Stop() override {}
        void Text(BroTracker::Bulk::Bytes) override {}
        void Finished(BroTracker::Bulk::Outcome) override {}
        void Abandoned() override {}
    };

    struct TuneBytes final : btt::Reader, btt::Writer {
        std::vector<uint8_t> bytes;
        uint32_t size() const override { return bytes.size(); }
        const void* identity() const override { return this; }
        bool resize(uint32_t length) override { bytes.resize(length); return true; }
        unsigned read(uint32_t offset, void* data, unsigned length) const override {
            if (offset > size() || length > size()-offset) return 0;
            std::memcpy(data, bytes.data()+offset, length);
            return length;
        }
        unsigned write(uint32_t offset, const void* data, unsigned length) override {
            if (offset > size() || length > size()-offset) return 0;
            std::memcpy(bytes.data()+offset, data, length);
            return length;
        }
    };

    static void StoppedNavigation(bool single) {
        Fixture device;
        BringUpSerial serial(nullptr, MakeSerialTransport(), {}, true);
        BringUpControls controls(serial, nullptr);
        LocalPatternEditor editor;
        auto& host=serial.bulk_->BinaryHost();
        auto& board=device.link.device;
        board.Disconnect();
        board.Connect();
        Usb::Control hello, reply, probe, confirmed, unused;
        Require(host.Start(2,hello));
        Require(board.Receive(hello.View(),reply));
        Require(host.Receive(reply.View(),probe));
        Require(board.Receive(probe.View(),confirmed));
        Require(host.Receive(confirmed.View(),unused));

        const uint32_t order[]{51,79,51};
        btt::Pattern first, second;
        first.Clear(32,8); second.Clear(32,8);
        second.Put(255,{NOTE_OFF,1,0});
        first.ready=second.ready=true;
        const btt::NewPattern patterns[]{{51,&first},{79,&second}};
        btt::NewTune tune;
        tune.identity.fill(0x27);
        tune.title="Stopped navigation fixture";
        tune.orders=order; tune.order_count=single ? 1 : 3;
        tune.patterns=patterns; tune.pattern_count=single ? 1 : 2;
        auto bytes=std::make_shared<TuneBytes>();
        Require(btt::WriteTune(*bytes,tune)==btt::Result::Ok);
        Require(serial.btt_working_.AdoptCandidate(bytes)==btt::Result::Ok);
        serial.btt_pattern_=51;
        serial.connected_=serial.stopped_=serial.initial_sync_ready_=true;
        serial.binary_startup_=BringUpSerial::BinaryStartup::Ready;
        std::strcpy(serial.device_facts_.boot,"01000000000000000000000000000000");
        Require(serial.pattern_target_.BindBinary(serial.device_facts_.boot));
        device.targets.active_pattern=51;
        device.targets.contextual_only=true;
        Require(serial.ReadTuneTarget(51,device.baseline));
        device.working.Published(device.baseline,0);
        Require(device.control.InitializeAudio(12500,100,device.baseline,device.bindings)==PatternPlayerStatus::Success);
        const auto finish_read=[&](uint32_t now) {
            Require(serial.RequestBinaryStartup(now));
            auto read=serial.bulk_->BinaryPacket().frame;
            Require(read.message==Usb::Message::PatternRead);
            Require(board.AdmitPattern(read)==Usb::Result::Accepted);
            Require(device.readback.Open(board,read,device.Stamp(),device.working,12500,now,false)==PublicationStatus::Receiving);
            while(device.readback.Active()) {
                Require(device.readback.Next(device.link.packet,board,device.Stamp(),0,now));
                Require(serial.ReceiveBinaryStartup(device.link.packet.frame));
            }
            Require(board.FinishPattern(read.epoch,read.request));
        };
        const auto refresh=[&](uint32_t now,bool complete) {
            serial.diagnostic_now_=now;
            Require(serial.RequestBinaryStartup(now));
            auto query=serial.bulk_->BinaryPacket().frame;
            Require(query.message==Usb::Message::PatternQuery);
            Require(board.AdmitPattern(query)==Usb::Result::Accepted);
            Require(AnswerQuery(board,query,device.link.packet,device.control.Snapshot(),device.targets,
                                device.working,device.publication,device.preview));
            Require(serial.ReceiveBinaryStartup(device.link.packet.frame));
            Require(board.FinishPattern(query.epoch,query.request));
            if(complete) finish_read(now);
        };
        serial.next_refresh_=true;
        refresh(1,true);
        const auto& baseline=*serial.btt_restore_snapshot_.Snapshot();
        serial.live_.telemetry_available=true;
        serial.live_.position.rows=32;
        serial.live_.position.channels=8;
        serial.live_.device_pattern=baseline;
        editor.Sync(serial.live_);
        Require(editor.Ready());
        serial.tune_activation_={*serial.pattern_target_.Activation(),51,true};
        serial.observed_editor_=*editor.Draft();
        serial.editor_seen_=true;
        serial.SyncEditor(editor,2);
        controls.ObserveEditor(editor);
        editor.RestoreCursor({31,7,EditField::Note});
        CHECK(!controls.NavigatePattern(PatternNavigation::PreviousPattern,2));
        if(single) {
            CHECK(!controls.NavigatePattern(PatternNavigation::NextPattern,2));
            CHECK_EQ(controls.DisplayedPattern(),51u);
            return;
        }

        Require(editor.Apply(EditorAction::NoteOff));
        serial.SyncEditor(editor,3);
        RealtimePattern edited;
        Require(serial.ReadTuneTarget(51,edited));
        CHECK_EQ(edited.cells[31][7].note,NOTE_OFF);
        // Deliver the already verified outgoing edit, independently of target reception.
        auto edited_snapshot=baseline;
        edited_snapshot.pattern=edited;
        serial.preview_.BinaryReadback(edited_snapshot,0,0,0);
        const auto go=[&](PatternNavigation direction,uint32_t outgoing,uint32_t incoming,
                          uint32_t now,bool legacy) {
            controls.BeginPatternNavigation(direction,now);
            CHECK_EQ(controls.DisplayedPattern(),outgoing);
            CHECK(editor.Locked());
            CHECK(!controls.NavigatePattern(direction,now));
            CHECK(!serial.Start());
            CHECK(serial.Stopped());
            auto& packet=serial.bulk_->BinaryPacket();
            Require(serial.ServiceBinaryPublication(now));
            auto frame=packet.frame;
            Begin begin;
            Require(ReadBegin(frame,begin));
            CHECK(begin.ActivatesStopped());
            CHECK_EQ(begin.target_pattern,incoming);
            Require(board.AdmitPattern(frame)==Usb::Result::Accepted);
            const auto response=[&](Usb::Result result,PublicationStatus status) {
                WriteStatus(device.link.packet,frame.request,begin.identity,result,status);
                Require(board.StampPattern(device.link.packet.frame));
                Require(serial.ReceiveBinaryPublication(device.link.packet.frame,now));
            };
            if(legacy) {
                response(Usb::Result::Stale,PublicationStatus::Dimensions);
                Require(board.FinishPattern(frame.epoch,frame.request));
                serial.SyncEditor(editor,now);
                CHECK_EQ(controls.DisplayedPattern(),outgoing);
                CHECK(!editor.Locked());
                return;
            }
            Require(device.Dispatch(frame)==PublicationStatus::Receiving);
            WriteStatus(device.link.packet,frame.request,begin.identity,Usb::Result::Accepted,
                        PublicationStatus::Receiving);
            device.link.packet.frame.epoch=frame.epoch-1;
            CHECK(!serial.ReceiveBinaryPublication(device.link.packet.frame,now));
            CHECK_EQ(controls.DisplayedPattern(),outgoing);
            response(Usb::Result::Accepted,PublicationStatus::Receiving);
            do {
                packet.frame={};
                Require(serial.ServiceBinaryPublication(now));
                frame=packet.frame;
                const auto received=device.Dispatch(frame);
                Require(received==(frame.message==Usb::Message::PatternCommit ?
                    PublicationStatus::Ready : PublicationStatus::Receiving));
            } while(frame.message!=Usb::Message::PatternCommit);
            response(Usb::Result::Completed,PublicationStatus::Ready);
            Require(board.FinishPattern(frame.epoch,frame.request));
            CHECK_EQ(serial.OwnedTunePattern(),outgoing);
            device.Audio();
            for(auto phase:{PatternRequest::Target,PatternRequest::TransitionCommitted}) {
                PatternAppliedRequest event;
                Require(device.control.TakeApplied(event));
                CHECK_EQ(event.request,phase);
                Require(device.targets.Complete(event,device.publication,device.target_storage,device.working));
                WriteNotice(device.link.packet,{phase,event.result,event.publication_id,incoming,
                    device.targets.active_context,0,0,event.transition});
                device.link.packet.frame.epoch=host.ReadyEpoch();
                Require(serial.ReceiveBinaryPublication(device.link.packet.frame,now));
            }
            serial.SyncEditor(editor,now);
            CHECK_EQ(serial.OwnedTunePattern(),outgoing);
            CHECK(editor.Locked());
            refresh(now,false);
            serial.SyncEditor(editor,now);
            CHECK_EQ(serial.OwnedTunePattern(),outgoing);
            CHECK(editor.Locked());
            finish_read(now);
            serial.SyncEditor(editor,now);
            controls.ObserveEditor(editor);
            CHECK_EQ(serial.OwnedTunePattern(),incoming);
            CHECK_EQ(controls.DisplayedPattern(),incoming);
            CHECK(!editor.Locked());
            CHECK(!editor.CanUndo());
            CHECK_EQ(editor.Cursor().row,31u);
            CHECK_EQ(editor.Cursor().channel,7u);
            CHECK_EQ(editor.Cursor().field,EditField::Note);
            CHECK(serial.Stopped());
            const auto& pattern_list=serial.WorkingTune().PatternList();
            CHECK_EQ(pattern_list[incoming==51 ? 0u : 1u],controls.DisplayedPattern());
        };
        go(PatternNavigation::NextPattern,51,79,4,true);
        go(PatternNavigation::NextPattern,51,79,5,false);
        CHECK(!controls.NavigatePattern(PatternNavigation::NextPattern,6));
        go(PatternNavigation::PreviousPattern,79,51,7,false);
        Same(*editor.Draft(),edited);
        CHECK_EQ(serial.WorkingTune().Order(),(std::vector<uint32_t>{51,79,51}));
        BttTuneSettings settings;
        Require(serial.WorkingTune().Settings(settings)==btt::Result::Ok);
        CHECK_EQ(settings.identity,tune.identity);
        const auto completed_request=serial.PatternTarget().Request().request;
        controls.Tick(3000);
        CHECK_EQ(serial.PatternTarget().Request().request,completed_request);
        Require(serial.Start());
        device.Transport(PatternRequest::Start);
        device.Audio(1);
        CHECK_EQ(device.control.Snapshot().position.pattern_row,0u);
        CHECK_EQ(device.targets.active_pattern,51u);
    }

    static void StoppedTargetAgainstLegacyDevice() {
        BringUpSerial serial(nullptr, MakeSerialTransport(), {}, true);
        auto& host = serial.bulk_->BinaryHost();
        Usb::Device device({1});
        device.Connect();
        Usb::Control hello, reply, probe, confirmed, unused;
        Require(host.Start(1, hello));
        Require(device.Receive(hello.View(), reply));
        Require(host.Receive(reply.View(), probe));
        Require(device.Receive(probe.View(), confirmed));
        Require(host.Receive(confirmed.View(), unused));
        Require(serial.bulk_->BinaryLink().Attach());

        auto& target = serial.pattern_target_;
        Require(target.BindBinary("01000000000000000000000000000000"));
        TargetContext context;
        context.context = context.pattern = context.next = 1;
        Require(target.AcceptState(context));
        serial.binary_pattern_context_ = {1, 1, 0};
        const auto active = target.Activation();
        Require(bool(active));
        Require(serial.StartPatternTarget(*active, 2, 0, Pattern(32), 1, true));
        CHECK(serial.ContextEditorHeld());
        Require(serial.ServiceBinaryPublication(1));
        const auto frame = serial.bulk_->BinaryPacket().frame;
        Begin begin;
        Require(ReadBegin(frame, begin));
        CHECK(begin.ActivatesStopped());
        CHECK_EQ(begin.target_pattern, 2u);
        CHECK_EQ(begin.entry, 0u);
        Require(device.AdmitPattern(frame) == Usb::Result::Accepted);
        auto& packet = serial.bulk_->BinaryPacket();
        WriteStatus(packet, frame.request, begin.identity, Usb::Result::Stale, PublicationStatus::Dimensions);
        Require(device.StampPattern(packet.frame));
        serial.OnBinaryFrame(packet.frame);
        CHECK_EQ(target.Request().phase, TargetPhase::Rejected);
        CHECK(target.Matches(*active));
        CHECK(!serial.ContextEditorHeld());
    }

    static void Run() {
        BringUpSerial serial(nullptr, MakeSerialTransport(), {}, true);
        auto& host = serial.bulk_->BinaryHost();
        Usb::Device device({1});
        device.Connect();
        Usb::Control hello, reply, probe, confirmed, unused;
        Require(host.Start(1, hello));
        Require(device.Receive(hello.View(), reply));
        Require(host.Receive(reply.View(), probe));
        Require(device.Receive(probe.View(), confirmed));
        Require(host.Receive(confirmed.View(), unused));
        auto& transfer = serial.bulk_->BinaryLink();
        Require(transfer.Attach());
        const auto refuse = [&](Usb::RequestId first, Usb::RequestId last, uint64_t epoch) {
            uint8_t body[4];
            for (unsigned i = 0; i < 4; ++i) body[i] = uint8_t(last >> (8 * i));
            serial.OnBinaryFrame({Usb::Message::ApplicationBusy, 0, first, epoch, {body, 4}});
        };
        const auto pending = [&](Usb::RequestId id) {
            const auto requests = host.PendingRequests();
            return std::find(requests.begin(), requests.end(), id) != requests.end();
        };

        // This request has its own completion path and falls outside the refusal.
        const auto submitted = host.IssueInstrument();
        serial.binary_visit_request_ = submitted;
        const auto rejected_query = host.IssuePattern();
        const uint8_t path[] = {'T'};
        Bulk::Descriptor descriptor;
        descriptor.path = {path, sizeof(path)};
        DownloadEndpoint endpoint;
        Require(transfer.Open({7}, Bulk::Direction::Download, descriptor, endpoint, 1));
        const auto download = transfer.Handle();
        const auto request = host.IssuePattern();
        Require(request != 0);

        DevicePatternSnapshot baseline{};
        baseline.version = 2;
        baseline.pattern = Pattern(32);
        baseline.tempo_hundredths = kDefaultTempo;
        auto draft = baseline.pattern;
        draft.cells[0][0].note = 60;
        Require(serial.publication_.Begin(8, baseline, draft, 1));
        serial.publication_.BinaryCommitQueued();
        serial.binary_publication_request_ = request;
        serial.binary_publication_kind_ = Kind::Publication;
        serial.binary_publication_open_ = serial.binary_publication_commit_ = true;
        const auto epoch = host.ReadyEpoch();
        refuse(rejected_query, request, epoch + 1);
        refuse(request + 1, request + 1, epoch);
        CHECK(pending(request));
        CHECK(pending(rejected_query));
        CHECK(serial.publication_.Blocking());

        refuse(rejected_query, request, epoch);
        CHECK(!pending(rejected_query));
        CHECK(!pending(request));
        CHECK(pending(download));
        CHECK(transfer.Transfer().Active());
        CHECK_EQ(transfer.Handle(), download);
        CHECK(pending(submitted));
        CHECK_EQ(serial.binary_visit_request_, submitted);
        CHECK_EQ(serial.publication_.Phase(), HostPublicationPhase::Rejected);
        CHECK_EQ(serial.publication_.Frozen().cells[0][0].note, 60u);
        CHECK(!serial.binary_publication_open_);
        CHECK(!serial.binary_publication_commit_);

        auto& target = serial.pattern_target_;
        Require(target.BindBinary("01000000000000000000000000000000"));
        TargetContext context;
        context.context = context.pattern = context.next = 1;
        Require(target.AcceptState(context));
        Require(target.Begin(1, 2, 0, draft, 2));
        target.BinaryCommitQueued();
        const auto target_request = host.IssuePattern();
        serial.binary_publication_request_ = target_request;
        serial.binary_publication_kind_ = Kind::Target;
        serial.binary_publication_commit_ = true;
        refuse(target_request, target_request, epoch);
        CHECK_EQ(target.Request().phase, TargetPhase::Busy);
        CHECK(!target.Busy());
        CHECK(!pending(target_request));

        auto& preview = serial.preview_;
        preview.BinaryIdentity(1);
        preview.BinaryReadback(baseline, 1, 1, 0);
        preview.Observe(draft, 3);
        Require(preview.TryBegin(baseline, 1000));
        preview.BinaryCommitQueued();
        const auto edit = host.IssuePattern();
        serial.binary_publication_request_ = edit;
        serial.binary_publication_kind_ = Kind::Sparse;
        serial.binary_publication_commit_ = true;
        refuse(target_request, target_request, epoch);
        CHECK(pending(edit));
        refuse(edit, edit, epoch);
        CHECK_EQ(preview.Phase(), HostPreviewPhase::Rejected);
        CHECK(!pending(edit));
        CHECK(preview.NeedsStatus());
        preview.BinaryIdentity(2); // Next identity from the post-refusal Pattern state.
        draft.cells[0][0].note = 61;
        preview.Observe(draft, 1001);
        Require(preview.TryBegin(baseline, 2000));
        CHECK(pending(download));
        CHECK(pending(submitted));
    }
};

TEST_CASE(SessionRam_binary_busy_settles_multipart_requests_across_the_refusal_range) {
    BtxBusyRegression::Run();
}
TEST_CASE(SessionRam_binary_stopped_navigation_confirms_editor_before_selection) {
    BtxBusyRegression::StoppedNavigation(false);
    BtxBusyRegression::StoppedNavigation(true);
}
TEST_CASE(SessionRam_binary_host_stopped_target_refusal_preserves_active_context) {
    BtxBusyRegression::StoppedTargetAgainstLegacyDevice();
}
#endif
