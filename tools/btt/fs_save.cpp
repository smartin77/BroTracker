#include "fs_save.h"
#include "bringup/btt_target_path.h"
#include "bringup/btt_export_protocol.h"
#include <cstdio>
#include <cstring>

namespace btt::prototype {
bool FsSave::Rename(const char* from,const char* to) noexcept {
    Scope lease;
    if(!lease || !SD.sdfs.card() || SD.sdfs.card()->errorCode())return false;
    const bool exists=SD.sdfs.exists(to);
    return !exists && !SD.sdfs.card()->errorCode() && SD.sdfs.rename(from,to);
}
bool FsSave::OpenRead(const char* path) noexcept {
    readable_=false;
    if(!backend_.ReadOpen(file_,path,length_))return false;
    readable_=true;return true;
}
bool FsSave::finish() {
    const bool synced=backend_.Sync(file_);
    const bool closed=backend_.Close(file_); // Check close even on sync failure.
    return synced && closed;
}
ReaderOwner FsSave::reopen() {
    return OpenRead(candidate_path_)?ReaderOwner::Pin(*this):ReaderOwner{};
}
bool FsSave::promote() {
    // Save has finished every read/compare. Consume the disposable scratch pin
    // before closing or renaming its storage; no reader outlives immutable bytes.
    // Close failure retains the wrapper even if SdFat closed its inner file.
    if(!scratch_)return false;
    scratch_->backing.reset();scratch_->accepted=false;
    if(refs_)return false;
    readable_=false;
    if(!backend_.Close(file_))return false;
    if(previous_)return false;
    bool exists;
    {Scope lease;if(!lease || !SD.sdfs.card() || SD.sdfs.card()->errorCode())return false;exists=SD.sdfs.exists(path_);if(SD.sdfs.card()->errorCode())return false;}
    if(exists) {
        if(!Rename(path_,previous_path_)){outcome_=SaveOutcome::PromotionFailed;return false;}
        previous_=true;
    }
    if(!Rename(candidate_path_,path_)) {
        outcome_=SaveOutcome::PromotionFailed;
        if(previous_) {
            if(!Rename(previous_path_,path_)){outcome_=SaveOutcome::RollbackFailed;return false;}
            previous_=false;
        }
        return false;
    }
    candidate_=false;promoted_=true;return true;
}
bool FsSave::Cleanup(bool ready) noexcept {
    if(!ready || refs_ || ExactActive() || exact_uncertain_)return false;
    readable_=false;
    if(!backend_.Close(file_))return false;
    if(previous_) {
        if(promoted_) {if(!backend_.Remove(previous_path_))return false;}
        else if(!Rename(previous_path_,path_))return false;
        previous_=false;
    }
    if(candidate_) {
        if(!backend_.Remove(candidate_path_))return false;
        candidate_=false;
    }
    return true;
}
bool FsSave::BeginExact(ReaderOwner source,FsBackings& registry,FsBackings::Token token,
    const char* destination,TargetBase base,bool ready) noexcept {
    if(!ready || !CanDestroy() || !source || !destination ||
       !BroTracker::ValidBttSaveDestination(destination,BTT_BACKING_DIRECTORY) ||
       source->identity()!=registry.Identity(token) || source->size()<32 || source->size()>1048576 ||
       (base.present?(base.length<32 || base.length>1048576):(base.length || base.raw || base.btt)))return false;
    ReaderOwner pin;if(registry.Acquire(token,pin)!=Code::Ok)return false;
    exact_source_=std::move(pin);base_=base;exact_phase_=1;exact_copied_=exact_uncertain_=false;
    outcome_=cause_=SaveOutcome::Failed;detail_=Result::Ok;promoted_=false;
    std::strcpy(path_,destination);std::snprintf(candidate_path_,sizeof(candidate_path_),"%s.candidate",path_);
    std::snprintf(previous_path_,sizeof(previous_path_),"%s.previous",path_);return true;
}
bool FsSave::RetryExact(bool ready) noexcept {
    if(!ready || ExactActive() || !exact_source_)return false;
    if(promoted_){readable_=false;if(!backend_.Close(file_))return false;exact_uncertain_=false;exact_phase_=15;return true;}
    if(!Cleanup(ready))return false;
    exact_source_.reset();return true;
}
void FsSave::ExactFail(SaveOutcome why,Document& scratch,bool quarantine) noexcept {
    scratch.backing.reset();scratch.accepted=false;readable_=false;
    outcome_=cause_=why;exact_phase_=255;
    // A post-promotion validation/close failure never authorizes deleting old
    // recovery data. Retain all evidence for the later explicit recovery slice.
    if(promoted_){exact_uncertain_=true;outcome_=SaveOutcome::CleanupRequired;return;}
    if(why==SaveOutcome::RollbackFailed)return;
    if(quarantine){outcome_=SaveOutcome::CleanupRequired;return;}
    if(!Cleanup(true))outcome_=SaveOutcome::CleanupRequired;
    if(CanDestroy())exact_source_.reset();
}
void FsSave::StepExact(Document& scratch,Workspace& work,bool ready) noexcept {
    if(!ExactActive() || !ready)return;
    const auto release=[&]{scratch.backing.reset();scratch.accepted=false;};
    switch(exact_phase_) {
    case 1: {
        bool facts[3]{};bool io=false;
        {Scope lease;if(!lease)return;
            io=!SD.sdfs.card() || SD.sdfs.card()->errorCode();
            const char* names[]={candidate_path_,previous_path_,path_};
            for(unsigned i=0;i<3 && !io;++i){facts[i]=SD.sdfs.exists(names[i]);io=SD.sdfs.card()->errorCode();}
        }
        if(io){ExactFail(SaveOutcome::Failed,scratch);return;}
        if((facts[0] && !candidate_) || facts[1]){ExactFail(SaveOutcome::Collision,scratch);return;}
        const bool exists=facts[2];
        if(exists!=base_.present){ExactFail(SaveOutcome::Invalid,scratch);return;}
        exact_phase_=exists?2:exact_copied_?14:6;return;
    }
    case 2:
        if(!OpenRead(path_)){ExactFail(file_.isOpen() && (file_.isDirectory() || file_.size()>1048576)?SaveOutcome::Invalid:SaveOutcome::Failed,scratch);return;}
        exact_phase_=3;return;
    case 3:
        detail_=Validate(ReaderOwner::Pin(*this),scratch,work);
        if(detail_!=Result::Ok || scratch.saved_bytes!=base_.length || scratch.whole_crc!=base_.btt){ExactFail(detail_==Result::Io || detail_==Result::Backing?SaveOutcome::Failed:SaveOutcome::Invalid,scratch);return;}
        release();exact_at_=0;exact_crc_=0xffffffffu;exact_phase_=4;return;
    case 4: {
        const auto n=std::min<uint32_t>(512,length_-exact_at_);
        if(read(exact_at_,work.block.data(),n)!=n){ExactFail(SaveOutcome::Failed,scratch);return;}
        exact_crc_=BroTracker::BttExportCrc(exact_crc_,work.block.data(),n);exact_at_+=n;
        if(exact_at_==length_)exact_phase_=5;return;
    }
    case 5:
        readable_=false;
        if(!backend_.Close(file_)){ExactFail(SaveOutcome::Failed,scratch,true);return;}
        if((exact_crc_^0xffffffffu)!=base_.raw){ExactFail(SaveOutcome::Invalid,scratch);return;}
        exact_phase_=exact_copied_?14:6;return;
    case 6:
        if(!backend_.Create(file_,candidate_path_)){ExactFail(SaveOutcome::Failed,scratch);return;}
        candidate_=true;exact_at_=0;exact_phase_=7;return;
    case 7: {
        const auto n=std::min<uint32_t>(512,exact_source_->size()-exact_at_);
        if(exact_source_->read(exact_at_,work.block.data(),n)!=n || write(exact_at_,work.block.data(),n)!=n){ExactFail(SaveOutcome::Failed,scratch);return;}
        exact_at_+=n;if(exact_at_==exact_source_->size())exact_phase_=8;return;
    }
    case 8:
        if(!finish()){ExactFail(SaveOutcome::Failed,scratch,file_.isOpen());return;}exact_phase_=9;return;
    case 9:
        if(!OpenRead(candidate_path_)){ExactFail(SaveOutcome::Failed,scratch);return;}exact_phase_=10;return;
    case 10:case 16:
        detail_=Validate(ReaderOwner::Pin(*this),scratch,work);
        if(detail_!=Result::Ok || scratch.saved_bytes!=exact_source_->size()){ExactFail(SaveOutcome::Failed,scratch);return;}
        release();exact_at_=0;++exact_phase_;return;
    case 11:case 17: {
        // Reuse two halves of the existing block, no additional file buffer.
        const auto n=std::min<uint32_t>(256,exact_source_->size()-exact_at_);
        if(exact_source_->read(exact_at_,work.block.data(),n)!=n || read(exact_at_,work.block.data()+256,n)!=n ||
           std::memcmp(work.block.data(),work.block.data()+256,n)){ExactFail(SaveOutcome::Failed,scratch);return;}
        exact_at_+=n;if(exact_at_==exact_source_->size())++exact_phase_;return;
    }
    case 12:
        readable_=false;if(!backend_.Close(file_)){ExactFail(SaveOutcome::Failed,scratch,true);return;}
        exact_copied_=true;exact_phase_=1;return; // Recheck target again before rename.
    case 14:
        scratch_=&scratch;
        if(!promote()){scratch_=nullptr;ExactFail(outcome_,scratch);return;}
        scratch_=nullptr;exact_phase_=15;return;
    case 15:
        if(!OpenRead(path_)){ExactFail(SaveOutcome::Failed,scratch);return;}exact_phase_=16;return;
    case 18:
        readable_=false;
        if(!backend_.Close(file_)){ExactFail(SaveOutcome::Failed,scratch);return;}
        exact_phase_=255;outcome_=cause_=SaveOutcome::Saved;
        if(!Cleanup(true))outcome_=SaveOutcome::BackupRetained;
        if(CanDestroy())exact_source_.reset();return;
    default:ExactFail(SaveOutcome::Failed,scratch);return;
    }
}
SaveOutcome FsSave::Run(const Document& source,FsBackings& registry,FsBackings::Token token,
    const char* destination,Document& scratch,Workspace& work,bool ready,uint32_t bpm) noexcept {
    // Busy must preserve the current transaction's paths and recovery history.
    if(!ready || !CanDestroy())return SaveOutcome::Busy;
    if(&source==&scratch || !source.accepted || !source.backing || !destination ||
       !BroTracker::ValidBttSaveDestination(destination,BTT_BACKING_DIRECTORY) || source.backing->identity()!=registry.Identity(token))
        return SaveOutcome::Invalid;
    // Acquire proves the matching token is still sealed and owned, not merely
    // an address of a retired/reused slot. All legal sources are private registry
    // files; rejecting that namespace (case-insensitively) excludes FAT aliasing.
    ReaderOwner pin;
    if(registry.Acquire(token,pin)!=Code::Ok)return SaveOutcome::Invalid;
    std::strcpy(path_,destination);
    std::snprintf(candidate_path_,sizeof(candidate_path_),"%s.candidate",path_);
    std::snprintf(previous_path_,sizeof(previous_path_),"%s.previous",path_);
    outcome_=cause_=SaveOutcome::Failed;detail_=Result::Ok;promoted_=false;
    bool exists;
    {
        Scope lease;if(!lease)return cause_=outcome_=SaveOutcome::Busy;
        if(SD.sdfs.exists(candidate_path_) || SD.sdfs.exists(previous_path_))return cause_=outcome_=SaveOutcome::Collision;
        exists=SD.sdfs.exists(path_);
    }
    const auto release=[&scratch](){scratch.backing.reset();scratch.accepted=false;};
    release();
    // Do not move an invalid canonical into a backup slot. Validation is full,
    // using the same caller-owned Document index, never another file buffer.
    if(exists) {
        if(!OpenRead(path_))detail_=Result::Io;
        else detail_=Validate(ReaderOwner::Pin(*this),scratch,work);
        release();readable_=false;
        const bool closed=backend_.Close(file_);
        if(detail_!=Result::Ok || !closed) {
            if(!closed)detail_=Result::Io;
            if(!Cleanup(ready))outcome_=SaveOutcome::CleanupRequired;
            return outcome_;
        }
    }
    if(!backend_.Create(file_,candidate_path_)) {
        // Failed exclusive open grants no deletion rights (including collision).
        detail_=Result::Io;
    } else {
        candidate_=true;
        scratch_=&scratch;
        detail_=btt::Save(source,*this,*this,scratch,work,bpm);
        scratch_=nullptr;
    }
    release();readable_=false;
    cause_=promoted_?SaveOutcome::Saved:outcome_;
    if(outcome_==SaveOutcome::RollbackFailed)return outcome_; // Explicit recovery retry only.
    if(promoted_)outcome_=SaveOutcome::Saved;
    if(!Cleanup(ready)) {
        if(promoted_)outcome_=SaveOutcome::BackupRetained;
        else if(outcome_!=SaveOutcome::RollbackFailed)outcome_=SaveOutcome::CleanupRequired;
    }
    return outcome_;
}
}
