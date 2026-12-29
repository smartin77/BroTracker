#pragma once

#include "binary_pattern.h"
#include "instrument_identity.h"
#include "live_instrument_visit.h"
#include "sample_waveform_protocol.h"

namespace BroTracker::BinaryInstrument {

using BinaryPattern::Packet;
using BinaryUsb::Frame;
using BinaryUsb::RequestId;

enum class Operation : uint8_t { Identity, WaveOpen, WaveNext, WaveResume, WaveRange, WaveCancel, Parameters, AuditionStart, AuditionCancel, VisitBegin, VisitKeep, VisitRestore, VisitTune, VisitReplace, Collection, Define, Relink, Replace, VisitRecover };
enum class Status : uint8_t { Ok, Busy, Stale, Unavailable, Failed };
constexpr unsigned kBlockBytes = 496, kWaveBlockPrefix = 14;

struct Command {
    Operation operation = Operation::Identity;
    uint8_t slot = 0;
    RequestId transfer = 0;
    uint32_t offset = 0;
    uint16_t count = 0;
    std::string_view path{};
};

bool WriteCommand(const BinaryUsb::Host&, Packet&, RequestId, const Command&) noexcept;
BinaryUsb::Result Admit(BinaryUsb::Device&, const Frame&, Command&) noexcept;
bool WriteIdentity(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch,
                   const InstrumentFacts&) noexcept;
bool ReadIdentity(const BinaryUsb::Host&, const Frame&, RequestId, unsigned slot,
                  InstrumentFacts&) noexcept;

struct Parameters {
    unsigned slot = 0, type = 0, midi_channel = 0;
    SampleTuning tuning{};
};

Parameters ReadParameters(const InstrumentDefinitions&, unsigned slot) noexcept;
bool WriteParameters(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch,
                     const Parameters&) noexcept;
bool ReadParameters(const BinaryUsb::Host&, const Frame&, RequestId, unsigned slot,
                    Parameters&) noexcept;

struct WaveReply {
    Status status = Status::Ok;
    RequestId transfer = 0;
    WaveformSource source{};
    WaveformFingerprint fingerprint{};
    uint32_t offset = 0;
    Bulk::Bytes pcm{};
};

bool WriteWave(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch, Operation,
               const WaveReply&) noexcept;
bool ReadWave(const BinaryUsb::Host&, const Frame&, RequestId, Operation, RequestId transfer,
              const WaveformSource& expected, uint32_t offset, unsigned limit, WaveReply&) noexcept;

// The caller resolves the current binding and supplies its existing SD and
// foreground service gates. Transfer IDs are the request IDs of WaveOpen.
class WaveTransfer {
public:
    void Open(uint64_t epoch, RequestId transfer, unsigned slot, const WaveformSource& source) noexcept;
    bool Credit(uint64_t epoch, const Command&, const WaveformSource&) noexcept;
    bool Cancel(uint64_t epoch, RequestId transfer) noexcept;
    unsigned ReadSize(uint64_t epoch, const WaveformSource&, bool playing, uint32_t elapsed) const noexcept;
    void Sent(unsigned bytes = 0) noexcept { pull_.Sent(bytes); }
    void Reset() noexcept { *this = {}; }
    const WaveformPull& Pull() const noexcept { return pull_; }
    bool SameEpoch(uint64_t epoch) const noexcept { return epoch && epoch_ == epoch; }

private:
    WaveformPull pull_{};
    uint64_t epoch_ = 0;
};

struct AuditionResult {
    Status status = Status::Ok;
    RequestId target = 0;
    uint8_t detail = 0;
};

bool WriteAuditionResult(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch,
                         Operation, const AuditionResult&) noexcept;
bool ReadAuditionResult(const BinaryUsb::Host&, const Frame&, RequestId, Operation,
                        RequestId target, AuditionResult&) noexcept;

// The audition engine still owns preparation, its streaming voice and the
// terminal result. This fence scopes cancellation to the admitted start.
class AuditionScope {
public:
    template<class Audition>
    Status Start(Audition& audition, uint64_t epoch, RequestId id, const Command& command,
                 uint32_t now) {
        if (!epoch || !id || command.operation != Operation::AuditionStart ||
            !ValidSamplePath(command.path)) return Status::Failed;
        char path[kSamplePathMaximum + 1]{};
        std::memcpy(path, command.path.data(), command.path.size());
        if (!audition.Request(id, path, now)) return Status::Failed;
        epoch_ = epoch;
        id_ = id;
        return Status::Ok;
    }

