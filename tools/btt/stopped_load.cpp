#include "stopped_load.h"
#include "bringup/host_pattern_publication.h"
#include "bulk/bulk.h"
#include "standalone_pattern.h"
#include <cstring>

namespace btt::production {
namespace {
constexpr bool RuntimeRowsSupported(unsigned rows) noexcept {
#ifdef BTT_RAM_SESSION
    return rows == kNativeRows;
#else
    return rows && rows <= BroTracker::kRealtimePatternRowCapacity;
#endif
}
}

#ifdef BTT_RAM_SESSION
bool StoppedLoad::PrepareDirectSource() noexcept {
    if(active_>=0 && direct_files_[active_].Opened()) {
        const auto identity=direct_files_[active_].identity();unsigned own=0;
        const ReaderOwner* pins[]={&document_.backing,&sealed_,&recovered_,&owners_[active_].backing()};
        for(const auto* p:pins)
            own+=bool(*p && (*p)->identity()==identity);
        if(direct_files_[active_].Pins()!=own)return false;
    }
    ReleaseDocument();sealed_.reset();recovered_.reset();
    direct_saved_path_[0]=0;
    if(active_<0)return true;
    auto& source=direct_files_[active_];
    if(source.Opened()) {
        std::strcpy(direct_saved_path_,source.Path());direct_saved_session_=direct_sources_session_[active_];
        if(owners_[active_].backing() && !owners_[active_].RelinquishBacking())return false;
        if(!source.Close())return false; // External export/reader pins are never faked away.
    }
    return true;
}
bool StoppedLoad::ResumeDirectSource(bool completed) noexcept {
    if(active_<0)return true;
    const char* path=direct_saved_path_;
    bool session=direct_saved_session_;
    if(completed && direct_storage_.Session()){path=kSessionPath;session=true;}
    else if(direct_storage_.Rotated()) {
        if(direct_storage_.Session() && BttPathEqual(path,kSessionPath))path=kSessionPreviousPath;
        else if(!completed && !direct_storage_.Session() && BttPathEqual(path,direct_storage_.Target()) &&
                !DirectStorage::NamedBackupPath(path,direct_saved_path_))return false;
    }
    if(!*path)return true; // New Tune has its bounded empty-RAM source.
    CompleteSessionInfo info;
    const auto result=direct_files_[active_].Open(path,session,document_,work_,completed && direct_storage_.Session()?&info:nullptr);
    if(result!=PatternFileResult::Ok){ReleaseDocument();return false;}
    recovered_=document_.backing;maps_[active_].whole_crc=document_.whole_crc;
    direct_sources_session_[active_]=session;
    if(completed && direct_storage_.Session()) {
        std::strcpy(active_path_,info.destination);
        session_generation_=accepted_generation_;edit_dirty_=false;
    }
    ReleaseDocument();return true;
}
bool StoppedLoad::BeginDirect(const Bulk::Descriptor& d,bool ready) noexcept {
    if(!ready || upload_owned_ || Busy() || ExportActive() || SaveRecoveryPending() || !d.path.data ||
       d.path.size<6 || d.path.size>sizeof(direct_path_) || (d.path.data[0]!='C' && PatternFileU32(d.path.data+1)!=accepted_generation_))return false;
    for(unsigned i=0;i<2;++i)if(int(i)!=active_ && !direct_files_[i].Close())return false;
    if(!PrepareDirectSource())return false;
    std::memcpy(direct_path_,d.path.data,d.path.size);direct_descriptor_=d;direct_descriptor_.path={direct_path_,d.path.size};
    if(!direct_storage_.Begin(direct_descriptor_,document_,work_,direct_saved_path_)) {
        ReleaseDocument();(void)direct_storage_.Release();
        if(!ResumeDirectSource(false)){playback_blocked_=true;reason_="source-reconciliation-required";}
        return false;
    }
    upload_owned_=true;upload_release_=false;upload_code_=Code::Ok;direct_receipt_=false;return true;
}
Bulk::Outcome StoppedLoad::CommitDirect(WorkingSession* metadata) noexcept {
    if(!upload_owned_ || !direct_storage_.Verified())return Bulk::Outcome::Failed;
    if(direct_path_[0]=='C' && !direct_storage_.Finalize(document_,work_))return Bulk::Outcome::Failed;
    if(direct_storage_.Session()) {
        CompleteSessionInfo info;if(!DecodeCompleteSession(direct_path_+5,info))return Bulk::Outcome::Failed;
        std::strcpy(active_path_,info.destination); // Match the verified session before emitting its receipt/CONTEXT.
        if(metadata){metadata->view=info.view;metadata->mute_mask=info.mute;metadata->RestoreLineage(info.lineage);}
    }
    direct_receipt_=true;return Bulk::Outcome::Ok;
}
#endif
Code StoppedLoad::BeginBackingRelocation(const char* destination,bool ready) noexcept {
    if(!ready || Busy() || !RetainsTune() || upload_owned_ || HandoffActive() ||
       SaveRecoveryPending() || session_.RecoveryPending() || private_scanning_ ||
       private_code_!=Code::Ok || backings_.RetirementPending() || edit_dirty_)return Code::Busy;
    // Keep production naming unchanged. Root work-file policy/rotation is a
    // later slice; this privileged API cannot rename a backing into a user tune.
    constexpr auto prefix=BTT_BACKING_DIRECTORY "/";
#ifdef BTT_WORKING_FILES
    if(!destination || !BttPathEqual(destination,kBttCurrentWork))return Code::Invalid;
#else
    if(!destination || !ValidSamplePath(destination,true) ||
       std::strncmp(destination,prefix,sizeof(BTT_BACKING_DIRECTORY)) ||
       !FsBackings::PrivateName(destination+sizeof(BTT_BACKING_DIRECTORY)))return Code::Invalid;
#endif
    const auto token=edited_?edited_token_:tokens_[active_];
    const auto identity=backings_.Identity(token);
    if(!identity)return Code::Stale;
    for(auto& owner:owners_)if(owner.backing() && owner.backing()->identity()==identity && !owner.CanDetachBacking(identity))return Code::Busy;
    // Completed validation scratch and sealed-copy pins no longer own work.
    // Capture full serialized integrity before closing; do not copy the Tune.
    ReleaseDocument();UsePattern();
    relocation_crc_=AcceptedCrc();
    if(Validate(AcceptedBacking(),document_,work_,{},&relocation_raw_)!=Result::Ok || document_.whole_crc!=relocation_crc_) {
        ReleaseDocument();return Code::Io;
    }
    const auto code=backings_.BeginRelocation(token,destination);
    ReleaseDocument();
    if(code!=Code::Ok)return code;
    relocation_owners_=0;
    for(unsigned i=0;i<2;++i)if(owners_[i].backing() && owners_[i].backing()->identity()==identity) {
        // All conditions were checked before the registry acquisition gate.
        if(!owners_[i].DetachBacking(identity)){relocation_code_=Code::Io;return relocation_code_;}
        relocation_owners_|=uint8_t(4u<<i);
    }
    if(recovered_ && recovered_->identity()==identity){relocation_owners_|=1;recovered_.reset();}
    if(edited_ && edited_->identity()==identity){relocation_owners_|=2;edited_.reset();}
    if(sealed_ && sealed_->identity()==identity)sealed_.reset();
    // External readers and export/download/recovery leases were not touched.
    // Only the registry can now prove zero outstanding pins.
    reason_="backing-relocation-pending";return relocation_code_=Code::Busy;
}
bool StoppedLoad::RebindRelocated(const ReaderOwner& source) noexcept {
    if(!source)return false;
    for(unsigned i=0;i<2;++i)if((relocation_owners_&(4u<<i)) && !owners_[i].CanRebindBacking(source))return false;
    for(unsigned i=0;i<2;++i)if((relocation_owners_&(4u<<i)) && !owners_[i].RebindBacking(source))return false;
    if(relocation_owners_&1)recovered_=source;
    if(relocation_owners_&2)edited_=source;
    return true;
}
Code StoppedLoad::StepBackingRelocation(bool ready) noexcept {
    if(!BackingRelocationActive())return Code::Stale;
    if(!ready)return Code::Busy;
    const auto code=backings_.RelocationStep();
    if(code!=Code::Ok){if(code==Code::Io)reason_="backing-relocation-recovery-required";return relocation_code_=code;}
    ReaderOwner candidate;
    if(backings_.RelocationPin(candidate)!=Code::Ok){reason_="backing-relocation-recovery-required";return relocation_code_=backings_.RejectRelocation();}
    uint32_t raw=0;
    const auto valid=Validate(candidate,document_,work_,{},&raw);
    const bool same=valid==Result::Ok && raw==relocation_raw_ && document_.whole_crc==relocation_crc_;
    ReleaseDocument();
    if(!same){reason_="backing-relocation-recovery-required";return relocation_code_=backings_.RejectRelocation();}
    if(!RebindRelocated(candidate)){reason_="backing-relocation-recovery-required";return relocation_code_=backings_.RejectRelocation();}
    // Rebind occurred under the gate, after validation of the same serialized
    // bytes. Runtime definitions/bindings and sample/source leases never moved.
    relocation_code_=backings_.CompleteRelocation();
    if(relocation_code_==Code::Ok){relocation_owners_=0;reason_="ok";
#ifdef BTT_WORKING_FILES
        private_pending_=private_scanning_=false;
#endif
    }
    return relocation_code_;
}
Code StoppedLoad::CancelBackingRelocation(bool ready) noexcept {
    if(!ready)return Code::Busy;
    ReaderOwner source;const auto code=backings_.CancelRelocation(source);
    if(code!=Code::Ok)return relocation_code_=code;
    if(!RebindRelocated(source))return relocation_code_=backings_.RejectRelocation();
    relocation_code_=backings_.CompleteRelocation();
    if(relocation_code_==Code::Ok){relocation_owners_=0;reason_="ok";}
    return relocation_code_;
}
Code StoppedLoad::RetryBackingRelocation(bool ready) noexcept {
    if(!ready)return Code::Busy;
    return relocation_code_=backings_.RetryRelocation();
}
bool StoppedLoad::PatternAdoptCommand(std::string_view line,const Bulk::Descriptor& d,bool verified,bool ready,char* reply,unsigned capacity) noexcept {
#ifdef BTT_RAM_SESSION
    (void)line;(void)d;(void)verified;(void)ready;(void)reply;(void)capacity;return false;
#else
    BttHandoff f;if(!ParseBttHandoff(line,f,"PADOPT"))return false;
    reply[0]=0;
    if(pattern_adoption_ && handoff_phase_ && f.id==handoff_.id) {
        if(!std::memcmp(&f,&handoff_,sizeof(f)) && handoff_phase_>=4)handoff_phase_=4;
        return true;
    }
    const unsigned staging=active_==0?1:0;
    if(!ready || !verified || !upload_owned_ || upload_release_ || !sealed_ || Busy() || HandoffActive() ||
       active_<0 || upload_context_!=accepted_generation_ || f.generation!=accepted_generation_ ||
       f.pattern!=accepted_pattern_ || f.length!=d.total || f.raw!=d.raw_crc || f.btt!=d.btt_crc ||
       token_live_[staging] || !owners_[staging].CanDestroy() || input_.isOpen() ||
       accepted_generation_==UINT32_MAX || PrivateCleanupActive() || SaveRecoveryPending() || backings_.RetirementPending()) {
        std::snprintf(reply,capacity,"BTBTT1 PADOPTED 1 %lu 1 0 0 0 %lu %lu %lu 5\n",
            (unsigned long)f.id,(unsigned long)f.length,(unsigned long)f.raw,(unsigned long)f.btt);return true;
    }
    // Transfer the already sealed registry owner into the ordinary stopped loader.
    // No named write, second decoded Tune or pathname-based upload reopening.
    staging_=staging;tokens_[staging_]=upload_token_;token_live_[staging_]=true;
    upload_owned_=upload_release_=upload_writer_=false;upload_token_={};
    definitions_.Reset(false);bindings_={};ReleaseDocument();UsePattern();
    expected_artifact_=true;expected_={f.length,f.raw,f.btt};
    new_tune_=new_session_pending_=false;digest_request_={};digest_generation_=0;boot_projection_=false;
    bytes_=offset_=publication_=omitted_=0;pattern_id_=f.pattern;tempo_=0;fresh_attempts_=0;
    std::strcpy(path_,active_path_);committed_cleanup_=false;reason_="pending";phase_=LoadPhase::Validate;
    handoff_=f;handoff_phase_=2;handoff_result_=0;pattern_adoption_=true;
    handoff_checkpoint_=unsigned(PatternFileResult::Busy);handoff_generation_=handoff_publication_=0;
    return true;

#endif
}
#ifndef BROTRACKER_BTT_STOPPED_LOAD
bool StoppedLoad::PatternExportCommand(std::string_view line,const Bulk::Id& operation,const Bulk::Descriptor& d,
    bool verified,bool ready,RealtimePattern& scratch,void* context,PatternWriter writer,char* reply,unsigned capacity) noexcept {
    BttCommitFacts f;uint32_t pattern;char path[256];
    if(!ParseBttPatternExport(line,f,pattern,path,sizeof(path)))return false;
    if(named_.id==f.id && named_.operation==f.operation && named_.length==f.length && named_.raw==f.raw &&
       named_.btt==f.btt && named_.base_raw==pattern && !std::strcmp(path_,path)) {
        FormatBttPatternExport(named_,path_,reply,capacity);return true;
    }
    f.outcome=unsigned(PatternFileResult::Busy);
    if(ready && verified && upload_owned_ && !upload_release_ && sealed_ && writer && !Busy() &&
       upload_context_==accepted_generation_ && active_>=0 && f.operation==operation &&
       f.length==d.total && f.raw==d.raw_crc && f.btt==d.btt_crc && !named_.id) {
        UsePattern();
        // VERIFIED retains these validated directory facts over the immutable lease.
        // Materialize the selected section; do not rescan the complete Tune.
        auto exported=document_.accepted && document_.backing && document_.backing->identity()==sealed_->identity() &&
            document_.saved_bytes==f.length && document_.whole_crc==f.btt?StandalonePattern(document_,pattern,maps_[active_].ids,maps_[active_].count,
            buffers_.pattern,work_,scratch):PatternFileResult::Invalid;
        const auto bpm=document_.bpm;ReleaseDocument();
        if(exported==PatternFileResult::Ok)exported=writer(context,path,scratch,bpm);
        f.outcome=unsigned(exported);f.base_raw=pattern;named_=f;std::strcpy(path_,path);
    }
    FormatBttPatternExport(f,path,reply,capacity);return true;
}
#endif
bool StoppedLoad::HandoffCommand(std::string_view line,bool ready,char* reply,unsigned capacity) noexcept {
#ifdef BTT_RAM_SESSION
    (void)line;(void)ready;(void)reply;(void)capacity;return false;
#else
    BttHandoff f;if(!ParseBttHandoff(line,f))return false;
    reply[0]=0;
    if(handoff_phase_ && f.id==handoff_.id) {
        // A duplicate is only a receipt query; never submit or checkpoint twice.
        if(!std::memcmp(&f,&handoff_,sizeof(f)) && handoff_phase_>=4)handoff_phase_=4;
        return true;
    }
    if(!ready || HandoffActive() || named_.state!=BttCommitState::Saved || !ValidBttTarget(path_) ||
       f.id!=named_.id || f.generation!=accepted_generation_ || f.generation!=named_context_ || f.pattern!=accepted_pattern_ ||
       f.length!=named_.length || f.raw!=named_.raw || f.btt!=named_.btt) {
        std::snprintf(reply,capacity,"BTBTT1 HANDED 1 %lu 1 0 0 0 %lu %lu %lu 5\n",
            (unsigned long)f.id,(unsigned long)f.length,(unsigned long)f.raw,(unsigned long)f.btt);return true;
    }
    pattern_adoption_=false;handoff_=f;handoff_phase_=1;handoff_result_=0;handoff_checkpoint_=unsigned(PatternFileResult::Busy);
    handoff_generation_=handoff_publication_=0;return true;

#endif
}
unsigned StoppedLoad::ServiceHandoff(WorkingSession& metadata,bool ready,char* reply,unsigned capacity,SessionSaveSchedule* schedule) noexcept {
    if(!handoff_phase_ || handoff_phase_==5)return 0;
    if(handoff_phase_==1) {
        if(!ready || upload_owned_ || private_scanning_ || backings_.RetirementPending())return 0;
        ExpectedArtifact expected{handoff_.length,handoff_.raw,handoff_.btt};
        if(handoff_.generation!=accepted_generation_ || !Begin(path_,handoff_.pattern,ready,{},&expected)) {
            handoff_result_=1;handoff_phase_=4;
        }else handoff_phase_=2;
    }
    if(handoff_phase_==2 && phase_==LoadPhase::Failed){handoff_result_=1;handoff_phase_=4;}
    if(handoff_phase_==3 && !Busy() && !private_scanning_ && !backings_.RetirementPending() && ready) {
        metadata.view={uint8_t(handoff_.view),uint8_t(handoff_.view>>8),uint8_t(handoff_.view>>16),uint8_t(handoff_.view>>24)};
        metadata.mute_mask=uint8_t(handoff_.mute);
        const auto result=Checkpoint(metadata,ready);
        if(result==PatternFileResult::Busy)return 0;
        if(schedule)schedule->Completed(result); // Latch I/O failure; never let ACK's pending intent replay it.
        handoff_checkpoint_=unsigned(result);
        handoff_result_=result==PatternFileResult::Ok?3:2;handoff_phase_=4;
        handoff_generation_=accepted_generation_;handoff_publication_=publication_;
    }
    if(handoff_phase_!=4)return 0;
    const auto n=std::snprintf(reply,capacity,"BTBTT1 %s 1 %lu %u %lu %lu %lu %lu %lu %lu %u\n",pattern_adoption_?"PADOPTED":"HANDED",
        (unsigned long)handoff_.id,unsigned(handoff_result_),(unsigned long)handoff_generation_,
        (unsigned long)handoff_publication_,(unsigned long)handoff_.pattern,(unsigned long)handoff_.length,(unsigned long)handoff_.raw,(unsigned long)handoff_.btt,unsigned(handoff_checkpoint_));
    if(n<=0 || unsigned(n)>=capacity)return 0;
    handoff_phase_=5;return unsigned(n);
}
bool StoppedLoad::BindNamed(std::string_view line,const Bulk::Id& operation,const Bulk::Descriptor& d,bool verified,bool ready,char* reply,unsigned capacity) noexcept {
#ifdef BTT_RAM_SESSION
    (void)line;(void)operation;(void)d;(void)verified;(void)ready;(void)reply;(void)capacity;return false;
#else
    BttCommitFacts request;char path[256];if(!ParseBttBind(line,request,path,sizeof(path)))return false;
    FormatBttCommit("BOUND",BindNamed(request,path,operation,d,verified,ready),path,reply,capacity);return true;
#endif
}
BttCommitFacts StoppedLoad::BindNamed(const BttCommitFacts& facts,const char* path,const Bulk::Id& operation,
                                     const Bulk::Descriptor& d,bool verified,bool ready) noexcept {
    auto request=facts;
#ifdef BTT_RAM_SESSION
    (void)path;(void)operation;(void)d;(void)verified;(void)ready;
    request.state=BttCommitState::Rejected;return request;
#else
    if(!path || !request.id || request.length<32 || request.length>1048576 ||
       (request.present?(request.base_length<32 || request.base_length>1048576):
        (request.base_length || request.base_raw || request.base_btt))) {
        request.state=BttCommitState::Rejected;return request;
    }
    if(request.id==named_.id && request.operation==named_.operation && !std::strcmp(path,path_) &&
       request.length==named_.length && request.raw==named_.raw && request.btt==named_.btt &&
       request.present==named_.present && request.base_length==named_.base_length && request.base_raw==named_.base_raw && request.base_btt==named_.base_btt) {
        return named_;
    }
    if(!ready || !verified || !upload_owned_ || upload_release_ || !sealed_ || !save_.CanDestroy() ||
       request.id<=named_last_ || !ValidBttTarget(path,BTT_BACKING_DIRECTORY) || request.operation!=operation ||
       request.length!=d.total || request.raw!=d.raw_crc || request.btt!=d.btt_crc || named_.state==BttCommitState::Bound) {
        request.state=BttCommitState::Rejected;return request;
    }
    ReleaseDocument(); // FsSave owns its own validation/comparison phases from here.
    named_=request;named_context_=accepted_generation_;named_.state=BttCommitState::Bound;named_last_=request.id;named_reply_=false;std::strcpy(path_,path);
    return named_;
#endif
}
Bulk::Outcome StoppedLoad::CommitNamed(bool ready) noexcept {
    if(named_.state==BttCommitState::Bound) {
        if(!save_.BeginExact(sealed_,backings_,upload_token_,path_,{named_.present,named_.base_length,named_.base_raw,named_.base_btt},ready)) {
            named_.state=BttCommitState::Failed;named_reply_=true;return Bulk::Outcome::Failed;
        }
        named_.state=BttCommitState::Pending;
    }
    if(named_.state==BttCommitState::Pending)return Bulk::Outcome::Pending;
    return named_.state==BttCommitState::Saved?Bulk::Outcome::Ok:Bulk::Outcome::Failed;
}
void StoppedLoad::StepNamed(bool ready) noexcept {
    if(named_.state!=BttCommitState::Pending || !ready)return;
    save_.StepExact(document_,work_,ready);
    if(save_.ExactActive())return;
    named_.outcome=uint32_t(save_.outcome());named_.artifacts=save_.Artifacts();
    named_.state=save_.outcome()==SaveOutcome::Saved && save_.CanDestroy()?BttCommitState::Saved:
        !save_.CanDestroy() || save_.promoted()?BttCommitState::Recovery:
        save_.outcome()==SaveOutcome::Invalid || save_.outcome()==SaveOutcome::Collision?BttCommitState::Rejected:BttCommitState::Failed;
    named_reply_=true;
}
unsigned StoppedLoad::NamedReply(char* out,unsigned capacity) noexcept {
    if(!named_reply_)return 0;
    const auto n=FormatBttCommit("COMMITTED",named_,path_,out,capacity);if(n)named_reply_=false;return n;
}
#ifndef BROTRACKER_BTT_STOPPED_LOAD
bool StoppedLoad::TargetCommand(std::string_view line,bool ready,char* reply,unsigned capacity) noexcept {
    uint32_t id=0;char path[256];
    if(!ParseBttTargetRequest(line,id,path,sizeof(path)))return false;
    const auto status=InspectTarget(id,path,ready);
    if(capacity)reply[0]=0;
    if(status!=BttTargetStatus::Pending)FormatBttTargetReply({id,status},path,reply,capacity);
    return true;
}
#endif
BttTargetStatus StoppedLoad::InspectTarget(uint32_t id,const char* path,bool ready) noexcept {
    if(!id || !path || !ValidBttTarget(path,BTT_BACKING_DIRECTORY))return BttTargetStatus::Rejected;
    if(!ready || Busy() || upload_owned_ || ExportActive() || PrivateCleanupPending() ||
       private_scanning_ || private_code_!=Code::Ok || input_.isOpen())return BttTargetStatus::Busy;
    ReleaseDocument();std::strcpy(path_,path);target_facts_={id,BttTargetStatus::Pending};
    bytes_=offset_=0;target_phase_=1;target_reply_=false;return BttTargetStatus::Pending;
}
unsigned StoppedLoad::read(uint32_t at,void* p,unsigned n) const {
    auto& file=const_cast<FsFile&>(input_);SdReadScope lease;
    return lease && file.isOpen() && file.size()==bytes_ && n<=512 && at<=bytes_ && n<=bytes_-at &&
        file.seekSet(at) && file.read(p,n)==int(n) && !file.getError()?n:0;
}
void StoppedLoad::StepTarget(bool ready) noexcept {
    if(target_phase_>=5)return; // Completion or explicitly quarantined close.
    if(!ready){target_facts_.status=BttTargetStatus::Busy;target_phase_=4;return;}
    if(target_phase_==1) {
        SdReadScope lease;if(!lease){target_facts_.status=BttTargetStatus::Busy;target_phase_=4;return;}
        // Same checked existence distinction as the production BTT session reader:
        // an SD error (including a latched earlier error) is never absence.
        if(!SD.sdfs.card() || SD.sdfs.card()->errorCode()){target_facts_.status=BttTargetStatus::Io;target_phase_=4;return;}
        const bool exists=SD.sdfs.exists(path_);
        if(SD.sdfs.card()->errorCode())target_facts_.status=BttTargetStatus::Io;
        else if(!exists)target_facts_.status=BttTargetStatus::Absent;
        else if(!input_.open(path_,O_RDONLY))target_facts_.status=BttTargetStatus::Io;
        else if(input_.isDirectory())target_facts_.status=BttTargetStatus::Directory;
        else if(input_.size()<32 || input_.size()>FsBackings::kMaxBytes)target_facts_.status=BttTargetStatus::Invalid;
        else {bytes_=uint32_t(input_.size());target_facts_.raw_crc=0xffffffffu;target_phase_=2;return;}
        target_phase_=4;return;
    }
    if(target_phase_==2) {
        const auto n=std::min<uint32_t>(512,bytes_-offset_);
        if(read(offset_,work_.block.data(),n)!=n){target_facts_.status=BttTargetStatus::Io;target_phase_=4;return;}
        target_facts_.raw_crc=BttExportCrc(target_facts_.raw_crc,work_.block.data(),n);offset_+=n;
        if(offset_==bytes_){target_facts_.raw_crc^=0xffffffffu;target_phase_=3;}return;
    }
    if(target_phase_==3) {
        // Existing full validator is synchronous. No second index or file bank.
        const auto result=Validate(ReaderOwner::Pin(*this),document_,work_);
        target_facts_.status=result==Result::Ok?BttTargetStatus::Valid:result==Result::Io || result==Result::Backing?BttTargetStatus::Io:BttTargetStatus::Invalid;
        if(result==Result::Ok){target_facts_.length=document_.saved_bytes;target_facts_.btt_crc=document_.whole_crc;}
        ReleaseDocument();target_phase_=4;return;
    }
    if(target_phase_==4) {
        if(target_refs_ || !CloseInput()){target_facts_.status=BttTargetStatus::Io;target_phase_=5;}
        else target_phase_=6;
        target_reply_=true;
    }
}
#ifndef BROTRACKER_BTT_STOPPED_LOAD
unsigned StoppedLoad::TargetReply(char* out,unsigned capacity) noexcept {
    if(!target_reply_)return 0;
    if(!target_facts_.id){ConsumeTargetReply();return 0;}
    const auto n=FormatBttTargetReply(target_facts_,path_,out,capacity);
    if(n)ConsumeTargetReply();return n;
}
#endif
bool StoppedLoad::CanEdit(const RealtimePattern& p) const noexcept {
    if(upload_owned_ || !RetainsTune() || Busy() || private_scanning_ || private_code_==Code::Io || backings_.RetirementPending() || ExportActive() || SaveRecoveryPending() || PlaybackBlocked() ||
       accepted_generation_==UINT32_MAX ||
#ifndef BTT_RAM_SESSION
       p.active_rows!=edit_pattern_.active_rows ||
#endif
       !RuntimeRowsSupported(p.active_rows) || p.active_channels!=edit_pattern_.active_channels)return false;
    for(unsigned r=0;r<p.active_rows;++r)for(unsigned c=0;c<p.active_channels;++c) {
        const auto slot=p.cells[r][c].instrument;
        if(slot!=kNoInstrumentUpdate && !StableId(slot))return false;
    }
    return true;
}
bool StoppedLoad::AcceptEdits(const RealtimePattern& p) noexcept {
    if(!CanEdit(p))return false;
    edit_pattern_=p;edit_dirty_=true;digest_generation_=0;++accepted_generation_;return true;
}
void StoppedLoad::AcceptTempo(uint32_t bpm) noexcept {
    if(upload_owned_ || !RetainsTune() || Busy() || private_scanning_ || private_code_==Code::Io || backings_.RetirementPending() || ExportActive() || PlaybackBlocked() || !ValidInteractiveTempo(bpm) || bpm==edit_tempo_)return;
    edit_tempo_=bpm;edit_dirty_=true;digest_generation_=0;
    if(accepted_generation_!=UINT32_MAX)++accepted_generation_;
}
bool StoppedLoad::SnapshotEdits() noexcept {
#ifdef BTT_RAM_SESSION
    // Device previews are not a complete musical authority. BTX snapshots are.
    return !edit_dirty_;
#else
    if(private_scanning_ || private_code_==Code::Io || backings_.RetirementPending())return false;
    if(edit_candidate_live_)return false; // Retain uncertain ownership; never replay IO.
    if(!edit_dirty_)return true;
    ReleaseDocument();UsePattern();
    auto result=Validate(AcceptedBacking(),document_,work_);
    if(result==Result::Ok && document_.whole_crc!=AcceptedCrc())result=Result::Backing;
    if(result==Result::Ok)result=Materialize(document_,accepted_pattern_,buffers_.pattern,work_);
    if(result==Result::Ok) {
        auto& p=buffers_.pattern;
        if(p.rows!=edit_pattern_.active_rows || p.channels!=edit_pattern_.active_channels)result=Result::Invalid;
        else for(unsigned r=0;r<p.rows;++r)for(unsigned c=0;c<p.channels;++c) {
            const auto i=r*p.channels+c;const auto cell=edit_pattern_.cells[r][c];
            p.notes[i]=cell.note;p.timing[i]=static_cast<uint8_t>(edit_pattern_.note_off_timing[r][c]);
            p.instruments[i]=cell.instrument==kNoInstrumentUpdate?0:StableId(cell.instrument);
        }
    }
    if(result!=Result::Ok){ReleaseDocument();return false;}
    FsBackings::Output output;ReaderOwner candidate;
    auto code=backings_.CreateFresh(output,edit_candidate_);
    FsBackings::Resources resources;edit_candidate_live_=backings_.InspectResources(edit_candidate_,resources);
    if(code==Code::Ok) {
        result=Rewrite(document_,output,work_,edit_tempo_,accepted_pattern_,&buffers_.pattern);
        if(result==Result::Ok && output.Finish(candidate)==Code::Ok) {
            Document checked;
            result=Validate(candidate,checked,work_);
            if(result==Result::Ok) {
                struct Compare final:Writer {
                    const Reader& r;
                    explicit Compare(const Reader& source):r(source){}
                    const void* identity()const override{return this;}
                    bool resize(uint32_t n)override{return n==r.size();}
                    unsigned write(uint32_t at,const void* p,unsigned n)override {
                        uint8_t bytes[512];return n<=512 && r.read(at,bytes,n)==n && !std::memcmp(p,bytes,n)?n:0;
                    }
                } compare(*candidate);
                result=Rewrite(document_,compare,work_,edit_tempo_,accepted_pattern_,&buffers_.pattern);
            }
            checked.backing.reset();
            if(result==Result::Ok) {
                ReleaseDocument();const auto previous=edited_token_;const bool had_previous=bool(edited_);
                edited_=std::move(candidate);edited_token_=edit_candidate_;edited_crc_=checked.whole_crc;
                edit_candidate_live_=false;edit_dirty_=false;
                private_pending_=true;
#ifdef BTT_RAM_SESSION
    private_pending_=false;
#endif
#ifdef BTT_WORKING_FILES
                private_scanning_=true;
                sealed_.reset();recovered_.reset();
                if(owners_[active_].backing() && !owners_[active_].RelinquishBacking())return false;
                if(token_live_[active_]) {
                    if(backings_.Discard(tokens_[active_])!=Code::Ok)(void)backings_.Retire(tokens_[active_]);
                    token_live_[active_]=false;
                }
#endif
                if(had_previous && backings_.Discard(previous)!=Code::Ok) {
                    (void)backings_.Retire(previous);private_pending_=true;private_code_=Code::Busy;return false;
                }
                return true;
            }
        }
    }
    (void)output.Cancel();candidate.reset();ReleaseDocument();
    // A quarantine is ambiguous: keep its wrapper/artifact and block later IO.
    if(edit_candidate_live_ && backings_.InspectResources(edit_candidate_,resources) && !resources.quarantined &&
       backings_.Discard(edit_candidate_)==Code::Ok)edit_candidate_live_=false;
    return false;

#endif
}
void StoppedLoad::UsePattern() noexcept {
    if(comparing_) {buffers_.comparison.~Document();new(&buffers_.pattern) Pattern;comparing_=false;}
}
void StoppedLoad::UseComparison() noexcept {
    if(!comparing_) {buffers_.pattern.~Pattern();new(&buffers_.comparison) Document;comparing_=true;}
}
SaveReport StoppedLoad::SavedStatus(uint32_t id) const noexcept {
    if(id && id==transaction_.id)return transaction_;
    if(id && id==last_save_.id)return last_save_;
    SaveReport report;report.id=id;report.reason="unknown-request";return report;
}
SaveReport StoppedLoad::Save(uint32_t id,bool ready) noexcept {
#ifdef BTT_RAM_SESSION
    (void)ready;SaveReport r;r.id=id;r.reason="host-snapshot-required";return r;
#else
    SaveReport report;report.id=id;
    if(!id || id<last_save_.id) {report.reason="stale-request";return report;}
    if(id==last_save_.id)return last_save_; // Includes rejected requests; never re-execute.
    if(ready && edit_candidate_live_ && !Busy() && !ExportActive()) {
        report.status=SaveStatus::RecoveryRequired;report.outcome=SaveOutcome::CleanupRequired;
        report.reason="edit-snapshot-recovery";return transaction_=last_save_=report;
    }
    const char* rejected=upload_owned_?"upload-owned":!ready?"not-settled":ExportActive()?"export-busy":Busy()?"load-busy":SaveRecoveryPending()?"save-recovery":
        !RetainsTune()?"no-retained-tune":!active_path_[0]?"no-saved-destination":std::strlen(active_path_)>245?"path-capacity":nullptr;
    if(rejected){report.reason=rejected;return last_save_=report;}
    if(!SnapshotEdits()) {
        report.status=edit_candidate_live_?SaveStatus::RecoveryRequired:SaveStatus::Failed;
        report.outcome=edit_candidate_live_?SaveOutcome::CleanupRequired:SaveOutcome::Failed;
        report.reason="edit-snapshot";return transaction_=last_save_=report;
    }
    // Rebuild the complete index from the active accepted immutable snapshot.
    // No runtime projection is consulted and the active owner's pins stay put.
    ReleaseDocument();UseComparison();
    auto validated=Validate(AcceptedBacking(),document_,work_);
    // Keep the original acceptance fingerprint, even though the index is
    // rebuilt. A substituted valid document must not become a new Save source.
    if(validated==Result::Ok && document_.whole_crc!=AcceptedCrc())validated=Result::Backing;
    if(validated!=Result::Ok) {
        report.status=SaveStatus::Failed;report.detail=validated;report.reason="source-validation";
    } else {
        report.outcome=save_.Run(document_,backings_,edited_?edited_token_:tokens_[active_],active_path_,buffers_.comparison,work_,true);
        report.cause=save_.cause();report.detail=save_.detail();
        if(report.outcome==SaveOutcome::Invalid || report.outcome==SaveOutcome::Busy) {
            report.cause=report.outcome;report.detail=report.outcome==SaveOutcome::Invalid?Result::Backing:Result::Io;
        }
        report.committed=report.outcome==SaveOutcome::Saved || report.outcome==SaveOutcome::BackupRetained;
        switch(report.outcome) {
        case SaveOutcome::Saved:report.status=SaveStatus::Saved;report.reason="ok";break;
        case SaveOutcome::BackupRetained:report.status=SaveStatus::BackupRetained;report.reason="backup-retained";break;
        case SaveOutcome::Collision:case SaveOutcome::RollbackFailed:case SaveOutcome::CleanupRequired:
            report.status=SaveStatus::RecoveryRequired;report.reason="recovery-required";break;
        case SaveOutcome::Busy:case SaveOutcome::Invalid:
            report.status=SaveStatus::Rejected;report.reason="backend-rejected";break;
        default:report.status=SaveStatus::Failed;report.reason="save-failed";break;
        }
    }
    if(report.status==SaveStatus::Saved)btt_generation_=accepted_generation_;
    ReleaseDocument(); // Immutable active backing stays unchanged even on success.
    transaction_=last_save_=report;return report;

#endif
}
RecoveryReport StoppedLoad::Recover(uint32_t id,uint32_t target,bool ready) noexcept {
    RecoveryReport report{id,target,RecoveryStatus::Rejected,"stale-request"};
    if(named_.state==BttCommitState::Pending || named_.state==BttCommitState::Recovery){report.reason="named-commit-owned-recovery";return report;}
    if(!id || id<last_recovery_.id)return report;
    if(id==last_recovery_.id) {
        if(target==last_recovery_.target)return last_recovery_;
        report.reason="request-mismatch";return report;
    }
    if(!target || target!=transaction_.id)report.reason="unknown-save";
    else if(!ready || Busy() || ExportActive())report.reason="not-settled";
    else if(transaction_.outcome==SaveOutcome::Collision)report.reason="unowned-artifacts";
    else if(edit_candidate_live_ && backings_.Discard(edit_candidate_)!=Code::Ok) {
        report.status=RecoveryStatus::Required;report.reason="edit-snapshot-recovery";
    }
    else if(edit_candidate_live_) {
        edit_candidate_live_=false;report.status=RecoveryStatus::Cleaned;report.reason="cleaned";
    }
    else if(save_.Cleanup(true)){report.status=RecoveryStatus::Cleaned;report.reason="cleaned";}
    else {report.status=RecoveryStatus::Required;report.reason="recovery-required";}
    return last_recovery_=report;
}
PatternFileResult StoppedLoad::Checkpoint(WorkingSession& metadata,bool ready) noexcept {
#ifdef BTT_RAM_SESSION
    (void)metadata;(void)ready;return PatternFileResult::Unsupported; // Host snapshot required.
#else
    if(upload_owned_ || !ready || Busy() || ExportActive() || SaveRecoveryPending() || !RetainsTune())return PatternFileResult::Busy;
    // Do not snapshot edits, invalidate lineage or replace the selected recovery
    // authority while sibling cleanup is still in progress.
    if(session_.RecoveryPending())return session_.RecoveryBlocked()?PatternFileResult::RecoveryRequired:PatternFileResult::Busy;
    if(session_generation_!=accepted_generation_)metadata.lineage_persisted=false;
    if(!SnapshotEdits())return edit_candidate_live_?PatternFileResult::RecoveryRequired:PatternFileResult::Io;
    ReleaseDocument();UseComparison();
    auto result=Validate(AcceptedBacking(),document_,work_);
    if(result!=Result::Ok || document_.whole_crc!=AcceptedCrc()) {ReleaseDocument();return PatternFileResult::Invalid;}
    if(!metadata.lineage[0]) {
        char id[33];std::snprintf(id,sizeof(id),"%08lx%08lx%08lx%08lx",(unsigned long)document_.whole_crc,
            (unsigned long)document_.saved_bytes,(unsigned long)accepted_pattern_,(unsigned long)accepted_generation_);
        metadata.EstablishLineage(id); // Content/generation fallback when no terminal claim exists.
    }
    BttSessionInfo info;info.view=metadata.view;info.mute=metadata.mute_mask;
    std::memcpy(info.lineage,metadata.lineage,sizeof(info.lineage));std::strcpy(info.destination,active_path_);info.pattern=accepted_pattern_;
    const auto saved=session_.Checkpoint(document_,info,buffers_.comparison,work_);
    ReleaseDocument();
    if(saved==PatternFileResult::BackupRetained){session_.RecoverSelected(false);private_pending_=true;}
    if(saved==PatternFileResult::RecoveryRequired){session_.RecoverSelected(true);private_pending_=true;}
    if(saved==PatternFileResult::Ok){metadata.lineage_persisted=true;session_generation_=accepted_generation_;}
    return saved;

#endif
}
PatternFileResult StoppedLoad::RestoreSession(const char* path,WorkingSession& metadata) noexcept {
#ifdef BTT_RAM_SESSION
    session_recognized_=false;
    if(upload_owned_ || Busy() || RetainsTune())return PatternFileResult::Busy;
    UsePattern();ReleaseDocument();CompleteSessionInfo info;
    auto result=direct_files_[0].Open(path,true,document_,work_,&info);
    // Distinguish complete wrappers from legacy session formats without guessing.
    session_recognized_=result!=PatternFileResult::Missing && result!=PatternFileResult::Unsupported;
    if(result!=PatternFileResult::Ok){ReleaseDocument();if(!direct_files_[0].Close())return PatternFileResult::RecoveryRequired;return result;}
    staging_=0;direct_sources_session_[0]=true;recovered_=document_.backing;
    // Lossless recovery is now established, even if runtime admission fails.
    active_=0;accepted_generation_=1;accepted_pattern_=info.pattern;maps_[0].whole_crc=info.crc;
    session_generation_=accepted_generation_;btt_generation_=0;
    std::strcpy(active_path_,info.destination);pattern_id_=info.pattern;tempo_=document_.bpm;
    metadata.view=info.view;metadata.mute_mask=info.mute;metadata.RestoreLineage(info.lineage);
    playback_blocked_=true;reason_=document_.major==kNativeVersion?"session-runtime-blocked":"session-btt-version-migration-required";phase_=LoadPhase::Complete;
    if(document_.major==kNativeVersion && ValidInteractiveTempo(tempo_) && owners_[0].Begin(document_,{pattern_id_,{}},work_,buffers_.pattern,scratch_)==Result::Ok) {
        bool supported=RuntimeRowsSupported(buffers_.pattern.rows) && buffers_.pattern.channels<=kRealtimePatternChannelCapacity;
        for(unsigned i=0;i<buffers_.pattern.rows*buffers_.pattern.channels;++i)
            for(unsigned fx=0;fx<3;++fx)supported&=!buffers_.pattern.fx[i][fx];
        if(supported) {
            // Boot-only bounded admission: no audio callbacks or transport yet.
            Admission state=Admission::Progress;
            for(unsigned i=0;i<8192 && (state==Admission::Progress || state==Admission::Scanned);++i) {
                (void)sources_.Service();state=owners_[0].Step(sources_,scratch_);
            }
            if(state==Admission::Ready && Project()) {playback_blocked_=false;boot_projection_=true;reason_="session-restored";}
            else reason_="session-resources-unavailable";
        } else reason_="session-effects-or-geometry-unsupported";
    }
    // Project failure uses the ordinary load-failure path; boot retains music.
    phase_=LoadPhase::Complete;ReleaseDocument();
    edit_pattern_=projection_;edit_tempo_=tempo_;edit_dirty_=false;
    private_pending_=private_scanning_=false;
    return PatternFileResult::Ok;
#else
    session_recognized_=false;
    if(upload_owned_ || Busy() || RetainsTune() || token_live_[0] || token_live_[1])return PatternFileResult::Busy;
    UsePattern();ReleaseDocument();BttSessionInfo info;
    auto result=session_.Open(path,info,document_,work_);session_recognized_=session_.recognized();
    if(!std::strcmp(path,kSessionPath)) {
        canonical_invalid_=result==PatternFileResult::Invalid;
        canonical_missing_=result==PatternFileResult::Missing;
    }
    const auto close=[&](){ReleaseDocument();return session_.FinishRead();};
    if(result!=PatternFileResult::Ok){
        if(session_recognized_)session_.RecoverSelected(true); // No selected authority: preserve recovery evidence.
        if(!close())return PatternFileResult::RecoveryRequired;
        return result;
    }
    // Snapshot the committed body into ordinary owned immutable backing. Never
    // retain a pathname into a mutable canonical/candidate/previous transaction.
    bool directory=false;
    {LoadWriteScope lease;directory=lease && (SD.sdfs.exists(BTT_BACKING_DIRECTORY) || SD.sdfs.mkdir(BTT_BACKING_DIRECTORY,true));}
    if(!directory){close();return PatternFileResult::Io;}
    staging_=0;
    auto created=backings_.CreateFresh(output_,tokens_[0]);
    FsBackings::Resources resources;token_live_[0]=backings_.InspectResources(tokens_[0],resources);
    bool copied=created==Code::Ok;
    for(uint32_t at=0;copied && at<info.bytes;) {
        const auto n=std::min<uint32_t>(512,info.bytes-at);
        copied=document_.backing->read(at,work_.block.data(),n)==n && output_.write(at,work_.block.data(),n)==n;at+=n;
    }
    const bool closed=close();
    const bool sealed=copied && closed && output_.Finish(recovered_)==Code::Ok;
    if(!sealed) {
        (void)output_.Cancel();recovered_.reset();
        if(token_live_[0] && backings_.Discard(tokens_[0])==Code::Ok)token_live_[0]=false;
        return created==Code::Capacity || created==Code::NamespaceExhausted?PatternFileResult::ResourceCapacity:PatternFileResult::RecoveryRequired;
    }
    if(Validate(recovered_,document_,work_)!=Result::Ok || document_.whole_crc!=info.crc || document_.saved_bytes!=info.bytes) {
        close();recovered_.reset();if(backings_.Discard(tokens_[0])==Code::Ok)token_live_[0]=false;return PatternFileResult::Invalid;
    }
    // Lossless recovery is now established, even if runtime admission fails.
    active_=0;accepted_generation_=1;accepted_pattern_=info.pattern;maps_[0].whole_crc=info.crc;
    session_generation_=accepted_generation_;btt_generation_=0;
    std::strcpy(active_path_,info.destination);pattern_id_=info.pattern;tempo_=document_.bpm;
    metadata.view=info.view;metadata.mute_mask=info.mute;metadata.RestoreLineage(info.lineage);
    playback_blocked_=true;reason_="session-runtime-blocked";phase_=LoadPhase::Complete;
    if(ValidInteractiveTempo(tempo_) && owners_[0].Begin(document_,{pattern_id_,{}},work_,buffers_.pattern,scratch_)==Result::Ok) {
        bool supported=RuntimeRowsSupported(buffers_.pattern.rows) && buffers_.pattern.channels<=kRealtimePatternChannelCapacity;
        for(unsigned i=0;i<buffers_.pattern.rows*buffers_.pattern.channels;++i)
            for(unsigned fx=0;fx<3;++fx)supported&=!buffers_.pattern.fx[i][fx];
        if(supported) {
            // Boot-only bounded admission: no audio callbacks or transport yet.
            Admission state=Admission::Progress;
            for(unsigned i=0;i<8192 && (state==Admission::Progress || state==Admission::Scanned);++i) {
                (void)sources_.Service();state=owners_[0].Step(sources_,scratch_);
            }
            if(state==Admission::Ready && Project()) {playback_blocked_=false;boot_projection_=true;reason_="session-restored";}
            else reason_="session-resources-unavailable";
        } else reason_="session-effects-or-geometry-unsupported";
    }
    // Project failure uses the ordinary load-failure path; boot retains music.
    phase_=LoadPhase::Complete;ReleaseDocument();
    edit_pattern_=projection_;edit_tempo_=tempo_;edit_dirty_=false;
    session_.RecoverSelected(!std::strcmp(path,kSessionPreviousPath),canonical_invalid_,canonical_missing_);private_pending_=true;
#ifdef BTT_WORKING_FILES
    private_scanning_=true;
#endif
    return PatternFileResult::Ok;

#endif
}
void StoppedLoad::ServicePrivate(bool ready) noexcept {
#ifdef BTT_RAM_SESSION
    (void)ready;private_pending_=private_scanning_=false;
#else
    if(!ready || BackingRelocationActive() || TargetActive() || (phase_>=LoadPhase::Open && phase_<=LoadPhase::Cleanup) || ExportActive() || !RetainsTune() || SaveRecoveryPending() || private_code_==Code::Io)return;
    if(backings_.RetirementPending()) {
        private_code_=backings_.RetirementStep();return;
    }
    if(session_.RecoveryPending()) {
        // Selection/validation precedes retirement of any recovery siblings.
        private_code_=session_.RecoveryStep();return;
    }
    if(!private_pending_)return;
#ifdef BTT_WORKING_FILES
    if(backings_.AtPath(edited_?edited_token_:tokens_[active_],kBttCurrentWork)) {
        private_pending_=private_scanning_=false;private_code_=Code::Ok;return;
    }
    // Validate only the two exact reserved names once. No root/legacy scan and
    // no deletion of conflicting/unknown bytes. Session recovery ran first.
    if(pair_check_<2) {
        const char* path=pair_check_?kBttPreviousWork:kBttCurrentWork;
        bool present=false;
        {
            SdReadScope lease;if(!lease)return;
            if(!SD.sdfs.card() || SD.sdfs.card()->errorCode()){private_code_=Code::Io;return;}
            present=SD.sdfs.exists(path);
            if(SD.sdfs.card()->errorCode()){private_code_=Code::Io;return;}
            if(present && (!input_.open(path,O_RDONLY) || input_.isDirectory() || !input_.size() || input_.size()>FsBackings::kMaxBytes)){
                private_code_=Code::Io;return;
            }
            if(present)bytes_=uint32_t(input_.size());
        }
        if(present) {
            target_phase_=1;
            const auto checked=Validate(ReaderOwner::Pin(*this),document_,work_);ReleaseDocument();target_phase_=0;
            if(!CloseInput() || checked!=Result::Ok){private_code_=Code::Io;return;}
            pair_present_|=uint8_t(1u<<pair_check_);
        }
        if(++pair_check_==2)backings_.AuthorizePair(pair_present_&1,pair_present_&2);
        return;
    }
    private_scanning_=false;private_code_=Code::Ok;
    const auto code=BeginBackingRelocation(kBttCurrentWork,ready);
    if(!BackingRelocationActive()) {
        private_scanning_=true;
        if(code!=Code::Busy)private_code_=Code::Io;
    }
    return;
#else
    private_code_=Code::Busy;
    if(private_restart_) {
        if(backings_.SweepHandlePending()) {
            if(backings_.SweepStep(input_,reinterpret_cast<char*>(work_.block.data()),work_.block.size())==Code::Io)private_code_=Code::Io;
            return;
        }
        if(!CloseInput()){private_code_=Code::Io;return;}
        private_scanning_=private_restart_=false;return;
    }
    if(!private_scanning_) {
        LoadWriteScope lease;if(!lease)return;
        if(input_.isOpen() || !input_.open(BTT_BACKING_DIRECTORY,O_RDONLY) || !input_.isDirectory()) {
            private_code_=Code::Io;return;
        }
        backings_.StartSweep();private_scanning_=true;return;
    }
    const auto code=backings_.SweepStep(input_,reinterpret_cast<char*>(work_.block.data()),work_.block.size());
    if(code==Code::Io){private_code_=Code::Io;return;}
    if(code==Code::Ok) {
        if(!CloseInput()){private_code_=Code::Io;return;}
        private_scanning_=private_pending_=false;private_code_=Code::Ok;
    }
#endif

#endif
}
bool StoppedLoad::CloseInput() noexcept {
    if(!input_.isOpen())return true;
    LoadWriteScope lease;
    return lease && input_.close();
}
#ifdef BTT_RAM_SESSION
bool StoppedLoad::InspectCanonical(CompleteSessionInfo& info,uint32_t& stamp,unsigned& ordinal) noexcept {
    if(Busy() || upload_owned_ || ExportActive() || PrivateCleanupPending())return false;
    auto& reader=direct_files_[active_==0?1:0];
    ReleaseDocument();
    const auto result=reader.Open(kSessionPath,true,document_,work_,&info,&stamp);
    ordinal=0;
    if(result==PatternFileResult::Ok)for(unsigned i=0;i<document_.count;++i) {
        const auto& entry=document_.entries[i];
        if(std::memcmp(entry.type,"PATT",4))continue;
        ++ordinal;
        if(entry.id==info.pattern)break;
    }
    ReleaseDocument();
    return reader.Close() && result==PatternFileResult::Ok;
}
bool StoppedLoad::BeginCanonical(uint32_t pattern,uint32_t stamp,bool ready) noexcept {
    if(!pattern || PrivateCleanupPending() || !Begin("checkpoint-recovery",pattern,ready))return false;
    canonical_recovery_=true;canonical_stamp_=stamp;return true;
}
bool StoppedLoad::FinishCanonical(WorkingSession& session) noexcept {
    if(!canonical_recovery_)return false;
    canonical_recovery_=false;
    if(phase_!=LoadPhase::Complete)return false;
    recovered_=owners_[active_].backing();
    session_generation_=accepted_generation_;
    session.view=canonical_view_;session.mute_mask=canonical_mute_;
    session.RestoreLineage(canonical_lineage_);
    return true;
}
#endif
bool StoppedLoad::Begin(const char* path,uint32_t initial_pattern,bool ready,BttLoadIdentity request,const ExpectedArtifact* expected) noexcept {
    if(upload_owned_ || !ready || Busy() || private_scanning_ || private_code_==Code::Io || backings_.RetirementPending() || ExportActive() || accepted_generation_==UINT32_MAX || SaveRecoveryPending() || !path || !ValidSamplePath(path))return false;
#ifdef BTT_RAM_SESSION
    // The old registry root is now a normal Tune directory. Keep only the
    // actual internal paths/namespaces reserved; all readiness/owner gates above
    // still apply to this explicit Load.
    if(BttWorkReserved(path) || BttReservedPath(path,"/BroTracker/.btt-load") ||
       BttReservedPath(path,"/BroTracker/.btt-prototype"))return false;
#else
    // The reserved registry namespace is never an arbitrary input domain.
    // FAT names are case-insensitive; rejecting only literal spelling could
    // allow retirement of an old snapshot to remove a requested "original".
    const char* directory=
#ifdef BTT_WORKING_FILES
        "/BroTracker/.btt-load"+1;
#else
        BTT_BACKING_DIRECTORY+1;
#endif
    const auto lower=[](char c){return c>='A' && c<='Z'?char(c-'A'+'a'):c;};
    unsigned prefix=0;
    while(directory[prefix] && path[prefix] && lower(directory[prefix])==lower(path[prefix]))++prefix;
    if(!directory[prefix] && (!path[prefix] || path[prefix]=='/'))return false;
#endif
    staging_=active_==0?1:0;
    if(token_live_[staging_] || !owners_[staging_].CanDestroy() || input_.isOpen())return false;
#ifdef BTT_RAM_SESSION
    canonical_recovery_=false;
#endif
    expected_artifact_=expected!=nullptr;expected_=expected?*expected:ExpectedArtifact{};
    definitions_.Reset(false);bindings_={};ReleaseDocument();sealed_.reset();UsePattern();
    new_tune_=new_session_pending_=false;
    digest_request_=request;digest_generation_=0;boot_projection_=false;
    bytes_=offset_=publication_=omitted_=0;pattern_id_=initial_pattern;tempo_=0;
    fresh_attempts_=0;
    if(path!=path_)std::strcpy(path_,path);committed_cleanup_=false;reason_="pending";phase_=LoadPhase::Open;return true;
}
bool StoppedLoad::BeginNew(unsigned rows,const char* identity,bool ready) noexcept {
    Bulk::Id decoded{};
    return identity && rows==kNativeRows && BttCommitId(identity,decoded) && BeginNew(decoded,ready);
}
bool StoppedLoad::BeginNew(const Bulk::Id& identity,bool ready) noexcept {
    if(identity==Bulk::Id{})return false;
    if(!Begin("new-tune",1,ready))return false;
    new_tune_=true;new_rows_=kNativeRows;path_[0]=0;
    std::memcpy(new_identity_,identity.data(),identity.size());
    return true;
}
PatternFileResult StoppedLoad::CheckpointNew(WorkingSession& metadata) noexcept {
#ifdef BTT_RAM_SESSION
    (void)metadata;new_session_pending_=false;return PatternFileResult::Ok; // Host coalesced checkpoint owns persistence.
#else
    if(!new_session_pending_ || Busy())return PatternFileResult::Busy;
    metadata.view={};metadata.RestoreLineage();
    const auto result=Checkpoint(metadata,true);
    if(result==PatternFileResult::Busy)return result;
    new_session_pending_=false;
    if(result!=PatternFileResult::Ok){phase_=LoadPhase::Failed;reason_="new-tune-session-save-failed";}
    return result;

#endif
}
bool StoppedLoad::Cancel() noexcept {
    if(BackingRelocationActive())return false; // Needs explicit settled backing cancellation.
    if(TargetActive()) {
        if(target_phase_==5)return false;
        target_facts_.status=BttTargetStatus::Busy;target_phase_=4;return true;
    }
    if(phase_==LoadPhase::Submitted || committed_cleanup_)return false; // No rollback after publication.
    if(!Busy())return true;
    Fail("cancelled");return true;
}
void StoppedLoad::Cleanup() noexcept {
    if(!CloseInput())return; // Quarantined wrapper remains owned, retry explicitly/next turn.
    if(owners_[staging_].Discard()!=Code::Ok)return;
    definitions_.Reset(false);bindings_={};sealed_.reset();ReleaseDocument();
    (void)output_.Cancel();
    if(token_live_[staging_]) {
        if(backings_.Discard(tokens_[staging_])!=Code::Ok)return;
        token_live_[staging_]=false;
    }
#ifdef BTT_RAM_SESSION
    if(!direct_files_[staging_].Close()){private_code_=Code::Io;return;}
#endif
    phase_=committed_cleanup_?LoadPhase::Complete:LoadPhase::Failed;
    if(committed_cleanup_){committed_cleanup_=false;reason_="ok";}
}
void StoppedLoad::Step(bool ready) noexcept {
    if(import_scratch_)return;
    if(BackingRelocationActive()){(void)StepBackingRelocation(ready);return;}
    if(named_.state==BttCommitState::Pending){StepNamed(ready);return;}
    if(TargetActive()){StepTarget(ready);return;}
    if(upload_owned_){ServiceUploadCleanup(ready);return;}
    // Service advances at most one producer action and itself yields to refills.
    (void)sources_.Service();
    if(phase_==LoadPhase::Cleanup){if(ready)Cleanup();return;}
#ifdef BTT_WORKING_FILES
    if(phase_==LoadPhase::Complete && private_pending_){ServicePrivate(ready);return;}
#endif
    if(!Busy()){ServicePrivate(ready);return;}
    if(!Busy() || phase_==LoadPhase::Submitted || phase_==LoadPhase::Ready)return;
    if(!ready){Fail("device-no-longer-idle");return;}
    switch(phase_) {
    case LoadPhase::Open: {
#ifdef BTT_RAM_SESSION
        if(new_tune_) {
            if(!empty_sources_[staging_].Reset(new_rows_,new_identity_,kDefaultTempo,work_)){Fail("new-tune-compose");return;}
            sealed_=ReaderOwner::Pin(empty_sources_[staging_]);
        }else {
            CompleteSessionInfo info;uint32_t stamp=0;
            const auto result=direct_files_[staging_].Open(canonical_recovery_?kSessionPath:path_,
                canonical_recovery_,document_,work_,&info,&stamp);
            if(result==PatternFileResult::Unsupported){Fail("btt-required-unsupported");return;}
            if(result!=PatternFileResult::Ok){Fail("input-validation-or-io");return;}
            if(canonical_recovery_) {
                if(stamp!=canonical_stamp_ || info.pattern!=pattern_id_){Fail("checkpoint-changed");return;}
                std::strcpy(path_,info.destination);
                canonical_view_=info.view;canonical_mute_=info.mute;
                std::memcpy(canonical_lineage_,info.lineage,sizeof(canonical_lineage_));
            }
            direct_sources_session_[staging_]=canonical_recovery_;sealed_=document_.backing;ReleaseDocument();
        }
        phase_=LoadPhase::Validate;return;
#else
        LoadWriteScope lease;if(!lease)return;
        // SdFat mkdir fails when the final directory already exists. Reuse it
        // only after a checked directory open/close; a regular file is no namespace.
        // Keep this handle in input_ so a failed close stays owned for Cleanup.
        if((!SD.sdfs.exists(BTT_BACKING_DIRECTORY) && !SD.sdfs.mkdir(BTT_BACKING_DIRECTORY,true)) ||
           !input_.open(BTT_BACKING_DIRECTORY,O_RDONLY)) {Fail("input-open-or-namespace");return;}
        const bool directory=input_.isDirectory();
        if(!input_.close()){Fail("namespace-close-quarantine");return;}
        if(new_tune_) {if(!directory){Fail("input-open-or-namespace");return;}phase_=LoadPhase::Copy;return;}
        if(!directory || !input_.open(path_,O_RDONLY)) {Fail("input-open-or-namespace");return;}
        if(input_.isDirectory() || !input_.size() || input_.size()>FsBackings::kMaxBytes){Fail("input-size-capacity");return;}
        bytes_=static_cast<uint32_t>(input_.size());
        // Do not nest registry's SD write guard.
        phase_=LoadPhase::Copy;return;
#endif
    }
#ifndef BTT_RAM_SESSION
    case LoadPhase::Copy: {
        if(!token_live_[staging_]) {
            if(fresh_attempts_==FsBackings::kFreshAttempts){Fail("snapshot-namespace-exhausted");return;}
            ++fresh_attempts_;
            const auto result=backings_.CreateFreshStep(output_,tokens_[staging_]);
            if(result==Code::Occupied)return; // Yield after each positively occupied name.
            if(result!=Code::Ok){
                FsBackings::Resources resources;
                token_live_[staging_]=backings_.InspectResources(tokens_[staging_],resources);
                Fail(result==Code::NamespaceExhausted?"snapshot-namespace-exhausted":
                     result==Code::Capacity?"snapshot-resource-capacity":
                     result==Code::Busy?"snapshot-owner-busy":"snapshot-create-io");return;
            }
            token_live_[staging_]=true;return;
        }
        if(new_tune_) {
            if(WriteEmptyTune(output_,work_,new_rows_,new_identity_,kDefaultTempo)!=Result::Ok){Fail("new-tune-write");return;}
            phase_=LoadPhase::Seal;return;
        }
        const unsigned n=std::min<uint32_t>(work_.block.size(),bytes_-offset_);
        {
            SdReadScope lease;if(!lease)return;
            if(input_.size()!=bytes_ || !input_.seekSet(offset_) || input_.read(work_.block.data(),n)!=int(n) || input_.getError()){
                Fail("snapshot-read-or-source-change");return;
            }
        }
        if(output_.write(offset_,work_.block.data(),n)!=n){Fail("snapshot-write");return;}
        offset_+=n;if(offset_==bytes_)phase_=LoadPhase::Seal;return;
    }
    case LoadPhase::Seal:
        if(!CloseInput()){Fail("input-close-quarantine");return;}
        if(output_.Finish(sealed_)!=Code::Ok){Fail("snapshot-seal-or-reopen");return;}
        phase_=LoadPhase::Validate;return;
#endif
    case LoadPhase::Validate: {
        uint32_t raw_crc=0;
        const auto result=btt::Validate(sealed_,document_,work_,{},expected_artifact_?&raw_crc:nullptr);
        if(result!=Result::Ok){Fail(result==Result::Capacity?"btt-capacity":result==Result::Unsupported?"btt-required-unsupported":"btt-validation-or-io");return;}
#ifdef BTT_RAM_SESSION
        if(document_.major!=kNativeVersion){Fail("btt-version-migration-required");return;}
#endif
        if(expected_artifact_ && (document_.saved_bytes!=expected_.length || raw_crc!=expected_.raw_crc || document_.whole_crc!=expected_.btt_crc)) {
            Fail("expected-artifact-mismatch");return;
        }
        if(!ValidInteractiveTempo(document_.bpm)){Fail("unsupported-bpm");return;}
        tempo_=document_.bpm;fresh_attempts_=0;phase_=LoadPhase::Scan;return;
    }
    case LoadPhase::Scan:
        if(!pattern_id_) {
            // Explicit LOAD 0: first representable stored pattern, one candidate
            // per foreground turn, borrowing the existing decode scratch only.
            while(fresh_attempts_<document_.count) {
                const auto& e=document_.entries[fresh_attempts_++];if(std::memcmp(e.type,"PATT",4))continue;
                const auto result=Materialize(document_,e.id,buffers_.pattern,work_);
                if(result!=Result::Ok){Fail("initial-pattern-read");return;}
                bool supported=RuntimeRowsSupported(buffers_.pattern.rows) && buffers_.pattern.channels<=kRealtimePatternChannelCapacity;
                for(unsigned i=0;i<buffers_.pattern.rows*buffers_.pattern.channels;++i)
                    for(unsigned fx=0;fx<3;++fx)supported&=!buffers_.pattern.fx[i][fx];
                if(supported)pattern_id_=e.id;
                return;
            }
            Fail("no-supported-initial-pattern");return;
        }
        if(owners_[staging_].Begin(document_,{pattern_id_,{}},work_,buffers_.pattern,scratch_)!=Result::Ok){Fail("initial-pattern-or-definition-scan");return;}
        maps_[staging_].whole_crc=document_.whole_crc;
        if(!RuntimeRowsSupported(buffers_.pattern.rows) || buffers_.pattern.channels>kRealtimePatternChannelCapacity){Fail("runtime-pattern-capacity");return;}
        for(unsigned i=0;i<buffers_.pattern.rows*buffers_.pattern.channels;++i)
            for(unsigned slot=0;slot<3;++slot)if(buffers_.pattern.fx[i][slot]){Fail("initial-pattern-fx-unsupported");return;}
        ReleaseDocument();sealed_.reset(); // Candidate retains every original byte.
        phase_=LoadPhase::Prepare;return;
    case LoadPhase::Prepare: {
        const auto state=owners_[staging_].Step(sources_,scratch_);
        if(state==Admission::Ready)phase_=LoadPhase::Project;
        else if(state==Admission::Blocked || state==Admission::Io) {
            const auto& owner=owners_[staging_];
            const char* reason=owner.unresolved_requirements()?"unresolved-initial-instrument":"required-settings-or-path-unsupported";
            for(unsigned i=0;i<owner.count();++i) {
                const auto* d=owner.At(i);if(!d->required)continue;
                if(d->path_status==PathStatus::Capacity)reason="path-capacity";
                switch(d->source_status) {
                case SourceStatus::Missing:reason="sample-missing";break;
                case SourceStatus::Unsupported:reason="sample-format-unsupported";break;
                case SourceStatus::Capacity:reason="sample-capacity";break;
                case SourceStatus::PathCapacity:reason="path-capacity";break;
                case SourceStatus::Quarantined:reason="sample-close-quarantine";break;
                case SourceStatus::Io:reason="sample-io";break;
                case SourceStatus::StorageUnavailable:reason="sample-storage-unavailable";break;
                case SourceStatus::GenerationExhausted:reason="sample-generation-or-ticket-exhausted";break;
                case SourceStatus::Stale:reason="sample-generation-stale";break;
                default:break;
                }
            }
            Fail(reason);
        }
        return;
    }
    case LoadPhase::Project:
        if(Project())phase_=LoadPhase::Ready;
        return;
    default:return;
    }
}
bool StoppedLoad::Project() noexcept {
    const auto& pattern_=buffers_.pattern;
    auto& owner=owners_[staging_];
    definitions_.Reset(false);bindings_={};omitted_=0;maps_[staging_].count=0;
    for(unsigned i=0;i<owner.count();++i) {
        const auto* d=owner.At(i);const auto& saved=d->saved;
        // Runtime slots contain representable definitions only. Stable IDs for
        // every omitted definition and its exact settings remain in the owner.
        if(d->settings!=SettingStatus::Supported || (saved.type==1 && d->path_status!=PathStatus::Valid && d->path_status!=PathStatus::Owned)) {
            if(d->required){Fail("required-definition-unsupported");return false;}
            ++omitted_;continue;
        }
        const char* path=nullptr;
        if(saved.type==1) {
            const auto n=saved.resource_length-1;
            if(n>kSamplePathMaximum || owner.backing()->read(saved.resource_offset+1,scratch_.path,n)!=n){Fail("definition-path-io");return false;}
            scratch_.path[n]=0;path=scratch_.path;
        }
        const unsigned slot=definitions_.Count();
        if(!definitions_.Append(slot,saved.type,path,d->effective_midi,
            saved.type==1?SampleTuning{d->effective_root,d->effective_fine}:kDefaultSampleTuning)){
            Fail("runtime-definition-or-path-capacity");return false;
        }
        maps_[staging_].ids[slot]=saved.id;++maps_[staging_].count;
        VariableRateSampleBinding binding;binding.instrument=slot;
        binding.type=saved.type==1?InstrumentType::Sample:saved.type==2?InstrumentType::MIDI:InstrumentType::Synth;
        binding.midi_channel=d->effective_midi;
        if(saved.type==1) {
            if(!d->source)continue; // Unused Sample definition: saved, no runtime PCM.
            const char* source_path=nullptr;
            if(!sources_.Access(d->source.token(),binding.sample,source_path)){Fail("sample-generation-stale");return false;}
            binding.reference_note=d->effective_root;binding.fine_tune_cents=d->effective_fine;binding.sample_level_percent=80;
        }
        if(bindings_.count==kVariableRateSampleBindingCapacity){Fail("runtime-binding-capacity");return false;}
        bindings_.bindings[bindings_.count++]=binding;
    }
    projection_={};projection_.active_rows=pattern_.rows;projection_.active_channels=pattern_.channels;
    for(unsigned i=0;i<pattern_.rows*pattern_.channels;++i) {
        const auto cell=pattern_.At(i);unsigned slot=kNoInstrumentUpdate;
        if(cell.instrument) {
            slot=0;while(slot<definitions_.Count() && maps_[staging_].ids[slot]!=cell.instrument)++slot;
            if(slot==definitions_.Count()){Fail("initial-instrument-not-representable");return false;}
        }
        const unsigned row=i/pattern_.channels,channel=i%pattern_.channels;
        projection_.cells[row][channel]={cell.note,static_cast<uint8_t>(slot)};
        projection_.note_off_timing[row][channel]=static_cast<NoteOffTiming>(cell.timing);
    }
    if(VariableRatePatternPlayer::ValidateTune(projection_,bindings_)!=VariableRatePatternPlayerStatus::Success){Fail("initial-runtime-musical-projection");return false;}
    return true;
}
bool StoppedLoad::Submit(SelectedPatternBringUpControl& control,PatternPublication& publication,uint32_t now) noexcept {
    return control.StorageReady() && StageSubmission(publication,now) && EnqueueSubmission(control,publication);
}
bool StoppedLoad::StageSubmission(PatternPublication& publication,uint32_t now) noexcept {
    if(phase_!=LoadPhase::Ready || publication.Busy())return false;
    if(handoff_phase_==2 && (handoff_.generation!=accepted_generation_ || active_<0 ||
       maps_[active_].count!=maps_[staging_].count ||
       std::memcmp(maps_[active_].ids,maps_[staging_].ids,sizeof(maps_[active_].ids)))) {
        Fail("saved-context-instrument-map-changed");return false;
    }
    if(!StageStoredPattern(publication,projection_,tempo_,now)){Fail("publication-capacity-or-identity");return false;}
    return true;
}
bool StoppedLoad::EnqueueSubmission(SelectedPatternBringUpControl& control,PatternPublication& publication) noexcept {
    // Native BTT has no mute settings. Explicit Tune replacement starts unmuted;
    // an internal Save/Pattern-import handoff retains the same document's mask.
    if(control.SubmitStoppedTune(*publication.Frozen(),bindings_,publication.Identity(),tempo_,!SameDocumentHandoff(),true)!=PatternRequestStatus::Accepted){
        publication.Finish();Fail("publication-rejected");return false;
    }
    publication_=publication.Identity();phase_=LoadPhase::Submitted;return true;
}
uint32_t StoppedLoad::ComputeRuntimeDigest(const RealtimePattern& pattern,uint32_t bpm,
    const InstrumentDefinitions& definitions,const VariableRateSampleBindings& bindings,
    const RuntimeMap& map) const noexcept {
    BttRuntimeDigest digest(pattern.active_rows,pattern.active_channels,bpm);
    for(unsigned r=0;r<pattern.active_rows;++r)for(unsigned c=0;c<pattern.active_channels;++c) {
        const auto cell=pattern.cells[r][c];
        digest.Cell(cell.note,cell.instrument,unsigned(pattern.note_off_timing[r][c]));
    }
    digest.SlotCount(definitions.Count());
    unsigned next=0;
    for(unsigned slot=0;slot<definitions.Count();++slot) {
        const auto& definition=*definitions.At(slot);
        const auto* binding=next<bindings.count && bindings.bindings[next].instrument==slot ?
            &bindings.bindings[next++] : nullptr;
        const auto type=InstrumentTypeCode(binding?binding->type:definition.type);
        digest.Slot(map.ids[slot],type,binding!=nullptr,
            type==2?(binding?binding->midi_channel:definition.midi_channel):0,
            type==1?(binding?binding->reference_note:definition.tuning.root):0,
            type==1?(binding?binding->fine_tune_cents:definition.tuning.cents):0,
            type==1 && binding?binding->sample_level_percent:0,
            type==1?std::string_view(definition.resource):std::string_view{});
    }
    return digest.Value();
}
StoppedLoad::BootProof StoppedLoad::BootContextDigest(uint32_t generation,uint32_t pattern,
    const RealtimePattern& published,const RealtimePattern& working,uint32_t published_tempo,
    const PatternBringUpStatus& status,uint32_t& digest) const noexcept {
    if(!status.boot_configured || status.fault!=PatternFault::None ||
       status.transport!=PatternTransportState::Stopped || status.pending_preview_id || status.pending_tempo_id ||
       !RetainsTune() || Busy() || PlaybackBlocked() || generation!=accepted_generation_ ||
       pattern!=accepted_pattern_)return BootProof::Unavailable;
    // A settled replacement/edit is explicitly outside the boot lifetime even
    // if the two mirrors happen to contain equal cells again.
    if(generation!=1 || status.published_id || status.working_id ||
       !SamePattern(published,working) || published_tempo!=status.tempo)return BootProof::Diverged;
    if(!boot_projection_ ||
       published_tempo!=tempo_ || published_tempo!=edit_tempo_ || published_tempo!=status.published_tempo ||
       status.active_rows!=projection_.active_rows || status.active_channels!=projection_.active_channels ||
       !SamePattern(published,projection_) || !SamePattern(working,edit_pattern_))return BootProof::Unavailable;
    digest=ComputeRuntimeDigest(projection_,published_tempo,definitions_,bindings_,maps_[active_]);
    return BootProof::Matched;
}
StoppedLoad::BootProof StoppedLoad::CurrentContextDigest(uint32_t generation,uint32_t pattern,
    const RealtimePattern& published,const RealtimePattern& working,uint32_t published_tempo,
    const PatternBringUpStatus& status,const InstrumentDefinitions& definitions,
    const VariableRateSampleBindings& bindings,uint32_t& digest,bool verify_working) const noexcept {
    if(!status.boot_configured || status.fault!=PatternFault::None ||
       status.transport!=PatternTransportState::Stopped || status.pending_preview_id || status.pending_tempo_id ||
       !RetainsTune() || Busy() || PlaybackBlocked() || generation!=accepted_generation_ ||
       pattern!=accepted_pattern_ || (!boot_projection_ && !status.published_id) ||
       published_tempo!=status.published_tempo || status.tempo!=edit_tempo_ ||
       status.active_rows!=working.active_rows || status.active_channels!=working.active_channels ||
       !SamePattern(working,edit_pattern_) || definitions.Count()!=maps_[active_].count)
        return BootProof::Unavailable;
    if(!verify_working && (!SamePattern(published,working) || published_tempo!=status.tempo))
        return BootProof::Diverged;
    // Use the acknowledged runtime definitions and bindings, including kept
    // Sample replacements, when verifying the current context.
    digest=ComputeRuntimeDigest(working,status.tempo,definitions,bindings,maps_[active_]);
    return BootProof::Matched;
}
bool StoppedLoad::Complete(const PatternAppliedRequest& applied,InstrumentDefinitions& definitions,
    VariableRateSampleBindings& bindings,InstrumentAvailability* availability) noexcept {
    if(phase_!=LoadPhase::Submitted || applied.request!=PatternRequest::Replace || applied.publication_id!=publication_)return false;
    if(applied.result!=PatternPlayerStatus::Success){Fail("audio-publication-rejected");return true;}
    // Candidate path refs keep assignment fallible allocation out of the handoff;
    // all matching strings already exist in the singleton pool.
    definitions=definitions_;bindings=bindings_;
    RefreshInstrumentAvailability(definitions,bindings,availability);
    // These candidate values match the frozen replacement acknowledged by audio.
    if(digest_request_)runtime_digest_=ComputeRuntimeDigest(projection_,applied.tempo,definitions_,bindings_,maps_[staging_]);
    const int previous=active_;active_=staging_;
    if(edited_) {
        edited_.reset();
        if(backings_.Discard(edited_token_)!=Code::Ok)(void)backings_.Retire(edited_token_);
    }
    recovered_.reset();playback_blocked_=false;
    edit_pattern_=projection_;edit_tempo_=tempo_;edit_dirty_=false;
    accepted_pattern_=pattern_id_;
    ++accepted_generation_; // Only successful real ACK establishes a new lifetime.
    if(digest_request_)digest_generation_=accepted_generation_;
    session_generation_=0;btt_generation_=0;
    if(handoff_phase_==2){handoff_phase_=3;if(!pattern_adoption_)btt_generation_=accepted_generation_;}
    std::strcpy(active_path_,path_); // Only a successfully acknowledged tune owns this destination.
#ifdef BTT_WORKING_FILES
    if(BttWorkReserved(path_))active_path_[0]=0; // Explicit work-file Load is unsaved, never a Save target.
#endif
    definitions_.Reset(false);bindings_={};
#ifdef BTT_RAM_SESSION
    new_session_pending_=false;
#else
    new_session_pending_=new_tune_;
#endif
    reason_="ok";phase_=LoadPhase::Complete;
    private_pending_=true;
#ifdef BTT_RAM_SESSION
    private_pending_=false;
#endif
#ifdef BTT_WORKING_FILES
    private_scanning_=true;
#endif
    if(previous>=0) {
        // Audio Configure has detached the old voices/bindings. Its producer
        // publication completed before this foreground ACK was consumed.
        staging_=previous;
        if(owners_[previous].Discard()!=Code::Ok || (token_live_[previous] && backings_.Discard(tokens_[previous])!=Code::Ok)){
            committed_cleanup_=true;reason_="committed-old-backing-cleanup-pending";phase_=LoadPhase::Cleanup;
        } else token_live_[previous]=false;
    }
#ifdef BTT_RAM_SESSION
    if(previous>=0 && !direct_files_[previous].Close()){playback_blocked_=true;reason_="old-source-close-uncertain";}
#endif
    return true;
}
bool StoppedLoad::BeginUpload(bool ready) noexcept {
#ifdef BTT_RAM_SESSION
    (void)ready;return false; // Old candidate selector is unsupported in production.
#else
    if(!ready || upload_owned_ || HandoffActive() || Busy() || ExportActive() || PrivateCleanupPending() ||
       private_scanning_ || private_code_==Code::Io || backings_.RetirementPending() || session_.RecoveryPending())return false;
    if(!save_.CanDestroy())return false;
    if(handoff_phase_>=4)handoff_phase_=0;
    named_={};named_reply_=false;
    upload_owned_=true;upload_release_=upload_writer_=upload_cleanup_blocked_=false;
    upload_context_=accepted_generation_;
    upload_attempts_=upload_cleanup_phase_=0;upload_token_={};upload_code_=Code::Ok;
    return true;

#endif
}
int StoppedLoad::WriteUpload(uint32_t at,const uint8_t* bytes,unsigned n) noexcept {
#ifdef BTT_RAM_SESSION
    if(!upload_owned_ || upload_release_)return -1;
    const auto count=direct_storage_.Write(at,bytes,n);if(count<0)upload_code_=Code::Io;return count;
#else
    if(!upload_owned_ || upload_release_ || !n || n>512)return -1;
    if(!upload_writer_) {
        if(upload_attempts_++>=FsBackings::kFreshAttempts){upload_code_=Code::NamespaceExhausted;return -1;}
        upload_code_=backings_.CreateFreshStep(output_,upload_token_);
        if(upload_code_==Code::Occupied)return 0;
        if(upload_code_!=Code::Ok)return -1;
        upload_writer_=true;return 0; // Exclusive creation and writing use distinct turns.
    }
    const auto count=output_.write(at,bytes,n);
    if(count!=n)upload_code_=Code::Io;
    return count==n?int(n):-1;

#endif
}
bool StoppedLoad::SealUpload() noexcept {
#ifdef BTT_RAM_SESSION
    return upload_owned_ && !upload_release_ && direct_storage_.Seal();
#else
    if(!upload_owned_ || upload_release_ || !upload_writer_)return false;
    upload_writer_=false;upload_code_=output_.Finish(sealed_);return upload_code_==Code::Ok;

#endif
}
bool StoppedLoad::RawUploadStep(uint32_t at,unsigned n,uint32_t& crc) noexcept {
#ifdef BTT_RAM_SESSION
    return upload_owned_ && !upload_release_ && direct_storage_.RawStep(at,n,crc,work_);
#else
    if(!upload_owned_ || upload_release_ || !sealed_ || !n || n>work_.block.size() || sealed_->read(at,work_.block.data(),n)!=n){upload_code_=Code::Io;return false;}
    crc=Bulk::Crc(crc,work_.block.data(),n);return true;

#endif
}
bool StoppedLoad::ValidateUpload(uint32_t length,uint32_t crc) noexcept {
#ifdef BTT_RAM_SESSION
    (void)length;(void)crc;
    ReleaseDocument();
    const bool ok=upload_owned_ && !upload_release_ && direct_storage_.ValidateBody(document_,work_);
    upload_code_=ok?Code::Ok:Code::Io;return ok;
#else
    if(!upload_owned_ || upload_release_ || !sealed_)return false;
    ReleaseDocument();const auto result=Validate(sealed_,document_,work_);
    const bool ok=result==Result::Ok && document_.saved_bytes==length && document_.whole_crc==crc;
    if(!ok)ReleaseDocument();
    upload_code_=ok?Code::Ok:result==Result::Io?Code::Io:Code::Invalid;return ok;

#endif
}
void StoppedLoad::ServiceUploadCleanup(bool ready) noexcept {
#ifdef BTT_RAM_SESSION
    if(!ready || !upload_release_)return;
    ReleaseDocument();sealed_.reset();
    const bool completed=direct_path_[0]=='C'?direct_receipt_:direct_storage_.Verified();
    if(!direct_storage_.Release()){upload_code_=Code::Io;upload_cleanup_blocked_=true;return;}
    if(!ResumeDirectSource(completed)){upload_code_=Code::Io;playback_blocked_=true;reason_="source-reconciliation-required";}
    upload_owned_=upload_release_=false;
#else
    if(!ready || !upload_release_ || upload_cleanup_blocked_)return;
    if(upload_cleanup_phase_==0) {
        ReleaseDocument();sealed_.reset();upload_cleanup_phase_=1;
        if(upload_writer_) {
            upload_writer_=false;
            if(output_.Cancel()!=Code::Ok){upload_code_=Code::Io;upload_cleanup_blocked_=true;}
        }
        // Last-pin close failures are recorded by the existing registry.
        FsBackings::Resources resources;
        if(backings_.InspectResources(upload_token_,resources) && resources.quarantined){upload_code_=Code::Io;upload_cleanup_blocked_=true;}
        return;
    }
    FsBackings::Resources resources;
    if(backings_.InspectResources(upload_token_,resources)) {
        const auto code=backings_.Discard(upload_token_);
        if(code!=Code::Ok){if(code!=Code::Busy){upload_code_=code;upload_cleanup_blocked_=true;}return;}
    }
    upload_owned_=upload_release_=false;upload_token_={};

#endif
}

}
