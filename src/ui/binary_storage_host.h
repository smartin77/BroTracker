#pragma once

#include "bringup/binary_storage.h"
#include "bringup/host_pattern_publication.h"
#include "bulk/binary_btt.h"
#include "btt_working_tune.h"

namespace BroTracker {

inline bool CanApplyNamedSave(bool confirmed, uint64_t saved_lifetime, uint64_t current_lifetime) noexcept {
    return confirmed && saved_lifetime == current_lifetime;
}

inline btt::Result ComposePatternImport(BttWorkingTune& candidate, const BttWorkingSnapshot& source,
                                        uint32_t pattern, const RealtimePattern& imported,
                                        const uint32_t* slots, unsigned count) {
    const auto adopted = candidate.AdoptCandidate(source.Document().backing);
    return adopted == btt::Result::Ok ? candidate.ImportPattern(pattern, imported, slots, count) : adopted;
}

namespace BinaryStorage {

enum class MutationResult { Pending, Saved, Failed, Cancelled, Unknown };

// Host foreground state for one direct BTT operation. Finished is called from
// the endpoint callback while Link still owns the correlated transfer handle.
class NamedMutation {
public:
    bool Begin(const BinaryUsb::Host& host, BinaryBtt::Link& link, const Bulk::Id& operation,
               const Bulk::Descriptor& frozen, uint64_t document_lifetime, Bulk::Endpoint& endpoint,
               uint32_t now) {
        if (result_ == MutationResult::Unknown || (handle_ && result_ == MutationResult::Pending) ||
            !host.ReadyEpoch() || link.Handle() ||
            operation == Bulk::Id{} || frozen.object != 3 || !frozen.path.data || frozen.path.size < 6 ||
            frozen.path.data[0] != 'T' || frozen.path.data[frozen.path.size - 1]) return false;
        const std::string_view target{reinterpret_cast<const char*>(frozen.path.data + 5), size_t(frozen.path.size - 6)};
        if (!ValidBttTarget(target)) return false;
        std::string frozen_target(target);
        std::vector<uint8_t> encoded(frozen.path.data, frozen.path.data + frozen.path.size);
        auto descriptor = frozen;
        descriptor.path.data = encoded.data();
        if (!link.Open(operation, Bulk::Direction::Upload, descriptor, endpoint, now)) return false;
        encoded_ = std::move(encoded);
        target_ = std::move(frozen_target);
        revision_ = frozen.revision;
        length_ = frozen.total;
        raw_ = frozen.raw_crc;
        btt_ = frozen.btt_crc;
        base_present_ = frozen.base_present;
        base_length_ = frozen.base_length;
        base_crc_ = frozen.base_crc;
        boot_ = host.Boot();
        epoch_ = host.ReadyEpoch();
        handle_ = link.Handle();
        operation_ = operation;
        lifetime_ = document_lifetime;
        accepted_ = committing_ = cancelling_ = false;
        result_ = MutationResult::Pending;
        return true;
    }

    void Observe(const BinaryUsb::Host& host, const BinaryBtt::Link& link) noexcept {
        if (!Pending()) return;
        if (!Current(host, link)) { Lost(); return; }
        if (link.Transfer().OperationPhase() == Bulk::Phase::Retained)
            result_ = link.Transfer().PeerError() ? MutationResult::Failed : MutationResult::Unknown;
    }

    bool Commit(const BinaryUsb::Host& host, BinaryBtt::Link& link) noexcept {
        if (!Pending() || !Current(host, link) || !accepted_ || cancelling_ || !link.Commit()) return false;
        committing_ = true;
        return true;
    }

    bool Accepted(const BinaryUsb::Host& host, const BinaryBtt::Link& link, const Bulk::Descriptor& received) noexcept {
        if (!Pending() || !Current(host, link)) return false;
        Bulk::Descriptor expected;
        expected.object = 3;
        expected.revision = revision_;
        expected.total = length_;
        expected.raw_crc = raw_;
        expected.btt_crc = btt_;
        expected.base_present = base_present_;
        expected.base_length = base_length_;
        expected.base_crc = base_crc_;
        expected.path = {encoded_.data(), uint16_t(encoded_.size())};
        accepted_ = SameDirectDescriptor(expected, received);
        return accepted_;
    }

    bool Cancel(const BinaryUsb::Host& host, BinaryBtt::Link& link) noexcept {
        if (!Pending() || !Current(host, link) || committing_ || cancelling_ || !link.Cancel()) return false;
        cancelling_ = true;
        return true;
    }

    void Finished(const BinaryUsb::Host& host, const BinaryBtt::Link& link, Bulk::Outcome result) noexcept {
        if (!Pending() || !Current(host, link)) return;
        if (result == Bulk::Outcome::Ok && committing_) result_ = MutationResult::Saved;
        if (result == Bulk::Outcome::Failed)
            result_ = cancelling_ ? MutationResult::Cancelled : MutationResult::Failed;
    }