    template<class Audition>
    Status Start(BinaryUsb::Device& device, Audition& audition, uint64_t epoch, RequestId id,
                 const Command& command, uint32_t now) {
        if (!epoch || device.ReadyEpoch() != epoch || (epoch_ == epoch && id <= id_))
            return Status::Stale;
        const auto previous = epoch_ == epoch ? id_ : 0;
        const auto status = Start(audition, epoch, id, command, now);
        if (status == Status::Ok && previous) device.FinishInstrument(epoch, previous);
        return status;
    }

    template<class Audition>
    Status Cancel(BinaryUsb::Device& device, Audition& audition, uint64_t epoch, RequestId target) {
        if (device.ReadyEpoch() != epoch) return Status::Stale;
        const auto status = Cancel(audition, epoch, target);
        if (status == Status::Ok) device.FinishInstrument(epoch, target);
        return status;
    }

    template<class Audition>
    void Disconnect(Audition& audition) {
        audition.Cancel();
        *this = {};
    }

    template<class Audition>
    Status Cancel(Audition& audition, uint64_t epoch, RequestId target) {
        if (!Matches(epoch, target)) return Status::Stale;
        audition.CancelThrough(target);
        *this = {};
        return Status::Ok;
    }

    template<class Audition>
    bool TakeResult(Audition& audition, uint64_t epoch, AuditionResult& result) {
        if (!id_ || epoch != epoch_) return false;
        unsigned detail = 0;
        if (audition.TakeResult(detail) != id_) return false;
        result = {detail ? Status::Failed : Status::Ok, id_, uint8_t(detail)};
        return true;
    }

    bool Matches(uint64_t epoch, RequestId target) const noexcept {
        return target && target == id_ && epoch == epoch_;
    }

private:
    uint64_t epoch_ = 0;
    RequestId id_ = 0;
};

// A newer local start abandons the previous result. A cancel only
// abandons its target after the matching device acknowledgement.
class AuditionClient {
public:
    bool Start(BinaryUsb::Host& host, Packet& packet, RequestId id, const Command& command) noexcept;
    bool Receive(BinaryUsb::Host& host, const Frame&, RequestId id, Operation,
                 RequestId target, AuditionResult&) noexcept;
    void Disconnect() noexcept { *this = {}; }

private:
    RequestId current_ = 0;
    uint64_t epoch_ = 0;
};

struct VisitRequest {
    Operation operation = Operation::VisitBegin;
    uint32_t tune = 0, visit = 0, stable = 0;
    LiveInstrumentVisit::ProcessIdentity process{};
    uint8_t slot = 0;
    SampleTuning tuning{};
    uint8_t type = 0, midi_channel = 0;
    std::string_view path{};
};

bool WriteVisit(const BinaryUsb::Host&, Packet&, RequestId, const VisitRequest&) noexcept;
BinaryUsb::Result AdmitVisit(BinaryUsb::Device&, const Frame&, VisitRequest&) noexcept;
bool WriteVisitResult(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch,
                      const VisitRequest&, unsigned result, unsigned count = 0) noexcept;
bool ReadVisitResult(const BinaryUsb::Host&, const Frame&, RequestId, const VisitRequest&,
                     uint32_t current_tune, uint32_t current_stable, unsigned& result,
                     unsigned* count = nullptr) noexcept;

enum class MutationOutcome { Idle, Pending, Applied, Rejected, Unknown };

// A result belongs to one admitted request. An outcome can become uncertain
// even on a live link, and uncertainty never authorizes a replay.
class MutationReceipt {
public:
    bool Begin(const BinaryUsb::Host& host, RequestId id) noexcept {
        if (state_ == MutationOutcome::Pending || !host.ReadyEpoch() || !id) return false;
        id_ = id;
        epoch_ = host.ReadyEpoch();
        state_ = MutationOutcome::Pending;
        return true;
    }

    bool Receive(BinaryUsb::Host& host, const Frame& frame, const VisitRequest& frozen,
                 uint32_t tune, uint32_t stable) noexcept {
        unsigned result;
        if (state_ != MutationOutcome::Pending || epoch_ != host.ReadyEpoch() ||
            !ReadVisitResult(host, frame, id_, frozen, tune, stable, result)) return false;
        host.FinishInstrument(id_);
        state_ = result == 0 ? MutationOutcome::Applied : MutationOutcome::Rejected;
        return true;
    }

    void Lose(BinaryUsb::Host& host) noexcept {
        if (state_ != MutationOutcome::Pending) return;
        if (epoch_ == host.ReadyEpoch()) host.FinishInstrument(id_);
        state_ = MutationOutcome::Unknown;
    }

