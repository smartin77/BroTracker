#include "bringup_serial.h"
#include "bringup/binary_storage.h"
#include "bringup/binary_session.h"
#include "binary_storage_host.h"
#include <algorithm>
#include <sstream>
#include "../../tools/btt/standalone_pattern.h"
#include "bringup/btt_pattern_export_protocol.h"
#include "bringup/pattern_import_protocol.h"
#include "bringup/session_ownership.h"

#ifndef BROTRACKER_BTX_BINARY_ONLY
bool BringUpSerial::BttSaveLine(uint32_t now) {
    const std::string_view line(line_,used_);
    if(line=="BTTEST1 ERROR command-busy" && btt_save_phase_==BttSavePhase::ContextWait) {
        btt_save_phase_=BttSavePhase::ContextRequest;btt_readonly_retry_=true;btt_readonly_retry_at_=now;
        return true; // Retry only the explicitly unexecuted read-only context query.
    }
    if(line.rfind("BTBTT1 PEXPORTED 1 ",0)==0) {
        if(btt_save_phase_!=BttSavePhase::PatternWait)return true;
        std::istringstream input(std::string(line.substr(18)));uint32_t id,len,raw,btt,result;std::string op,token,extra;
        char path[256];BroTracker::Bulk::Id operation;
        if(!(input>>id>>op>>len>>raw>>btt>>result>>token) || input>>extra ||
           !BroTracker::BttCommitId(op,operation) || operation!=bulk_->UploadOperation() || id!=btt_pattern_export_id_ ||
           len!=btt_save_.length || raw!=btt_save_.raw_crc || btt!=btt_save_.btt_crc ||
           !BroTracker::DecodePathToken(token,path,sizeof(path),true) || btt_save_.target!=path || result>unsigned(BroTracker::PatternFileResult::ResourceCapacity))return true;
        if(!result) {
            btt_save_.file_saved=true;
            if(btt_save_lifetime_==btt_document_lifetime_){pattern_source_=btt_save_.target;pattern_source_path_=true;}
            FailBttSave(BttSaveState::Saved,"Pattern saved; references current instrument slots; definitions/samples are external");
        }else FailBttSave(BttSaveState::Failed,BroTracker::PatternFileResultName(BroTracker::PatternFileResult(result)));
        return true;
    }
    if(btt_save_phase_==BttSavePhase::ContextWait && line.rfind("BTBTT1 CONTEXT 1 ",0)==0) {
        std::istringstream input(std::string(line.substr(17)));uint32_t gen,pattern;std::string token,extra;
        char path[256];
        if(!(input>>gen>>pattern>>token) || input>>extra || !gen || pattern!=btt_pattern_ ||
           (token!="-" && !BroTracker::DecodePathToken(token,path,sizeof(path),true))) {
            btt_mismatch_=btt_restore_hold_=true;
            FinishBttSave(BttSaveState::Saved,"File saved; current device context could not be confirmed");return true;
        }
        btt_save_context_=gen;
        if(direct_cap_) {
            if(btt_save_session_ || btt_save_export_) {
                if(!StartDirectTransfer(now))FailBttSave(BttSaveState::Failed,"Session snapshot transfer refused");
            }else if(target_client_.Request(btt_save_.target.c_str(),now)) {
                btt_save_.base=target_client_.Facts();btt_save_phase_=BttSavePhase::Inspect;
            }else FailBttSave(BttSaveState::Rejected,"Target inspection refused");
        }else btt_save_phase_=BttSavePhase::HandoffRequest;
        return true;
    }
    if(line.rfind("BTBTT1 HANDED 1 ",0)!=0)return false;
    uint32_t f[9]{};
    if(btt_save_phase_!=BttSavePhase::HandoffWait ||
       !BroTracker::SnapshotFields(line_,used_,"BTBTT1 HANDED 1 ",f,9) ||
       f[0]!=btt_save_.commit.id || f[5]!=btt_save_.length || f[6]!=btt_save_.raw_crc || f[7]!=btt_save_.btt_crc)return true;
    if(f[1]<1 || f[1]>3 || f[8]>unsigned(BroTracker::PatternFileResult::ResourceCapacity) ||
       (f[1]==3 && f[8]!=unsigned(BroTracker::PatternFileResult::Ok)))return true;
    if(f[1]==1) {
        btt_mismatch_=btt_restore_hold_=true;
        FinishBttSave(BttSaveState::Saved,"File saved; exact-artifact device handoff rejected, previous context retained");return true;
    }
    if(!f[2] || !f[3] || f[4]!=btt_pattern_ || btt_save_lifetime_!=btt_document_lifetime_ || btt_working_.Revision()!=btt_save_.revision) {
        btt_mismatch_=btt_restore_hold_=true;
        FinishBttSave(BttSaveState::Unconfirmed,"File saved; applied-context response differs from frozen host document");return true;
    }
    btt_save_.device_applied=true;btt_save_.session_persisted=f[1]==3;
    btt_generation_=f[2];btt_adopted_revision_=btt_save_.revision;btt_context_path_=btt_save_.target;
    btt_save_pattern_.transfer_id=f[3];pattern_assembler_.InstallConfirmed(btt_save_pattern_);
    preview_.ConfirmWorking(btt_save_pattern_,f[3],0);preview_.Suspend(false);
    snapshot_requested_=true;next_refresh_=true;tempo_.Refresh();collection_request_=true;collection_ready_=false;
    const auto reason=std::string("File saved; device applied; session checkpoint ")+BroTracker::PatternFileResultName(BroTracker::PatternFileResult(f[8]))+"; restart continuity not confirmed";
    FinishBttSave(BttSaveState::Saved,f[1]==3?"Tune saved; device applied; complete session checkpoint confirmed":reason.c_str());return true;
}
#endif

bool BringUpSerial::BttSaveSettled()const {
    if(const auto* state=pattern_target_.State(); state && state->protected_preview) return false;
    return connected_ && device_facts_valid_ && MidiRecoveryStopped() &&
        !TransportPending() && !PublicationBusy() && FileIdle() && (!FilePending() || btt_save_session_) &&
        !PatternListBusy() && !InstrumentVisitActive() && !InstrumentCommitPending() && !audition_queued_ &&
        !audition_cancel_id_ && !exit_requested_ && !btt_mismatch_ && !BttLoading() &&
        !btt_restore_pending_ && !btt_restore_hold_ && !export_receiver_.Active() &&
        SdStatus()!=SdAvailability::Unavailable &&
        (!tempo_.Supported() || tempo_.Synchronized()) &&
        (!mute_.Supported() || mute_.Synchronized());
}

