#include "bringup_serial.h"
#include "binary_storage_host.h"
#include <sstream>
#include <algorithm>
#include <charconv>
#include <random>
#include "bringup/pattern_import_protocol.h"
#include "bringup/pattern_target_usb.h"
#include "bringup/session_ownership.h"

bool BringUpSerial::RequestPatternImport(std::string_view path,uint32_t now) {
    if(!pattern_import_cap_ || (!direct_cap_ && !upload_cap_) || pattern_import_cancel_ || !BttSaveSettled() || UserActionsBlocked() ||
       pending_!=Command::None || tx_offset_!=tx_size_ || !next_snapshot_id_ ||
       !BroTracker::ValidPatternTarget(path))return false;
    if(btt_working_.Snapshot(pattern_import_snapshot_)!=btt::Result::Ok)return false;
    pattern_import_id_=next_snapshot_id_++;
    pattern_import_next_=pattern_import_cells_=0;
    pattern_import_read_.Clear();pattern_import_read_.Request(pattern_import_id_,now,2);
    pattern_pending_path_=path;
    tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 CONTEXT 1\n");
    tx_offset_=0;tx_write_attempted_=false;
    btt_at_=now;btt_submitted_=false;btt_load_=BttLoad::PatternImport;pattern_import_phase_=PatternImport::Context;
    pattern_load_state_=PatternLoadState::Pending;preview_.Suspend(true);
    std::strcpy(file_status_,"Reading standalone Pattern; destination Tune BPM retained");return true;
}
bool BringUpSerial::PatternImportLine(std::string_view line,uint32_t now) {
    if(line=="BTBTT1 PIMPORTCAP 1"){pattern_import_cap_=connected_;return true;}
    if(btt_load_!=BttLoad::PatternImport)return false;
    if(line.rfind("BTBTT1 CONTEXT 1 ",0)==0 && pattern_import_phase_==PatternImport::Context) {
        std::istringstream input(std::string(line.substr(17)));uint32_t generation,pattern;std::string token,extra;
        char path[256];
        if(!(input>>generation>>pattern>>token) || input>>extra || !generation || pattern!=btt_pattern_ ||
           (token!="-" && !BroTracker::DecodePathToken(token.c_str(),path,sizeof(path),true)) ||
           (!direct_cap_ && (token=="-"?std::string():std::string(path))!=btt_destination_)) {
            FailBttLoad("Pattern import context changed; current host Tune retained",true);return true;
        }
        btt_generation_=generation;char encoded[512];
        if(!BroTracker::EncodePathToken(pattern_pending_path_.c_str(),encoded,sizeof(encoded))){FailBttLoad("Invalid Pattern path",false);return true;}
        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 PREAD 1 %u %s\n",pattern_import_id_,encoded);
        tx_offset_=0;tx_write_attempted_=false;pattern_import_phase_=PatternImport::Read;
        pattern_import_read_.Request(pattern_import_id_,now,2);return true;
    }
    if(line.rfind("BTBTT1 PREADERROR 1 ",0)==0 && pattern_import_phase_==PatternImport::Read) {
        std::istringstream input(std::string(line.substr(20)));uint32_t id;std::string reason,extra;
        if(input>>id>>reason && !(input>>extra) && id==pattern_import_id_) {
            const auto message="Pattern import rejected: "+reason+"; current Tune retained";FailBttLoad(message.c_str(),false);
        }return true;
    }
    if((line.rfind("BTPATTERN1 BEGIN ",0)==0 || line.rfind("BTPATTERN1 CELL ",0)==0 ||
        line.rfind("BTPATTERN1 END ",0)==0 || line.rfind("BTPATTERN1 SNAPERR ",0)==0) && pattern_import_phase_==PatternImport::Read) {
        BroTracker::SnapshotMessage message;
        const bool parsed=BroTracker::ParseSnapshotMessage(line.data(),line.size(),message);
        if(parsed && (message.fields[0]!=pattern_import_id_ || message.version!=2))return true;
        const auto result=pattern_import_read_.Accept(line.data(),line.size(),now);
        if(result!=BroTracker::SnapshotAssemblyStatus::Ignored && parsed) {
            if(message.kind==BroTracker::SnapshotMessageKind::Begin)pattern_import_cells_=message.fields[4];
            if(message.kind==BroTracker::SnapshotMessageKind::Cell && (message.fields[1]+1)%16==0 && message.fields[1]+1<pattern_import_cells_)
                pattern_import_next_=message.fields[1]+1;
        }
        if(result==BroTracker::SnapshotAssemblyStatus::Rejected || result==BroTracker::SnapshotAssemblyStatus::Timeout)
            FailBttLoad("Pattern import read failed; current Tune retained",false);
        return true;
    }
    if(line.rfind("BTBTT1 PADOPTED 1 ",0)==0) {
        uint32_t f[9]{};
        if(pattern_import_phase_!=PatternImport::Wait || !BroTracker::SnapshotFields(line.data(),line.size(),"BTBTT1 PADOPTED 1 ",f,9) ||
           f[0]!=pattern_import_id_ || f[5]!=bulk_->UploadLength() || f[6]!=bulk_->UploadRawCrc() || f[7]!=bulk_->UploadBttCrc())return true;
        if(f[1]==1){FailBttLoad("Pattern import rejected before application; current Tune retained",false);return true;}
        if((f[1]!=2 && f[1]!=3) || !f[2] || !f[3] || f[4]!=btt_pattern_)return true;
        if(btt_working_.AdoptCandidate(pattern_import_snapshot_.Document().backing)!=btt::Result::Ok) {
            FailBttLoad("Pattern applied but host adoption failed; reconciliation required",true);return true;
        }
        btt_generation_=f[2];btt_adopted_revision_=btt_working_.Revision();
        pattern_import_runtime_.transfer_id=f[3];pattern_assembler_.InstallConfirmed(pattern_import_runtime_);
        preview_.FileLoaded();preview_.ConfirmWorking(pattern_import_runtime_,f[3],0);preview_.Suspend(false);
        btt_editor_install_=true;btt_restore_install_=true;editor_seen_=false;
        btt_restore_snapshot_.InstallConfirmed(pattern_import_runtime_);
        pattern_load_state_=PatternLoadState::Succeeded;btt_load_=BttLoad::Idle;
        bulk_->ReleaseUpload();pattern_import_snapshot_={};pattern_import_read_.Clear();
        snapshot_requested_=true;next_refresh_=true;tempo_.Refresh();collection_request_=true;collection_ready_=false;
        std::snprintf(file_status_,sizeof(file_status_),"Pattern imported; Tune unsaved; BPM retained; session %s",f[1]==3?"checkpoint confirmed":"checkpoint failed");
        Log("Pattern import:",file_status_);return true;
    }
    if(line.rfind("BTBTT1 ERROR ",0)==0 || line.rfind("BTTEST1 ERROR command-",0)==0) {
        FailBttLoad("Pattern import command rejected; current host Tune retained",btt_submitted_);return true;
    }
    return false;
}
void BringUpSerial::ServicePatternImport(uint32_t now) {
    if(now-btt_at_>=60000){FailBttLoad("Pattern import timed out; current host Tune retained",btt_submitted_);return;}
    if(pattern_import_phase_==PatternImport::Read) {
        if(pattern_import_next_ && tx_offset_==tx_size_ && pending_==Command::None) {
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 PREADNEXT 1 %u %u\n",pattern_import_id_,pattern_import_next_);
            tx_offset_=0;tx_write_attempted_=false;pattern_import_next_=0;
        }
        if(pattern_import_read_.Tick(now)==BroTracker::SnapshotAssemblyStatus::Timeout){FailBttLoad("Pattern read timed out; current Tune retained",false);return;}
        const auto* read=pattern_import_read_.Snapshot();if(!read)return;
        BroTracker::BttWorkingTune candidate;
        const auto imported=BroTracker::ComposePatternImport(candidate,pattern_import_snapshot_,btt_pattern_,
            read->pattern,btt_map_.data(),unsigned(btt_map_.size()));
        if(!candidate.Ready()) {
            FailBttLoad("Pattern import allocation/validation failed; current Tune retained",false);return;
        }
        if(imported!=btt::Result::Ok) {
            FailBttLoad(imported==btt::Result::Unsupported?"Pattern channel count differs from destination Tune; current Tune retained":
                imported==btt::Result::Capacity?"Pattern import allocation failed; current Tune retained":
                "Pattern import rejected: unresolved instrument slot or invalid contents; current Tune retained",false);return;
        }
        if(candidate.Snapshot(pattern_import_snapshot_)!=btt::Result::Ok) {
            FailBttLoad("Pattern import snapshot composition failed; current Tune retained",false);return;
        }
        pattern_import_runtime_=*read;pattern_import_runtime_.tempo_hundredths=btt_working_.Bpm();
        if(direct_cap_) {
            if(!next_publication_id_ || !pattern_assembler_.Snapshot() ||
               !publication_.Begin(next_publication_id_,*pattern_assembler_.Snapshot(),read->pattern,now,btt_working_.Bpm())) {
                FailBttLoad("Pattern publication unavailable; current Tune retained",false);return;
            }
            next_publication_id_=0;next_fresh_=false;next_refresh_=true;
            pattern_import_phase_=PatternImport::Wait;return;
        }
        if(!bulk_->Upload(pattern_import_snapshot_,device_facts_.boot,now)){FailBttLoad("Pattern import upload unavailable; current Tune retained",false);return;}
        pattern_import_phase_=PatternImport::Upload;
    }
    if(direct_cap_ && pattern_import_phase_==PatternImport::Wait) {
        publication_.Tick(now);
        const auto phase=publication_.Phase();
        if(phase==BroTracker::HostPublicationPhase::Success) {
            if(btt_working_.AdoptCandidate(pattern_import_snapshot_.Document().backing)!=btt::Result::Ok) {
                FailBttLoad("Pattern applied; host RAM adoption failed",true);return;
            }
            (void)publication_.TakeConfirmed();
            btt_adopted_revision_=btt_working_.Revision();btt_editor_install_=btt_restore_install_=true;editor_seen_=false;
            pattern_import_runtime_.transfer_id=pattern_assembler_.Snapshot()->transfer_id;
            btt_restore_snapshot_.InstallConfirmed(pattern_import_runtime_);
            preview_.FileLoaded();preview_.Published(pattern_import_runtime_.pattern);preview_.Suspend(false);
            pattern_load_state_=PatternLoadState::Succeeded;btt_load_=BttLoad::Idle;
            pattern_import_snapshot_={};pattern_import_read_.Clear();
            std::strcpy(file_status_,"Pattern imported into current RAM session; checkpoint pending");return;
        }
        if(phase==BroTracker::HostPublicationPhase::Rejected || phase==BroTracker::HostPublicationPhase::Mismatch || phase==BroTracker::HostPublicationPhase::Uncertain) {
            FailBttLoad("Pattern publication failed; host Tune retained",btt_submitted_);return;
        }
        if(tx_offset_!=tx_size_ || pending_!=Command::None)return;
        if(phase==BroTracker::HostPublicationPhase::Sending) {
            std::size_t n=0;if(publication_.FormatLine(tx_,sizeof(tx_),n)) {
                tx_size_=unsigned(n);tx_offset_=0;tx_publication_=true;tx_write_attempted_=false;
                if(publication_.CommitLine())btt_submitted_=true;
            }
        }else if(publication_.NeedsReadback() && !pattern_assembler_.Active())RequestBttReadback(now);
        return;
    }
    if(pattern_import_phase_==PatternImport::Upload) {
        if(bulk_->UploadResult()==BttBulkTransport::Result::Failed){FailBttLoad("Pattern import upload failed; current Tune retained",false);return;}
        if(bulk_->UploadResult()!=BttBulkTransport::Result::Verified)return;
        pattern_import_phase_=PatternImport::Adopt;
    }
    if(pattern_import_phase_==PatternImport::Adopt && tx_offset_==tx_size_ && pending_==Command::None) {
        const auto view=host_view_.row | (host_view_.channel<<8) | (unsigned(host_view_.field)<<16) | (unsigned(host_view_.header)<<24);
        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 PADOPT 1 %u %u %u %u %u %u %u %u\n",pattern_import_id_,btt_generation_,btt_pattern_,
            bulk_->UploadLength(),bulk_->UploadRawCrc(),bulk_->UploadBttCrc(),view,unsigned(mute_.Mask()));
        tx_offset_=0;tx_write_attempted_=false;btt_submitted_=true;pattern_import_phase_=PatternImport::Wait;
        std::strcpy(file_status_,"Applying imported Pattern through stopped Tune publication");
    }
}