    MutationOutcome State() const noexcept { return state_; }

private:
    RequestId id_ = 0;
    uint64_t epoch_ = 0;
    MutationOutcome state_ = MutationOutcome::Idle;
};

// The owner supplies the same stopped admission gate, source preparation,
// and audio exclusion used by the existing Instrument command handler.
template<class Stream, class Player>
unsigned ApplyStopped(const VisitRequest& command, RequestId id, bool ready,
                      InstrumentDefinitions& definitions, VariableRateSampleBindings& bindings,
                      Stream& stream, Player& player) {
    const auto op = command.operation;
    const auto* existing = definitions.At(command.slot);
    if (op == Operation::Define ? command.slot != definitions.Count() :
        !existing || (op == Operation::Relink && existing->type != InstrumentType::Sample)) return 2;
    if (!ready) return 3;
    if (op < Operation::Define || op > Operation::Replace) return 2;
    stream.Publish(player);
    stream.ReleaseUnused(bindings, true);
    InstrumentDefineRequest request;
    request.request = id;
    request.expected = command.slot;
    request.type = command.type;
    const auto sources = stream.SourceCount();
    VariableRateSampleBinding prepared;
    prepared.type = InstrumentType::Sample;
    prepared.reference_note = kSampleRootDefault;
    prepared.sample_level_percent = 80;
    if (request.type == 1) {
        if (!ValidSamplePath(command.path)) return 4;
        std::memcpy(request.resource, command.path.data(), command.path.size());
        if (!ResourcePaths().CanAcquire(request.resource)) return 9;
        const auto status = stream.PreparePath(request.resource, prepared.sample);
        if (status != InstrumentAvailability::Ready)
            return status == InstrumentAvailability::PathCapacity ? 9 :
                status == InstrumentAvailability::ResourceUnavailable ? 4 : 6;
    }
    unsigned result = 2;
    switch (op) {
    case Operation::Define:
        result = CommitInstrumentDefinition(definitions, bindings, request, true,
            [&](const auto& binding) { return player.AppendInstrumentBinding(binding); },
            request.type == 1 ? &prepared : nullptr);
        break;
    case Operation::Relink:
        result = RelinkSampleDefinition(definitions, bindings, request, prepared, true,
            [&](const auto& binding) { return player.ReplaceSampleBinding(binding); });
        break;
    case Operation::Replace:
        result = ReplaceInstrumentDefinition(definitions, bindings, request, prepared, true,
            [&](const auto& binding) { return player.ReplaceInstrumentBinding(binding); });
        break;
    default: break;
    }
    if (!result) {
        stream.Publish(player);
        if (op != Operation::Define) stream.ReleaseUnused(bindings, true);
    } else if (stream.SourceCount() > sources) stream.DiscardLast(request.resource);
    return result;
}

// The production owner supplies the same readiness gate and callbacks for
// audio exclusion, rollback pins and accepting retained-Tune changes.
class VisitScope {
public:
    template<class Owner>
    unsigned Apply(const VisitRequest& command, uint32_t tune, uint32_t stable, bool ready,
                   LiveInstrumentVisit& visit, Owner& owner, bool abandoned = false) {
        if (!tune || tune != command.tune || (command.stable && command.stable != stable)) return 2;
        if (!ready) return 3;
        const auto id = command.visit;
        const auto& process = command.process;
        if (command.operation == Operation::VisitBegin) {
            if (visit.Active() && tune_ != tune) return 2;
            const bool fresh = !visit.Active() || visit.Identity() != id;
            if (!visit.Begin(id, owner.Definitions(), owner.Bindings(), process)) return 2;
            tune_ = tune;
            if (fresh) owner.VisitReady(visit);
            return 0;
        }
        if (tune_ != tune || visit.Identity() != id) return 2;
        if (command.operation == Operation::VisitRecover) {
            if (!abandoned) return 2;
            const auto result = owner.Recover(visit, id, process);
            if (!result) tune_ = 0;
            return result;
        }
        if (!visit.OwnedBy(process)) return 2;
        switch (command.operation) {
        case Operation::VisitKeep: {
            bool changed = false;
            for (unsigned slot = 0; slot < owner.Definitions().Count(); ++slot)
                changed |= visit.Edited(slot);
            if (!visit.End(id, process)) return 2;
            tune_ = 0;
            owner.VisitKept(changed);
            return 0;
        }
        case Operation::VisitRestore:
            return owner.Restore(visit, command.slot);
        case Operation::VisitTune:
            return owner.EditTuning(visit, command.slot, command.tuning);
        case Operation::VisitReplace: {
            InstrumentDefineRequest request;
            request.expected = command.slot;
            request.type = command.type;
            request.midi_channel = command.midi_channel;
            if (!command.path.empty())
                std::memcpy(request.resource, command.path.data(), command.path.size());
            return owner.Replace(visit, request);
        }
        default: return 2;
        }
    }

private:
    uint32_t tune_ = 0;
};

template<class Loader, class Owner>
unsigned ApplyRetainedVisit(VisitScope& scope, const VisitRequest& command, bool ready,
                            const Loader& loader, LiveInstrumentVisit& visit, Owner& owner,
                            bool abandoned = false) {
    if (!loader.RetainsTune() || command.operation == Operation::VisitTune) return 2;
    if (command.operation == Operation::VisitReplace) {
        const auto* original = visit.OriginalDefinitions().At(command.slot);
        if (!original || original->type != InstrumentType::Sample || command.type != 1) return 2;
    }
    return scope.Apply(command, loader.MusicalGeneration(), loader.StableId(command.slot),
                       ready && !loader.Busy(), visit, owner, abandoned);
}

enum class WaveStep { Pending, ReplyReady, Invalid };

// Called after the foreground grants an SD read. The live binding is resolved
// again for each credit. A refused TX admission can retry without advancing
// the pull cursor. The caller calls Sent only after successful TX admission.
template<class ReadPcm>
WaveStep StageWaveBlock(const BinaryUsb::Device& device, Packet& packet, RequestId request,
                        uint64_t epoch, Operation op, const WaveTransfer& wave,
                        const WaveformSource& current, bool playing, uint32_t elapsed,
                        ReadPcm&& read_pcm, unsigned& staged_bytes) {
    staged_bytes = 0;
    const auto& pull = wave.Pull();
    if (device.ReadyEpoch() != epoch || !wave.SameEpoch(epoch) || pull.pending != WaveformPull::Reply::Data ||
        op < Operation::WaveNext || op > Operation::WaveRange) return WaveStep::Invalid;
    WaveReply reply{Status::Stale, pull.id};
    if (current.token && current.token == pull.token) {
        const auto count = wave.ReadSize(epoch, current, playing, elapsed);
        if (!count) return WaveStep::Pending;
        auto* pcm = packet.data + kWaveBlockPrefix;
        const bool ok = read_pcm(current.token, pull.cursor, pcm, count);
        reply.status = ok ? Status::Ok : Status::Failed;
        if (ok) {
            reply.source = current;
            reply.offset = pull.cursor;
            reply.pcm = {pcm, uint16_t(count)};
        }
    }
    if (!WriteWave(device, packet, request, epoch, op, reply)) return WaveStep::Invalid;
    staged_bytes = reply.pcm.size;
    return WaveStep::ReplyReady;
}

// Foreground owns one outstanding credit. The platform supplies its existing
// refill/control/TX admission gate before an SD read can be attempted.
class WaveForeground {
public:
    bool Submit(uint64_t epoch, RequestId id, const Command& command, const WaveformSource& current) {
        if (pending_ || !id || !transfer_.Credit(epoch, command, current)) return false;
        epoch_ = epoch;
        pending_ = id;
        operation_ = command.operation;
        return true;
    }