const char* BringUpSerial::BttNamedSaveBlocker(bool pattern_export)const {
    if(!connected_)return "Connect and synchronize with Teensy";
    if(!btt_working_.Ready())return "Load or create a complete Tune first";
    if(!pattern_export && !direct_cap_ && !handoff_cap_)return "Firmware lacks saved-context handoff capability";
    if(!direct_cap_ && !upload_cap_)return "Firmware lacks BTT candidate upload capability";
    if(pattern_export && !pattern_export_cap_)return "Firmware lacks selected Pattern export capability";
    if(!pattern_export && !target_client_.Supported())return "Firmware lacks target inspection capability";
    if(!pattern_export && !direct_cap_ && !bulk_->NamedCommitSupported())return "Firmware lacks scoped named Save capability";
    if(BttSaveInProgress())return "Save is in progress";
    if(btt_save_.state==BttSaveState::Unconfirmed || btt_save_.commit.state==BroTracker::BttCommitState::Recovery)
        return "Reconcile the previous uncertain Save before retrying";
    if(SdStatus()==SdAvailability::Unavailable)return "SD storage is unavailable";
    if(UserActionsBlocked())return "Synchronize or recover the current Tune first";
    if(!MidiRecoveryStopped())return "Stop playback and wait for MIDI recovery";
    if(!BttSaveSettled() || pending_!=Command::None || tx_offset_!=tx_size_)
        return "Wait for pending storage, editor or transport work";
    return "";
}

bool BringUpSerial::RequestBttSave(LocalPatternEditor& editor,const char* target,uint32_t now,bool complete_context,bool pattern_export) {
        BroTracker::DevTraceRequest trace(log_,"RequestBttSave");
        trace.Detail("target=%s complete_context=%u pattern_export=%u",target?target:"(null)",unsigned(complete_context),unsigned(pattern_export));
        const bool trace_result=[&]() -> bool {
    if(BttSaveInProgress() || btt_save_.state==BttSaveState::Unconfirmed ||
       btt_save_.commit.state==BroTracker::BttCommitState::Recovery ||
       (btt_save_.commit.id && bulk_->UploadActive()))return false;
    // Preserve outstanding/uncertain result and recovery evidence; no implicit retry.
    btt_save_={};btt_save_.target=target?target:"";
    btt_save_session_=false;btt_save_complete_=complete_context;
    btt_save_export_=pattern_export;
    if(complete_context && !CompleteTuneSaveAvailable()) {
        FinishBttSave(BttSaveState::Rejected,CompleteTuneSaveBlocker());return false;
    }
    if(pattern_export && *NamedPatternSaveBlocker()) {
        FinishBttSave(BttSaveState::Rejected,NamedPatternSaveBlocker());return false;
    }
    if(!target || (pattern_export?!BroTracker::ValidPatternTarget(target):!BroTracker::ValidBttTarget(target))) {
        FinishBttSave(BttSaveState::Rejected,pattern_export?"Invalid or reserved SD-relative Pattern target":"Invalid or reserved SD-relative .btt target");return false;
    }
    if((!direct_cap_ && !upload_cap_) || (pattern_export?!pattern_export_cap_:!target_client_.Supported() || (!direct_cap_ && !bulk_->NamedCommitSupported()))) {
        FinishBttSave(BttSaveState::Rejected,"Firmware lacks target inspection, upload or scoped commit capability");return false;
    }
    SyncEditor(editor,now); // Observe the last draft before composing every pattern.
    if(UserActionsBlocked() || !BttSaveSettled() || !btt_working_.Ready() ||
       !editor.Ready() || pending_!=Command::None || tx_offset_!=tx_size_) {
        FinishBttSave(BttSaveState::Rejected,"Save requires stopped, settled editor and idle storage/transport");return false;
    }
    if(btt_working_.Snapshot(btt_save_snapshot_)!=btt::Result::Ok) {
        FinishBttSave(BttSaveState::Failed,"Complete BTT snapshot validation/composition failed");return false;
    }
    const auto& d=btt_save_snapshot_.Document();
    btt_save_.revision=btt_save_snapshot_.Revision();btt_save_.length=d.saved_bytes;btt_save_.btt_crc=d.whole_crc;
    uint8_t block[512];uint32_t crc=0xffffffffu;
    for(uint32_t at=0;at<d.saved_bytes;) {
        const auto n=std::min<uint32_t>(sizeof(block),d.saved_bytes-at);
        if(d.backing->read(at,block,n)!=n) {
            FinishBttSave(BttSaveState::Failed,"Frozen snapshot integrity read failed");return false;
        }
        crc=BroTracker::BttExportCrc(crc,block,n);at+=n;
    }
    btt_save_.raw_crc=crc^0xffffffffu;btt_save_boot_=device_facts_.boot;
    btt_save_lifetime_=btt_document_lifetime_;
    if(pattern_export && direct_cap_) {
        btt_save_phase_=BttSavePhase::ContextRequest;btt_save_at_=now;btt_save_.state=BttSaveState::Pending;
        btt_save_.reason="Saving selected RAM Pattern directly";editor.SetLocked(true);return true;
    }
    if(pattern_export) {
        btt::Pattern p;btt::Workspace work;BroTracker::RealtimePattern out;
        const auto result=btt::StandalonePattern(d,btt_pattern_,btt_map_.data(),unsigned(btt_map_.size()),p,work,out);
        if(result!=BroTracker::PatternFileResult::Ok) {
            FinishBttSave(BttSaveState::Rejected,"Standalone Pattern cannot carry this pattern's FX, opaque fields, geometry or unresolved slot references");return false;
        }
        if(btt_pattern_export_id_==UINT32_MAX || !bulk_->Upload(btt_save_snapshot_,btt_save_boot_.c_str(),now)) {
            FinishBttSave(BttSaveState::Failed,"Pattern snapshot upload admission failed");return false;
        }
        ++btt_pattern_export_id_;btt_save_phase_=BttSavePhase::Upload;
        btt_save_.state=BttSaveState::Pending;btt_save_.reason="Uploading authoritative selected-Pattern source";
        editor.SetLocked(true);return true;
    }
    if(direct_cap_ && !pattern_export) {
        editor.SetLocked(true);btt_save_phase_=BttSavePhase::ContextRequest;btt_save_at_=now;
        btt_save_.state=BttSaveState::Pending;btt_save_.reason="Saving frozen BTX snapshot directly; session unchanged";return true;
    }
    if(complete_context) {
        btt::Pattern p;btt::Workspace work;
        if(btt::Materialize(d,btt_pattern_,p,work)!=btt::Result::Ok) {
            FinishBttSave(BttSaveState::Rejected,"Selected pattern cannot be frozen");return false;
        }
        btt_save_pattern_={};btt_save_pattern_.version=2;btt_save_pattern_.tempo_hundredths=d.bpm;
        auto& out=btt_save_pattern_.pattern;out.active_rows=p.rows;out.active_channels=p.channels;
        if(p.rows>BroTracker::kRealtimePatternRowCapacity || p.channels>BroTracker::kRealtimePatternChannelCapacity) {
            FinishBttSave(BttSaveState::Rejected,"Selected pattern geometry cannot be applied");return false;
        }
        for(unsigned r=0;r<p.rows;++r)for(unsigned c=0;c<p.channels;++c) {
            const auto v=p.At(r*p.channels+c);unsigned slot=BroTracker::kNoInstrumentUpdate;
            if(v.instrument) {
                const auto it=std::find(btt_map_.begin(),btt_map_.end(),v.instrument);
                if(it==btt_map_.end()){FinishBttSave(BttSaveState::Rejected,"Selected instrument has no current slot binding");return false;}
                slot=unsigned(it-btt_map_.begin());
            }
            if(v.fx[0] || v.fx[1] || v.fx[2]){FinishBttSave(BttSaveState::Rejected,"Selected FX cannot be applied by current realtime engine");return false;}
            out.cells[r][c]={v.note,uint8_t(slot)};out.note_off_timing[r][c]=BroTracker::NoteOffTiming(v.timing);
        }
        editor.SetLocked(true);
    }
    if(!target_client_.Request(target,now)) {
        FinishBttSave(BttSaveState::Rejected,"Target inspection admission refused");return false;
    }
    btt_save_.base=target_client_.Facts();
    btt_save_.state=BttSaveState::Pending;btt_save_.reason="Inspecting target for frozen snapshot";
    btt_save_phase_=BttSavePhase::Inspect;return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,btt_save_.reason.c_str());
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestBttSave",trace.Id());
        return trace_result;
    }

