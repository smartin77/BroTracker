#include "binary_pattern.h"
#include "host_pattern_target.h"

namespace BroTracker::BinaryPattern {
namespace {

uint64_t Get(const uint8_t* p, unsigned n = 4) noexcept {
    uint64_t value = 0;
    for (unsigned i = 0; i < n; ++i) value |= uint64_t(p[i]) << (8 * i);
    return value;
}

void Put(uint8_t* p, uint64_t value, unsigned n = 4) noexcept {
    for (unsigned i = 0; i < n; ++i) p[i] = uint8_t(value >> (8 * i));
}

Context GetContext(const uint8_t* p) noexcept {
    return {uint32_t(Get(p)), uint32_t(Get(p + 4)), uint32_t(Get(p + 8))};
}

void PutContext(uint8_t* p, Context context) noexcept {
    Put(p, context.activation);
    Put(p + 4, context.pattern);
    Put(p + 8, context.revision);
}

bool Geometry(unsigned rows, unsigned channels) noexcept {
    return rows == 32 && channels && channels <= kRealtimePatternChannelCapacity;
}

Begin GetBegin(const uint8_t* p) noexcept {
    Begin value;
    value.kind = Kind(p[0]);
    value.rows = p[1];
    value.channels = p[2];
    value.entry = p[3];
    value.identity = uint32_t(Get(p + 4));
    value.base = GetContext(p + 8);
    if (value.kind == Kind::Sparse) value.count = uint16_t(Get(p + 20, 2));
    else value.tempo = uint32_t(Get(p + 20));
    value.target_pattern = uint32_t(Get(p + 24));
    return value;
}

constexpr PatternRequest kEventPhases[]{PatternRequest::Replace, PatternRequest::Preview,
    PatternRequest::PreviewApplied, PatternRequest::PreviewSuperseded, PatternRequest::PreviewOutgoing,
    PatternRequest::Target, PatternRequest::TargetCanceled, PatternRequest::TransitionCommitted};
constexpr uint8_t kHistoricalDone = 8;
constexpr unsigned kHistoricalSize = 14;

}

uint8_t* Packet::Init(Message message, RequestId request, unsigned size) noexcept {
    frame = {message, 0, request, 0, {data, uint16_t(size)}};
    return data;
}

void WriteBegin(Packet& packet, RequestId id,
                const Begin& begin) noexcept {
    auto* p = packet.Init(Message::PatternBegin, id, 28);
    p[0] = uint8_t(begin.kind);
    p[1] = begin.rows;
    p[2] = begin.channels;
    p[3] = begin.entry;
    Put(p + 4, begin.identity);
    PutContext(p + 8, begin.base);
    Put(p + 20, begin.kind == Kind::Sparse ? begin.count : begin.tempo);
    Put(p + 24, begin.target_pattern);
}

bool ReadBegin(const Frame& frame, Begin& begin) noexcept {
    if (frame.message != Message::PatternBegin || frame.body.size != 28 || !frame.body.data) return false;
    begin = GetBegin(frame.body.data);
    return true;
}

void WriteRead(Packet& packet, RequestId id, Context context, bool pending) noexcept {
    auto* p = packet.Init(Message::PatternRead, id, 13);
    PutContext(p, context);
    p[12] = pending;
}

void WriteCommit(Packet& packet, RequestId id, uint32_t hash) noexcept {
    Put(packet.Init(Message::PatternCommit, id, 4), hash);
}

void WriteStatus(Packet& packet, RequestId id, uint32_t identity,
                 BinaryUsb::Result result, PublicationStatus reason) noexcept {
    auto* p = packet.Init(Message::PatternStatus, id, 6);
    Put(p, identity);
    p[4] = uint8_t(result);
    p[5] = uint8_t(reason);
}

bool ReadStatus(const BinaryUsb::Host& host, const Frame& frame, uint32_t identity,
                BinaryUsb::Result& result, PublicationStatus& reason) noexcept {
    if (frame.message != Message::PatternStatus || !host.MatchPattern(frame)) return false;
    const auto* p = frame.body.data;
    if (Get(p) != identity || p[4] < uint8_t(BinaryUsb::Result::Accepted) ||
        p[4] > uint8_t(BinaryUsb::Result::OutcomeUnknown) ||
        p[5] > unsigned(PublicationStatus::StaleBase)) return false;
    result = BinaryUsb::Result(p[4]);
    reason = PublicationStatus(p[5]);
    return true;
}

uint32_t BeginHash(const Begin& begin) noexcept {
    if (begin.kind == Kind::Sparse)
        return SparsePreviewHeaderHash(begin.identity, begin.base.revision, begin.count);
    if (begin.kind == Kind::Publication && begin.tempo) return SnapshotHeaderHash(begin.rows, begin.channels, begin.tempo);
    return PublicationHeaderHash(begin.rows, begin.channels);
}

unsigned WriteBlock(Packet& packet, RequestId id,
                    const RealtimePattern& pattern, unsigned first, Message message,
                    uint32_t& hash) noexcept {
    const unsigned channels = pattern.active_channels;
    const unsigned total = pattern.active_rows * channels;
    if (!Geometry(pattern.active_rows, channels) || first >= total) return 0;
    const auto count = std::min(kCellsPerBlock, total - first);
    auto* p = packet.Init(message, id, 2 + 3 * count);
    Put(p, first, 2);
    p += 2;
    for (unsigned i = first; i < first + count; ++i) {
        const auto row = i / channels, channel = i % channels;
        const auto cell = pattern.cells[row][channel];
        for (auto byte : {cell.note, cell.instrument, uint8_t(pattern.note_off_timing[row][channel])}) {
            *p++ = byte;
            hash = SnapshotHashByte(hash, byte);
        }
    }
    return count;
}

bool WriteSparse(Packet& packet, RequestId id,
                 const SparsePreviewCell* cells, unsigned first, unsigned count, uint32_t& hash) noexcept {
    if (!cells || !count || count > kCellsPerBlock || first >= kSparsePreviewCellCapacity ||
        count > kSparsePreviewCellCapacity - first) return false;
    auto* p = packet.Init(Message::PatternBlock, id, 2 + 5 * count);
    Put(p, first, 2);
    p += 2;
    for (unsigned i = 0; i < count; ++i) {
        const auto& cell = cells[i];
        for (auto byte : {cell.row, cell.channel, cell.note, cell.instrument, uint8_t(cell.timing)})
            *p++ = byte;
        hash = SparsePreviewHashCell(hash, cell);
    }
    return true;
}

void WriteNotice(Packet& packet, const Notice& notice) noexcept {
    const auto phase = std::find(std::begin(kEventPhases), std::end(kEventPhases), notice.phase);
    if (notice.historical_done || phase == std::end(kEventPhases)) {
        packet.frame = {};
        return;
    }
    auto* p = packet.Init(Message::PatternEvent, 0, 39);
    p[0] = uint8_t(phase - std::begin(kEventPhases));
    p[1] = uint8_t(notice.result);
    Put(p + 2, notice.identity);
    Put(p + 6, notice.pattern);
    Put(p + 10, notice.activation);
    Put(p + 14, notice.replacement);
    Put(p + 18, notice.outgoing);
    Put(p + 22, notice.occurrence.absolute_tick, 8);
    Put(p + 30, notice.occurrence.sample_position, 8);
    p[38] = notice.occurrence.entry_row;
}

bool ReadNotice(const BinaryUsb::Host& host, const Frame& frame, Notice& notice) noexcept {
    if ((frame.message != Message::PatternEvent && frame.message != Message::PatternReceipt) ||
        !host.MatchPattern(frame)) return false;
    const auto* p = frame.body.data;
    if (frame.body.size == kHistoricalSize) {
        if (p[0] != kHistoricalDone || p[1] != uint8_t(PatternPlayerStatus::Success) ||
            !Get(p + 2) || !Get(p + 6)) return false;
        notice = {PatternRequest::TransitionCommitted, PatternPlayerStatus::Success,
                  uint32_t(Get(p + 2)), uint32_t(Get(p + 6)), uint32_t(Get(p + 10)),
                  0, 0, {}, true};
        return true;
    }
    if (p[0] >= std::size(kEventPhases) || p[1] > unsigned(PatternPlayerStatus::StalePreparation))
        return false;
    notice = {kEventPhases[p[0]], PatternPlayerStatus(p[1]), uint32_t(Get(p + 2)),
        uint32_t(Get(p + 6)), uint32_t(Get(p + 10)), uint32_t(Get(p + 14)),
        uint32_t(Get(p + 18)), {Get(p + 22, 8), Get(p + 30, 8), p[38]}};
    return true;
}

void WriteQuery(Packet& packet, RequestId id, uint32_t target) noexcept {
    Put(packet.Init(Message::PatternQuery, id, 4), target);
}

bool AnswerQuery(const BinaryUsb::Device& device, const Frame& frame, Packet& packet, const PatternBringUpStatus& status, const UsbPatternTargetState& targets,
    const PatternPreviewReadback& working, const PatternPublication& publication,
    const PatternPublication& preview) noexcept {
    if (frame.message != Message::PatternQuery || !device.OwnsPattern(frame)) return false;
    const auto id = frame.request;
    const auto identity = uint32_t(Get(frame.body.data));
    if (identity) {
        UsbPatternTargetState::Receipt receipt;
        const auto found = targets.QueryReceipt(identity, receipt);
        if (found == UsbPatternTargetState::Query::Unknown) {
            const auto staging = targets.Staging(publication) && targets.incoming.request == identity;
            WriteStatus(packet, id, identity, staging ? BinaryUsb::Result::Accepted : BinaryUsb::Result::OutcomeUnknown,
                        staging ? PublicationStatus::Receiving : PublicationStatus::Identity);
        } else if (found == UsbPatternTargetState::Query::ReceiptOnly &&
                   receipt.phase == PatternRequest::TransitionCommitted) {
            auto* p = packet.Init(Message::PatternReceipt, id, kHistoricalSize);
            p[0] = kHistoricalDone;
            p[1] = uint8_t(receipt.result);
            Put(p + 2, identity);
            Put(p + 6, receipt.target.pattern);
            Put(p + 10, receipt.target.context);
        } else {
            const auto committed = found == UsbPatternTargetState::Query::Committed;
            WriteNotice(packet, {receipt.phase, receipt.result, identity, receipt.target.pattern,
                committed ? targets.committed_context : receipt.target.context, receipt.replacement_id,
                committed ? targets.committed_outgoing_edit : 0,
                committed ? targets.occurrence : VariableRatePatternTransition{}});
            packet.frame.message = Message::PatternReceipt;
            packet.frame.request = id;
        }
        packet.frame.epoch = frame.epoch;
        return true;
    }

    if (status.pattern_context != targets.active_context ||
        status.pending_target_id != targets.accepted.request || status.working_id != working.working_id ||
        status.pending_preview_id != working.pending_id || status.published_id != working.published_id) {
        WriteStatus(packet, id, 0, BinaryUsb::Result::Busy, PublicationStatus::Busy);
        packet.frame.epoch = frame.epoch;
        return true;
    }
    auto* p = packet.Init(Message::PatternState, id, 38);
    PutContext(p, {targets.active_context, targets.active_pattern, working.working_id});
    Put(p + 12, working.published_id);
    Put(p + 16, working.pending_id);
    Put(p + 20, targets.accepted.request);
    Put(p + 24, targets.accepted.pattern);
    Put(p + 28, publication.NextIdentity());
    Put(p + 32, preview.NextIdentity());
    p[36] = targets.accepted.entry;
    p[37] = targets.contextual_only;
    packet.frame.epoch = frame.epoch;
    return true;
}

bool ReadState(const BinaryUsb::Host& host, const Frame& frame, State& state) noexcept {
    if (frame.message != Message::PatternState || !host.MatchPattern(frame)) return false;
    const auto* p = frame.body.data;
    if ((p[36] != 0 && p[36] != 32) || p[37] > 1) return false;
    state = {GetContext(p), uint32_t(Get(p + 12)), uint32_t(Get(p + 16)), uint32_t(Get(p + 20)),
             uint32_t(Get(p + 24)), uint32_t(Get(p + 28)), uint32_t(Get(p + 32)), p[36], bool(p[37])};
    return true;
}

bool ReconcileTarget(HostPatternTarget& target, const Notice& notice) {
    TargetFeedback feedback{TargetPhase::Accepted, notice.identity, notice.activation,
                            notice.pattern, notice.replacement};
    switch (notice.phase) {
    case PatternRequest::Target:
        if (notice.result == PatternPlayerStatus::StalePreparation) feedback.phase = TargetPhase::Stale;
        else if (notice.result != PatternPlayerStatus::Success) feedback.phase = TargetPhase::Rejected;
        break;
    case PatternRequest::TargetCanceled:
        feedback.phase = notice.replacement ? TargetPhase::Replaced : TargetPhase::Canceled;
        break;
    case PatternRequest::PreviewOutgoing:
        feedback.phase = TargetPhase::Outgoing;
        break;
    case PatternRequest::TransitionCommitted:
        if (notice.historical_done) {
            feedback.phase = TargetPhase::Done;
            return notice.result == PatternPlayerStatus::Success && target.AcceptFeedback(feedback);
        }
        if (!notice.activation || notice.occurrence.entry_row || notice.result != PatternPlayerStatus::Success) return false;
        feedback.phase = TargetPhase::Committed;
        feedback.context = notice.activation - 1;
        return target.AcceptOccurrence({feedback, notice.activation, notice.occurrence.entry_row,
            notice.outgoing, notice.occurrence.absolute_tick, notice.occurrence.sample_position});
    default: return false;
    }
    return target.AcceptFeedback(feedback);
}

bool ReconcileState(HostPatternTarget& target, const State& state) {
    if (state.entry) return false;
    return target.AcceptState({state.active.activation, state.active.pattern, state.published,
        state.active.revision, state.pending_edit, state.pending_target, state.pending_pattern,
        state.entry, state.next_publication, state.contextual});
}

bool Reader::BeginRead(const BinaryUsb::Host& host, RequestId id, Context expected, uint32_t now, bool pending) noexcept {
    if (request_ || !host.ReadyEpoch() || !snapshots_.Request(id, now, 2)) return false;
    request_ = id;
    expected_ = expected;
    count_ = 0;
    verified_epoch_ = host.ReadyEpoch();
    verified_boot_ = host.Boot();
    verified_ = false;
    pending_ = pending;
    return true;
}

SnapshotAssemblyStatus Reader::Receive(const BinaryUsb::Host& host, const Frame& frame,
                                       uint32_t now) noexcept {
    using Status = SnapshotAssemblyStatus;
    if (!request_ || frame.request != request_ || !host.MatchPattern(frame)) return Status::Ignored;
    if (host.ReadyEpoch() != verified_epoch_ || host.Boot() != verified_boot_) return Status::Ignored;
    const auto* p = frame.body.data;
    SnapshotMessage value{2, SnapshotMessageKind::Error, {request_}};
    if (frame.message == Message::PatternReadBegin) {
        if (GetContext(p) == expected_ && Geometry(p[12], p[13]) && bool(p[18]) == pending_) {
            count_ = uint16_t(p[12] * p[13]);
            value = {2, SnapshotMessageKind::Begin, {request_, p[12], p[13], uint32_t(Get(p + 14)), count_}};
        }
    } else if (frame.message == Message::PatternReadBlock) {
        const unsigned start = Get(p, 2);
        for (unsigned i = 0; i < (frame.body.size - 2u) / 3; ++i) {
            const auto* cell = p + 2 + i * 3;
            value = {2, SnapshotMessageKind::Cell, {request_, start + i, cell[0], cell[1], cell[2]}};
            const auto result = snapshots_.Accept(value, now);
            if (result != Status::Receiving) {
                Cancel();
                return result;
            }
        }
        return Status::Receiving;
    } else if (frame.message == Message::PatternReadEnd) {
        value = {2, SnapshotMessageKind::End, {request_, count_, uint32_t(Get(p))}};
    } else if (frame.message != Message::PatternStatus) return Status::Ignored;

    const auto result = snapshots_.Accept(value, now);
    if (result == Status::Complete && !pending_) {
        verified_context_ = expected_;
        verified_ = true;
    }
    if (result != Status::Receiving) Cancel();
    return result;
}

PublicationStatus Receiver::Receive(const BinaryUsb::Device& device, const Frame& frame,
    Context current, PatternTransportState transport,
    const RealtimePattern& working, bool blocked, uint32_t now, Submit submit, void* owner) noexcept {
    using Status = PublicationStatus;
    if (!device.OwnsPattern(frame)) return Status::NotConnected;
    const auto* p = frame.body.data;
    if (frame.message == Message::PatternBegin) {
        if (request_ || blocked) return Status::Busy;
        const auto begin = GetBegin(p);
        if (!(begin.base == current)) return Status::StaleBase;
        if (begin.kind > Kind::Target || !begin.identity) return Status::Malformed;
        if ((begin.kind == Kind::Target) != bool(begin.target_pattern)) return Status::Malformed;
        if (begin.kind == Kind::Sparse) {
            if (begin.rows || begin.channels || begin.entry || Get(p + 22, 2))
                return Status::Malformed;
            if (!Geometry(working.active_rows, working.active_channels)) return Status::Dimensions;
        } else if (!Geometry(begin.rows, begin.channels) ||
                   begin.entry ||
                   (begin.tempo && begin.kind != Kind::Publication && !begin.ActivatesStopped())) return Status::Dimensions;
        if ((begin.kind == Kind::Target && begin.ActivatesStopped() != (transport == PatternTransportState::Stopped)) ||
            (begin.kind == Kind::Publication && transport == PatternTransportState::Playing))
            return Status::Busy;
        const auto tempo = begin.kind == Kind::Publication ? begin.tempo : 0;
        begin_ = begin;
        const auto result = begin.kind == Kind::Sparse
            ? Store().AcceptSparse({PublicationKind::Begin, {begin.identity, current.revision, begin.count}},
                                  now, working, current.revision)
            : Store().Accept({PublicationKind::Begin,
                             {begin.identity, begin.rows, begin.channels, unsigned(begin.rows * begin.channels), tempo},
                             tempo ? 2u : 1u}, now);
        if (result == Status::Receiving) {
            request_ = frame.request;
            epoch_ = frame.epoch;
        }
        return result;
    }

    if (!Owns(frame)) return Status::Identity;
    // Full/sparse edits bind the working revision. A target can coexist with
    // outgoing edits. The existing prepared-plan validation checks coherence.
    if (current.activation != begin_.base.activation || current.pattern != begin_.base.pattern ||
        ((begin_.kind != Kind::Target || begin_.ActivatesStopped()) && current.revision != begin_.base.revision)) {
        Cancel();
        return Status::StaleBase;
    }
    const bool sparse = begin_.kind == Kind::Sparse;
    const auto total = sparse ? begin_.count : unsigned(begin_.rows * begin_.channels);
    const auto id = begin_.identity;
    const auto accept = [&](PublicationKind kind, unsigned index, const uint8_t* cell) {
        if (sparse) return Store().AcceptSparse({kind, {id, index, cell[0], cell[1], cell[2], cell[3], cell[4]}},
                                                now, working, current.revision);
        return Store().Accept({kind, {id, index, cell[0], cell[1], cell[2]}}, now);
    };
    if (frame.message == Message::PatternBlock) {
        const unsigned stride = sparse ? 5 : 3;
        const unsigned first = Get(p, 2), bytes = frame.body.size - 2u, count = bytes / stride;
        if (!count || bytes % stride || count > kCellsPerBlock || first >= total || count > total - first) {
            Cancel();
            return Status::Cell;
        }
        for (unsigned i = 0; i < count; ++i) {
            const auto result = accept(PublicationKind::Cell, first + i, p + 2 + i * stride);
            if (result != Status::Receiving) {
                Cancel();
                return result;
            }
        }
        return Status::Receiving;
    }
    if (frame.message != Message::PatternCommit) return Status::Malformed;
    if (blocked || (begin_.kind == Kind::Publication && transport == PatternTransportState::Playing) ||
        (begin_.kind == Kind::Target && begin_.ActivatesStopped() != (transport == PatternTransportState::Stopped))) {
        Cancel();
        return Status::Busy;
    }
    const auto hash = uint32_t(Get(p));
    const auto result = sparse
        ? Store().AcceptSparse({PublicationKind::Commit, {id, total, hash}}, now, working, current.revision)
        : Store().Accept({PublicationKind::Commit, {id, total, hash}}, now);
    if (result != Status::Ready) {
        Cancel();
        return result;
    }
    request_ = 0;
    if (!submit || !Store().Freeze()) {
        Store().Cancel();
        return Status::Busy;
    }
    const auto admitted = submit(owner, Store(), begin_);
    if (admitted == PatternRequestStatus::Accepted) return Status::Ready;
    Store().Finish();
    return admitted == PatternRequestStatus::StalePreparation ? Status::StaleBase : Status::Busy;
}

void Receiver::Cancel() noexcept {
    if (request_) Store().Cancel();
    request_ = 0;
}

bool Receiver::Tick(uint32_t now) noexcept {
    if (!request_ || !Store().Tick(now)) return false;
    request_ = 0;
    return true;
}

PublicationStatus Readback::Open(const BinaryUsb::Device& device, const Frame& frame,
    Context current, const PatternPreviewReadback& working,
    uint32_t tempo, uint32_t now, bool blocked) noexcept {
    if (frame.message != Message::PatternRead || !device.OwnsPattern(frame)) return PublicationStatus::NotConnected;
    const bool pending = frame.body.data[12];
    if (pending && !working.pending_id) return PublicationStatus::StaleBase;
    if (!pending && working.working_id != current.revision) return PublicationStatus::StaleBase;
    if (pending) current.revision = working.pending_id;
    if (!(GetContext(frame.body.data) == current)) return PublicationStatus::StaleBase;
    const auto& source = pending ? working.pending : working.working;
    return Stage(frame.request, frame.epoch, current, source, tempo, now, blocked, pending);
}

PublicationStatus Readback::Stage(RequestId id, uint64_t epoch, Context current, const RealtimePattern& source,
                                   uint32_t tempo, uint32_t now, bool blocked, bool pending) noexcept {
    if (!id || !epoch) return PublicationStatus::NotConnected;
    if (!tempo || !Geometry(source.active_rows, source.active_channels)) return PublicationStatus::Dimensions;
    if (!storage_.StageSnapshot(source, Active() || blocked)) return PublicationStatus::SnapshotBusy;
    stamp_ = current;
    epoch_ = epoch;
    request_ = id;
    tempo_ = tempo;
    started_ = now;
    first_ = 0;
    header_ = false;
    pending_ = pending;
    hash_ = SnapshotHeaderHash(source.active_rows, source.active_channels, tempo);
    return PublicationStatus::Receiving;
}

bool Readback::Next(Packet& packet, const BinaryUsb::Device& device, Context current,
                    uint32_t pending_revision, uint32_t now) noexcept {
    if (!Active()) return false;
    if (device.ReadyEpoch() != epoch_) {
        Cancel();
        return false;
    }
    const auto& source = storage_.SnapshotSource();
    if (pending_) current.revision = pending_revision;
    if (!(current == stamp_) || now - started_ >= kPatternSnapshotTimeoutMs) {
        WriteStatus(packet, request_, 0, BinaryUsb::Result::Stale,
                    current == stamp_ ? PublicationStatus::Timeout : PublicationStatus::StaleBase);
        Cancel();
    } else if (!header_) {
        auto* p = packet.Init(Message::PatternReadBegin, request_, 19);
        PutContext(p, stamp_);
        p[12] = source.active_rows;
        p[13] = source.active_channels;
        Put(p + 14, tempo_);
        p[18] = pending_;
        header_ = true;
    } else if (first_ < unsigned(source.active_rows * source.active_channels)) {
        first_ += WriteBlock(packet, request_, source, first_, Message::PatternReadBlock, hash_);
    } else {
        Put(packet.Init(Message::PatternReadEnd, request_, 4), hash_);
        Cancel();
    }
    packet.frame.epoch = epoch_;
    return true;
}

}