    template<class ReadPcm, class Send>
    WaveStep Service(BinaryUsb::Device& device, Packet& packet, const WaveformSource& current,
                     bool foreground_ready, bool playing, uint32_t now, ReadPcm&& read, Send&& send) {
        if (!pending_) return WaveStep::Invalid;
        if (epoch_ != device.ReadyEpoch()) {
            Reset();
            return WaveStep::Invalid;
        }
        if (!foreground_ready) return WaveStep::Pending;
        unsigned bytes = 0;
        const auto result = StageWaveBlock(device, packet, pending_, epoch_, operation_, transfer_,
            current, playing, now - last_read_, [&](auto token, auto offset, auto* pcm, auto size) {
                last_read_ = now;
                return read(token, offset, pcm, size);
            }, bytes);
        if (result != WaveStep::ReplyReady || !send(packet.frame))
            return result == WaveStep::Invalid ? result : WaveStep::Pending;
        device.FinishInstrument(epoch_, pending_);
        pending_ = 0;
        if (bytes) transfer_.Sent(bytes);
        else transfer_.Reset();
        return WaveStep::ReplyReady;
    }

    bool Cancel(BinaryUsb::Device& device, uint64_t epoch, RequestId target) {
        if (epoch != device.ReadyEpoch() || !transfer_.Cancel(epoch, target)) return false;
        if (pending_) device.FinishInstrument(epoch_, pending_);
        pending_ = 0;
        return true;
    }

    void Reset() { *this = {}; }
    WaveTransfer& Transfer() noexcept { return transfer_; }

private:
    WaveTransfer transfer_;
    RequestId pending_ = 0;
    uint64_t epoch_ = 0;
    uint32_t last_read_ = 0;
    Operation operation_ = Operation::WaveNext;
};

}