void BringUpSerial::FinishBttSave(BttSaveState state,const char* why) {
    if(btt_save_session_) {
        session_save_succeeded_=state==BttSaveState::Saved;
        session_save_recovery_required_=!session_save_succeeded_;
        host_checkpoint_failed_=!session_save_succeeded_;
        if(session_save_succeeded_) {
            if (bulk_->UsesBinaryUsb()) btt_context_path_ = btt_destination_;
            checkpoint_revision_=btt_save_.revision;checkpoint_lifetime_=btt_save_lifetime_;checkpoint_pattern_=btt_save_pattern_id_;
            checkpoint_mute_=CheckpointMute();checkpoint_destination_=btt_destination_;checkpoint_view_=save_view_;
            checkpoint_context_=btt_save_context_;
            checkpoint_edit_=btt_save_edit_;
            checkpoint_crc_=btt_save_.btt_crc;
            checkpoint_tempo_id_=tempo_.State().applied_id;checkpoint_mute_next_=mute_.NextIdentity();
            session_lineage_persisted_=true;
        }
        std::snprintf(file_status_,sizeof(file_status_),"Session save: %s",session_save_succeeded_?"ok":"failed; current RAM retained");
        BroTracker::HostLog(log_, BroTracker::HostLogLevel::Basic, "Session checkpoint", file_status_);
        file_action_=FileAction::None;
        if(exit_requested_) {
            if(session_save_succeeded_)FinishSessionExit();
            else FailExit(why);
        }
    }
    if(!btt_save_session_ && !btt_save_export_ && btt_save_snapshot_ &&
       BroTracker::CanApplyNamedSave(state==BttSaveState::Saved || btt_save_.file_saved,
                                    btt_save_lifetime_,btt_document_lifetime_)) {
        btt_named_save_={true,btt_save_.target,btt_save_.revision,
            btt_save_.length,btt_save_.raw_crc,btt_save_.btt_crc};
        // Accept the BTX named target only for this frozen document's confirmed
        // result. Device backing/destination and session lineage remain owned there.
        btt_destination_=btt_save_.target;
    }
    btt_save_.state=state;btt_save_.reason=why;btt_save_phase_=BttSavePhase::Idle;
    btt_save_snapshot_={}; // Keep revision/integrity/result, not another RAM copy.
}
void BringUpSerial::FailBttSave(BttSaveState state,const char* why) {
    btt_save_.state=state;btt_save_.reason=why;
    bulk_->ReleaseUpload();btt_save_phase_=BttSavePhase::Release;
}
void BringUpSerial::DisconnectBttSave() {
    if(!BttSaveInProgress())return;
    if(direct_cap_) {
        bulk_->ReleaseUpload();
        FinishBttSave(BttSaveState::Unconfirmed,"Direct write outcome unconfirmed after disconnect; target may be incomplete; no replay");return;
    }
    if(btt_save_phase_==BttSavePhase::PatternWait) {
        bulk_->ReleaseUpload();FinishBttSave(BttSaveState::Unconfirmed,"Pattern Save outcome unconfirmed after disconnect; do not replay");return;
    }
    if(btt_save_.file_saved) {
        btt_mismatch_=btt_restore_hold_=true;
        FinishBttSave(BttSaveState::Unconfirmed,"File saved; device/session handoff unconfirmed after disconnect; no replay");return;
    }
    if(btt_save_phase_==BttSavePhase::Commit) {
        btt_save_.commit=bulk_->CommitResult();
        FinishBttSave(BttSaveState::Unconfirmed,"Connection lost after commit binding; do not replay, inspect/reconcile outcome");
    }else {
        bulk_->ReleaseUpload();
        FinishBttSave(BttSaveState::Failed,"Disconnected before commit; private cleanup belongs to device upload owner");
    }
}
void BringUpSerial::CancelBttSave() {
    BroTracker::DevTraceRequest trace(log_,"CancelBttSave");
    if(!BttSaveInProgress() || btt_save_phase_==BttSavePhase::Release)return;
    if(btt_save_phase_==BttSavePhase::PatternWait){btt_save_.reason="Pattern writer requested; waiting for actual checked result";return;}
    if(btt_save_.file_saved){btt_save_.reason="File saved; waiting for actual device/session handoff outcome";return;}
    using C=BroTracker::BttCommitState;
    const auto state=bulk_->CommitResult().state;
    if(!direct_cap_ && btt_save_phase_==BttSavePhase::Commit && state!=C::Binding && state!=C::Bound) {
        btt_save_.reason="Commit barrier crossed; awaiting checked completion or explicit recovery evidence";return;
    }
    FailBttSave(BttSaveState::Failed,"Cancelled before commit barrier; private upload release requested");
}

