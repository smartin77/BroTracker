#include "binary_storage_host.h"

namespace BroTracker::BinaryStorage {

bool PatternImport::Begin(const BinaryUsb::Host& host, RequestId id, BinaryPattern::Context current,
                          uint32_t now, uint64_t lifetime, const BttWorkingSnapshot& source) {
    if (request_ || result_ == ImportResult::Prepared || result_ == ImportResult::Applying ||
        result_ == ImportResult::Unknown || !host.ReadyEpoch() || !source ||
        !current.activation || !current.pattern || !current.revision ||
        !reader_.BeginRead(host, id, current, now)) return false;
    boot_ = host.Boot();
    epoch_ = host.ReadyEpoch();
    context_ = current;
    request_ = id;
    lifetime_ = lifetime;
    revision_ = source.Revision();
    snapshot_ = source;
    result_ = ImportResult::Reading;
    return true;
}

void PatternImport::CloseRead(BinaryUsb::Host& host) noexcept {
    if (request_ && Connected(host)) host.FinishStorage(request_);
    request_ = 0;
}

ImportResult PatternImport::Receive(BinaryUsb::Host& host, const Frame& frame, uint32_t now,
                                    BinaryPattern::Context current, uint64_t lifetime,
                                    const BttWorkingTune& tune, const uint32_t* slots, unsigned count) {
    if (result_ != ImportResult::Reading) return result_;
    if (!Connected(host) || !(current == context_) || lifetime != lifetime_ || tune.Revision() != revision_) {
        Lost(host);
        return result_;
    }
    PatternFileResult failure;
    const auto received = ReadPatternFileFailure(host, frame, request_, failure)
        ? SnapshotAssemblyStatus::Rejected : reader_.Receive(host, frame, now);
    if (received == SnapshotAssemblyStatus::Ignored || received == SnapshotAssemblyStatus::Receiving)
        return result_;
    CloseRead(host);
    const auto* read = reader_.VerifiedFor(host, context_);
    BttWorkingTune candidate;
    if (received != SnapshotAssemblyStatus::Complete || !read ||
        ComposePatternImport(candidate, snapshot_, context_.pattern, read->pattern, slots, count) != btt::Result::Ok ||
        candidate.Snapshot(snapshot_) != btt::Result::Ok) {
        reader_.Disconnect();
        snapshot_ = {};
        return result_ = ImportResult::Failed;
    }
    tempo_ = tune.Bpm();
    return result_ = ImportResult::Prepared;
}

bool PatternImport::Submitted(const BinaryUsb::Host& host, BinaryPattern::Context current,
                              uint32_t applied_revision, uint64_t lifetime, uint64_t revision,
                              uint32_t now) noexcept {
    if (result_ != ImportResult::Prepared || !Connected(host) || !(current == context_) ||
        !applied_revision || applied_revision == context_.revision || lifetime != lifetime_ ||
        revision != revision_) return false;
    applied_revision_ = applied_revision;
    submitted_at_ = now;
    result_ = ImportResult::Applying;
    return true;
}

RequestId PatternImport::BeginVerification(BinaryUsb::Host& host, BinaryPattern::Reader& reader,
                                           uint32_t now) noexcept {
    if (result_ != ImportResult::Applying || verification_ || !Connected(host)) return 0;
    const auto id = host.IssuePattern();
    if (!id) return 0;
    if (!reader.BeginRead(host, id, {context_.activation, context_.pattern, applied_revision_}, now)) {
        host.FinishPattern(id);
        return 0;
    }
    return verification_ = id;
}

ImportResult PatternImport::Confirm(BinaryUsb::Host& host, BinaryPattern::Context confirmed,
                                    const BinaryPattern::Reader& reader, uint64_t lifetime,
                                    BttWorkingTune& tune) {
    if (result_ != ImportResult::Applying) return result_;
    const BinaryPattern::Context expected{context_.activation, context_.pattern, applied_revision_};
    if (!Connected(host) || !(confirmed == expected)) return result_;
    const auto* readback = reader.VerifiedFor(host, confirmed);
    if (!verification_ || !readback || readback->transfer_id != verification_) return result_;
    host.FinishPattern(verification_);
    verification_ = 0;
    const auto* candidate = reader_.VerifiedFor(host, context_);
    if (!candidate || lifetime != lifetime_ || tune.Revision() != revision_ ||
        readback->tempo_hundredths != tempo_ || !SamePattern(candidate->pattern, readback->pattern) ||
        tune.AdoptCandidate(snapshot_.Document().backing) != btt::Result::Ok) {
        reader_.Disconnect();
        snapshot_ = {};
        return result_ = ImportResult::Unknown;
    }
    snapshot_ = {};
    reader_.Disconnect();
    return result_ = ImportResult::Applied;
}

bool PatternImport::Cancel(BinaryUsb::Host& host) noexcept {
    if (result_ != ImportResult::Reading && result_ != ImportResult::Prepared) return false;
    CloseRead(host);
    reader_.Disconnect();
    snapshot_ = {};
    result_ = ImportResult::Cancelled;
    return true;
}

void PatternImport::Lost(BinaryUsb::Host& host) noexcept {
    if (result_ != ImportResult::Reading && result_ != ImportResult::Prepared &&
        result_ != ImportResult::Applying) return;
    CloseRead(host);
    if (verification_ && Connected(host)) host.FinishPattern(verification_);
    verification_ = 0;
    reader_.Disconnect();
    snapshot_ = {};
    result_ = result_ == ImportResult::Applying ? ImportResult::Unknown : ImportResult::Failed;
}

}
