#pragma once
// Isolated foreground resource admission. No production publication or SD calls.
#include "foundation.h"
#include "arena.h"
#include "bringup/resource_path.h"

namespace btt::prototype {
struct SourceToken {
    uint32_t generation=0;
    unsigned slot=0;
    bool operator==(SourceToken b) const noexcept {return generation==b.generation && slot==b.slot;}
};
enum class SourceStatus:uint8_t { NotRequired, NotPrepared, Pending, Ready, Missing, Capacity, PathCapacity, Unsupported, Io, Released,
    Quarantined, Stale, GenerationExhausted, StorageUnavailable };
class SourceService;
class SourceLease {
    SourceService* service_=nullptr;
    SourceToken token_{};
public:
    SourceLease() noexcept = default;
    SourceLease(const SourceLease&)=delete;
    SourceLease& operator=(const SourceLease&)=delete;
    SourceLease(SourceLease&& p) noexcept {swap(p);}
    SourceLease& operator=(SourceLease&& p) noexcept {if(this!=&p){Reset();swap(p);}return *this;}
    ~SourceLease(){Reset();}
    void swap(SourceLease& p) noexcept {std::swap(service_,p.service_);std::swap(token_,p.token_);}
    void Reset() noexcept;
    bool Clone(SourceLease& candidate) const noexcept;
    SourceToken token() const noexcept {return token_;}
    explicit operator bool() const noexcept {return service_!=nullptr;}
    // Service must already own one successful reservation. No ownership on failure.
    static SourceLease Adopt(SourceService& service,SourceToken token) noexcept {
        SourceLease p;p.service_=&service;p.token_=token;return p;
    }
};
class SourceService {
public:
    virtual ~SourceService() = default;
    // Compatibility includes asset identity/format, never Root/Fine Tune. The
    // service pins immutable PCM/source metadata and independently owns its path.
    // It must not reclaim any active, rollback, voice or candidate pin.
    virtual SourceStatus Acquire(const char* path,SourceLease& candidate) noexcept = 0;
    // A request identity scopes asynchronous work/cancellation, never lease refs.
    // Services that complete synchronously need not implement these hooks.
    virtual SourceStatus AcquireFor(const void*,const char* path,SourceLease& candidate) noexcept {return Acquire(path,candidate);}
    virtual SourceStatus CancelFor(const void*) noexcept {return SourceStatus::Released;}
    virtual bool Retain(SourceToken) noexcept = 0;
    virtual void Release(SourceToken) noexcept = 0;
};
inline void SourceLease::Reset() noexcept {if(service_)service_->Release(token_);service_=nullptr;token_={};}
inline bool SourceLease::Clone(SourceLease& candidate) const noexcept {
    if(!service_ || !service_->Retain(token_))return false;
    candidate=Adopt(*service_,token_);return true;
}

enum class PathStatus:uint8_t { Absent, Valid, Invalid, TooLong, UnavailableBase, UnsupportedEncoding, Owned, Capacity };
enum class SettingStatus:uint8_t { Supported, UnsupportedType, UnsupportedValue, UnsupportedEncoding, Inappropriate };
enum class Admission { Empty, Scanned, Progress, Ready, Blocked, Io, Cancelled };
struct Definition {
    SavedInstrument saved;
    BroTracker::ResourcePathRef path;
    SourceLease source;
    uint16_t effective_root=0,effective_fine=0,effective_midi=0;
    PathStatus path_status=PathStatus::Absent;
    SettingStatus settings=SettingStatus::Supported;
    SourceStatus source_status=SourceStatus::NotRequired;
    bool required=false;
};
struct AdmissionScratch {char path[BroTracker::kSamplePathMaximum+1]{};};
struct InitialRequirements {
    uint32_t pattern_id=0;
    std::array<uint32_t,8> incoming_instruments{}; // Explicit carry-in; zero is unknown/unbound.
};
class StoppedExchange;
class Candidate {
    friend class StoppedExchange;
    ReaderOwner backing_;
    const void* detached_identity_=nullptr;
    uint32_t detached_length_=0;
    std::array<Definition,99> definitions_{};
    uint32_t initial_pattern_=0;
    unsigned count_=0,cursor_=0;
    Admission state_=Admission::Empty;
    SourceService* pending_service_=nullptr;
    SourceStatus cleanup_=SourceStatus::Released;
    bool linked_=false,unresolved_=false;
    void ReleaseRuntime() noexcept;
    Admission Block(Admission result) noexcept;
    Result Path(Definition&,AdmissionScratch&) noexcept;
public:
    Candidate() noexcept = default;
    Candidate(const Candidate&)=delete;
    Candidate& operator=(const Candidate&)=delete;
    ~Candidate(){ReleaseRuntime();}
    bool CanDestroy() const noexcept {return !linked_ && !pending_service_ && !detached_identity_;}
    SourceStatus cleanup_status() const noexcept {return cleanup_;}
    // Caller supplies arena-owned scratch/Pattern. No complete Document copy.
    Result Begin(const Document&,InitialRequirements,Workspace&,Pattern&,AdmissionScratch&) noexcept;
    // At most one path or source acquisition/poll. Pending keeps this definition
    // and all earlier leases. Only the service's foreground driver advances I/O.
    Admission Step(SourceService&,AdmissionScratch&) noexcept;
    // Busy while owned cleanup is pending, Io while quarantined. Continue the
    // service driver and retry; CanDestroy remains false until acknowledged.
    Code Cancel() noexcept;
    Code Discard() noexcept;
    unsigned count() const noexcept {return count_;}
    uint32_t initial_pattern() const noexcept {return initial_pattern_;}
    const Definition* At(unsigned i) const noexcept {return i<count_?&definitions_[i]:nullptr;}
    const Definition* Find(uint32_t id) const noexcept;
    const ReaderOwner& backing() const noexcept {return backing_;}
    // Only the stopped coordinator's gated registry transaction may suspend a
    // completed admission. Sample/source leases, paths and definition metadata
    // stay owned. No admission/path reads are permitted until the same immutable
    // Reader identity has been rebound; this is deliberately not Discard().
    bool CanDetachBacking(const void* identity)const noexcept {
        return !linked_ && !pending_service_ && !detached_identity_ && backing_ &&
            backing_->identity()==identity && state_!=Admission::Scanned && state_!=Admission::Progress;
    }
    bool DetachBacking(const void* identity) noexcept {
        if(!CanDetachBacking(identity))return false;
        detached_identity_=identity;detached_length_=backing_->size();backing_.reset();return true;
    }
    bool CanRebindBacking(const ReaderOwner& backing)const noexcept {
        return detached_identity_ && backing && backing->identity()==detached_identity_ && backing->size()==detached_length_;
    }
    bool RebindBacking(const ReaderOwner& backing) noexcept {
        if(!CanRebindBacking(backing))return false;
        backing_=backing;detached_identity_=nullptr;detached_length_=0;return true;
    }
    bool RelinquishBacking() noexcept {
        if(linked_ || pending_service_ || detached_identity_ || state_!=Admission::Ready)return false;
        backing_.reset();return true; // Admission/project completed; runtime leases stay owned.
    }
    Admission state() const noexcept {return state_;}
    bool initial_resources_ready() const noexcept {return state_==Admission::Ready;}
    bool unresolved_requirements() const noexcept {return unresolved_;}
};
// Simulates ownership handoff only. `stopped` is a test precondition, not a
// device acknowledgement. Neither player binding nor production API is touched.
class StoppedExchange {
    Candidate* current_=nullptr;
    Candidate* previous_=nullptr;
public:
    Code Commit(Candidate&,bool stopped) noexcept;
    Code Rollback(bool stopped) noexcept;
    Code ReleasePrevious(bool stopped) noexcept;
    Code Detach(bool stopped) noexcept;
    const Candidate* current() const noexcept {return current_;}
    const Candidate* previous() const noexcept {return previous_;}
};
}