void BringUpSerial::ServiceBttSave(uint32_t now) {
    if(!BttSaveInProgress())return;
    if(!connected_ || !device_facts_valid_ || btt_save_boot_!=device_facts_.boot) {DisconnectBttSave();return;}
#ifndef BROTRACKER_BTX_BINARY_ONLY
    if(btt_save_phase_==BttSavePhase::PatternRequest || btt_save_phase_==BttSavePhase::PatternWait) {
        if(now-btt_save_at_>=15000){FailBttSave(BttSaveState::Unconfirmed,"Pattern Save result timed out; do not replay");return;}
        if(btt_save_phase_==BttSavePhase::PatternRequest && !stop_queued_ && pending_==Command::None && tx_offset_==tx_size_) {
            char op[33],token[512];BroTracker::BttCommitHex(bulk_->UploadOperation(),op);
            if(!BroTracker::EncodePathToken(btt_save_.target.c_str(),token,sizeof(token))){FailBttSave(BttSaveState::Rejected,"Invalid Pattern path");return;}
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 PEXPORT 1 %u %s %u %u %u %u %s\n",btt_pattern_export_id_,op,
                btt_save_.length,btt_save_.raw_crc,btt_save_.btt_crc,btt_pattern_,token);
            tx_offset_=0;tx_write_attempted_=false;btt_save_phase_=BttSavePhase::PatternWait;
        }
        return;
    }
    if(btt_save_phase_>=BttSavePhase::ContextRequest) {
        if(now-btt_save_at_>=30000) {
            btt_mismatch_=btt_restore_hold_=true;
            FinishBttSave(BttSaveState::Unconfirmed,"File saved; device/session handoff timed out; do not replay");return;
        }
        if(stop_queued_ || pending_!=Command::None || tx_offset_!=tx_size_)return;
        if(btt_readonly_retry_) {
            if(now-btt_readonly_retry_at_<250)return;
            btt_readonly_retry_=false;
        }
        if(btt_save_phase_==BttSavePhase::ContextRequest) {
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 CONTEXT 1\n");
            tx_offset_=0;tx_write_attempted_=false;btt_save_phase_=BttSavePhase::ContextWait;
        }else if(btt_save_phase_==BttSavePhase::HandoffRequest) {
            if(btt_save_lifetime_!=btt_document_lifetime_ || btt_save_.revision!=btt_working_.Revision()) {
                btt_mismatch_=btt_restore_hold_=true;
                FinishBttSave(BttSaveState::Saved,"File saved; context handoff deferred because host document changed");return;
            }
            const auto v=host_view_;const uint32_t packed=v.row|(v.channel<<8)|(unsigned(v.field)<<16)|(unsigned(v.header)<<24);
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 HANDOFF 1 %u %u %u %u %u %u %u %u\n",
                btt_save_.commit.id,btt_save_context_,btt_pattern_,btt_save_.length,btt_save_.raw_crc,btt_save_.btt_crc,packed,mute_.Mask());
            tx_offset_=0;tx_write_attempted_=false;btt_save_phase_=BttSavePhase::HandoffWait;
        }
        return;
    }
#endif
    target_client_.Tick(now);
    using T=BroTracker::BttTargetStatus;using U=BttBulkTransport::Result;using C=BroTracker::BttCommitState;
    if(btt_save_phase_==BttSavePhase::Release) {
        bulk_->ReleaseUpload();
        if(!bulk_->UploadActive() && !target_client_.Active())FinishBttSave(btt_save_.state,btt_save_.reason.c_str());
        return;
    }
#ifndef BROTRACKER_BTX_BINARY_ONLY
    if(btt_save_phase_==BttSavePhase::Commit) {
        btt_save_.commit=bulk_->CommitResult();
        switch(btt_save_.commit.state) {
        case C::Saved:
            btt_save_.file_saved=true;
            if(btt_save_complete_) {
                if(btt_save_lifetime_!=btt_document_lifetime_) {
                    FinishBttSave(BttSaveState::Saved,"File saved for previous document; current context unchanged");break;
                }
                btt_named_save_={true,btt_save_.target,btt_save_.revision,btt_save_.length,btt_save_.raw_crc,btt_save_.btt_crc};
                btt_destination_=btt_save_.target;
                btt_save_phase_=BttSavePhase::ContextRequest;btt_save_at_=now;
                btt_save_.reason="File saved; applying exact saved artifact and checkpointing same document";
            }else FinishBttSave(BttSaveState::Saved,"Named artifact saved; device context/session unchanged");break;
        case C::Rejected:
            if(bulk_->CommitSubmitted())
                FinishBttSave(BttSaveState::Rejected,"Checked commit rejected target/base; post-barrier ownership retained, not saved");
            else FailBttSave(BttSaveState::Rejected,"Binding rejected; private upload release requested");
            break;
        case C::Failed: FinishBttSave(BttSaveState::Failed,"Checked commit failed; inspect outcome and owned artifact evidence");break;
        case C::Recovery: FinishBttSave(BttSaveState::Failed,"Commit requires recovery; owned artifacts retained, not saved");break;
        case C::Unconfirmed: FinishBttSave(BttSaveState::Unconfirmed,"Commit outcome unconfirmed; never replay automatically, reconcile explicitly");break;
        default: break;
        }
        return;
    }
