#include "bringup_serial.h"
#include <algorithm>

bool BringUpSerial::BttSaveSettled()const {
    return connected_ && device_facts_valid_ && MidiRecoveryStopped() &&
        !TransportPending() && !PublicationBusy() && FileIdle() && !FilePending() &&
        !PatternListBusy() && !InstrumentCommitPending() && !audition_queued_ &&
        !audition_cancel_ && !exit_requested_ && !btt_mismatch_ && !BttLoading() &&
        !btt_restore_pending_ && !btt_restore_hold_ && !export_receiver_.Active() &&
        SdStatus()!=SdAvailability::Unavailable &&
        (!tempo_.Supported() || tempo_.Synchronized()) &&
        (!mute_.Supported() || mute_.Synchronized());
}

bool BringUpSerial::RequestBttSave(LocalPatternEditor& editor,const char* target,uint32_t now) {
    if(BttSaveInProgress() || btt_save_.state==BttSaveState::Unconfirmed ||
       btt_save_.commit.state==BroTracker::BttCommitState::Recovery ||
       (btt_save_.commit.id && bulk_->UploadActive()))return false;
    // Preserve outstanding/uncertain result and recovery evidence; no implicit retry.
    btt_save_={};btt_save_.target=target?target:"";
    if(!target || !BroTracker::ValidBttTarget(target)) {
        FinishBttSave(BttSaveState::Rejected,"Invalid or reserved SD-relative .btt target");return false;
    }
    if(!upload_cap_ || !target_client_.Supported() || !bulk_->NamedCommitSupported()) {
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
    if(!target_client_.Request(target,now)) {
        FinishBttSave(BttSaveState::Rejected,"Target inspection admission refused");return false;
    }
    btt_save_.base=target_client_.Facts();
    btt_save_.state=BttSaveState::Pending;btt_save_.reason="Inspecting target for frozen snapshot";
    btt_save_phase_=BttSavePhase::Inspect;return true;
}

void BringUpSerial::FinishBttSave(BttSaveState state,const char* why) {
    if(state==BttSaveState::Saved && btt_save_snapshot_ &&
       btt_save_lifetime_==btt_document_lifetime_) {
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
    if(btt_save_phase_==BttSavePhase::Commit) {
        btt_save_.commit=bulk_->CommitResult();
        FinishBttSave(BttSaveState::Unconfirmed,"Connection lost after commit binding; do not replay, inspect/reconcile outcome");
    }else {
        bulk_->ReleaseUpload();
        FinishBttSave(BttSaveState::Failed,"Disconnected before commit; private cleanup belongs to device upload owner");
    }
}
void BringUpSerial::CancelBttSave() {
    if(!BttSaveInProgress() || btt_save_phase_==BttSavePhase::Release)return;
    using C=BroTracker::BttCommitState;
    const auto state=bulk_->CommitResult().state;
    if(btt_save_phase_==BttSavePhase::Commit && state!=C::Binding && state!=C::Bound) {
        btt_save_.reason="Commit barrier crossed; awaiting checked completion or explicit recovery evidence";return;
    }
    FailBttSave(BttSaveState::Failed,"Cancelled before commit barrier; private upload release requested");
}

void BringUpSerial::ServiceBttSave(uint32_t now) {
    if(!BttSaveInProgress())return;
    if(!connected_ || !device_facts_valid_ || btt_save_boot_!=device_facts_.boot) {DisconnectBttSave();return;}
    target_client_.Tick(now);
    using T=BroTracker::BttTargetStatus;using U=BttBulkTransport::Result;using C=BroTracker::BttCommitState;
    if(btt_save_phase_==BttSavePhase::Release) {
        bulk_->ReleaseUpload();
        if(!bulk_->UploadActive() && !target_client_.Active())FinishBttSave(btt_save_.state,btt_save_.reason.c_str());
        return;
    }
    if(btt_save_phase_==BttSavePhase::Commit) {
        btt_save_.commit=bulk_->CommitResult();
        switch(btt_save_.commit.state) {
        case C::Saved: FinishBttSave(BttSaveState::Saved,"Named artifact saved; BTX target/baseline accepted, device context/session/adoption unchanged");break;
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
        if(!bulk_->CommitUpload(btt_save_.base.id,btt_save_.target.c_str(),btt_save_.base,now)) {
            FailBttSave(BttSaveState::Rejected,"Checked commit admission refused; private upload release requested");return;
        }
        btt_save_phase_=BttSavePhase::Commit;btt_save_.commit=bulk_->CommitResult();
        btt_save_.reason="Binding target/base and committing frozen snapshot; awaiting confirmed result";
    }
}
