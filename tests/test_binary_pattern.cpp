#include "test_framework.h"
#include "bringup/binary_pattern.h"
#include "bringup/host_pattern_target.h"
#include "bringup/variable_rate_player_adapter.h"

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

struct Fixture {
    using Player = VariableRatePatternPlayer;
    using Control = BasicPatternBringUpControl<VariableRateBringUpPlayer, VariableRateSampleBindings, true>;
    Link link;
    RealtimePattern baseline = Pattern(16), target_storage;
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
        const auto kind = begin.kind == Kind::Publication ? Prep::Publication :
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
        WriteBegin(link.packet, link.boot, id, begin);
        const auto command = link.Command();
        Require(link.device.AdmitPattern(command) == Usb::Result::Accepted);
        CHECK_EQ(Dispatch(command), expected);
        if (expected != PublicationStatus::Receiving) Finish(id, command.epoch);
        return id;
    }

    void Finish(RequestId id, uint32_t epoch) {
        Require(link.device.FinishPattern(epoch, id));
        Require(link.host.FinishPattern(id));
    }

    PublicationStatus Commit(RequestId id, uint32_t identity, uint32_t hash) {
        WriteCommit(link.packet, link.boot, id, hash);
        const auto command = link.Command();
        const auto result = Dispatch(command);
        const auto code = result == PublicationStatus::Ready ? Usb::Result::Completed : Usb::Result::Stale;
        WriteStatus(link.packet, link.boot, id, identity, code, result);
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
            const auto count = WriteBlock(link.packet, link.boot, id, pattern, first, Message::PatternBlock, hash);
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
        WriteNotice(link.packet, link.boot, {event.request, event.result, event.publication_id,
            pattern, targets.active_context, event.replacement_id, targets.committed_outgoing_edit, event.transition});
        Notice notice;
        Require(ReadNotice(link.host, link.Reply(), notice));
        CHECK_EQ(notice.phase, expected);
        return notice;
    }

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
        Require(reader.BeginRead(id, stamp, now, pending));
        WriteRead(link.packet, link.boot, id, stamp, pending);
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
            Require(readback.Next(link.packet, link.boot, stamp, working.pending_id, now));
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
        WriteQuery(link.packet, link.boot, id, target);
        const auto command = link.Command();
        Require(link.device.AdmitPattern(command) == Usb::Result::Accepted);
        Require(AnswerQuery(link.device, command, link.packet, link.boot, control.Snapshot(),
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

TEST_CASE(BinaryPatternPublishesAndReadsEveryGeometry) {
    for (const unsigned rows : {16u, 32u, 64u}) {
        Fixture f;
        const auto pattern = Pattern(rows);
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
            const auto count = WriteBlock(f.link.packet, f.link.boot, id, host_publication.Frozen(),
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
    Require(WriteSparse(f.link.packet, f.link.boot, id, edits, 0, 2, hash));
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
    Require(WriteBlock(f.link.packet, f.link.boot, id, f.baseline, 64, Message::PatternBlock, hash) == 64);
    const auto out_of_order = f.link.Command();
    CHECK_EQ(f.Dispatch(out_of_order), PublicationStatus::Cell);
    f.Finish(id, out_of_order.epoch);
    CHECK_EQ(f.control.Snapshot().working_id, 1u);
}

TEST_CASE(BinaryPatternTargetReplacementStopAndConnectionGates) {
    Fixture f;
    f.Transport(PatternRequest::Start);
    auto pattern = Pattern(16);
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
    Require(WriteBlock(f.link.packet, f.link.boot, id, pattern, 0, Message::PatternBlock, hash) == 64);
    auto command = f.link.Command();
    auto stale = command;
    ++stale.epoch;
    CHECK_EQ(f.Dispatch(stale), PublicationStatus::NotConnected);
    f.link.buffers.rx[Usb::kHeader] ^= 0x80;
    CHECK_EQ(f.Dispatch(command), PublicationStatus::NotConnected);
    f.link.buffers.rx[Usb::kHeader] ^= 0x80;
    CHECK_EQ(f.Dispatch(command), PublicationStatus::Receiving);

    const auto encoded_size = Usb::Encode(f.link.packet.frame, f.link.buffers.tx.data(), f.link.buffers.tx.size());
    Require(encoded_size > 4);
    f.link.buffers.tx[encoded_size - 2] ^= 0x80;
    Frame damaged;
    for (unsigned i = 0; i + 1 < encoded_size; ++i)
        f.link.decoder.Feed(f.link.buffers.tx[i], f.link.buffers.rx.data(), damaged);
    CHECK_EQ(f.link.decoder.Feed(0, f.link.buffers.rx.data(), damaged), Usb::Decoder::Event::Invalid);

    for (unsigned i = 1; i < Usb::Requests::kNormal; ++i) {
        const auto queued = f.link.host.IssuePattern();
        Require(queued != 0);
        WriteRead(f.link.packet, f.link.boot, queued, f.Stamp());
        Require(f.link.device.AdmitPattern(f.link.Command()) == Usb::Result::Accepted);
    }
    CHECK_EQ(f.link.host.IssuePattern(), 0u);
    Usb::Control wrong_lane, ignored;
    Require(f.link.device.StopResult(command.epoch, id, Usb::Result::Completed, wrong_lane));
    CHECK(!f.link.host.Receive(f.link.Wire(wrong_lane.View()), ignored));
    CHECK(!f.link.device.ObserveStop(command.epoch, id, Usb::Result::Completed));
    Usb::Control stop;
    Require(f.link.host.Stop(stop));
    Require(f.link.device.AdmitStop(f.link.Wire(stop.View())) == Usb::Result::Accepted);
    f.receiver.Cancel();
    f.Finish(id, command.epoch);
    f.Transport(PatternRequest::Stop);
    f.Event(PatternRequest::TargetCanceled);
    CHECK_EQ(f.control.Snapshot().pending_target_id, 0u);
    CHECK(!f.publication.Busy());

    f.Transport(PatternRequest::Start);
    auto pending = f.Full(Kind::Target, 14, pattern, 55);
    const auto old_id = f.Open(pending);
    auto pending_hash = BeginHash(pending);
    Require(WriteBlock(f.link.packet, f.link.boot, old_id, pattern, 0, Message::PatternBlock, pending_hash) == 64);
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
    WriteQuery(f.link.packet, f.link.boot, state_id, 0);
    auto query_state = f.link.Command();
    Require(f.link.device.AdmitPattern(query_state) == Usb::Result::Accepted);
    Require(AnswerQuery(f.link.device, query_state, f.link.packet, f.link.boot, f.control.Snapshot(),
                        f.targets, f.working, f.publication, f.preview));
    State initial;
    Require(ReadState(f.link.host, f.link.Reply(), initial));
    Require(ReconcileState(host_target, initial));
    f.Finish(state_id, query_state.epoch);
    f.Transport(PatternRequest::Start);
    const auto boundary = f.Boundary(16);
    f.RenderTo(boundary);
    auto next = Pattern(16);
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
    f.Audio(1);
    Require(ReconcileTarget(host_target, f.Event(PatternRequest::PreviewOutgoing)));
    CHECK_EQ(host_target.Outgoing().request, 1u);
    const auto committed = f.Event(PatternRequest::TransitionCommitted);
    CHECK_EQ(committed.pattern, 55u);
    CHECK_EQ(committed.outgoing, 1u);
    CHECK_EQ(committed.occurrence.sample_position, boundary);
    CHECK_EQ(committed.activation, old_activation + 1);
    Require(ReconcileTarget(host_target, committed));
    CHECK_EQ(host_target.Occurrence().target.pattern, 55u);
    CHECK(!host_target.Settled());
    CHECK_EQ(f.Stamp().pattern, 55u);
    f.BeginRead();
    CHECK(!f.reader.VerifiedFor(f.Stamp()));
    f.Read();
    Require(f.snapshots.Snapshot() != nullptr);
    Same(f.snapshots.Snapshot()->pattern, next);

    const auto id = f.link.host.IssuePattern();
    WriteQuery(f.link.packet, f.link.boot, id, 10);
    const auto query = f.link.Command();
    Require(f.link.device.AdmitPattern(query) == Usb::Result::Accepted);
    Require(AnswerQuery(f.link.device, query, f.link.packet, f.link.boot, f.control.Snapshot(),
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
    f.RenderTo(f.Boundary(16) + 1);
    const auto pattern = Pattern(16);
    f.Transfer(f.Full(Kind::Target, 10, pattern, 51), pattern);
    f.Audio();
    CHECK_EQ(f.Event(PatternRequest::Target).result, PatternPlayerStatus::Success);
    f.RenderTo(f.Boundary(32));
    CHECK_EQ(f.Stamp().pattern, 0u);
    f.Audio(1);
    CHECK_EQ(f.Event(PatternRequest::TransitionCommitted).pattern, 51u);
}

TEST_CASE(BinaryPatternHistoricalDoneCannotReconcileAsACommit) {
    Fixture f;
    HostPatternTarget host_target;
    f.QueryState(host_target);
    f.Transport(PatternRequest::Start);
    const auto pattern = Pattern(16);
    for (unsigned index = 0; index < 2; ++index) {
        f.Transfer(f.Full(Kind::Target, 10 + index, pattern, 51 + index), pattern);
        f.Audio();
        f.Event(PatternRequest::Target);
        f.RenderTo(f.Boundary((index + 1) * 16));
        f.Audio(1);
        f.Event(PatternRequest::TransitionCommitted);
    }
    CHECK_EQ(f.Stamp().pattern, 52u);

    // The host still has the first transition's origin. Replaying a fabricated
    // COMMITTED here would move it to the old Pattern and unsettle handoff.
    auto reply = f.Query(10);
    Notice receipt;
    Require(ReadNotice(f.link.host, reply, receipt));
    CHECK_EQ(reply.body.size, 30u);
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
    CHECK_EQ(reply.body.size, 55u);
    CHECK(!receipt.historical_done);
    CHECK_EQ(receipt.activation, 2u);
    CHECK_EQ(receipt.occurrence.sample_position, f.Boundary(32));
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
    const auto pattern = Pattern(16);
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