#endif
    if(direct_cap_ && btt_save_phase_==BttSavePhase::Upload) {
        const auto result=bulk_->UploadResult();
        if(result==BttBulkTransport::Result::Saved) {
            btt_save_.session_persisted=btt_save_session_;btt_save_.file_saved=!btt_save_session_;
            if(btt_save_export_){pattern_source_=btt_save_.target;pattern_source_path_=true;}
            FinishBttSave(BttSaveState::Saved,btt_save_session_?"Complete session checkpoint confirmed":(btt_save_export_?"Pattern saved directly; session unchanged":"Tune saved directly from BTX RAM; session unchanged"));
        }else if(result==BttBulkTransport::Result::Unconfirmed) {
            FinishBttSave(BttSaveState::Unconfirmed,"Direct write acknowledgement unconfirmed; reconnect and inspect; no replay");
        }else if(result==BttBulkTransport::Result::Failed || result==BttBulkTransport::Result::Released) {
            FailBttSave(BttSaveState::Failed,"Direct write failed or interrupted; target may be incomplete; no replay");
        }
        return;
    }
    if(!BttSaveSettled()) {FailBttSave(BttSaveState::Rejected,"Stopped/settled admission lost before commit");return;}
    // Let a queued priority STOP and any partially owned TEXT finish first.
    if(stop_queued_ || pending_!=Command::None || tx_offset_!=tx_size_)return;
    if(btt_save_phase_==BttSavePhase::Inspect) {
        const auto f=target_client_.Facts();
        if(f.status==T::Pending)return;
        if(f.id!=btt_save_.base.id || btt_save_.target!=target_client_.Path()) {
            FailBttSave(BttSaveState::Failed,"Target inspection correlation lost");return;
        }
        btt_save_.base=f;
        if(f.status!=T::Absent && f.status!=T::Valid) {
            const char* reason=f.status==T::Invalid?"Target is not a valid BTT":f.status==T::Directory?"Target is a directory":
                f.status==T::Busy?"Target inspection Busy":f.status==T::Io?"Target inspection I/O failure":
                f.status==T::Unconfirmed?"Target inspection timed out; no upload/commit sent":"Target inspection rejected";
            FailBttSave(f.status==T::Io || f.status==T::Unconfirmed?BttSaveState::Failed:BttSaveState::Rejected,reason);return;
        }
        if(direct_cap_ && !btt_save_export_) {
            if(!StartDirectTransfer(now))FailBttSave(BttSaveState::Failed,"Direct named snapshot transfer refused");
            return;
        }
#ifndef BROTRACKER_BTX_BINARY_ONLY
        if(!bulk_->Upload(btt_save_snapshot_,btt_save_boot_.c_str(),now)) {
            FailBttSave(BttSaveState::Failed,"Frozen snapshot upload admission failed");return;
        }
        btt_save_phase_=BttSavePhase::Upload;btt_save_.reason="Uploading frozen snapshot; VERIFIED is not saved";
    }else if(btt_save_phase_==BttSavePhase::Upload) {
        const auto state=bulk_->UploadResult();
        if(state==U::Pending)return;
        if(state!=U::Verified) {FailBttSave(BttSaveState::Failed,"Snapshot upload failed or released before VERIFIED");return;}
        if(bulk_->UploadRevision()!=btt_save_.revision || bulk_->UploadLength()!=btt_save_.length ||
           bulk_->UploadRawCrc()!=btt_save_.raw_crc || bulk_->UploadBttCrc()!=btt_save_.btt_crc) {
            FailBttSave(BttSaveState::Failed,"VERIFIED integrity/revision does not match frozen snapshot");return;
        }
        if(btt_save_export_){btt_save_phase_=BttSavePhase::PatternRequest;btt_save_at_=now;btt_save_.reason="Writing standalone selected Pattern";return;}
        if(!bulk_->CommitUpload(btt_save_.base.id,btt_save_.target.c_str(),btt_save_.base,now)) {
            FailBttSave(BttSaveState::Rejected,"Checked commit admission refused; private upload release requested");return;
        }
        btt_save_phase_=BttSavePhase::Commit;btt_save_.commit=bulk_->CommitResult();
        btt_save_.reason="Binding target/base and committing frozen snapshot; awaiting confirmed result";
#else
        FailBttSave(BttSaveState::Rejected,"Direct Save is unavailable");
#endif
    }
}

bool BringUpSerial::StartDirectTransfer(uint32_t now) {
    if(btt_save_lifetime_!=btt_document_lifetime_ || btt_save_.revision!=btt_working_.Revision())return false;
    std::vector<uint8_t> path,pattern_bytes;
    if(btt_save_session_) {
        BroTracker::CompleteSessionInfo info;const auto& d=btt_save_snapshot_.Document();
        info.bytes=d.saved_bytes;info.crc=d.whole_crc;info.pattern=btt_save_pattern_id_;
        info.view={uint8_t(save_view_.row),uint8_t(save_view_.channel),uint8_t(save_view_.field),uint8_t(save_view_.header)};info.mute=CheckpointMute();
        std::strcpy(info.lineage,session_lineage_);std::strcpy(info.destination,btt_destination_.c_str());
        const bool contextual=HasOwnedContext();
        if(contextual && !ContextCheckpointReady())return false;
        path.resize(contextual?329:325);
        if(!BroTracker::EncodeSessionCheckpoint(info,btt_save_context_,
            contextual?pattern_target_.State()->working:0,contextual,path.data()))return false;
    }else {
        path.resize(6+btt_save_.target.size());
        if(!BroTracker::EncodeDirectFileTarget(btt_save_export_,btt_save_.target,btt_save_context_,
                                               path.data(),unsigned(path.size())))return false;
    }
    if(btt_save_export_) {
        btt::Pattern pattern;btt::Workspace work;BroTracker::RealtimePattern out;
        const auto& d=btt_save_snapshot_.Document();
        if(btt::StandalonePattern(d,btt_pattern_,btt_map_.data(),unsigned(btt_map_.size()),pattern,work,out)!=BroTracker::PatternFileResult::Ok)return false;
        pattern_bytes.resize(BroTracker::kPatternFileCapacity);size_t n=0;
        if(BroTracker::EncodePatternFile(BroTracker::PatternFileKind::Development,out,d.bpm,pattern_bytes.data(),pattern_bytes.size(),n)!=BroTracker::PatternFileResult::Ok)return false;
        pattern_bytes.resize(n);
    }
    if(!bulk_->UploadDirect(btt_save_snapshot_,btt_save_boot_.c_str(),now,std::move(path),btt_save_.base,std::move(pattern_bytes)))return false;
    if(btt_save_export_){btt_save_.length=bulk_->UploadLength();btt_save_.raw_crc=bulk_->UploadRawCrc();btt_save_.btt_crc=0;}
    btt_save_phase_=BttSavePhase::Upload;return true;
}
bool BringUpSerial::ContextCheckpointReady()const {
    const auto* state=pattern_target_.State();
    if(!contextual_checkpoint_cap_ || !direct_cap_ || !device_facts_valid_ ||
       !btt_working_.Ready() || !HasOwnedContext() || !TuneEditorOwnsActivation() ||
       !state || !pattern_target_.Settled() || state->pattern!=tune_activation_.pattern ||
       state->pending || state->pending_edit || preview_.UnsettledEdit() || tune_reconciliation_.target ||
       tune_target_.request || tune_pending_.request || tune_outgoing_.uncertain_edit || btt_restore_hold_ || btt_restore_pending_ ||
       btt_mismatch_ || continuity_pending_)return false;
    const auto* remote=ReadPatternContext(tune_activation_.activation);
    BroTracker::RealtimePattern retained;
    return remote && ReadTuneTarget(state->pattern,retained) && BroTracker::SamePattern(retained,*remote);
}