    void Lost() noexcept {
        if (Pending()) result_ = MutationResult::Unknown;
    }

    // Explicit owner reconciliation clears the fence without promoting it to Saved.
    bool AcknowledgeUnknown() noexcept {
        if (result_ != MutationResult::Unknown) return false;
        result_ = MutationResult::Failed;
        return true;
    }
    MutationResult Result() const noexcept { return result_; }
    bool MayApplyBaseline(uint64_t current_lifetime) const noexcept {
        return CanApplyNamedSave(result_ == MutationResult::Saved, lifetime_, current_lifetime);
    }
    template<class Baseline>
    bool ApplyBaseline(uint64_t current_lifetime, Baseline& baseline, std::string& destination) const {
        if (!MayApplyBaseline(current_lifetime)) return false;
        Baseline saved{true, target_, revision_, length_, raw_, btt_};
        std::string path(target_);
        baseline = std::move(saved);
        destination = std::move(path);
        return true;
    }
private:
    bool Pending() const noexcept { return handle_ && result_ == MutationResult::Pending; }
    bool Current(const BinaryUsb::Host& host, const BinaryBtt::Link& link) const noexcept {
        return host.ReadyEpoch() == epoch_ && host.Boot() == boot_ && link.Handle() == handle_ &&
            link.Transfer().Operation() == operation_;
    }
    BinaryUsb::BootId boot_{};
    Bulk::Id operation_{};
    RequestId handle_ = 0;
    uint64_t epoch_ = 0;
    uint64_t lifetime_ = 0;
    std::string target_;
    std::vector<uint8_t> encoded_;
    uint64_t revision_ = 0;
    uint32_t length_ = 0, raw_ = 0, btt_ = 0;
    uint32_t base_length_ = 0, base_crc_ = 0;
    bool base_present_ = false;
    MutationResult result_ = MutationResult::Failed;
    bool accepted_ = false, committing_ = false, cancelling_ = false;
};

enum class ImportResult { Reading, Prepared, Applying, Applied, Cancelled, Failed, Unknown };

class PatternImport {
public:
    explicit PatternImport(PatternSnapshotAssembler& staging) : reader_(staging) {}
    bool Begin(const BinaryUsb::Host&, RequestId, BinaryPattern::Context, uint32_t now,
               uint64_t lifetime, const BttWorkingSnapshot&);
    ImportResult Receive(BinaryUsb::Host&, const Frame&, uint32_t now, BinaryPattern::Context current,
                         uint64_t lifetime, const BttWorkingTune&, const uint32_t* slots, unsigned count);
    const DevicePatternSnapshot* Candidate() const noexcept {
        return result_ == ImportResult::Prepared ? reader_.VerifiedFor(context_) : nullptr;
    }
    uint32_t PublicationTempo() const noexcept { return tempo_; }
    bool Submitted(const BinaryUsb::Host&, BinaryPattern::Context current,
                   uint32_t applied_revision, uint64_t lifetime, uint64_t revision, uint32_t now) noexcept;
    RequestId BeginVerification(BinaryUsb::Host&, BinaryPattern::Reader&, uint32_t now) noexcept;
    ImportResult Confirm(BinaryUsb::Host&, BinaryPattern::Context confirmed,
                         const BinaryPattern::Reader&, uint64_t lifetime, BttWorkingTune&);
    bool Cancel(BinaryUsb::Host&) noexcept;
    RequestId ActiveRead() const noexcept { return request_; }
    void Tick(BinaryUsb::Host& host, uint32_t now) noexcept {
        if (!Connected(host) || (result_ == ImportResult::Reading && reader_.TimedOut(now)) ||
            (result_ == ImportResult::Applying && now - submitted_at_ >= kPatternPublicationTimeoutMs))
            Lost(host);
    }
    void Lost(BinaryUsb::Host&) noexcept;
    ImportResult Result() const noexcept { return result_; }
private:
    bool Connected(const BinaryUsb::Host& host) const noexcept {
        return epoch_ && host.ReadyEpoch() == epoch_ && host.Boot() == boot_;
    }
    void CloseRead(BinaryUsb::Host&) noexcept;
    BinaryPattern::Reader reader_;
    BinaryPattern::Context context_{};
    BinaryUsb::BootId boot_{};
    BttWorkingSnapshot snapshot_{};
    RequestId request_ = 0;
    RequestId verification_ = 0;
    uint64_t epoch_ = 0;
    uint32_t tempo_ = 0, applied_revision_ = 0, submitted_at_ = 0;
    uint64_t lifetime_ = 0, revision_ = 0;
    ImportResult result_ = ImportResult::Failed;
};

}
}
