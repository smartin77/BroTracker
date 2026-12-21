#pragma once
#include "foundation.h"
#include "arena.h"
#include <algorithm>
#include <cstdio>
#include <limits>
#include <cstring>
#include "bringup/btt_work_paths.h"

#ifndef BTT_BACKING_DIRECTORY
#define BTT_BACKING_DIRECTORY "/BroTracker/.btt-prototype"
#endif
// Per-build namespace, not a mutable/borrowed runtime path. Diagnostic builds
// select a fresh private child directory; all default users retain their paths.
static_assert(sizeof(BTT_BACKING_DIRECTORY)<=64,"Backing directory exceeds bounded slot path");

namespace btt::prototype {
// All file mutations in the private namespace MUST go through this registry.
// Files are exclusive-created, write-once, then sealed. No pathname imports,
// overwrite opens or automatic source deletion. Relocation
// is an explicit gated transaction over an already owned, sealed identity.
template<class Backend> class Backings {
public:
    static constexpr unsigned kSlots=3;
    static constexpr unsigned kFreshAttempts=256;
    static constexpr uint32_t kMaxBytes=1048576;
    struct Token {uint32_t domain=0,generation=0;unsigned slot=kSlots;};
    enum class RelocationPhase { Idle, Waiting, RemovePrevious, MovePrevious, Rename, Reopen, Verify, Failed };
    enum class RelocationFailure { None, Close, Probe, Rename, Reopen, Verify };
    // Inspect() is a recorded operation result, not a live-resource predicate.
    // This snapshot never clears history/quarantine or retries a close.
    struct Resources {
        Code recorded=Code::Ok;
        uint32_t refs=0;
        bool writer=false,open=false,quarantined=false,poisoned=false;
        bool retiring=false;
    };
private:
    enum class State {Free, Writing, Sealed, Retired, Quarantine};
    struct Slot final:Reader,ReaderControl {
        Backings* pool=nullptr;
        typename Backend::Handle file;
        Token token{};
        State state=State::Free;
        uint32_t refs=0,length=0;
        bool writer=false,created=false,poisoned=false,sealed=false;
        bool retiring=false;
        Code last=Code::Ok;
        char path[96]{};
        Slot() noexcept = default;
        void retain() noexcept override {++refs;}
        void release() noexcept override {
            if(!--refs)pool->Retire(*this);
        }
        const Reader* reader() const noexcept override {return state==State::Sealed?this:nullptr;}
        uint32_t count() const noexcept override {return refs;}
        uint32_t size() const override {return length;}
        const void* identity() const override {return state==State::Sealed?this:nullptr;}
        unsigned read(uint32_t at,void* p,unsigned n) const override {return pool->Read(token,at,p,n);}
    };
    Backend& backend_;
    std::array<Slot,kSlots> slots_{};
    uint32_t domain_=0,next_=1;
    unsigned sweep_slot_=kSlots;
    uint8_t sweep_kept_=0;
    Token relocation_token_{};
    RelocationPhase relocation_phase_=RelocationPhase::Idle;
    RelocationFailure relocation_failure_=RelocationFailure::None;
    char relocation_path_[96]{};
    bool relocation_moved_=false;
#ifdef BTT_WORKING_FILES
    bool current_owned_=false,previous_owned_=false,pair_changed_=false;
#endif
    inline static uint32_t next_domain_=1;
    Slot* Lookup(Token t) noexcept {
        if(t.domain!=domain_ || !t.generation || t.slot>=kSlots)return nullptr;
        auto& s=slots_[t.slot];
        return s.state!=State::Free && s.token.generation==t.generation?&s:nullptr;
    }
    bool Close(Slot& s) noexcept {
        if(!backend_.Close(s.file)) {s.last=Code::Io;s.state=State::Quarantine;return false;}
        return true;
    }
    void Retire(Slot& s) noexcept {
        s.state=State::Retired;
        (void)Close(s); // Last-release cannot report: Inspect/Discard exposes failure.
    }
    Code Abort(Token token) noexcept {
        auto* s=Lookup(token);if(!s)return Code::Stale;
        s->writer=false;s->state=State::Retired;
        return Close(*s)?Code::Ok:Code::Io;
    }
public:
    class Output final:public Writer {
        friend class Backings;
        Backings* pool_=nullptr;
        Token token_{};
        void Release() noexcept {if(pool_)(void)pool_->Abort(token_);pool_=nullptr;}
    public:
        Output() noexcept = default;
        Output(const Output&)=delete;
        Output& operator=(const Output&)=delete;
        Output(Output&& p) noexcept:pool_(p.pool_),token_(p.token_) {p.pool_=nullptr;}
        Output& operator=(Output&& p) noexcept {
            if(this!=&p) {Release();pool_=p.pool_;token_=p.token_;p.pool_=nullptr;}return *this;
        }
        ~Output() {Release();}
        Token token() const noexcept {return token_;}
        const void* identity() const override {return pool_?pool_->Identity(token_):nullptr;}
        unsigned write(uint32_t at,const void* p,unsigned n) override {
            return pool_?pool_->Write(token_,at,p,n):0;
        }
        bool resize(uint32_t n) override {return pool_ && pool_->Resize(token_,n)==Code::Ok;}
        Code Finish(ReaderOwner& candidate) noexcept {
            if(!pool_)return Code::Stale;
            auto* pool=pool_;pool_=nullptr;return pool->Seal(token_,candidate);
        }
        Code Cancel() noexcept {
            if(!pool_)return Code::Stale;
            auto* pool=pool_;pool_=nullptr;return pool->Abort(token_);
        }
    };
    // Backend context must outlive this pool and every pin (e.g. a static SD
    // service). It is not owned or destroyed by a slot or Document.
    explicit Backings(Backend& backend) noexcept:backend_(backend) {
        // A domain is never reused within this process, even when the pool is
        // destroyed/reconstructed at the same address. Exhaustion is fallible.
        domain_=next_domain_;
        if(next_domain_)++next_domain_;
        for(auto& s:slots_)s.pool=this;
    }
    Backings(const Backings&)=delete;
    Backings& operator=(const Backings&)=delete;
    bool CanDestroy() const noexcept {
        if(RelocationActive())return false;
        for(const auto& s:slots_)if(s.refs || s.writer || s.state==State::Quarantine || backend_.Open(s.file))return false;
        return true;
    }
    // Infrequent registry mutations are cold. Reads, acquisition, reference
    // release/close and asynchronous Sample preparation retain their placement.
    BTT_FLASHMEM("backing_create") Code Create(Output& candidate,Token& token) noexcept {
#ifdef BTT_RAM_SESSION
        (void)candidate;token={};return Code::Invalid;
#else
        if(RelocationActive())return Code::Busy;
        if(!domain_ || !next_)return Code::Capacity;
        if(candidate.pool_)return Code::Busy;
        unsigned index=0;while(index<kSlots && slots_[index].state!=State::Free)++index;
        if(index==kSlots)return Code::Capacity;
        auto& s=slots_[index];s.token={domain_,next_++,index};s.last=Code::Ok;
        token=s.token; // Failed-open quarantine must remain addressable for checked cleanup.
        s.length=0;s.poisoned=false;s.created=false;s.sealed=false;s.retiring=false;
#ifdef BTT_WORKING_FILES
        // A previous boot can leave a candidate without owning this process's
        // RAM slot. Probe the bounded namespace independently of slot identity;
        // never overwrite/retire those bytes or treat a probe error as absence.
        unsigned name=0;
        for(;name<kSlots;++name) {
            std::snprintf(s.path,sizeof(s.path),BTT_BACKING_DIRECTORY "/candidate%u.bttwork",name);
            bool present=false;const auto code=backend_.Probe(s.path,present);
            if(code!=Code::Ok)return code;
            if(!present)break;
        }
        if(name==kSlots)return Code::NamespaceExhausted;
#else
        std::snprintf(s.path,sizeof(s.path),BTT_BACKING_DIRECTORY "/%08lx-%u-%08lx.btt",
            static_cast<unsigned long>(domain_),index,static_cast<unsigned long>(s.token.generation));
#endif
        if(!backend_.Create(s.file,s.path)) {
            // O_EXCL failure never authorizes deletion of an existing file.
            s.state=State::Retired;
            if(Close(s))s.state=State::Free;
            return Code::Io;
        }
        s.created=true;s.state=State::Writing;s.writer=true;
        candidate.pool_=this;candidate.token_=s.token;token=s.token;return Code::Ok;
#endif
    }
    // One foreground action. A negative Exists is NOT proof of absence (SdFat
    // also returns false on IO); only successful O_EXCL grants ownership.
    // Never retry a failed create, even if a later probe might find a name.
    BTT_FLASHMEM("backing_fresh_step") Code CreateFreshStep(Output& candidate,Token& token) noexcept {
#ifdef BTT_RAM_SESSION
        (void)candidate;token={};return Code::Invalid;
#else
        if(RelocationActive())return Code::Busy;
        if(candidate.pool_)return Code::Busy;
        token={};
        if(!domain_ || !next_)return Code::NamespaceExhausted;
#ifdef BTT_WORKING_FILES
        return Create(candidate,token);
#else
        unsigned index=0;while(index<kSlots && slots_[index].state!=State::Free)++index;
        if(index==kSlots)return Code::Capacity;
        auto& s=slots_[index];
        std::snprintf(s.path,sizeof(s.path),BTT_BACKING_DIRECTORY "/%08lx-%u-%08lx.btt",
            static_cast<unsigned long>(domain_),index,static_cast<unsigned long>(next_));
        if(backend_.Exists(s.path)) {++next_;return Code::Occupied;}
        return Create(candidate,token);
#endif
#endif
    }
    // Synchronous callers (edit snapshot/boot recovery) share the same bounded
    // naming/ownership rules; no directory walk or historical artifact cleanup.
    BTT_FLASHMEM("backing_fresh") Code CreateFresh(Output& candidate,Token& token) noexcept {
        for(unsigned attempt=0;attempt<kFreshAttempts;++attempt) {
            const auto code=CreateFreshStep(candidate,token);
            if(code!=Code::Occupied)return code;
        }
        return Code::NamespaceExhausted;
    }
    Code Acquire(Token token,ReaderOwner& candidate) noexcept {
        if(RelocationActive())return Code::Busy;
        return AcquireUnlocked(token,candidate);
    }
private:
    Code AcquireUnlocked(Token token,ReaderOwner& candidate) noexcept {
        auto* s=Lookup(token);if(!s)return Code::Stale;
        if(s->state==State::Retired && s->created && s->sealed) {
            uint32_t length=0;
            if(!backend_.ReadOpen(s->file,s->path,length) || length!=s->length) {
                (void)Close(*s);s->last=Code::Io;return Code::Io;
            }
            s->state=State::Sealed;
        }
        if(s->state!=State::Sealed)return s->state==State::Quarantine?Code::Io:Code::Busy;
        // Copies cannot exhaust uint32 refs within the bounded arena/target
        // address space. Explicit acquisitions still guard the counter limit.
        if(s->refs==std::numeric_limits<uint32_t>::max())return Code::Capacity;
        candidate=ReaderOwner::Pin(*s);return Code::Ok;
    }
public:
    // Foreground only, under the coordinator's stopped/settled exclusion. The
    // gate is installed BEFORE any coordinator pins are detached. Existing pins
    // may still copy/read/release; only actual zero refs permits a rename.
    bool RelocationActive()const noexcept{return relocation_phase_!=RelocationPhase::Idle;}
    RelocationPhase RelocationState()const noexcept{return relocation_phase_;}
    RelocationFailure RelocationError()const noexcept{return relocation_failure_;}
#ifdef BTT_WORKING_FILES
    // Coordinator has validated these exact reserved files, never a root scan.
    void AuthorizePair(bool current,bool previous) noexcept {current_owned_=current;previous_owned_=previous;}
#endif
    BTT_FLASHMEM("backing_move_begin") Code BeginRelocation(Token token,const char* destination) noexcept {
        if(RelocationActive() || SweepHandlePending())return Code::Busy;
        for(const auto& other:slots_)if(other.writer || other.retiring)return Code::Busy;
        auto* s=Lookup(token);if(!s)return Code::Stale;
        if(!s->created || !s->sealed || s->writer || s->retiring)return Code::Busy;
#ifdef BTT_WORKING_FILES
        if(BroTracker::BttWorkLoadPath(s->path))return Code::Busy; // Pair replacement starts from a distinct candidate.
#endif
        if(s->state==State::Quarantine || s->last==Code::Io)return Code::Io;
        // A caller can only relocate an owned source, never import an arbitrary
        // path. Destination admission/namespace reservation is its contract.
        if(!destination || !destination[0] || std::strlen(destination)>=sizeof(relocation_path_))return Code::Invalid;
        for(const auto& other:slots_)if(other.state!=State::Free && SamePath(other.path,destination))return Code::Occupied;
        std::strcpy(relocation_path_,destination);relocation_token_=token;
        relocation_moved_=false;relocation_failure_=RelocationFailure::None;
#ifdef BTT_WORKING_FILES
        pair_changed_=false;
#endif
        relocation_phase_=RelocationPhase::Waiting;return Code::Ok;
    }
    BTT_FLASHMEM("backing_move_step") Code RelocationStep() noexcept {
        if(!RelocationActive())return Code::Stale;
        if(relocation_phase_==RelocationPhase::Failed)return Code::Io;
        auto* s=Lookup(relocation_token_);if(!s)return Code::Stale;
        if(relocation_phase_==RelocationPhase::Waiting) {
            if(s->refs || s->writer)return Code::Busy;
            // Final release already attempted the checked close. Do not retry a
            // quarantined close implicitly, even when SdFat closed its inner file.
            if(s->state==State::Quarantine || backend_.Open(s->file))return RelocationFail(RelocationFailure::Close);
#ifdef BTT_WORKING_FILES
            if(BroTracker::BttPathEqual(relocation_path_,BroTracker::kBttCurrentWork)) {
                for(const auto& old:slots_)if(&old!=s && old.state!=State::Free && BroTracker::BttWorkLoadPath(old.path) &&
                    (old.refs || old.writer || backend_.Open(old.file) || old.state==State::Quarantine))return Code::Busy;
                for(const auto* path:{BroTracker::kBttCurrentWork,BroTracker::kBttPreviousWork}) {
                    bool present=false;auto code=backend_.Probe(path,present);
                    if(code!=Code::Ok)return code==Code::Busy?code:RelocationFail(RelocationFailure::Probe);
                    if(present && !(BroTracker::BttPathEqual(path,BroTracker::kBttCurrentWork)?current_owned_:previous_owned_))return Code::Occupied;
                }
                relocation_phase_=RelocationPhase::RemovePrevious;return Code::Busy;
            }
#endif
            bool present=false;const auto code=backend_.Probe(relocation_path_,present);
            if(code!=Code::Ok)return code==Code::Busy?code:RelocationFail(RelocationFailure::Probe);
            if(present)return Code::Occupied;
            relocation_phase_=RelocationPhase::Rename;return Code::Busy;
        }
#ifdef BTT_WORKING_FILES
        if(relocation_phase_==RelocationPhase::RemovePrevious) {
            bool present=false;auto code=backend_.Probe(BroTracker::kBttPreviousWork,present);
            if(code!=Code::Ok)return code==Code::Busy?code:RelocationFail(RelocationFailure::Probe);
            if(present && !previous_owned_)return Code::Occupied;
            if(present) {
                if(!backend_.Remove(BroTracker::kBttPreviousWork))return RelocationFail(RelocationFailure::Rename);
                pair_changed_=true;
                for(auto& old:slots_)if(BroTracker::BttPathEqual(old.path,BroTracker::kBttPreviousWork))old.created=false;
            }
            previous_owned_=false;relocation_phase_=RelocationPhase::MovePrevious;return Code::Busy;
        }
        if(relocation_phase_==RelocationPhase::MovePrevious) {
            bool present=false;auto code=backend_.Probe(BroTracker::kBttCurrentWork,present);
            if(code!=Code::Ok)return code==Code::Busy?code:RelocationFail(RelocationFailure::Probe);
            if(present && !current_owned_)return Code::Occupied;
            if(present) {
                if(!backend_.RenameNew(BroTracker::kBttCurrentWork,BroTracker::kBttPreviousWork))return RelocationFail(RelocationFailure::Rename);
                pair_changed_=true;previous_owned_=true;
                for(auto& old:slots_)if(BroTracker::BttPathEqual(old.path,BroTracker::kBttCurrentWork))std::strcpy(old.path,BroTracker::kBttPreviousWork);
            }
            current_owned_=false;relocation_phase_=RelocationPhase::Rename;return Code::Busy;
        }
#endif
        if(relocation_phase_==RelocationPhase::Rename) {
            if(s->refs || s->writer || backend_.Open(s->file))return Code::Busy;
            if(!backend_.RenameNew(s->path,relocation_path_))return RelocationFail(RelocationFailure::Rename);
            // Same Slot, token, length and bytes; only a confirmed rename may
            // update its reopen path. A false rename is ambiguous, never replayed.
            std::strcpy(s->path,relocation_path_);relocation_moved_=true;
#ifdef BTT_WORKING_FILES
            if(BroTracker::BttPathEqual(s->path,BroTracker::kBttCurrentWork))current_owned_=true;
#endif
            relocation_phase_=RelocationPhase::Reopen;return Code::Busy;
        }
        if(relocation_phase_==RelocationPhase::Reopen) {
            uint32_t length=0;
            if(!backend_.ReadOpen(s->file,s->path,length) || length!=s->length)
                return RelocationFail(RelocationFailure::Reopen);
            s->state=State::Sealed;relocation_phase_=RelocationPhase::Verify;
        }
        return Code::Ok; // Still gated: caller must validate before completing.
    }
    Code RelocationPin(ReaderOwner& reader) noexcept {
        if(relocation_phase_!=RelocationPhase::Verify)return Code::Busy;
        return AcquireUnlocked(relocation_token_,reader);
    }
    Code CompleteRelocation() noexcept {
        if(relocation_phase_!=RelocationPhase::Verify)return Code::Busy;
        auto* s=Lookup(relocation_token_);
        if(!s || !s->refs || s->state!=State::Sealed)return Code::Busy;
        relocation_phase_=RelocationPhase::Idle;return Code::Ok;
    }
    Code RejectRelocation() noexcept {return RelocationFail(RelocationFailure::Verify);}
    // Explicit recovery only. Rename/verification uncertainty cannot be resolved
    // by guessing which pathname won or accepting different serialized bytes.
    BTT_FLASHMEM("backing_move_retry") Code RetryRelocation() noexcept {
        if(relocation_phase_!=RelocationPhase::Failed)return Code::Busy;
        if(relocation_failure_!=RelocationFailure::Close && relocation_failure_!=RelocationFailure::Probe && relocation_failure_!=RelocationFailure::Reopen)return Code::Io;
        auto* s=Lookup(relocation_token_);if(!s)return Code::Stale;
        if(s->refs || s->writer)return Code::Busy;
        if(!Close(*s))return Code::Io;
        s->state=State::Retired;s->last=Code::Ok;
        relocation_failure_=RelocationFailure::None;
        relocation_phase_=relocation_moved_?RelocationPhase::Reopen:RelocationPhase::Waiting;
        return Code::Busy;
    }
    BTT_FLASHMEM("backing_move_cancel") Code CancelRelocation(ReaderOwner& source) noexcept {
        if(!RelocationActive())return Code::Stale;
        if(relocation_moved_ || relocation_phase_==RelocationPhase::Failed)return Code::Io;
#ifdef BTT_WORKING_FILES
        if(pair_changed_)return Code::Io;
#endif
        const auto code=AcquireUnlocked(relocation_token_,source);
        if(code!=Code::Ok)return RelocationFail(RelocationFailure::Reopen);
        // Caller reattaches its owners before CompleteRelocation opens the gate.
        relocation_phase_=RelocationPhase::Verify;return Code::Ok;
    }
    Code OpenWriter(Token token,Output&) noexcept {
        return Lookup(token)?Code::Busy:Code::Stale; // Write-once: only Create grants a writer.
    }
    const void* Identity(Token token) noexcept {return Lookup(token);}
    Code Inspect(Token token) noexcept {auto* s=Lookup(token);return s?s->last:Code::Stale;}
    bool AtPath(Token token,const char* path) noexcept {auto* s=Lookup(token);return s && SamePath(s->path,path);}
    bool InspectResources(Token token,Resources& output) noexcept {
        auto* s=Lookup(token);if(!s)return false;
        output={s->last,s->refs,s->writer,backend_.Open(s->file),s->state==State::Quarantine,s->poisoned,s->retiring};
        return true;
    }
    BTT_FLASHMEM("backing_discard") Code Discard(Token token) noexcept {
        if(RelocationActive())return Code::Busy;
        auto* s=Lookup(token);if(!s)return Code::Stale;
        if(s->refs || s->writer)return Code::Busy;
        if(!Close(*s))return Code::Io;
        if(s->created
#ifdef BTT_WORKING_FILES
           && !BroTracker::BttWorkLoadPath(s->path)
#endif
           && !backend_.Remove(s->path)) {s->last=Code::Io;return Code::Io;}
        s->state=State::Free;s->created=false;s->retiring=false;return Code::Ok;
    }
    // Relinquish an obsolete identity, not its readers. Foreground service will
    // finish checked retirement as soon as the last independent pin is released.
    Code Retire(Token token) noexcept {
        if(RelocationActive())return Code::Busy;
        auto* s=Lookup(token);if(!s)return Code::Stale;
        s->retiring=true;return Code::Ok;
    }
    bool RetirementPending() const noexcept {
        for(const auto& s:slots_)if(s.retiring)return true;
        return false;
    }
    BTT_FLASHMEM("backing_retire_step") Code RetirementStep() noexcept {
        if(RelocationActive())return Code::Busy;
        bool waiting=false;
        for(auto& s:slots_)if(s.retiring) {
            if(s.refs || s.writer){waiting=true;continue;}
            return Discard(s.token);
        }
        return waiting?Code::Busy:Code::Ok;
    }
    // Only the exact generated grammar in this exclusive private namespace is
    // disposable. No subdirectories, aliases, suffixes or arbitrary tune paths.
    static bool PrivateName(const char* name) noexcept {
        if(std::strlen(name)!=23 || name[8]!='-' || name[9]<'0' || name[9]>='0'+kSlots || name[10]!='-')return false;
        const auto lower=[](char c){return c>='A'&&c<='Z'?char(c+32):c;};
        uint32_t domain=0,generation=0;
        for(unsigned i=0;i<8;++i) {
            const auto hex=[&](char c)->int {c=lower(c);return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;};
            const int a=hex(name[i]),b=hex(name[11+i]);if(a<0||b<0)return false;
            domain=(domain<<4)|unsigned(a);generation=(generation<<4)|unsigned(b);
        }
        return domain && generation && name[19]=='.' && lower(name[20])=='b' && lower(name[21])=='t' && lower(name[22])=='t';
    }
    // Borrow one FREE slot's wrapper/path, never a new file handle or index.
    // Backend examines one raw directory record per call; deletion is a later
    // checked action. Live registry paths, including quarantine, always win.
    BTT_FLASHMEM("backing_sweep_step") Code SweepStep(typename Backend::Handle& directory,char* name,unsigned capacity) noexcept {
#ifdef BTT_WORKING_FILES
        return Code::Ok; // Root files and all legacy history are never swept.
#endif
        if(RelocationActive())return Code::Busy;
        if(sweep_slot_<kSlots) {
            auto& s=slots_[sweep_slot_];
            if(!Close(s))return Code::Io;
            if(s.created && !backend_.Remove(s.path)){s.last=Code::Io;return Code::Io;}
            s.state=State::Free;s.created=false;sweep_slot_=kSlots;return Code::Busy;
        }
        unsigned index=0;while(index<kSlots && slots_[index].state!=State::Free)++index;
        if(index==kSlots)return Code::Busy;
        auto& s=slots_[index];
        const auto code=backend_.Next(directory,s.file,s.path,sizeof(s.path),name,capacity);
        if(!backend_.Open(s.file))return code==Code::Stale?Code::Ok:code;
        s.token={};s.created=false;s.state=State::Retired;sweep_slot_=index;
        if(code!=Code::Ok)return code; // Retain ambiguous open/name wrapper for checked close.
        bool owned=false;
        const auto same=[](const char* a,const char* b) {
            const auto lower=[](char c){return c>='A'&&c<='Z'?char(c+32):c;};
            while(*a && lower(*a)==lower(*b)){++a;++b;}return !*a && !*b;
        };
        for(unsigned i=0;i<kSlots;++i)if(i!=index && slots_[i].state!=State::Free && same(slots_[i].path,s.path))owned=true;
        s.created=!owned && backend_.Regular(s.file) && PrivateName(s.path+sizeof(BTT_BACKING_DIRECTORY));
        if(owned && backend_.Regular(s.file) && PrivateName(s.path+sizeof(BTT_BACKING_DIRECTORY)))++sweep_kept_;
        return Code::Busy;
    }
    bool SweepHandlePending() const noexcept {return sweep_slot_<kSlots;}
    void StartSweep() noexcept {sweep_kept_=0;}
    unsigned SweepKept()const noexcept{return sweep_kept_;}
    unsigned Read(Token token,uint32_t at,void* p,unsigned n) noexcept {
        auto* s=Lookup(token);
        if(!s || s->state!=State::Sealed || !p || n>512 || at>s->length || n>s->length-at)return 0;
        if(!backend_.Read(s->file,at,p,n)) {s->last=Code::Io;return 0;}
        return n;
    }
private:
    static bool SamePath(const char* a,const char* b) noexcept {
        const auto lower=[](char c){return c>='A'&&c<='Z'?char(c+32):c;};
        while(*a && lower(*a)==lower(*b)){++a;++b;}return !*a && !*b;
    }
    Code RelocationFail(RelocationFailure failure) noexcept {
        relocation_failure_=failure;relocation_phase_=RelocationPhase::Failed;return Code::Io;
    }
    // Only the unique Output lease can mutate or seal its file. In particular,
    // a caller cannot seal via a token and leave an old writer able to abort a pin.
    BTT_FLASHMEM("backing_write") unsigned Write(Token token,uint32_t at,const void* p,unsigned n) noexcept {
        auto* s=Lookup(token);
        if(!s || s->state!=State::Writing || !s->writer || s->poisoned)return 0;
        if(!p || n>512 || at>kMaxBytes || n>kMaxBytes-at) {s->last=Code::Invalid;s->poisoned=true;return 0;}
        if(!backend_.Write(s->file,at,p,n)) {s->last=Code::Io;s->poisoned=true;return 0;}
        s->length=std::max<uint32_t>(s->length,at+n);return n;
    }
    BTT_FLASHMEM("backing_resize") Code Resize(Token token,uint32_t n) noexcept {
        auto* s=Lookup(token);if(!s)return Code::Stale;
        if(s->state!=State::Writing || !s->writer || s->poisoned)return Code::Busy;
        if(n>kMaxBytes)return Code::Capacity;
        if(!backend_.Resize(s->file,n)) {s->poisoned=true;s->last=Code::Io;return Code::Io;}
        s->length=n;return Code::Ok;
    }
    BTT_FLASHMEM("backing_seal") Code Seal(Token token,ReaderOwner& candidate) noexcept {
        auto* s=Lookup(token);if(!s)return Code::Stale;
        if(s->state!=State::Writing || !s->writer)return Code::Busy;
        s->writer=false;
        const bool synced=!s->poisoned && backend_.Sync(s->file);
        s->state=State::Retired;
        const bool closed=Close(*s);
        if(!synced || !closed) {s->last=Code::Io;return Code::Io;}
        s->sealed=true;
        const auto result=Acquire(token,candidate);
        if(result!=Code::Ok)s->last=result;
        return result;
    }
};
}
