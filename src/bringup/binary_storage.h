#pragma once

#include "binary_pattern.h"
#include "btt_commit_protocol.h"
#include "storage_ready_wait.h"
#include "wav_directory.h"

namespace BroTracker::BinaryStorage {

using BinaryPattern::Packet;
using BinaryUsb::Frame;
using BinaryUsb::RequestId;

enum class Operation : uint8_t {
    PatternList, TuneList, SampleList, SampleBrowse, SdStatus, WaitReady, InspectTune, BindTune, TuneOutcome,
    LoadTune, CancelLoad, ReadPatternFile, CancelPatternRead
};
enum class Status : uint8_t { Ok, Busy, Missing, Io, NotDirectory, InvalidPath, Unavailable, Timeout };
enum class LoadStatus : uint8_t { Complete, Rejected, Failed, Cancelled, OutcomeUnknown };
struct Query {
    Operation operation = Operation::PatternList;
    uint32_t offset = 0;
    bool fallback = false;
    bool sample_metadata = false;
    std::string_view directory{};
    BttCommitFacts named{};
};

struct Page {
    Status status = Status::Ok;
    uint32_t next = 0;
    uint8_t scanned = 0, fallback = 0;
    bool done = false;
    std::string_view directory{};
};
struct Entry {
    std::string_view name{};
    bool directory = false;
    WavFileFacts facts{};
};

// The storage owner supplies the same stopped admission gate and scratch
// used for a standalone Pattern read. Import into the Tune stays host-owned.
template<class Files, class Backend>
PatternFileResult OpenPatternFile(const Query& query, RequestId id, uint64_t epoch, bool ready, uint32_t now,
                                  BinaryPattern::Context current, Files& files, Backend& backend,
                                  RealtimePattern& scratch, BinaryPattern::Readback& readback) noexcept {
    if (query.operation != Operation::ReadPatternFile || !id || !epoch || !ValidPatternTarget(query.directory))
        return PatternFileResult::Invalid;
    if (!ready || readback.Active()) return PatternFileResult::Busy;
    uint32_t tempo = 0;
    const auto result = files.LoadRelative(backend, query.directory, scratch, tempo);
    if (result != PatternFileResult::Ok) return result;
    const auto staged = readback.Stage(id, epoch, current, scratch, tempo, now, false);
    return staged == PublicationStatus::Receiving ? PatternFileResult::Ok :
        staged == PublicationStatus::Dimensions ? PatternFileResult::Invalid : PatternFileResult::Busy;
}

bool WritePatternFileFailure(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch,
                             PatternFileResult) noexcept;
bool ReadPatternFileFailure(const BinaryUsb::Host&, const Frame&, RequestId,
                            PatternFileResult&) noexcept;

bool WriteQuery(const BinaryUsb::Host&, Packet&, RequestId, const Query&) noexcept;
BinaryUsb::Result Admit(BinaryUsb::Device&, const Frame&, Query&) noexcept;
bool WritePage(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch, Operation,
               const Page&, unsigned index, bool first, bool last) noexcept;
bool Append(Packet&, const Entry&) noexcept;
using SendFrame = bool (*)(void*, const Frame&);
enum class SendResult { Pending, Complete, Invalid };
struct PageCursor {
    uint8_t index = 0;
    bool started = false, complete = false;
    SendResult Step(BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch, Operation, Page,
                    const PatternDirectoryPage*, const WavBrowsePage*, SendFrame, void*) noexcept;
};

class PageReader {
public:
    bool Open(const BinaryUsb::Host&, const Frame&, RequestId, Operation) noexcept;
    bool Next(Entry&) noexcept;
    Page page{};
    uint8_t index = 0;
    bool first = false, last = false;
private:
    Bulk::Bytes records_{};
};

// The host supplies its existing staging page and publishes it only on Complete.
enum class ReceiveResult { Ignored, Pending, Complete, Failed };
class BrowseReceiver {
public:
    void Begin(const BinaryUsb::Host& host, RequestId id) noexcept {
        request_ = id;
        epoch_ = host.ReadyEpoch();
        started_ = false;
    }
    ReceiveResult Receive(BinaryUsb::Host&, const Frame&, WavBrowsePage&, Status&) noexcept;
private:
    RequestId request_ = 0;
    uint64_t epoch_ = 0;
    bool started_ = false;
};

class ListReceiver {
public:
    void Begin(const BinaryUsb::Host& host, RequestId id, Operation operation) noexcept {
        request_ = id;
        epoch_ = host.ReadyEpoch();
        operation_ = operation;
        started_ = false;
    }
    ReceiveResult Receive(BinaryUsb::Host&, const Frame&, PatternDirectoryPage&, Status&) noexcept;
private:
    RequestId request_ = 0;
    uint64_t epoch_ = 0;
    Operation operation_ = Operation::PatternList;
    bool started_ = false;
};

// Shares the production rendezvous timer and consumes foreground readiness facts.
class Readiness {
public:
    explicit Readiness(StorageReadyWait& wait) noexcept : wait_(wait) {}
    bool Begin(Operation, RequestId, uint64_t epoch, uint32_t now) noexcept;
    SendResult Step(BinaryUsb::Device&, Packet&, uint32_t now, bool available, bool ready,
                    SendFrame, void*) noexcept;
private:
    StorageReadyWait& wait_;
    RequestId id_ = 0;
    uint64_t epoch_ = 0;
    Operation operation_ = Operation::SdStatus;
    Status status_ = Status::Busy;
    bool decided_ = false, waiting_ = false;
};

bool WriteInspection(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch,
                     const BttTargetFacts&) noexcept;
bool ReadInspection(const BinaryUsb::Host&, const Frame&, RequestId, BttTargetFacts&) noexcept;
bool WriteNamedReply(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch, Operation,
                     const BttCommitFacts&) noexcept;
bool ReadNamedReply(const BinaryUsb::Host&, const Frame&, RequestId, Operation,
                    const Bulk::Id&, BttCommitFacts&) noexcept;
bool WriteLoadReply(const BinaryUsb::Device&, Packet&, RequestId, uint64_t epoch, Operation,
                    LoadStatus, RequestId target, uint32_t generation, uint32_t pattern) noexcept;
bool ReadLoadReply(const BinaryUsb::Host&, const Frame&, RequestId, Operation, LoadStatus&,
                   RequestId& target, uint32_t& generation, uint32_t& pattern) noexcept;
LoadStatus CancelPatternRead(BinaryUsb::Device&, const Query&, uint64_t read_epoch,
                             BinaryPattern::Readback&) noexcept;

template<class Loader>
class TuneLoad {
public:
    explicit TuneLoad(Loader& loader) noexcept : loader_(loader) {}
    bool Begin(const Query& query, RequestId id, uint64_t epoch, bool ready) noexcept {
        if (id_ || !id || !epoch || query.operation != Operation::LoadTune ||
            !ValidBttTarget(query.directory)) return false;
        char path[kSamplePathMaximum + 1]{};
        std::memcpy(path, query.directory.data(), query.directory.size());
        id_ = id;
        epoch_ = epoch;
        admitted_ = loader_.Begin(path, 0, ready, {uint32_t(epoch >> 32), uint32_t(epoch)});
        cancelled_ = false;
        return true;
    }
    LoadStatus Cancel(const Query& query, uint64_t epoch) noexcept {
        if (query.operation != Operation::CancelLoad || !admitted_ || epoch != epoch_ ||
            !id_ || query.offset != id_) return LoadStatus::OutcomeUnknown;
        using Phase = decltype(loader_.phase());
        const auto phase = loader_.phase();
        if (phase == Phase::Complete || phase == Phase::Failed || !loader_.Cancel())
            return LoadStatus::Rejected;
        cancelled_ = true;
        return LoadStatus::Complete;
    }
    SendResult Step(BinaryUsb::Device& device, Packet& packet, SendFrame send, void* context) noexcept {
        if (!id_ || !send) return SendResult::Invalid;
        using Phase = decltype(loader_.phase());
        const auto phase = loader_.phase();
        if (admitted_ && phase != Phase::Complete && phase != Phase::Failed) return SendResult::Pending;
        if (device.ReadyEpoch() != epoch_) {
            id_ = 0;
            return SendResult::Invalid;
        }
        const auto status = !admitted_ ? LoadStatus::Rejected : phase == Phase::Complete ? LoadStatus::Complete :
            cancelled_ ? LoadStatus::Cancelled : LoadStatus::Failed;
        const bool complete = status == LoadStatus::Complete;
        if (!WriteLoadReply(device, packet, id_, epoch_, Operation::LoadTune, status, id_,
                            complete ? loader_.MusicalGeneration() : 0,
                            complete ? loader_.AcceptedPattern() : 0))
            return SendResult::Invalid;
        if (!send(context, packet.frame)) return SendResult::Pending;
        const bool finished = device.FinishStorage(epoch_, id_);
        id_ = 0;
        return finished ? SendResult::Complete : SendResult::Invalid;
    }
private:
    Loader& loader_;
    RequestId id_ = 0;
    uint64_t epoch_ = 0;
    bool admitted_ = false, cancelled_ = false;
};

template<class Loader>
BttCommitFacts BindTune(Loader& loader, const Query& query, const Bulk::Id& operation,
                       const Bulk::Descriptor& descriptor, bool verified, bool ready) noexcept {
    if (query.operation != Operation::BindTune || !ValidBttTarget(query.directory)) return {};
    char path[kSamplePathMaximum + 1]{};
    std::memcpy(path, query.directory.data(), query.directory.size());
    return loader.BindNamed(query.named, path, operation, descriptor, verified, ready);
}

template<class Loader>
BttCommitFacts TuneOutcome(const Loader& loader, const Bulk::Id& operation) noexcept {
    const auto& facts = loader.NamedFacts();
    if (facts.id && facts.operation == operation) return facts;
    BttCommitFacts unknown;
    unknown.operation = operation;
    unknown.state = BttCommitState::Unconfirmed;
    return unknown;
}

template<class Loader>
class Inspection {
public:
    explicit Inspection(Loader& loader) noexcept : loader_(loader) {}
    bool Begin(const Query& query, RequestId id, uint64_t epoch, bool ready) noexcept {
        if (id_ || !id || !epoch || query.operation != Operation::InspectTune ||
            !ValidBttTarget(query.directory)) return false;
        char path[kSamplePathMaximum + 1]{};
        std::memcpy(path, query.directory.data(), query.directory.size());
        id_ = id;
        epoch_ = epoch;
        status_ = loader_.InspectTarget(id, path, ready);
        return true;
    }
    SendResult Step(BinaryUsb::Device& device, Packet& packet, SendFrame send, void* context) noexcept {
        if (!id_ || !send) return SendResult::Invalid;
        const bool pending = status_ == BttTargetStatus::Pending;
        if (pending && !loader_.TargetReplyReady()) return SendResult::Pending;
        const auto facts = pending ? loader_.TargetFacts() : BttTargetFacts{id_, status_};
        if (device.ReadyEpoch() != epoch_ || facts.id != id_ ||
            !WriteInspection(device, packet, id_, epoch_, facts)) {
            if (pending && facts.id == id_) loader_.ConsumeTargetReply();
            id_ = 0;
            return SendResult::Invalid;
        }
        if (!send(context, packet.frame)) return SendResult::Pending;
        if (pending) loader_.ConsumeTargetReply();
        const bool finished = device.FinishStorage(epoch_, id_);
        id_ = 0;
        return finished ? SendResult::Complete : SendResult::Invalid;
    }
private:
    Loader& loader_;
    RequestId id_ = 0;
    uint64_t epoch_ = 0;
    BttTargetStatus status_ = BttTargetStatus::Idle;
};

inline Status BrowseStatus(WavDirectoryResult result) noexcept {
    switch (result) {
    case WavDirectoryResult::Ok: return Status::Ok;
    case WavDirectoryResult::Missing: return Status::Missing;
    case WavDirectoryResult::ReadError: return Status::Io;
    case WavDirectoryResult::NotDirectory: return Status::NotDirectory;
    case WavDirectoryResult::Busy: return Status::Busy;
    case WavDirectoryResult::InvalidPath: return Status::InvalidPath;
    }
    return Status::Io;
}

// Cooperatively steps the existing SD job. Its completed page stays pinned until
// the last fragment enters TX, and the caller retains its production readiness gate.
template<class Job>
class CooperativeBrowse {
public:
    explicit CooperativeBrowse(Job& job) noexcept : job_(job) {}
    bool Begin(const Query& query, RequestId id, uint64_t epoch, bool ready) noexcept {
        if (id_ || !id || !epoch || job_.Busy() || job_.Done() ||
            query.operation != Operation::SampleBrowse || !ValidWavDirectory(query.directory) ||
            query.offset % 32 || (query.fallback && query.offset)) return false;
        WavOpenRequest request;
        request.version = query.sample_metadata ? 8 : 9;
        request.request = id;
        request.offset = query.offset;
        request.fallback = query.fallback;
        std::memcpy(request.directory, query.directory.data(), query.directory.size());
        running_ = ready && job_.Begin(request);
        id_ = id;
        epoch_ = epoch;
        cursor_ = {};
        return true;
    }
    SendResult Step(BinaryUsb::Device& device, Packet& packet, SendFrame send, void* context) noexcept {
        if (!id_) return SendResult::Invalid;
        if (device.ReadyEpoch() != epoch_) {
            if (running_ && job_.Busy()) job_.Step();
            if (running_ && job_.Busy()) return SendResult::Pending;
            if (running_ && job_.Done()) job_.Consumed();
            id_ = 0;
            return SendResult::Invalid;
        }
        if (running_ && job_.Busy()) {
            job_.Step();
            return SendResult::Pending;
        }
        const auto status = running_ ? BrowseStatus(job_.Result()) : Status::Busy;
        const auto* page = status == Status::Ok ? &job_.Page() : nullptr;
        const auto result = cursor_.Step(device, packet, id_, epoch_, Operation::SampleBrowse,
                                         {status}, nullptr, page, send, context);
        if (result != SendResult::Pending) {
            if (running_) job_.Consumed();
            id_ = 0;
        }
        return result;
    }
private:
    Job& job_;
    PageCursor cursor_{};
    RequestId id_ = 0;
    uint64_t epoch_ = 0;
    bool running_ = false;
};

// The caller retains its existing foreground admission and storage lease policy.
template<class Backend>
Status ReadList(Backend& backend, const Query& query, PatternDirectoryPage& page) noexcept {
    const auto result = query.operation == Operation::SampleList
        ? ReadWavDirectoryPage(backend, query.offset, page)
        : ReadPatternDirectoryPage(backend, query.offset, page, query.operation == Operation::TuneList);
    return result == PatternFileResult::Ok ? Status::Ok :
        result == PatternFileResult::Busy ? Status::Busy : Status::Io;
}

template<class Backend>
Status ReadBrowse(Backend& backend, const Query& query, RequestId id, WavBrowsePage& page) noexcept {
    WavOpenRequest request;
    request.version = query.sample_metadata ? 4 : 9;
    request.request = id;
    request.offset = query.offset;
    request.fallback = query.fallback;
    if (!ValidWavDirectory(query.directory)) return Status::InvalidPath;
    std::memcpy(request.directory, query.directory.data(), query.directory.size());
    return BrowseStatus(ReadWavBrowsePage(backend, request, page));
}

}