bool BringUpSerial::StartDirectCheckpoint(uint32_t now) {
    if(!direct_cap_ || BttSaveInProgress() || !btt_working_.Ready() || !MidiRecoveryStopped() ||
       !FileIdle() || InstrumentVisitActive() ||
       tx_offset_!=tx_size_ || pending_!=Command::None || !bulk_->TransferAdmissionIdle() ||
       (bulk_->UsesBinaryUsb() ? !BinaryCheckpointReady() : !mute_.Synchronized() || !tempo_.Synchronized()))return false;
    const auto* state=pattern_target_.State();
    const bool contextual=state && state->protected_preview;
    if((contextual || tune_activation_.protected_preview) && !ContextCheckpointReady())return false;
    btt_save_pattern_id_=contextual?state->pattern:btt_pattern_;
    if(checkpoint_pattern_==btt_save_pattern_id_ && checkpoint_revision_==btt_working_.Revision() && checkpoint_lifetime_==btt_document_lifetime_ &&
       checkpoint_mute_==CheckpointMute() && checkpoint_destination_==btt_destination_ &&
       checkpoint_view_.row==save_view_.row && checkpoint_view_.channel==save_view_.channel &&
       checkpoint_view_.field==save_view_.field && checkpoint_view_.header==save_view_.header &&
       (!contextual || !restart_cap_ || (checkpoint_context_==state->context && checkpoint_edit_==state->working &&
           checkpoint_tempo_id_==tempo_.State().applied_id && checkpoint_mute_next_==mute_.NextIdentity()))) {
        session_save_succeeded_=true;session_save_recovery_required_=false;file_action_=FileAction::None;
        std::strcpy(file_status_,"Session save: ok; unchanged");
        if (exit_requested_)
            BroTracker::HostLog(log_, BroTracker::HostLogLevel::Basic, "Session checkpoint", file_status_);
        if(exit_requested_)FinishSessionExit();
        return true;
    }
    btt_save_session_=true;btt_save_export_=btt_save_complete_=false;btt_save_={};
    if(btt_working_.Snapshot(btt_save_snapshot_)!=btt::Result::Ok){FinishBttSave(BttSaveState::Failed,"Complete RAM session snapshot composition failed; retained work is volatile");return true;}
    const auto& d=btt_save_snapshot_.Document();btt_save_.revision=btt_save_snapshot_.Revision();
    btt_save_.length=d.saved_bytes;btt_save_.btt_crc=d.whole_crc;
    if(!BroTracker::ValidSessionLineage(session_lineage_)) {
        std::snprintf(session_lineage_,sizeof(session_lineage_),"%08x%08x%08x%08x",d.whole_crc,d.saved_bytes,btt_pattern_,btt_generation_);
    }
    btt_save_boot_=device_facts_.boot;btt_save_lifetime_=btt_document_lifetime_;
    btt_save_phase_=BttSavePhase::ContextRequest;btt_save_at_=now;btt_save_.state=BttSaveState::Pending;
    file_action_=FileAction::Session;file_requested_at_=now;session_save_succeeded_=session_save_recovery_required_=false;
    btt_save_context_=btt_save_edit_=0;
    if (bulk_->UsesBinaryUsb()) binary_checkpoint_phase_ = BinaryCheckpointPhase::WaitingForStorage;
    if(contextual) {
        btt_save_context_=state->context;
        btt_save_edit_=state->working;
        if(!bulk_->UsesBinaryUsb() && !StartDirectTransfer(now)) {
            FailBttSave(BttSaveState::Failed,"Contextual session snapshot transfer refused");
            return true;
        }
    }
    if(exit_requested_){exit_phase_=ExitPhase::Saving;exit_status_="Saving frozen complete session...";}
    return true;
}
unsigned BringUpSerial::CheckpointMute() const {
    return bulk_->UsesBinaryUsb() ? live_.mute_mask.value_or(0) : mute_.Mask();
}

bool BringUpSerial::BinaryCheckpointReady() const {
    const bool contextual = HasOwnedContext();
    const auto* snapshot = preview_.Supported() ? preview_.WorkingReadback() : pattern_assembler_.Snapshot();
    return binary_checkpoint_state_current_ && editor_seen_ && snapshot &&
        (!tempo_.Supported() || tempo_.Synchronized()) && (!mute_.Supported() || mute_.Synchronized()) &&
        binary_activation_ == binary_pattern_context_.activation &&
        snapshot->tempo_hundredths == live_.tempo_hundredths &&
        btt_working_.Bpm() == live_.tempo_hundredths &&
        BroTracker::SamePattern(observed_editor_, snapshot->pattern) &&
        (contextual ? ContextCheckpointReady() : !tune_activation_.protected_preview) &&
        !UserActionsBlocked(true) && !btt_editor_install_ && !btt_restore_pending_;
}

