#pragma once

#include "binary_pattern.h"
#include "session_ownership.h"

namespace BroTracker::BinarySession {

using BinaryUsb::Frame;
using BinaryUsb::RequestId;
using BinaryPattern::Packet;
enum class Operation : uint8_t {
    State, Restart, Release, Claim, RecoveryInfo, RecoveryApply, RecoveryStatus, CheckCurrent, CheckBoot,
    StartupMetadata, EstablishLineage
};
enum class Status : uint8_t { Rejected, Completed, Pending, Busy, OutcomeUnknown, Diverged };
enum class LineageAdmission : uint8_t { Rejected, Ephemeral, Allowed };

struct Command {
    Operation operation = Operation::State;
    uint32_t first=0, second=0, third=0;
    Bulk::Id lineage{};
};
struct Reply {
    Operation operation = Operation::State;
    Status status = Status::Rejected;
    Bulk::Bytes detail{}; // Borrows the RX input.
};

struct Checkpoint {
    BinaryPattern::Context active{};
    uint32_t sequence=0, published=0, generation=0, bytes=0, raw=0, crc=0;
    uint16_t tempo=0;
    uint8_t mute=0;
};
struct Offer {
    uint32_t context=0, stamp=0, pattern=0, ordinal=0, bytes=0, crc=0;
    std::string_view destination{}; // Borrows the RX input.
};

Bulk::Id Scope(const BinaryUsb::Host&) noexcept;
Bulk::Id Scope(const BinaryUsb::Device&) noexcept;
bool WriteCommand(const BinaryUsb::Host&, Packet&, RequestId, Command) noexcept;
bool ReadReply(const BinaryUsb::Host&, const Frame&, Operation expected, Reply&) noexcept;
bool ReadCheckpoint(const Reply&, Checkpoint&) noexcept;
bool ReadLineage(const Reply&, Bulk::Id&, bool& persisted) noexcept;
bool ReadOffer(const Reply&, Offer&) noexcept;
bool ReadIntegrity(const Reply&, uint32_t (&fields)[5]) noexcept;
bool ReadStartupMetadata(const Reply&, PatternFileResult&, SessionView&) noexcept;

// Adapter supplies the settled checks and authoritative storage operations.
// These calls run only in the foreground with outbound space already owned.
struct Storage {
    virtual bool CheckpointBacking(uint32_t crc) const noexcept=0;
    virtual bool InspectCanonical(CompleteSessionInfo&,uint32_t& stamp,unsigned& ordinal) noexcept=0;
    virtual bool BeginCanonical(uint32_t pattern,uint32_t stamp,bool ready) noexcept=0;
    virtual void CorrelateRecovery(uint64_t epoch,RequestId) noexcept=0;
    virtual Status RecoveryStatus(uint64_t epoch,RequestId) const noexcept=0;
    virtual Status Integrity(bool boot,uint32_t generation,uint32_t pattern,uint32_t& digest) noexcept=0;
protected:
    ~Storage()=default;
};

struct StateView {
    const PatternBringUpStatus& playback;
    const UsbPatternTargetState& targets;
    WorkingSession& session;
    uint32_t generation;
    bool saved, protected_context, settled;
    PatternFileResult boot_result = PatternFileResult::Missing;
    LineageAdmission lineage = LineageAdmission::Rejected;
};

bool Answer(BinaryUsb::Device&, const Frame&, Packet&, const StateView&, RestartProof&,
            RecoveryOffer&, Storage&) noexcept;

// The production download callback also uses this lease's DownloadFinished.
// The binary adapter calls it only for the verified, complete download of the
// checkpoint acquired for this reader and clears it on every new attempt.
bool CanReadCheckpoint(const StateView&, const RestartProof&, const Storage&, const Bulk::Id&) noexcept;

}