bool BringUpSerial::BttPatternReadback()const{
    return btt_load_==BttLoad::RestoreBaseline || (btt_load_==BttLoad::Readback && !btt_restoring_);
}
void BringUpSerial::RequestBttReadback(uint32_t now){
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Recovery attempt","operation=btt-readback trigger=%s attempt=%u elapsed_ms=%u deadline_ms=60000 decision=read-only-attempt; LOAD not replayed",btt_restoring_?"restore":"load",btt_readback_retries_+1,now-btt_at_);
    if(!next_snapshot_id_){FailBttLoad("Pattern readback identity exhausted",true);return;}
    btt_readback_retry_pending_=false;
    btt_readback_id_=next_snapshot_id_++;
    pattern_assembler_.Request(btt_readback_id_,now,2);
    tx_size_=std::snprintf(tx_,sizeof(tx_),"BTPATTERN1 GET 2 %u\n",btt_readback_id_);
    tx_offset_=0;tx_write_attempted_=false;
}
void BringUpSerial::BttReadbackFailed(uint32_t now){
    if(btt_readback_retry_pending_)return;
    pattern_assembler_.Cancel();
    if(btt_readback_retries_>=2){
        FailBttLoad("BTT host adoption failed: pattern readback incomplete; prior host draft retained",true);
        return;
    }
    ++btt_readback_retries_;btt_readback_retry_pending_=true;btt_readback_retry_at_=now;
    Log("BTT pattern readback incomplete; fresh-ID read-only retry in 1000 ms; LOAD is not replayed");
}
bool BringUpSerial::SavedRecoveryAvailable() const {
    return saved_recovery_cap_ && ProtectedTuneUnavailable() && btt_restore_hold_ && MidiRecoveryStopped();
}
bool BringUpSerial::BeginSavedRecovery(uint32_t now) {
    if(!SavedRecoveryAvailable() || BttLoading() || !bulk_->Framed() || !btt_current_cap_)return false;
    try {
        std::random_device random;
        btt_boot_request_={uint32_t(random())|1u,uint32_t(random())};
    }catch(const std::exception&){return false;}
    std::copy_n(device_facts_.boot,btt_restore_boot_.size(),btt_restore_boot_.begin());
    saved_recovery_offer_={};saved_recovery_=true;
    btt_at_=now;btt_status_pending_=btt_submitted_=false;btt_load_=BttLoad::RecoveryInfo;
    return true;
}
bool BringUpSerial::ConfirmSavedRecovery(uint32_t now) {
    if(btt_load_!=BttLoad::RecoveryConfirm || !SavedRecoveryAvailable() ||
       !bulk_->Framed() || bulk_->LinkIdentity()!=saved_recovery_offer_.link)return false;
    btt_at_=now;btt_load_=BttLoad::RecoveryApply;
    return true;
}
void BringUpSerial::CancelSavedRecovery() {
    if(btt_load_==BttLoad::RecoveryInfo || btt_load_==BttLoad::RecoveryConfirm)
        FailBttLoad("Saved checkpoint recovery canceled; live Tune retained",true);
}
std::string BringUpSerial::SavedRecoveryText() const {
    if(btt_load_==BttLoad::RecoveryInfo)return "Verifying saved checkpoint...";
    if(btt_load_!=BttLoad::RecoveryConfirm)return file_status_;
    const auto& offer=saved_recovery_offer_;
    const auto name=offer.destination.empty()?std::string("Unnamed Tune"):
        offer.destination.substr(offer.destination.find_last_of('/')+1);
    return "Restore saved "+name+"\nPAT "+(offer.ordinal<10?"0":"")+std::to_string(offer.ordinal)+
        "\n\nUnsaved live changes may be lost.\nEnter / A: OK, restore checkpoint\nEscape / B: Cancel, keep live Tune";
}
void BringUpSerial::FailBttLoad(const char* why,bool mismatch){
    if(tune_boot_proof_==TuneBootProof::Checking) tune_boot_proof_=TuneBootProof::Failed;
    if(btt_load_==BttLoad::PatternImport){
        if(pattern_import_phase_==PatternImport::Read)pattern_import_cancel_=pattern_import_id_;
        bulk_->ReleaseUpload();pattern_import_snapshot_={};pattern_import_read_.Clear();
    }
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Recovery attempt","operation=btt-load-or-restore result=%s elapsed_ms=%u deadline_ms=60000 decision=abandon-retain-host; no mutation replay",why,diagnostic_now_-btt_at_);
    btt_readonly_retry_=false;
    restart_restoring_=false;restart_read_={};
    saved_recovery_=false;saved_recovery_offer_={};
    btt_readback_retry_pending_=false;
    if(BttPatternReadback())pattern_assembler_.Cancel();
    if(btt_restoring_ || btt_restore_pending_) {btt_restore_pending_=false;btt_restore_hold_=true;btt_restoring_=false;mismatch=true;}
    btt_mismatch_|=mismatch;btt_load_=BttLoad::Idle;pattern_load_state_=PatternLoadState::Failed;btt_received_.reset();btt_status_pending_=false;
    std::snprintf(file_status_,sizeof(file_status_),"%.150s",why);Log("BTT LOAD:",file_status_);
    preview_.Suspend(btt_mismatch_);
}
void BringUpSerial::CancelBttLoad(){
    BroTracker::DevTraceRequest trace(log_,"CancelBttLoad");
    if(!BttLoading())return;
    if(btt_load_==BttLoad::PatternImport && btt_submitted_){std::strcpy(file_status_,"Pattern application requested; waiting for checked outcome");return;}
    if(btt_load_==BttLoad::PatternImport){
        if(direct_cap_ && pattern_import_phase_==PatternImport::Wait) {
            if(btt_submitted_){std::strcpy(file_status_,"Pattern publication sent; waiting for its actual result");return;}
            publication_.StopRequested();stop_queued_=true;
        }
        FailBttLoad("Pattern import cancelled before application; current Tune retained",false);return;
    }
    bulk_->CancelDownload();
    // A transmitted LOAD is never replayed/rolled back. Its cancellation may
    // race publication; keep the prior host model locked until explicit reload.
    FailBttLoad("BTT LOAD cancelled; prior host draft retained",btt_submitted_);
}
void BringUpSerial::ServiceBttRestoreDeadline(uint32_t now){
    if(!btt_restore_pending_)return;
    const auto elapsed=now-btt_restore_tick_;btt_restore_tick_=now;
    // Deliberate pre-transfer playback deferral does not consume stopped time.
    // A transfer already admitted still has its ordinary transaction deadline.
    if(!BttLoading() && (Playing() || Paused()))return;
    if(elapsed>=kBttRestoreTimeoutMs-btt_restore_elapsed_){
        bulk_->CancelDownload();
        FailBttLoad(btt_load_==BttLoad::BootDigest ?
            "BTT context confirmation timed out; session SAVE not performed" :
            "Current BTT restoration timed out, including discovery; session SAVE not performed",true);
    }else btt_restore_elapsed_+=elapsed;
}
void BringUpSerial::StartBttRestore(uint32_t now){
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Recovery attempt","operation=btt-restore trigger=accepted-device-context connection_attempt=%u elapsed_ms=%u deadline_ms=%u decision=read-only-discovery",connection_attempt_,btt_restore_elapsed_,kBttRestoreTimeoutMs);
    btt_restoring_=true;btt_restore_verified_=false;btt_restore_retries_=0;
    btt_boot_matched_=false;btt_boot_request_={};btt_current_check_=false;btt_current_state_={};
    restart_restoring_=restart_cap_ && !btt_working_.Ready() && pattern_target_.State() &&
        pattern_target_.State()->protected_preview;
    restart_read_={};
    if(restart_restoring_)std::copy_n(device_facts_.boot,btt_restore_boot_.size(),btt_restore_boot_.begin());
    if(!restart_restoring_ && tune_boot_proof_!=TuneBootProof::Checking && (btt_boot_cap_ || btt_current_cap_)) {
        std::copy_n(device_facts_.boot,btt_restore_boot_.size(),btt_restore_boot_.begin());
        try {
            std::random_device random;
            btt_boot_request_={uint32_t(random())|1u,uint32_t(random())};
        } catch(const std::exception&) {
            FailBttLoad("Boot context challenge unavailable; prior host draft retained",true);return;
        }
    }
    btt_at_=now;btt_poll_=now;btt_status_pending_=false;btt_submitted_=false;
    btt_restore_snapshot_.Clear();btt_load_=restart_restoring_?BttLoad::RestartProof:BttLoad::Context;
    preview_.Suspend(true);
    std::strcpy(file_status_,"Restoring current complete BTT; no named-file LOAD");
}
bool BringUpSerial::RestartProofMatches() const {
    const auto* state=pattern_target_.State();
    return device_facts_valid_ && !std::strcmp(device_facts_.boot,btt_restore_boot_.data()) &&
        BroTracker::RestartHostContextMatches(state,MidiRecoveryStopped(),pattern_target_.Settled(),
            session_lineage_persisted_,mute_.Known(),mute_.Mask(),restart_read_.context,
            restart_read_.pattern,restart_read_.edit,restart_read_.mute);
}
bool BringUpSerial::BttLine(uint32_t now){
    const std::string_view line(line_,used_);
    if(PatternImportLine(line,now))return true;
    if(line=="BTBTT1 RESTARTCAP 1"){restart_cap_=connected_;return true;}
    if(line=="BTBTT1 RECOVERCAP 1"){saved_recovery_cap_=connected_;return true;}
    if(line=="BTBTT1 RECOVER REJECTED 1" && saved_recovery_) {
        FailBttLoad("Saved checkpoint unavailable or device not settled",true);return true;
    }
    constexpr std::string_view recovery_offer="BTBTT1 RECOVER OFFER 1 ";
    if(line.rfind(recovery_offer,0)==0 && btt_load_==BttLoad::RecoveryInfo && btt_status_pending_) {
        std::istringstream input(std::string(line.substr(recovery_offer.size())));
        auto& p=saved_recovery_offer_;std::string token,extra;
        char path[BroTracker::kSamplePathMaximum+1]{};
        const auto* state=pattern_target_.State();
        if(!(input>>p.context>>p.stamp>>p.pattern>>p.ordinal>>p.bytes>>p.crc>>token) || input>>extra ||
           !p.pattern || !p.ordinal || !p.bytes || !state || state->context!=p.context ||
           (token!="-" && (!BroTracker::DecodePathToken(token.c_str(),path,sizeof(path),true) ||
                           !BroTracker::ValidSamplePath(path)))) {
            FailBttLoad("Invalid saved checkpoint offer",true);return true;
        }
        p.link=bulk_->LinkIdentity();p.destination=path;
        btt_load_=BttLoad::RecoveryConfirm;btt_status_pending_=false;return true;
    }
    if(line=="BTBTT1 RESTART RELEASED 1") {
        if(exit_requested_ && exit_phase_==ExitPhase::Releasing) {
            exit_phase_=ExitPhase::Saved;exit_done_=true;exit_status_="Session saved; restart ownership released.";
            Log(exit_status_.c_str());
        }
        return true;
    }
    if(line=="BTBTT1 RESTART UNAVAILABLE 1" && restart_restoring_) {
        if(btt_load_==BttLoad::RestartProof && ++btt_restore_retries_<4) {
            btt_status_pending_=false;btt_readonly_retry_=true;btt_readonly_retry_at_=now;
        }else if(!btt_restore_verified_)FailBttLoad("No verified restart checkpoint for the stopped activation",true);
        return true;
    }
    constexpr std::string_view restart_ready="BTBTT1 RESTART READY 1 ";
    if(line.rfind(restart_ready,0)==0 && restart_restoring_ && btt_load_==BttLoad::RestartProof && btt_status_pending_) {
        std::istringstream input(std::string(line.substr(restart_ready.size())));
        auto& p=restart_read_;std::string extra;
        if(!(input>>p.sequence>>p.context>>p.pattern>>p.edit>>p.generation>>p.bytes>>p.raw>>p.crc>>p.bpm>>p.mute) ||
           input>>extra || !p.sequence || !p.generation || !p.bytes || !RestartProofMatches()) {
            FailBttLoad("Restart checkpoint identity differs from live state",true);return true;
        }
        p.link=bulk_->LinkIdentity();
        btt_load_=BttLoad::Context;btt_status_pending_=false;return true;
    }
    if(line=="BTBTT1 RESTART CLAIMED 1" && restart_restoring_ && btt_load_==BttLoad::RestartClaim && btt_status_pending_) {
        if(!bulk_->Framed() || bulk_->LinkIdentity()!=restart_read_.link) {
            FailBttLoad("Restart claim link changed",true);return true;
        }
        btt_status_pending_=false;btt_restore_verified_=true;btt_load_=BttLoad::Readback;
        return true;
    }
    if(restart_restoring_ && !btt_restore_verified_ && btt_load_==BttLoad::Readback && line.rfind("BTPREVIEW2 ",0)==0) {
        uint32_t context=0,f[4]{};
        std::size_t length=used_;
        const auto* state=pattern_target_.State();
        if(BroTracker::UnwrapContextualPreview(line_,length,context) && context==restart_read_.context &&
           state && BroTracker::SnapshotFields(line_,length,"BTPREVIEW1 READ 1 ",f,4) &&
           f[0]==btt_restore_read_id_ && f[1]==0 && f[2]==state->published && f[3]==restart_read_.edit)
            btt_restore_label_=true;
        else if(context==restart_read_.context && std::string_view(line_,length)=="BTPREVIEW1 READERR 1" &&
                ++btt_readback_retries_<3) {
            btt_load_=BttLoad::RestoreBaseline;btt_readonly_retry_=true;btt_readonly_retry_at_=now;
        }else FailBttLoad("Restart contextual readback identity mismatch",true);
        return true;
    }
    if(line=="BTBULK1 CONTEXTSESSION 1"){contextual_checkpoint_cap_=connected_;return true;}
    if(line=="BTBULK1 DIRECTCAP 1"){direct_cap_=connected_;bulk_->AllowDirect(direct_cap_);return true;}
    if(line=="BTBTT1 HANDOFFCAP 1"){handoff_cap_=connected_;return true;}
    if(line=="BTBTT1 PEXPORTCAP 1"){pattern_export_cap_=connected_;return true;}
    if(BttSaveLine(now))return true;
    if(line=="BTTEST1 ERROR command-busy" && btt_status_pending_ &&
       (btt_load_==BttLoad::Map || btt_load_==BttLoad::Context || btt_load_==BttLoad::RestoreCheck ||
        btt_load_==BttLoad::BootDigest || btt_load_==BttLoad::Digest)) {
        // Explicit non-execution of a read-only query. Never retry LOAD or a
        // mutation here; retain the existing overall Load/restore deadline.
        btt_status_pending_=false;btt_readonly_retry_=true;btt_readonly_retry_at_=now;
        return true;
    }
    if(!BroTracker::HostDebugLogging() && line.rfind("BTBTT1 ",0)==0)Log("RX BTT:",line_);
    if(line=="BTBTT1 CONTEXTCAP 1"){btt_context_cap_=connected_;return true;}
    if(btt_restoring_ && btt_load_==BttLoad::Readback &&
       (line.rfind("BTPREVIEW1 READ",0)==0 || line.rfind("BTPREVIEW1 BEGIN ",0)==0 ||
        line.rfind("BTPREVIEW1 CELL ",0)==0 || line.rfind("BTPREVIEW1 END ",0)==0)){
        if(line.rfind("BTPREVIEW1 READ ",0)==0){
            uint32_t f[4]{};
            if(btt_restore_label_ || !BroTracker::SnapshotFields(line_,used_,"BTPREVIEW1 READ 1 ",f,4) || f[0]!=btt_restore_read_id_ || f[1]!=0)
                FailBttLoad("Current BTT readback identity mismatch",true);
            else btt_restore_label_=true;
            return true;
        }
        if(!btt_restore_label_){FailBttLoad("Current BTT readback missing identity",true);return true;}
        std::string normalized(line);normalized.replace(0,10,"BTPATTERN1");
        const auto result=btt_restore_snapshot_.Accept(normalized.data(),normalized.size(),now);
        if(result==BroTracker::SnapshotAssemblyStatus::Rejected || result==BroTracker::SnapshotAssemblyStatus::Timeout) {
            if(restart_restoring_ && ++btt_readback_retries_<3) {
                btt_load_=BttLoad::RestoreBaseline;btt_readonly_retry_=true;btt_readonly_retry_at_=now;
            }else FailBttLoad("Current BTT working readback failed; host work retained",true);
        }
        return true;
    }
    if(line.rfind("BTBTT1 CONTEXT 1 ",0)==0){
        if(!btt_restoring_ || (btt_load_!=BttLoad::Context && btt_load_!=BttLoad::RestoreCheck) || !btt_status_pending_)return true;
        std::istringstream input(std::string(line.substr(17)));uint32_t revision,pattern;std::string token,extra;
        char path[BroTracker::kSamplePathMaximum+1]{};
        if(!(input>>revision>>pattern>>token) || input>>extra || !revision || !pattern ||
           (token!="-" && (!BroTracker::DecodePathToken(token.c_str(),path,sizeof(path),true) || !BroTracker::ValidSamplePath(path)))) {
            FailBttLoad("Malformed current BTT context; host work retained",true);return true;
        }
        btt_status_pending_=false;
        if(restart_restoring_ && (revision!=restart_read_.generation || pattern!=restart_read_.pattern)) {
            FailBttLoad("Restart checkpoint and retained Tune identity differ",true);return true;
        }
        if(btt_load_==BttLoad::RestoreCheck){
            if(revision==btt_generation_ && pattern==btt_pattern_ && btt_context_path_==path){
                btt_restore_verified_=true;
                btt_load_=btt_boot_matched_?BttLoad::BootDigest:BttLoad::Readback;
                return true;
            }
            if(btt_boot_matched_){
                FailBttLoad("Boot context changed before adoption; prior host draft retained",true);return true;
            }
            if(++btt_restore_retries_>2){FailBttLoad("Current BTT changed repeatedly; restoration rejected",true);return true;}
            btt_received_.reset();btt_restore_snapshot_.Clear();
            Log("Current BTT changed during restoration; bounded retry");
        }
        if(tune_boot_proof_==TuneBootProof::Checking && pattern!=tune_activation_.pattern) {
            FailBttLoad("Reboot selected a different Tune Pattern; prior host draft retained",true);return true;
        }
        btt_generation_=revision;btt_pattern_=pattern;btt_context_path_=path;
        if(tune_boot_proof_!=TuneBootProof::Checking) btt_map_.fill(0);
        btt_map_offset_=0;btt_load_=BttLoad::Map;
        return true;
    }
    if(line==BroTracker::kBttCurrentCapability){btt_current_cap_=connected_;return true;}
    if(line.rfind("BTBTT1 CURRENTCHECKED ",0)==0){
        if(btt_load_==BttLoad::BootDigest && btt_current_check_ && btt_status_pending_)ConfirmBttDigest(line,true);
        return true;
    }
    if(line==BroTracker::kBttBootCapability){btt_boot_cap_=connected_;return true;}
    if(line.rfind("BTBTT1 BOOTCHECKED ",0)==0){
        if(btt_load_==BttLoad::BootDigest && !btt_current_check_ && btt_status_pending_)ConfirmBttDigest(line,true);
        return true;
    }
    if(line==BroTracker::kBttDigestCapability){btt_digest_cap_=connected_;return true;}
    if(line.rfind("BTBTT1 DIGESTED ",0)==0){
        if(btt_load_==BttLoad::Digest && btt_status_pending_)ConfirmBttDigest(line,false);
        return true;
    }
    if(line=="BTBTT1 NEWCAP 1"){new_tune_supported_=connected_;return true;}
    if(line=="BTBTT1 LOADCAP 1"){btt_cap_=connected_;return true;}
    if(line=="BTBTT1 COMMITCAP 1 scoped"){bulk_->AllowNamedCommit(connected_);return true;}
    if(line=="BTBTT1 TARGETCAP 1"){if(connected_)target_client_.Capability();return true;}
    if(target_client_.Reply(line))return true;
    if(line=="BTBULK1 UPLOADCAP 1 1 candidate verified"){upload_cap_=connected_;bulk_->AllowVerifiedUpload(upload_cap_);return true;}
    if(line=="BTBULK1 DOWNLOADCAP 1 1 current"){download_cap_=connected_;return true;}
    if(line.rfind("BTBTT1 PRIVATE 1 ",0)==0){
        uint32_t f[4]{};if(BroTracker::SnapshotFields(line_,used_,"BTBTT1 PRIVATE ",f,4) && f[0]==1){
            if(btt_restore_pending_ && !BttLoading() && btt_status_pending_){
                btt_restore_readiness_=true;btt_status_pending_=false;
            }
            if(btt_load_==BttLoad::Waiting || btt_load_==BttLoad::Device)btt_status_pending_=false;
            btt_private_pending_=f[1]!=0 || f[2]!=0;
            if(f[1]==5 && (BttLoading() || btt_restore_pending_))FailBttLoad("Private/session cleanup I/O; prior host draft retained",btt_submitted_);
        }return true;
    }
    if(line.rfind("BTBTT1 STATE 1 ",0)==0){
        if(((visit_scoped_ && InstrumentVisitActive()) || AbandonedInstrumentVisit()) && !BttLoading()) {
            btt_restore_offered_=true;
            return true;
        }
        if(btt_context_cap_ && !btt_restore_offered_ && !BttLoading()) {
            unsigned phase,pattern,bpm,omitted,retained;char reason[80];int n=0;
            if(std::sscanf(line_,"BTBTT1 STATE 1 %u %79s %u %u %u %u%n",&phase,reason,&pattern,&bpm,&omitted,&retained,&n)==6 && !line_[n] && retained && pattern){
                btt_restore_offered_=true;
                // Admission runs inside the serial burst, before the next editor
                // frame. Check surviving authority here as well as in SyncEditor.
                if(btt_restore_survived_ && (btt_restore_dirty_ || BttModelDirty())) {
                    btt_restore_hold_=btt_mismatch_=true;
                    std::strcpy(file_status_,"Host draft retained; explicit reconciliation required before current BTT restoration");
                }else {
                    btt_restore_pending_=true;btt_restore_readiness_=false;
                    btt_restore_elapsed_=0;btt_restore_tick_=now;
                    btt_poll_=now-1000;btt_status_pending_=false;
                    std::strcpy(file_status_,"Current BTT restoration pending; STOP required while playing");
                }
            }
        }
        if(btt_load_==BttLoad::Device){
            unsigned phase,pattern,bpm,omitted,retained;char reason[80];int n=0;
            if(std::sscanf(line_,"BTBTT1 STATE 1 %u %79s %u %u %u %u%n",&phase,reason,&pattern,&bpm,&omitted,&retained,&n)!=6 || line_[n]){FailBttLoad("Malformed BTT LOAD result",true);return true;}
            if(phase==11 && !std::strcmp(reason,"ok") && retained && pattern){
                if(saved_recovery_) {
                    const auto* active=pattern_target_.State();
                    if(!active || active->protected_preview || active->context==saved_recovery_offer_.context) {
                        btt_load_=BttLoad::RecoveryCheck;btt_poll_=now-1000;
                        return true;
                    }
                }
                btt_pattern_=pattern;btt_map_.fill(0);btt_map_offset_=0;btt_generation_=0;btt_status_pending_=false;btt_load_=BttLoad::Map;
                std::strcpy(file_status_,"BTT loaded on device; receiving complete tune into host RAM");
            }else if(phase==12)FailBttLoad(reason,btt_new_tune_ || saved_recovery_);
        }return true;
    }
    if(line.rfind("BTBTT1 MAP 1 ",0)==0){
        if(btt_load_!=BttLoad::Map || !btt_status_pending_)return true;
        std::istringstream input(std::string(line.substr(13)));uint32_t generation,pattern,offset;
        if(!(input>>generation>>pattern>>offset) || !generation || pattern!=btt_pattern_ || offset!=btt_map_offset_ || (btt_generation_ && generation!=btt_generation_)){
            FailBttLoad("BTT stable identity/generation mismatch",true);return true;
        }
        const auto count=std::min(8u,99u-offset);bool end=false;
        for(unsigned i=0;i<count;++i){uint32_t id;if(!(input>>id)){FailBttLoad("Incomplete BTT stable map",true);return true;}if(tune_boot_proof_==TuneBootProof::Checking && btt_map_[offset+i]!=id) {
                FailBttLoad("Reboot Tune instrument map differs; prior host draft retained",true);return true;
            }
            btt_map_[offset+i]=id;end|=!id;}
        std::string extra;if(input>>extra){FailBttLoad("Malformed BTT stable map",true);return true;}
        btt_generation_=generation;btt_map_offset_+=count;btt_status_pending_=false;
        if(end || btt_map_offset_==99){
            if(!bulk_->Download(device_facts_.boot,btt_generation_,now)){FailBttLoad("Binary download admission failed; prior host draft retained",true);return true;}
            btt_load_=BttLoad::Download;
        }return true;
    }
    if(btt_restore_pending_ && !BttLoading() && line.rfind("BTBTT1 ERROR ",0)==0){
        // Discovery never shares a flight with the initial pattern read. A
        // rejected startup read must release its assembler before readiness poll.
        if(pattern_assembler_.Active()){
            pattern_assembler_.Cancel();snapshot_failed_=true;snapshot_retry_pending_=false;
            Log("Initial BTT pattern read rejected; fresh readback follows authoritative readiness");
        }else if(btt_status_pending_)FailBttLoad("Current BTT readiness discovery rejected; session SAVE not performed",true);
        return true;
    }
    if(BttLoading() && line.rfind("BTBTT1 ERROR ",0)==0){
        if(btt_load_==BttLoad::Digest || btt_load_==BttLoad::BootDigest)
            FailBttLoad("Device rejected BTT runtime confirmation; prior host draft retained",true);
        else
            FailBttLoad("Device BTT LOAD/map rejected; prior host draft retained",btt_load_!=BttLoad::Device);
        return true;
    }
    return false;
}
void BringUpSerial::ServiceBttLoad(uint32_t now){
    if(btt_load_==BttLoad::PatternImport){ServicePatternImport(now);return;}
    if(btt_restoring_ && (btt_boot_request_ || restart_restoring_) &&
       (!device_facts_valid_ || std::strcmp(device_facts_.boot,btt_restore_boot_.data()))){
        bulk_->CancelDownload();FailBttLoad("BTT context boot identity changed; prior host draft retained",true);return;
    }
    if(btt_restoring_ && btt_load_==BttLoad::Readback && btt_restore_snapshot_.Tick(now)==BroTracker::SnapshotAssemblyStatus::Timeout){FailBttLoad("Current BTT readback timed out",true);return;}
    if(btt_load_==BttLoad::RecoveryConfirm)return;
    if(now-btt_at_>=60000){CancelBttLoad();return;}
    if(btt_readonly_retry_) {
        if(now-btt_readonly_retry_at_<(restart_restoring_ && btt_load_==BttLoad::RestoreBaseline ? 1000u : 250u))return;
        btt_readonly_retry_=false;
    }
    if(tx_offset_!=tx_size_ || pending_!=Command::None)return;
    if(BttPatternReadback() && btt_readback_retry_pending_){
        if(now-btt_readback_retry_at_>=1000)RequestBttReadback(now);
        return;
    }
    auto queue=[&](const char* command){tx_size_=std::snprintf(tx_,sizeof(tx_),"%s\n",command);tx_offset_=0;tx_write_attempted_=false;btt_poll_=now;};
    if(btt_load_==BttLoad::RecoveryInfo){
        if(!btt_status_pending_ || now-btt_poll_>=1000){queue("BTBTT1 RECOVER INFO 1");btt_status_pending_=true;}
    }else if(btt_load_==BttLoad::RecoveryApply){
        const auto& p=saved_recovery_offer_;
        if(!bulk_->Framed() || bulk_->LinkIdentity()!=p.link || !SavedRecoveryAvailable()) {
            FailBttLoad("Saved checkpoint recovery link or state changed",true);return;
        }
        char command[96];std::snprintf(command,sizeof(command),"BTBTT1 RECOVER APPLY 1 %u %u",p.context,p.stamp);
        queue(command);btt_load_=BttLoad::Device;btt_submitted_=true;btt_pending_path_=p.destination;
        btt_new_tune_=false;btt_digest_request_={};host_view_seen_=false;
        btt_context_path_=p.destination;btt_boot_matched_=btt_restore_verified_=false;
        btt_current_state_={};
        std::strcpy(file_status_,"Restoring the confirmed canonical checkpoint...");
    }else if(btt_load_==BttLoad::RecoveryCheck){
        const auto* active=pattern_target_.State();
        if(active && !active->protected_preview && active->context!=saved_recovery_offer_.context) {
            btt_load_=BttLoad::Device;queue("BTBTT1 STATUS");
        }else if(now-btt_poll_>=1000)queue("BTTARGET1 GET 1");
    }else if(btt_load_==BttLoad::RestartProof){
        if(!bulk_->Framed()){
            if(!bulk_->Negotiate(device_facts_.boot,now))FailBttLoad("Restart link negotiation failed",true);
        }else if(!btt_status_pending_ || now-btt_poll_>=1000){queue("BTBTT1 RESTART GET 1");btt_status_pending_=true;}
    }else if(btt_load_==BttLoad::RestartClaim){
        if(!bulk_->Framed() || bulk_->LinkIdentity()!=restart_read_.link || !RestartProofMatches()) {
            FailBttLoad("Restart claim identity changed",true);return;
        }
        if(!btt_status_pending_ || now-btt_poll_>=BroTracker::kRestartClaimRetryMs){
            if(btt_restore_retries_==BroTracker::kRestartClaimAttempts) {
                FailBttLoad("Restart claim reply unconfirmed",true);return;
            }
            char command[96];std::snprintf(command,sizeof(command),"BTBTT1 RESTART CLAIM 1 %u",restart_read_.sequence);
            queue(command);btt_status_pending_=true;++btt_restore_retries_;
        }
    }else if(btt_load_==BttLoad::Context || btt_load_==BttLoad::RestoreCheck){
        if(!btt_status_pending_){queue("BTBTT1 CONTEXT 1");btt_status_pending_=true;}
    }else if(btt_load_==BttLoad::RestoreBaseline){
        if(restart_restoring_) {
            const auto* state=pattern_target_.State();
            if(state) {
                if(const auto* verified=preview_.WorkingReadback(restart_read_.context,state->published,restart_read_.edit)) {
                    btt_restore_snapshot_.InstallConfirmed(*verified);
                    btt_load_=BttLoad::Readback;
                    return;
                }
            }
        }
        if(!restart_restoring_ && !pattern_assembler_.Snapshot())return;
        if(!next_snapshot_id_){FailBttLoad("Working readback identity exhausted",true);return;}
        const auto id=next_snapshot_id_++;btt_restore_snapshot_.Request(id,now,2);btt_restore_read_id_=id;btt_restore_label_=false;
        if(restart_restoring_)
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTPREVIEW2 %u GET 1 %u 0\n",restart_read_.context,id);
        else tx_size_=std::snprintf(tx_,sizeof(tx_),"BTPREVIEW1 GET 1 %u 0\n",id);
        tx_offset_=0;tx_write_attempted_=false;
        btt_load_=BttLoad::Readback;
    }else if(btt_load_==BttLoad::Waiting){
        if(!btt_private_pending_){
            if(btt_digest_request_ && !bulk_->Framed()){
                if(!bulk_->Negotiate(device_facts_.boot,now))FailBttLoad("BTT digest link negotiation failed",false);
                return;
            }
            if(btt_new_tune_)
                tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 NEW 1 %u %s\n",btt::kNativeRows,btt_new_identity_.c_str());
            else if(btt_digest_request_)
                tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 LOAD2 1 %" PRIu32 " %" PRIu32 " %s\n",
                    btt_digest_request_.high,btt_digest_request_.low,btt_pending_path_.c_str());
            else tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 LOAD 0 %s\n",btt_pending_path_.c_str());
            tx_offset_=0;tx_write_attempted_=false;
            btt_load_=BttLoad::Device;btt_submitted_=true;btt_poll_=now;
        }else if(!btt_status_pending_ || now-btt_poll_>=1000){queue("BTBTT1 STATUS");btt_status_pending_=true;}
    }else if(btt_load_==BttLoad::Device && now-btt_poll_>=1000)queue("BTBTT1 STATUS");
    else if(btt_load_==BttLoad::Map && !bulk_->Framed()){
        if(!bulk_->Negotiate(device_facts_.boot,now))FailBttLoad("Binary link negotiation failed; prior host draft retained",true);
    }else if(btt_load_==BttLoad::Map && !btt_status_pending_){
        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 MAP 1 %u\n",btt_map_offset_);tx_offset_=0;tx_write_attempted_=false;btt_status_pending_=true;
    }else if(btt_load_==BttLoad::Download){
        if(bulk_->DownloadResult()==BttBulkTransport::Result::Failed){FailBttLoad(bulk_->DownloadError(),true);return;}
        if(bulk_->DownloadResult()==BttBulkTransport::Result::Ready){
            btt_received_=bulk_->TakeVerifiedCandidate();btt_load_=BttLoad::Readback;
            pattern_assembler_.Clear();
            if(saved_recovery_)btt_restoring_=true;
            if(btt_restoring_)btt_load_=BttLoad::RestoreBaseline;
            else {preview_.FileLoaded();preview_.Suspend(true);}
            btt_readback_retries_=0;
            if(!btt_restoring_ && btt_digest_request_){
                btt_load_=BttLoad::Digest;btt_digest_polls_=0;btt_status_pending_=false;
            }else if(btt_restoring_ && btt_boot_request_){
                btt_current_check_=btt_current_cap_ && (!btt_boot_cap_ || btt_generation_!=1);
                btt_load_=BttLoad::BootDigest;btt_status_pending_=false;
            }else if(!restart_restoring_)RequestBttReadback(now);
        }
    }else if(btt_load_==BttLoad::BootDigest){
        if(btt_status_pending_)return;
        ++btt_boot_request_.low;
        char command[96];
        std::snprintf(command,sizeof(command),"BTBTT1 %s 1 %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32,
            btt_current_check_?"CURRENTCHECK":"BOOTCHECK",btt_boot_request_.high,btt_boot_request_.low,
            btt_generation_,btt_pattern_);
        queue(command);btt_status_pending_=true;
    }else if(btt_load_==BttLoad::Digest){
        if(btt_status_pending_ && now-btt_poll_<1000)return;
        if(btt_digest_polls_==3){FailBttLoad("BTT runtime confirmation timed out; prior host draft retained",true);return;}
        char command[96];
        std::snprintf(command,sizeof(command),"BTBTT1 DIGEST 1 %" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRIu32,
            btt_digest_request_.high,btt_digest_request_.low,btt_generation_,btt_pattern_);
        queue(command);btt_status_pending_=true;++btt_digest_polls_;
    }else if(btt_load_==BttLoad::Readback){
        const auto* snapshot=btt_restoring_?btt_restore_snapshot_.Snapshot():pattern_assembler_.Snapshot();if(!snapshot)return;
        // The pre-CLAIM readback verified the active Pattern and instrument map.
        // Recheck the live scope and verify the bytes copied into host ownership.
        if(restart_restoring_ && btt_restore_verified_) {
            if(!RestartProofMatches() || !bulk_->Framed() || bulk_->LinkIdentity()!=restart_read_.link ||
               !btt_received_ || btt_received_->saved_bytes!=restart_read_.bytes ||
               bulk_->VerifiedRawCrc()!=restart_read_.raw) {
                FailBttLoad("Restart checkpoint integrity or live context mismatch",true);return;
            }
            InstallBtt(restart_read_.bytes,restart_read_.crc);
            return;
        }
        if(!btt_received_){FailBttLoad("Verified BTT candidate unavailable; prior host draft retained",true);return;}
        const auto& document=*btt_received_;
        btt::Workspace work;btt::Pattern pattern;
        if(btt::Materialize(document,btt_pattern_,pattern,work)!=btt::Result::Ok ||
           pattern.rows!=snapshot->pattern.active_rows || pattern.channels!=snapshot->pattern.active_channels || document.bpm!=snapshot->tempo_hundredths){FailBttLoad("BTT/editor readback mismatch; prior host draft retained",true);return;}
        bool ended=false;for(unsigned i=0;i<99;++i){const auto id=btt_map_[i];if(!id){ended=true;continue;}
            if(ended || !btt::Find(document,"INST",id) || std::find(btt_map_.begin(),btt_map_.begin()+i,id)!=btt_map_.begin()+i){FailBttLoad("BTT instrument identity map invalid",true);return;}}
        for(unsigned r=0;r<pattern.rows;++r)for(unsigned c=0;c<pattern.channels;++c){
            const auto cell=pattern.At(r*pattern.channels+c);const auto got=snapshot->pattern.cells[r][c];
            const auto stable=got.instrument==BroTracker::kNoInstrumentUpdate?0:got.instrument<99?btt_map_[got.instrument]:0;
            if(cell.note!=got.note || cell.instrument!=stable || cell.timing!=uint8_t(snapshot->pattern.note_off_timing[r][c])){FailBttLoad("BTT stable cell/readback mismatch; prior host draft retained",true);return;}
        }
        if(restart_restoring_) {
            if(!RestartProofMatches() || document.saved_bytes!=restart_read_.bytes ||
               document.whole_crc!=restart_read_.crc || bulk_->VerifiedRawCrc()!=restart_read_.raw ||
               document.bpm!=restart_read_.bpm) {
                FailBttLoad("Restart checkpoint integrity or live context mismatch",true);return;
            }
            btt_load_=BttLoad::RestartClaim;btt_status_pending_=false;btt_restore_retries_=0;return;
        }else if(btt_restoring_ && !btt_restore_verified_){btt_load_=BttLoad::RestoreCheck;btt_status_pending_=false;return;}
        AdoptBtt(document);
    }
}
void BringUpSerial::ConfirmBttDigest(std::string_view reply,bool boot){
    const bool current=boot && btt_current_check_;
    const std::string_view prefix=current?"BTBTT1 CURRENTCHECKED 1 ":
        boot?"BTBTT1 BOOTCHECKED 1 ":"BTBTT1 DIGESTED 1 ";
    const auto rejected=[&](){FailBttLoad("BTT runtime confirmation mismatch; prior host draft retained",true);};
    if(reply.substr(0,prefix.size())!=prefix){rejected();return;}
    reply.remove_prefix(prefix.size());
    const char* expected_boot=boot?btt_restore_boot_.data():device_facts_.boot;
    if(reply.size()<34 || reply.substr(0,32)!=expected_boot ||
       std::strcmp(expected_boot,device_facts_.boot) || reply[32]!=' '){
        rejected();return;
    }
    reply.remove_prefix(33);
    uint32_t fields[10]{};
    const unsigned last=current?9:boot?5:4;
    for(unsigned i=0;i<=last;++i){
        const auto split=reply.find(' ');
        if((i==last)!=(split==reply.npos)){rejected();return;}
        const auto field=reply.substr(0,split);
        const auto parsed=std::from_chars(field.data(),field.data()+field.size(),fields[i]);
        if(parsed.ec!=std::errc{} || parsed.ptr!=field.data()+field.size()){rejected();return;}
        if(i<last)reply.remove_prefix(split+1);
    }
    const auto request=boot?btt_boot_request_:btt_digest_request_;
    if(!device_facts_valid_ || !(request==BroTracker::BttLoadIdentity{fields[0],fields[1]}) ||
       fields[2]!=btt_generation_ || fields[3]!=btt_pattern_){rejected();return;}
    if(boot && fields[4]==1 && fields[5]==0 && !btt_boot_matched_){
        if(saved_recovery_){rejected();return;}
        if(!current && btt_current_cap_){
            btt_current_check_=true;btt_status_pending_=false;return;
        }
        btt_load_=BttLoad::RestoreBaseline;RequestBttReadback(diagnostic_now_);return;
    }
    if(boot && fields[4]!=2){rejected();return;}
    if(current) {
        const std::array<uint32_t,4> state{fields[6],fields[7],fields[8],fields[9]};
        if(!state[2] || state[2]!=state[3] || (btt_boot_matched_ && state!=btt_current_state_)){
            rejected();return;
        }
        btt_current_state_=state;
    }
    VerifyBttDigest(fields[boot?5:4],boot);
}
void BringUpSerial::VerifyBttDigest(uint32_t value,bool boot){
    const auto rejected=[&](){FailBttLoad("BTT runtime confirmation mismatch; prior host draft retained",true);};
    if(!btt_received_){rejected();return;}
    const auto& document=*btt_received_;
    btt::Workspace work;btt::Pattern pattern;
    if(btt::Materialize(document,btt_pattern_,pattern,work)!=btt::Result::Ok ||
       !pattern.rows || pattern.rows>BroTracker::kRealtimePatternRowCapacity ||
       !pattern.channels || pattern.channels>BroTracker::kRealtimePatternChannelCapacity ||
       !BroTracker::ValidInteractiveTempo(document.bpm)){rejected();return;}
    unsigned slots=0;
    while(slots<btt_map_.size() && btt_map_[slots]){
        const auto stable=btt_map_[slots];
        if(std::find(btt_map_.begin(),btt_map_.begin()+slots,stable)!=btt_map_.begin()+slots){
            rejected();return;
        }
        ++slots;
    }
    if(std::any_of(btt_map_.begin()+slots,btt_map_.end(),[](uint32_t id){return id!=0;})){
        rejected();return;
    }
    BroTracker::DevicePatternSnapshot baseline;
    baseline.version=2;baseline.transfer_id=btt_generation_;baseline.tempo_hundredths=document.bpm;
    baseline.pattern.active_rows=pattern.rows;baseline.pattern.active_channels=pattern.channels;
    BroTracker::BttRuntimeDigest digest(pattern.rows,pattern.channels,document.bpm);
    std::array<bool,99> used{};
    for(unsigned r=0;r<pattern.rows;++r)for(unsigned c=0;c<pattern.channels;++c){
        const auto cell=pattern.At(r*pattern.channels+c);
        if(cell.fx[0] || cell.fx[1] || cell.fx[2]){rejected();return;}
        unsigned slot=BroTracker::kNoInstrumentUpdate;
        if(cell.instrument){
            const auto mapped=std::find(btt_map_.begin(),btt_map_.begin()+slots,cell.instrument);
            if(mapped==btt_map_.begin()+slots){rejected();return;}
            slot=unsigned(mapped-btt_map_.begin());used[slot]=true;
        }
        baseline.pattern.cells[r][c]={cell.note,static_cast<uint8_t>(slot)};
        baseline.pattern.note_off_timing[r][c]=static_cast<BroTracker::NoteOffTiming>(cell.timing);
        digest.Cell(cell.note,slot,cell.timing);
    }
    digest.SlotCount(slots);
    for(unsigned slot=0;slot<slots;++slot){
        btt::SavedInstrument saved;
        const auto stable=btt_map_[slot];
        if(btt::InspectInstrument(document,stable,saved,work)!=btt::Result::Ok ||
           saved.type<1 || saved.type>3 || saved.present!=saved.understood ||
           (saved.type!=1 && ((saved.present&3) || saved.resource_present)) ||
           (saved.type!=2 && (saved.present&4))){rejected();return;}
        const auto midi=saved.type==2?(saved.present&4?saved.midi:1):0;
        const auto root=saved.type==1?(saved.present&1?saved.root:60):0;
        const auto fine=saved.type==1 && (saved.present&2)?saved.fine:0;
        std::string_view path;
        if(saved.type==1){
            auto& block=work.block;
            if(!saved.resource_present || saved.resource_encoding!=6 ||
               saved.resource_length<2 || saved.resource_length>BroTracker::kSamplePathMaximum+1 ||
               document.backing->read(saved.resource_offset,block.data(),saved.resource_length)!=saved.resource_length ||
               block[0]){rejected();return;}
            path={reinterpret_cast<const char*>(block.data()+1),saved.resource_length-1};
            if(!BroTracker::ValidSamplePath(path) || root<24 || root>127 || fine>99){rejected();return;}
        }
        if(saved.type==2 && (midi<1 || midi>16)){rejected();return;}
        digest.Slot(stable,saved.type,saved.type!=1 || used[slot],midi,root,fine,
                    saved.type==1 && used[slot]?80:0,path);
    }
    if(digest.Value()!=value || (boot && btt_current_check_ && btt_current_state_[2]!=document.bpm)){
        rejected();return;
    }
    if(boot && !btt_boot_matched_){
        btt_boot_matched_=true;btt_status_pending_=false;btt_load_=BttLoad::RestoreCheck;
        return;
    }
    AdoptBtt(document);
    if(pattern_load_state_==PatternLoadState::Succeeded){
        pattern_assembler_.InstallConfirmed(baseline);
        if(boot){
            btt_restore_snapshot_.InstallConfirmed(baseline);
            preview_.ConfirmWorking(baseline,btt_current_state_[0],btt_current_state_[1]);
        }
        Log(boot?(btt_current_check_?"BTT current context confirmed; published and working baselines agree":
                   "BTT boot context confirmed; published and working baselines agree"):
                 "BTT runtime confirmation validated; no baseline GET");
    }
}
void BringUpSerial::AdoptBtt(const btt::Document& document){
    if(saved_recovery_ && (document.saved_bytes!=saved_recovery_offer_.bytes ||
       document.whole_crc!=saved_recovery_offer_.crc || btt_pattern_!=saved_recovery_offer_.pattern)) {
        FailBttLoad("Recovered Tune differs from confirmed checkpoint",true);return;
    }
    if(tune_boot_proof_==TuneBootProof::Checking) {
        if(!btt_working_.SameTuneIdentity(document)) {
            FailBttLoad("Reboot Tune identity differs; prior host draft retained",true);
            return;
        }
        tune_boot_proof_=TuneBootProof::Verified;
        btt_received_.reset();btt_load_=BttLoad::Idle;
        btt_restore_pending_=btt_restoring_=btt_restore_hold_=false;
        return;
    }
    InstallBtt(document.saved_bytes,document.whole_crc);
}
void BringUpSerial::InstallBtt(uint32_t bytes,uint32_t crc){
    const auto expected_raw=restart_restoring_?std::optional<uint32_t>{restart_read_.raw}:std::nullopt;
    if(btt_working_.AdoptCandidate(btt_received_->backing,expected_raw)!=btt::Result::Ok){
        FailBttLoad("Host BTT adoption failed; prior host draft retained",true);return;
    }
    const bool restored=btt_restoring_;
    // A successful host replacement establishes a new document lifetime, even
    // when the tune ID or pathname matches. Failed loads never reach this point.
    if(!++btt_document_lifetime_)++btt_document_lifetime_;
    tune_activation_={};tune_target_={};tune_pending_={};tune_outgoing_={};tune_reconnect_=false;
    tune_reconciliation_={};tune_boot_proof_=TuneBootProof::None;
    btt_named_save_={};
    if(!restored && !saved_recovery_ && !btt_new_tune_ && BroTracker::ValidBttTarget(btt_pending_path_))
        btt_named_save_={true,btt_pending_path_,btt_working_.Revision(),bytes,bulk_->VerifiedRawCrc(),crc};
    btt_received_.reset();btt_adopted_revision_=btt_working_.Revision();btt_destination_=btt_restoring_?btt_context_path_:btt_pending_path_;
    if(BroTracker::BttWorkReserved(btt_destination_))btt_destination_.clear();
    btt_load_=BttLoad::Idle;btt_mismatch_=btt_restore_hold_=false;btt_editor_install_=true;pattern_load_state_=PatternLoadState::Succeeded;
    continuity_pending_=continuity_ready_=continuity_auto_=false;
    pattern_source_=btt_destination_;
    if(btt_restoring_){
        btt_restore_pending_=btt_restore_hold_=btt_restoring_=false;btt_restore_install_=true;
        startup_decided_=true;initial_sync_ready_=true;
        if(direct_cap_ && session_lineage_persisted_){checkpoint_revision_=btt_working_.Revision();checkpoint_lifetime_=btt_document_lifetime_;
            checkpoint_pattern_=btt_pattern_;checkpoint_mute_=mute_.Mask();checkpoint_destination_=btt_context_path_;checkpoint_view_=host_view_;host_checkpoint_failed_=false;}
        // Drop old preview readbacks only after validated complete adoption.
        // This does not reset session-owned cursor/view or mute.
        preview_.FileLoaded();
        if(restart_restoring_) {
            const auto activation=pattern_target_.Activation();
            const auto* state=pattern_target_.State();
            const auto* working=btt_restore_snapshot_.Snapshot();
            tune_activation_={*activation,restart_read_.pattern,true};
            preview_.BindContext(activation->context,false);
            preview_.ConfirmWorking(*working,state->published,state->working);
            checkpoint_context_=activation->context;checkpoint_edit_=state->working;checkpoint_crc_=restart_read_.crc;
            checkpoint_tempo_id_=tempo_.State().applied_id;checkpoint_mute_next_=mute_.NextIdentity();
            if(restore_view_pending_)checkpoint_view_=restored_view_;
            restart_restoring_=false;restart_read_={};
            Log("Verified canonical checkpoint adopted on the same boot");
        }
    }else {preview_session_=false;preview_.FileLoaded();}
    if(saved_recovery_) {
        checkpoint_revision_=btt_working_.Revision();checkpoint_lifetime_=btt_document_lifetime_;
        checkpoint_pattern_=btt_pattern_;checkpoint_mute_=mute_.Mask();checkpoint_destination_=btt_destination_;
        checkpoint_view_=restore_view_pending_?restored_view_:host_view_;host_checkpoint_failed_=false;
        host_view_seen_=false;
        saved_recovery_=false;saved_recovery_offer_={};
        Log("Explicit canonical checkpoint recovery synchronized");
    }
    preview_.Suspend(false);
    snapshot_requested_=true;snapshot_failed_=false;tempo_.Refresh();next_refresh_=true;collection_request_=true;collection_ready_=false;
    std::snprintf(file_status_,sizeof(file_status_),"BTT %s | pattern %u | host RAM",restored?"restored":"loaded",btt_pattern_);
    char evidence[180];std::snprintf(evidence,sizeof(evidence),"bytes=%u raw_crc=%u embedded_crc=%u generation=%u pattern=%u patterns=%u instruments=%u",bytes,bulk_->VerifiedRawCrc(),crc,btt_generation_,btt_pattern_,unsigned(btt_working_.PatternIds().size()),unsigned(btt_working_.InstrumentIds().size()));Log(restored?"BTT current context restored:":"BTT host adoption validated:",evidence);
}
bool BringUpSerial::ModelEdits(const LocalPatternEditor& editor){
    const auto* draft=editor.Draft();if(!draft)return true;
    if(!editor_seen_ || !BroTracker::SamePattern(*draft,observed_editor_))for(unsigned r=0;r<draft->active_rows;++r)for(unsigned c=0;c<draft->active_channels;++c){
        if(editor_seen_ && draft->cells[r][c].note==observed_editor_.cells[r][c].note && draft->cells[r][c].instrument==observed_editor_.cells[r][c].instrument && draft->note_off_timing[r][c]==observed_editor_.note_off_timing[r][c])continue;
        const auto cell=draft->cells[r][c];const uint32_t stable=cell.instrument==BroTracker::kNoInstrumentUpdate?0:cell.instrument<99?btt_map_[cell.instrument]:0;
        if((cell.instrument!=BroTracker::kNoInstrumentUpdate && !stable) || btt_working_.EditCell(tune_activation_.pattern?tune_activation_.pattern:btt_pattern_,r,c,cell.note,stable,uint8_t(draft->note_off_timing[r][c]))!=btt::Result::Ok){
            std::strcpy(file_status_,"Host BTT edit rejected/allocation failed; playback publication blocked");btt_mismatch_=true;return false;
        }
    }
    return true;
}