bool BringUpSerial::ReceiveBinaryCheckpoint(const BroTracker::BinaryUsb::Frame& frame, uint32_t now) {
    using namespace BroTracker::BinaryStorage;
    if (!binary_checkpoint_request_ || frame.request != binary_checkpoint_request_) return false;
    auto& host = bulk_->BinaryHost();
    const auto request = binary_checkpoint_request_;
    if (binary_checkpoint_phase_ == BinaryCheckpointPhase::Release) {
        BroTracker::BinarySession::Reply reply;
        if (!BroTracker::BinarySession::ReadReply(host, frame, BroTracker::BinarySession::Operation::Release, reply))
            return false;
        host.FinishSession(request);
        binary_checkpoint_request_ = 0;
        if (reply.status == BroTracker::BinarySession::Status::Completed) {
            exit_done_ = true;
            exit_phase_ = ExitPhase::Saved;
            exit_status_ = "Session saved; restart ownership released.";
            Log(exit_status_.c_str());
        }
        return true;
    }
    if (binary_checkpoint_phase_ == BinaryCheckpointPhase::WaitingForStorage) {
        PageReader ready;
        if (!ready.Open(host, frame, request, Operation::WaitReady) || !ready.first || !ready.last)
            return false;
        host.FinishStorage(request);
        binary_checkpoint_request_ = 0;
        if (ready.page.status != Status::Ok) {
            FinishBttSave(BttSaveState::Failed, "Device storage did not become ready for the checkpoint");
        } else if (HasOwnedContext()) {
            const auto* target = pattern_target_.State();
            if (!target || target->context != btt_save_context_ || target->working != btt_save_edit_ ||
                !BinaryCheckpointReady() || !MidiRecoveryStopped() || !StartDirectTransfer(now))
                FinishBttSave(BttSaveState::Failed, "Contextual checkpoint changed or transfer refused");
        } else binary_checkpoint_phase_ = BinaryCheckpointPhase::Context;
        return true;
    }
    CurrentTune context;
    if (!ReadTuneContext(host, frame, request, context)) return false;
    host.FinishStorage(request);
    binary_checkpoint_request_ = 0;
    // Applied previews advance the retained Tune generation even when its
    // named destination and active Pattern stay the same. The checked
    // Pattern readback still has to match the frozen editor before upload.
    if (context.status != Status::Ok || context.generation < btt_generation_ ||
        context.pattern != btt_save_pattern_id_ || context.destination != btt_context_path_ ||
        !BinaryCheckpointReady() || !MidiRecoveryStopped() || priority_stop_pending_) {
        FinishBttSave(BttSaveState::Failed, "Checked Tune context changed before the session checkpoint");
        return true;
    }
    btt_save_context_ = context.generation;
    btt_generation_ = context.generation;
    if (!StartDirectTransfer(now))
        FinishBttSave(BttSaveState::Failed, "Binary session snapshot transfer refused");
    return true;
}

bool BringUpSerial::ReceiveBinaryNamedSave(const BroTracker::BinaryUsb::Frame& frame, uint32_t now) {
    using namespace BroTracker::BinaryStorage;
    const auto id = binary_named_request_;
    if (!id || frame.request != id) return false;
    auto& host = bulk_->BinaryHost();
    if (binary_named_inspection_) {
        BroTracker::BttTargetFacts facts;
        if (!ReadInspection(host, frame, id, facts)) return false;
        target_client_.ApplyInspection(facts);
    } else {
        CurrentTune context;
        if (!ReadTuneContext(host, frame, id, context)) return false;
        if (!btt_save_session_ && btt_save_phase_ == BttSavePhase::ContextWait) {
            if (context.status != BroTracker::BinaryStorage::Status::Ok ||
                context.generation != btt_generation_ || context.pattern != btt_pattern_ ||
                context.destination != btt_context_path_ || !BttSaveSettled()) {
                FailBttSave(BttSaveState::Rejected, "Device Tune context changed before Save");
            } else {
                btt_save_context_ = context.generation;
                if (btt_save_export_) {
                    if (!StartDirectTransfer(now))
                        FailBttSave(BttSaveState::Failed, "Direct Pattern transfer refused");
                } else if (target_client_.Request(btt_save_.target.c_str(), now)) {
                    btt_save_.base = target_client_.Facts();
                    btt_save_phase_ = BttSavePhase::Inspect;
                } else FailBttSave(BttSaveState::Rejected, "Target inspection refused");
            }
        }
    }
    host.FinishStorage(id);
    binary_named_request_ = 0;
    return true;
}

bool BringUpSerial::ServiceBinaryStandaloneSave(uint32_t now) {
    using namespace BroTracker;
    if(file_action_!=FileAction::PatternSave || btt_working_.Ready())return false;
    if(binary_standalone_save_) {
        const auto result=bulk_->UploadResult();
        if(result==BttBulkTransport::Result::Pending || result==BttBulkTransport::Result::Verified)return true;
        binary_standalone_save_=false;
        file_action_=FileAction::None;
        pattern_save_succeeded_=result==BttBulkTransport::Result::Saved;
        if(pattern_save_succeeded_) {
            pattern_source_=pattern_save_destination_;
            pattern_source_path_=pattern_save_path_;
        }
        std::strcpy(file_status_,pattern_save_succeeded_?"Pattern saved":
            result==BttBulkTransport::Result::Unconfirmed?"Pattern Save acknowledgment unconfirmed":
            "Pattern Save failed; current Pattern retained");
        return true;
    }
    if(now-file_requested_at_>=15000) {
        file_action_=FileAction::None;
        std::strcpy(file_status_,"Pattern Save deadline expired before writing");
        return true;
    }
    if(!MidiRecoveryStopped() || !binary_checkpoint_state_current_ || !editor_seen_ ||
       !pattern_save_supported_ || !bulk_->TransferAdmissionIdle())return false;
    const auto* working=preview_.WorkingReadback();
    if(!working || !SamePattern(working->pattern,observed_editor_) ||
       working->tempo_hundredths!=live_.tempo_hundredths)return false;
    auto destination=pattern_save_destination_;
    if(!pattern_save_path_) {
        if(!DevelopmentHasExtension(destination))destination+=".btdev";
        destination=std::string(kDevelopmentDirectory+1)+destination;
    }
    std::vector<uint8_t> path(6+destination.size()),bytes(kPatternFileCapacity);
    size_t size=0;
    if(!EncodeDirectFileTarget(true,destination,0,path.data(),unsigned(path.size())) ||
       EncodePatternFile(PatternFileKind::Development,working->pattern,working->tempo_hundredths,
                         bytes.data(),bytes.size(),size)!=PatternFileResult::Ok) {
        file_action_=FileAction::None;
        std::strcpy(file_status_,"Standalone Pattern destination or contents rejected");
        return true;
    }
    bytes.resize(size);
    binary_standalone_save_=bulk_->UploadDirect({},device_facts_.boot,now,std::move(path),{},std::move(bytes));
    if(!binary_standalone_save_) {
        file_action_=FileAction::None;
        std::strcpy(file_status_,"Standalone Pattern transfer refused");
    }
    return true;
}

bool BringUpSerial::ServiceBinaryNamedSave(uint32_t now) {
    using namespace BroTracker::BinaryStorage;
    if (btt_save_session_ && BttSaveInProgress()) return false;
    auto& host = bulk_->BinaryHost();
    target_client_.Tick(now);
    const bool waiting_context = btt_save_phase_ == BttSavePhase::ContextWait;
    if (waiting_context && now - btt_save_at_ >= 15000)
        FailBttSave(BttSaveState::Failed, "Named Save context query timed out");
    if (binary_named_request_) {
        if (binary_named_inspection_ ? target_client_.Active() : btt_save_phase_ == BttSavePhase::ContextWait)
            return true;
        host.FinishStorage(binary_named_request_);
        binary_named_request_ = 0;
    }
    const bool inspect = target_client_.Active();
    if (!inspect && btt_save_phase_ != BttSavePhase::ContextRequest) {
        if (!BttSaveInProgress()) return false;
        ServiceBttSave(now);
        return true;
    }
    const auto id = host.IssueStorage();
    if (!id) return true;
    Query query{inspect ? Operation::InspectTune : Operation::TuneContext};
    if (inspect) query.directory = target_client_.Path();
    if (!WriteQuery(host, bulk_->BinaryPacket(), id, query)) {
        host.FinishStorage(id);
        if (inspect) target_client_.ApplyInspection({id, BroTracker::BttTargetStatus::Rejected});
        else FailBttSave(BttSaveState::Rejected, "Named Save context query refused");
        return true;
    }
    binary_named_request_ = id;
    binary_named_inspection_ = inspect;
    if (!inspect) btt_save_phase_ = BttSavePhase::ContextWait;
    return true;
}

bool BringUpSerial::ServiceBinaryCheckpoint(uint32_t now) {
    using namespace BroTracker::BinaryStorage;
    if (!direct_cap_ || exit_done_) return false;
    if (exit_requested_ && exit_phase_ == ExitPhase::Releasing) {
        if (binary_checkpoint_request_ || now - exit_release_at_ < 250) return true;
        auto& host = bulk_->BinaryHost();
        const auto id = host.IssueSession();
        if (!id) return true;
        auto& packet = bulk_->BinaryPacket();
        if (BroTracker::BinarySession::WriteCommand(host, packet, id,
            {BroTracker::BinarySession::Operation::Release, checkpoint_context_, checkpoint_edit_, checkpoint_crc_})) {
            exit_release_at_ = now;
            binary_checkpoint_request_ = id;
        } else {
            packet.frame = {};
            host.FinishSession(id);
            exit_done_ = true;
            exit_status_ = "Session saved; restart ownership release could not be sent.";
        }
        return true;
    }
    if (btt_save_session_ && BttSaveInProgress()) {
        if (btt_save_phase_ == BttSavePhase::Upload) {
            ServiceBttSave(now);
            return true;
        }
        auto& host = bulk_->BinaryHost();
        if (now - btt_save_at_ >= 5000) {
            if (binary_checkpoint_request_) host.FinishStorage(binary_checkpoint_request_);
            binary_checkpoint_request_ = 0;
            FinishBttSave(BttSaveState::Failed, "Binary checkpoint readiness or context response timed out");
            return true;
        }
        if (binary_checkpoint_request_) return true;
        const auto id = host.IssueStorage();
        if (!id) return true;
        auto& packet = bulk_->BinaryPacket();
        const auto operation = binary_checkpoint_phase_ == BinaryCheckpointPhase::WaitingForStorage ?
            Operation::WaitReady : Operation::TuneContext;
        if (!WriteQuery(host, packet, id, {operation})) {
            packet.frame = {};
            host.FinishStorage(id);
            FinishBttSave(BttSaveState::Failed, "Binary checkpoint request could not be encoded");
        } else binary_checkpoint_request_ = id;
        return true;
    }
    const bool closing = exit_requested_ && exit_phase_ == ExitPhase::Readiness;
    const bool requested = file_action_==FileAction::Session;
    if(requested && now-file_requested_at_>=15000) {
        file_action_=FileAction::None;
        session_save_succeeded_=false;
        std::strcpy(file_status_,"Session checkpoint deadline expired before writing");
        return true;
    }
    if ((closing || checkpoint_on_stop_ || requested) && (!FilePending() || requested) && !PatternListBusy() &&
        !host_checkpoint_failed_ && !session_save_uncertain_ &&
        BinaryCheckpointReady() && MidiRecoveryStopped()) {
        if(!requested)save_view_ = host_view_;
        if (StartDirectCheckpoint(now)) {
            checkpoint_on_stop_ = false;
            return true;
        }
    }
    return false;
}

void BringUpSerial::ServiceHostCheckpoint(uint32_t now) {
    if(!direct_cap_ || !btt_working_.Ready())return;
    const auto revision=btt_working_.Revision();const auto mask=mute_.Mask();
    if(revision!=checkpoint_observed_ || mask!=checkpoint_observed_mute_) {
        checkpoint_observed_=revision;checkpoint_observed_mute_=mask;checkpoint_changed_at_=now;host_checkpoint_failed_=false;
    }
    const bool dirty=revision!=checkpoint_revision_ || checkpoint_lifetime_!=btt_document_lifetime_ || mask!=checkpoint_mute_ ||
        (HasOwnedContext() && tune_activation_.pattern!=checkpoint_pattern_);
    if((checkpoint_on_stop_ || (dirty && uint32_t(now-checkpoint_changed_at_)>=1000)) &&
       !host_checkpoint_failed_ && !session_save_uncertain_ &&
       !exit_requested_ && !UserActionsBlocked() && !FilePending() && !PatternListBusy() && (HasOwnedContext()?ContextCheckpointReady():BttSaveSettled())) {
        save_view_=host_view_;
        if(StartDirectCheckpoint(now))checkpoint_on_stop_=false;
    }
}
