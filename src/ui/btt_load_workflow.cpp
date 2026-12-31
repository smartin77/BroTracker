#include "bringup_serial.h"
#include "binary_storage_host.h"
#include <sstream>
#include <algorithm>
#include <charconv>
#include <random>
#include "bringup/pattern_import_protocol.h"
#include "bringup/pattern_target_usb.h"
#include "bringup/session_ownership.h"
#include "bringup/binary_session.h"

namespace {
bool HashRuntimeInstruments(const btt::Document& document, const std::array<uint32_t,99>& map,
                            const std::array<bool,99>& used, unsigned slots,
                            BroTracker::BttRuntimeDigest& digest) {
    btt::Workspace work;
    digest.SlotCount(slots);
    for(unsigned slot=0;slot<slots;++slot){
        btt::SavedInstrument saved;
        const auto stable=map[slot];
        if(btt::InspectInstrument(document,stable,saved,work)!=btt::Result::Ok ||
           saved.type<1 || saved.type>3 || saved.present!=saved.understood ||
           (saved.type!=1 && ((saved.present&3) || saved.resource_present)) ||
           (saved.type!=2 && (saved.present&4)))return false;
        const auto midi=saved.type==2?(saved.present&4?saved.midi:1):0;
        const auto root=saved.type==1?(saved.present&1?saved.root:60):0;
        const auto fine=saved.type==1 && (saved.present&2)?saved.fine:0;
        std::string_view path;
        if(saved.type==1){
            auto& block=work.block;
            if(!saved.resource_present || saved.resource_encoding!=6 ||
               saved.resource_length<2 || saved.resource_length>BroTracker::kSamplePathMaximum+1 ||
               document.backing->read(saved.resource_offset,block.data(),saved.resource_length)!=saved.resource_length ||
               block[0])return false;
            path={reinterpret_cast<const char*>(block.data()+1),saved.resource_length-1};
            if(!BroTracker::ValidSamplePath(path) || root<24 || root>127 || fine>99)return false;
        }
        if(saved.type==2 && (midi<1 || midi>16))return false;
        digest.Slot(stable,saved.type,saved.type!=1 || used[slot],midi,root,fine,
                    saved.type==1 && used[slot]?80:0,path);
    }
    return true;
}
}

bool BringUpSerial::ServiceVisitVerification(uint32_t now) {
    using namespace BroTracker;
    if (visit_id_ || !visit_verify_pending_ ||
        CompareDeviceBoot(visit_device_, device_facts_) != BootComparison::SameBoot ||
        visit_pattern_activation_ != binary_pattern_context_.activation ||
        (!visit_context_only_ && !MidiRecoveryStopped()) || BttLoading()) return false;
    auto& host = bulk_->BinaryHost();
    if (visit_verify_request_) {
        if (now - visit_verify_at_ < 5000) return true;
        host.FinishPattern(visit_verify_request_);
        visit_verify_request_ = visit_verify_generation_ = 0;
        return false;
    }
    if (now - visit_verify_at_ < 1000) return false;
    if (!visit_verify_generation_ && visit_verify_attempts_ >= 4) return false;
    const auto id = host.IssuePattern();
    if (!id) return false;
    auto& packet = bulk_->BinaryPacket();
    const bool encoded = visit_verify_generation_ ?
        BinarySession::WriteCommand(host, packet, id,
            {BinarySession::Operation::CheckCurrent, visit_verify_generation_, btt_pattern_}) :
        BinaryStorage::WriteQuery(host, packet, id, {BinaryStorage::Operation::TuneContext});
    visit_verify_at_ = now;
    if (encoded) {
        visit_verify_request_ = id;
        if (!visit_verify_generation_) ++visit_verify_attempts_;
    }
    else {
        packet.frame = {};
        host.FinishPattern(id);
    }
    return encoded;
}

bool BringUpSerial::ReceiveVisitVerification(const BroTracker::BinaryUsb::Frame& frame, uint32_t now) {
    using namespace BroTracker;
    const auto id = visit_verify_request_;
    if (!id || frame.request != id) return false;
    auto& host = bulk_->BinaryHost();
    if (!visit_verify_generation_) {
        BinaryStorage::CurrentTune context;
        if (!BinaryStorage::ReadTuneContext(host, frame, id, context)) return false;
        if (context.status == BinaryStorage::Status::Ok && context.pattern == btt_pattern_ &&
            context.destination == btt_context_path_) {
            if (visit_context_only_) {
                btt_generation_ = context.generation;
                visit_verify_pending_ = visit_context_only_ = false;
            } else {
                visit_verify_generation_ = context.generation;
                visit_verify_at_ = now - 1000;
            }
        }
    } else {
        BinarySession::Reply reply;
        if (!BinarySession::ReadReply(host, frame, BinarySession::Operation::CheckCurrent, reply))
            return false;
        uint32_t fields[5]{};
        const auto* snapshot = binary_pattern_reader_.VerifiedFor(host, binary_pattern_context_);
        const auto* confirmed = btt_working_.InstrumentDocument();
        if (confirmed && snapshot && BinarySession::ReadIntegrity(reply, fields) &&
            fields[1] == binary_pattern_published_ && fields[2] == binary_pattern_context_.revision &&
            fields[3] == fields[4] && fields[4] == snapshot->tempo_hundredths) {
            const auto& pattern = snapshot->pattern;
            BttRuntimeDigest digest(pattern.active_rows, pattern.active_channels, fields[4]);
            const unsigned slots = unsigned(std::find(btt_map_.begin(), btt_map_.end(), 0) - btt_map_.begin());
            std::array<bool,99> used{};
            for (unsigned r=0; r<pattern.active_rows; ++r)
                for (unsigned c=0; c<pattern.active_channels; ++c) {
                    const auto cell = pattern.cells[r][c];
                    if (cell.instrument < slots) used[cell.instrument] = true;
                    digest.Cell(cell.note, cell.instrument, unsigned(pattern.note_off_timing[r][c]));
                }
            auto prior = digest, staged = digest;
            const bool restored = HashRuntimeInstruments(*confirmed, btt_map_, used, slots, prior) &&
                prior.Value() == fields[0];
            const bool kept = visit_keep_uncertain_ && visit_sample_staged_ &&
                HashRuntimeInstruments(visit_sample_edit_.Document(), btt_map_, used, slots, staged) &&
                staged.Value() == fields[0];
            if (restored || (kept && ConfirmVisitSampleEdit(true))) {
                visit_sample_edit_ = {};
                visit_sample_staged_ = visit_keep_uncertain_ = false;
                visit_verify_pending_ = false;
                btt_generation_ = visit_verify_generation_;
                btt_mismatch_ = btt_restore_hold_ = false;
                direct_cap_ = true;
                bulk_->AllowDirect(true);
                live_edit_supported_ = retained_edit_cap_ = true;
                visit_error_.clear();
            }
        }
        visit_verify_generation_ = 0;
    }
    host.FinishPattern(id);
    visit_verify_request_ = 0;
    return true;
}

bool BringUpSerial::RequestPatternImport(std::string_view path,uint32_t now) {
    if(!pattern_import_cap_ || (!direct_cap_ && !upload_cap_) || pattern_import_cancel_ || !BttSaveSettled() || UserActionsBlocked() ||
       pending_!=Command::None || tx_offset_!=tx_size_ || (!bulk_->UsesBinaryUsb() && !next_snapshot_id_) ||
       !BroTracker::ValidPatternTarget(path))return false;
    if(btt_working_.Snapshot(pattern_import_snapshot_)!=btt::Result::Ok)return false;
    if(bulk_->UsesBinaryUsb()) {
        binary_import_reader_.Disconnect();
        pattern_pending_path_=path;
        btt_at_=now;btt_submitted_=false;btt_load_=BttLoad::PatternImport;pattern_import_phase_=PatternImport::Context;
        pattern_load_state_=PatternLoadState::Pending;preview_.Suspend(true);
        std::strcpy(file_status_,"Reading standalone Pattern; destination Tune BPM retained");
        return true;
    }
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
bool BringUpSerial::ReceiveBinaryPatternImport(const BroTracker::BinaryUsb::Frame& frame,uint32_t now) {
    using namespace BroTracker;
    const auto id=binary_import_request_;
    if(!id || frame.request!=id || btt_load_!=BttLoad::PatternImport)return false;
    auto& host=bulk_->BinaryHost();
    if(pattern_import_phase_==PatternImport::Context) {
        BinaryStorage::CurrentTune context;
        if(!BinaryStorage::ReadTuneContext(host,frame,id,context))return false;
        host.FinishStorage(id);
        binary_import_request_=0;
        if(context.status!=BinaryStorage::Status::Ok || context.pattern!=btt_pattern_ ||
            context.destination!=btt_context_path_)
            FailBttLoad("Pattern import context changed; current host Tune retained",true);
        else {
            btt_generation_=context.generation;
            pattern_import_phase_=PatternImport::Read;
        }
        return true;
    }
    if(pattern_import_phase_!=PatternImport::Read)return false;
    PatternFileResult failure;
    if(BinaryStorage::ReadPatternFileFailure(host,frame,id,failure)) {
        host.FinishStorage(id);
        binary_import_request_=0;
        binary_import_reader_.Cancel();
        FailBttLoad(PatternFileResultName(failure),false);
        return true;
    }
    const auto result=binary_import_reader_.Receive(host,frame,now);
    if(result==SnapshotAssemblyStatus::Ignored)return false;
    if(result!=SnapshotAssemblyStatus::Receiving) {
        host.FinishStorage(id);
        binary_import_request_=0;
        if(result!=SnapshotAssemblyStatus::Complete)
            FailBttLoad("Pattern import read failed; current Tune retained",false);
    }
    return true;
}

bool BringUpSerial::ServiceBinaryPatternImport(uint32_t now) {
    using namespace BroTracker;
    if(btt_load_!=BttLoad::PatternImport)return false;
    auto& host=bulk_->BinaryHost();
    if(now-btt_at_>=60000) {
        FailBttLoad("Pattern import deadline; current Tune retained",btt_submitted_);
        return true;
    }
    if(binary_import_request_)return true;
    if(pattern_import_phase_==PatternImport::Wait || pattern_import_read_.Snapshot()) {
        ServicePatternImport(now);
        return false;
    }
    const auto id=host.IssueStorage();
    if(!id)return true;
    BinaryStorage::Query query{BinaryStorage::Operation::TuneContext};
    if(pattern_import_phase_==PatternImport::Read) {
        query.operation=BinaryStorage::Operation::ReadPatternFile;
        query.directory=pattern_pending_path_;
        if(!binary_import_reader_.BeginRead(host,id,binary_pattern_context_,now)) {
            host.FinishStorage(id);
            FailBttLoad("Pattern import read admission refused",false);
            return true;
        }
    }
    if(BinaryStorage::WriteQuery(host,bulk_->BinaryPacket(),id,query))binary_import_request_=id;
    else {
        host.FinishStorage(id);
        bulk_->BinaryPacket().frame={};
        FailBttLoad("Pattern import request refused",false);
    }
    return true;
}
bool BringUpSerial::ServiceBinaryLoadCancel(uint32_t now) {
    using namespace BroTracker::BinaryStorage;
    auto& host=bulk_->BinaryHost();
    if(binary_cancel_request_ && now-binary_cancel_at_>=5000) {
        host.FinishStorage(binary_cancel_request_);
        binary_cancel_request_=0;
    }
    if(!binary_cancel_target_ || binary_cancel_sent_)return false;
    const auto id=host.IssueStorage();
    if(!id)return false;
    if(!WriteQuery(host,bulk_->BinaryPacket(),id,{binary_cancel_operation_,binary_cancel_target_})) {
        host.FinishStorage(id);
        bulk_->BinaryPacket().frame={};
        return false;
    }
    binary_cancel_request_=id;
    binary_cancel_at_=now;
    binary_cancel_sent_=true;
    return true;
}

bool BringUpSerial::ReceiveBinaryLoadCancel(const BroTracker::BinaryUsb::Frame& frame) {
    using namespace BroTracker::BinaryStorage;
    if(!binary_cancel_request_ || frame.request!=binary_cancel_request_)return false;
    LoadStatus status;
    BroTracker::BinaryUsb::RequestId target=0;
    uint32_t generation=0,pattern=0;
    auto& host=bulk_->BinaryHost();
    if(!ReadLoadReply(host,frame,binary_cancel_request_,binary_cancel_operation_,status,target,generation,pattern) ||
       target!=binary_cancel_target_)return false;
    host.FinishStorage(binary_cancel_request_);
    binary_cancel_request_=0;
    if(binary_cancel_operation_==Operation::CancelPatternRead)binary_cancel_target_=0;
    else if(status!=LoadStatus::Complete)
        std::strcpy(file_status_,"Tune cancel not confirmed; waiting for the original result");
    return true;
}
#ifndef BROTRACKER_BTX_BINARY_ONLY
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
#endif

void BringUpSerial::ServicePatternImport(uint32_t now) {
    if(now-btt_at_>=60000){FailBttLoad("Pattern import timed out; current host Tune retained",btt_submitted_);return;}
    if(pattern_import_phase_==PatternImport::Read) {
#ifndef BROTRACKER_BTX_BINARY_ONLY
        if(pattern_import_next_ && tx_offset_==tx_size_ && pending_==Command::None) {
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 PREADNEXT 1 %u %u\n",pattern_import_id_,pattern_import_next_);
            tx_offset_=0;tx_write_attempted_=false;pattern_import_next_=0;
        }
#endif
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
#ifndef BROTRACKER_BTX_BINARY_ONLY
        if(!bulk_->Upload(pattern_import_snapshot_,device_facts_.boot,now)){FailBttLoad("Pattern import upload unavailable; current Tune retained",false);return;}
        pattern_import_phase_=PatternImport::Upload;
#else
        FailBttLoad("Direct Pattern import unavailable; current Tune retained",false);
        return;
#endif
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
            if(bulk_->UsesBinaryUsb() && btt_generation_!=UINT32_MAX)++btt_generation_;
            pattern_import_snapshot_={};pattern_import_read_.Clear();
            std::strcpy(file_status_,"Pattern imported into current RAM session; checkpoint pending");return;
        }
        if(phase==BroTracker::HostPublicationPhase::Rejected || phase==BroTracker::HostPublicationPhase::Mismatch || phase==BroTracker::HostPublicationPhase::Uncertain) {
            FailBttLoad("Pattern publication failed; host Tune retained",btt_submitted_);return;
        }
#ifndef BROTRACKER_BTX_BINARY_ONLY
        if(bulk_->UsesBinaryUsb() || tx_offset_!=tx_size_ || pending_!=Command::None)return;
        if(phase==BroTracker::HostPublicationPhase::Sending) {
            std::size_t n=0;if(publication_.FormatLine(tx_,sizeof(tx_),n)) {
                tx_size_=unsigned(n);tx_offset_=0;tx_publication_=true;tx_write_attempted_=false;
                if(publication_.CommitLine())btt_submitted_=true;
            }
        }else if(publication_.NeedsReadback() && !pattern_assembler_.Active())RequestBttReadback(now);
#endif
        return;
    }
#ifndef BROTRACKER_BTX_BINARY_ONLY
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
#endif
}

bool BringUpSerial::BttPatternReadback()const{
    return btt_load_==BttLoad::RestoreBaseline || (btt_load_==BttLoad::Readback && !btt_restoring_);
}
#ifndef BROTRACKER_BTX_BINARY_ONLY
void BringUpSerial::RequestBttReadback(uint32_t now){
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Recovery attempt","operation=btt-readback trigger=%s attempt=%u elapsed_ms=%u deadline_ms=60000 decision=read-only-attempt; LOAD not replayed",btt_restoring_?"restore":"load",btt_readback_retries_+1,now-btt_at_);
    if(!next_snapshot_id_){FailBttLoad("Pattern readback identity exhausted",true);return;}
    btt_readback_retry_pending_=false;
    btt_readback_id_=next_snapshot_id_++;
    pattern_assembler_.Request(btt_readback_id_,now,2);
    tx_size_=std::snprintf(tx_,sizeof(tx_),"BTPATTERN1 GET 2 %u\n",btt_readback_id_);
    tx_offset_=0;tx_write_attempted_=false;
}
#endif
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
    saved_recovery_offer_={};saved_recovery_=true;binary_recovery_apply_=0;
    btt_at_=now;btt_status_pending_=btt_submitted_=false;btt_load_=BttLoad::RecoveryInfo;
    return true;
}
bool BringUpSerial::ConfirmSavedRecovery(uint32_t now) {
    if(btt_load_!=BttLoad::RecoveryConfirm || !SavedRecoveryAvailable() ||
       !bulk_->Framed() || SessionScope()!=saved_recovery_offer_.link)return false;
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
    if(binary_import_request_) {
        bulk_->BinaryHost().FinishStorage(binary_import_request_);
        binary_import_request_=0;
        binary_import_reader_.Disconnect();
    }
    if (binary_btt_restore_request_) {
        auto& packet = bulk_->BinaryPacket();
        if (packet.frame.request == binary_btt_restore_request_) packet.frame = {};
        bulk_->BinaryHost().FinishPattern(binary_btt_restore_request_);
        binary_btt_restore_request_ = 0;
    }
    binary_recovery_apply_ = 0;
    if(tune_boot_proof_==TuneBootProof::Checking) tune_boot_proof_=TuneBootProof::Failed;
    if(btt_load_==BttLoad::PatternImport){
        if(!bulk_->UsesBinaryUsb() && pattern_import_phase_==PatternImport::Read)
            pattern_import_cancel_=pattern_import_id_;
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
    if (bulk_->UsesBinaryUsb() && btt_load_==BttLoad::Device && binary_btt_restore_request_ &&
        bulk_->BinaryPacket().frame.request!=binary_btt_restore_request_) {
        if(binary_cancel_target_!=binary_btt_restore_request_) {
            binary_cancel_target_=binary_btt_restore_request_;
            binary_cancel_operation_=BroTracker::BinaryStorage::Operation::CancelLoad;
            binary_cancel_sent_=false;
        }
        std::strcpy(file_status_,"Cancelling Tune load; waiting for the original result");
        return;
    }
    if (binary_btt_restore_request_) {
        auto& packet = bulk_->BinaryPacket();
        if (packet.frame.request == binary_btt_restore_request_) {
            packet.frame = {};
            if(btt_load_==BttLoad::Device)btt_submitted_=false;
        }
        bulk_->BinaryHost().FinishPattern(binary_btt_restore_request_);
        binary_btt_restore_request_ = 0;
    }
    BroTracker::DevTraceRequest trace(log_,"CancelBttLoad");
    if(!BttLoading())return;
    if(btt_load_==BttLoad::PatternImport && btt_submitted_){std::strcpy(file_status_,"Pattern application requested; waiting for checked outcome");return;}
    if(btt_load_==BttLoad::PatternImport){
        if(bulk_->UsesBinaryUsb() && pattern_import_phase_==PatternImport::Read && binary_import_request_) {
            if(bulk_->BinaryPacket().frame.request==binary_import_request_)bulk_->BinaryPacket().frame={};
            else {
                binary_cancel_target_=binary_import_request_;
                binary_cancel_operation_=BroTracker::BinaryStorage::Operation::CancelPatternRead;
                binary_cancel_sent_=false;
            }
        }
        if(direct_cap_ && pattern_import_phase_==PatternImport::Wait) {
            if(btt_submitted_){std::strcpy(file_status_,"Pattern publication sent; waiting for its actual result");return;}
            publication_.StopRequested();
            if(!bulk_->UsesBinaryUsb())stop_queued_=true;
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
    if (!bulk_->UsesBinaryUsb() || !restart_restoring_) btt_restore_snapshot_.Clear();
    btt_load_=restart_restoring_?BttLoad::RestartProof:BttLoad::Context;
    preview_.Suspend(true);
    std::strcpy(file_status_,"Restoring current complete BTT; no named-file LOAD");
}
BroTracker::Bulk::Id BringUpSerial::SessionScope() const {
    return bulk_->UsesBinaryUsb() ? BroTracker::BinarySession::Scope(bulk_->BinaryHost()) : bulk_->LinkIdentity();
}

bool BringUpSerial::RestartProofMatches() const {
    const auto* state=pattern_target_.State();
    return device_facts_valid_ && !std::strcmp(device_facts_.boot,btt_restore_boot_.data()) &&
        BroTracker::RestartHostContextMatches(state,MidiRecoveryStopped(),pattern_target_.Settled(),
            session_lineage_persisted_,bulk_->UsesBinaryUsb()?live_.mute_mask.has_value():mute_.Known(),
            CheckpointMute(),restart_read_.context,
            restart_read_.pattern,restart_read_.edit,restart_read_.mute);
}
#ifndef BROTRACKER_BTX_BINARY_ONLY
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
        ApplyBttContext({revision,pattern,path,BroTracker::BinaryStorage::Status::Ok});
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
        uint32_t f[4]{};
        if(BroTracker::SnapshotFields(line_,used_,"BTBTT1 PRIVATE ",f,4) && f[0]==1 && f[1]<=7 && f[2]<=1)
            ApplyBttCleanup({f[3],uint8_t(f[1]),f[2]!=0});
        return true;
    }
    if(line.rfind("BTBTT1 STATE 1 ",0)==0){
        if((visit_scoped_ && InstrumentVisitActive()) && !BttLoading()) {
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
        BroTracker::BinaryStorage::InstrumentMapPage page;
        std::istringstream input(std::string(line.substr(13)));uint32_t offset;
        if(!(input>>page.generation>>page.pattern>>offset) || offset>=btt_map_.size()){
            FailBttLoad("BTT stable identity/generation mismatch",true);return true;
        }
        page.offset=uint8_t(offset);
        page.count=uint8_t(std::min(page.stable.size(),btt_map_.size()-offset));
        page.status=BroTracker::BinaryStorage::Status::Ok;
        for(unsigned i=0;i<page.count;++i)
            if(!(input>>page.stable[i])){FailBttLoad("Incomplete BTT stable map",true);return true;}
        std::string extra;if(input>>extra){FailBttLoad("Malformed BTT stable map",true);return true;}
        ApplyBttMap(page,now);
        return true;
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
#endif

void BringUpSerial::ApplyBttCleanup(const BroTracker::BinaryStorage::CleanupFacts& cleanup) {
    if(btt_restore_pending_ && !BttLoading() && btt_status_pending_) {
        btt_restore_readiness_=true;
        btt_status_pending_=false;
    }
    if(btt_load_==BttLoad::Waiting || btt_load_==BttLoad::Device)btt_status_pending_=false;
    btt_private_pending_=cleanup.code!=0 || cleanup.pending;
    if(cleanup.code==5 && (BttLoading() || btt_restore_pending_))
        FailBttLoad("Private/session cleanup I/O; prior host draft retained",btt_submitted_);
}
void BringUpSerial::ApplyBttContext(const BroTracker::BinaryStorage::CurrentTune& context) {
    if(!btt_restoring_ || (btt_load_!=BttLoad::Context && btt_load_!=BttLoad::RestoreCheck) ||
       !btt_status_pending_)return;
    btt_status_pending_=false;
    const auto revision=context.generation,pattern=context.pattern;
    if (bulk_->UsesBinaryUsb() && saved_recovery_ &&
        (pattern != saved_recovery_offer_.pattern || context.destination != saved_recovery_offer_.destination)) {
        FailBttLoad("Recovered Tune destination or Pattern differs from the accepted offer", true);
        return;
    }
    if(context.status!=BroTracker::BinaryStorage::Status::Ok || !revision || !pattern) {
        FailBttLoad("Current BTT context unavailable; host work retained",true);return;
    }
    if(restart_restoring_ && (revision!=restart_read_.generation || pattern!=restart_read_.pattern)) {
        FailBttLoad("Restart checkpoint and retained Tune identity differ",true);return;
    }
    if(btt_load_==BttLoad::RestoreCheck) {
        if(revision==btt_generation_ && pattern==btt_pattern_ && btt_context_path_==context.destination) {
            btt_restore_verified_=true;
            btt_load_=btt_boot_matched_?BttLoad::BootDigest:BttLoad::Readback;
            return;
        }
        if(btt_boot_matched_) {
            FailBttLoad("Boot context changed before adoption; prior host draft retained",true);return;
        }
        if(++btt_restore_retries_>2){FailBttLoad("Current BTT changed repeatedly; restoration rejected",true);return;}
        btt_received_.reset();btt_restore_snapshot_.Clear();
        Log("Current BTT changed during restoration; bounded retry");
    }
    if(tune_boot_proof_==TuneBootProof::Checking && pattern!=tune_activation_.pattern) {
        FailBttLoad("Reboot selected a different Tune Pattern; prior host draft retained",true);return;
    }
    btt_generation_=revision;btt_pattern_=pattern;btt_context_path_=context.destination;
    if(tune_boot_proof_!=TuneBootProof::Checking)btt_map_.fill(0);
    btt_map_offset_=0;btt_load_=BttLoad::Map;
}
void BringUpSerial::ApplyBttMap(const BroTracker::BinaryStorage::InstrumentMapPage& page,uint32_t now) {
    if(btt_load_!=BttLoad::Map || !btt_status_pending_)return;
    if(page.status!=BroTracker::BinaryStorage::Status::Ok || !page.generation ||
       page.pattern!=btt_pattern_ || page.offset!=btt_map_offset_ ||
       page.offset>=btt_map_.size() ||
       page.count!=std::min(page.stable.size(),btt_map_.size()-page.offset) ||
       (btt_generation_ && page.generation!=btt_generation_)){
        FailBttLoad("BTT stable identity/generation mismatch",true);return;
    }
    bool end=false;
    for(unsigned i=0;i<page.count;++i) {
        auto& current=btt_map_[page.offset+i];
        const auto stable=page.stable[i];
        if(tune_boot_proof_==TuneBootProof::Checking && current!=stable) {
            FailBttLoad("Reboot Tune instrument map differs; prior host draft retained",true);return;
        }
        current=stable;
        end|=!stable;
    }
    btt_generation_=page.generation;
    btt_map_offset_+=page.count;
    btt_status_pending_=false;
    if(end || btt_map_offset_==btt_map_.size()) {
        if(!bulk_->Download(device_facts_.boot,btt_generation_,now)) {
            FailBttLoad("Binary download admission failed; prior host draft retained",true);return;
        }
        btt_load_=BttLoad::Download;
    }
}
bool BringUpSerial::RestartCandidateMatches() const {
    const auto* snapshot = btt_restore_snapshot_.Snapshot();
    if (!snapshot || !btt_received_ || SessionScope() != restart_read_.link || !RestartProofMatches() ||
        btt_received_->saved_bytes != restart_read_.bytes || bulk_->VerifiedRawCrc() != restart_read_.raw ||
        btt_received_->whole_crc != restart_read_.crc || btt_received_->bpm != restart_read_.bpm ||
        snapshot->tempo_hundredths != restart_read_.bpm) return false;
    btt::Workspace scratch;
    btt::Pattern pattern;
    if (btt::Materialize(*btt_received_, restart_read_.pattern, pattern, scratch) != btt::Result::Ok ||
        pattern.rows != snapshot->pattern.active_rows || pattern.channels != snapshot->pattern.active_channels)
        return false;
    bool ended = false;
    for (unsigned i = 0; i < btt_map_.size(); ++i) {
        const auto stable = btt_map_[i];
        if (!stable) { ended = true; continue; }
        if (ended || !btt::Find(*btt_received_, "INST", stable) ||
            std::find(btt_map_.begin(), btt_map_.begin() + i, stable) != btt_map_.begin() + i) return false;
    }
    for (unsigned row = 0; row < pattern.rows; ++row)
        for (unsigned column = 0; column < pattern.channels; ++column) {
            const auto cell = pattern.At(row * pattern.channels + column);
            const auto got = snapshot->pattern.cells[row][column];
            if (got.instrument != BroTracker::kNoInstrumentUpdate &&
                (got.instrument >= btt_map_.size() || !btt_map_[got.instrument])) return false;
            const auto stable = got.instrument == BroTracker::kNoInstrumentUpdate ? 0u : btt_map_[got.instrument];
            if (cell.note != got.note || cell.instrument != stable ||
                cell.timing != uint8_t(snapshot->pattern.note_off_timing[row][column])) return false;
        }
    return true;
}

bool BringUpSerial::ReceiveBinaryBttRestore(const BroTracker::BinaryUsb::Frame& frame, uint32_t now) {
    using namespace BroTracker;
    using namespace BinaryStorage;
    const auto request = binary_btt_restore_request_;
    if (!request || frame.request != request) return false;
    auto& host = bulk_->BinaryHost();
    const auto complete = [&] {
        host.FinishPattern(request);
        binary_btt_restore_request_ = 0;
    };
    if (btt_load_ == BttLoad::Waiting) {
        CleanupFacts facts;
        if (!ReadCleanup(host, frame, request, Operation::CleanupState, facts)) return false;
        complete();
        ApplyBttCleanup(facts);
        btt_status_pending_ = false;
        return true;
    }
    if (btt_load_ == BttLoad::Device) {
        LoadStatus status;
        BinaryUsb::RequestId target = 0;
        uint32_t generation = 0, pattern = 0;
        const auto operation = btt_new_tune_ ? Operation::NewTune : Operation::LoadTune;
        if (!ReadLoadReply(host, frame, request, operation, status, target, generation, pattern)) return false;
        complete();
        if(binary_cancel_target_==request) {
            if(binary_cancel_request_)host.FinishStorage(binary_cancel_request_);
            binary_cancel_request_=binary_cancel_target_=0;
        }
        btt_status_pending_ = false;
        if (status != LoadStatus::Complete) {
            FailBttLoad("Device did not complete Tune replacement; prior host work retained",
                        status != LoadStatus::Rejected && status != LoadStatus::Cancelled);
            return true;
        }
        btt_generation_ = generation;
        btt_pattern_ = pattern;
        btt_load_ = BttLoad::Context;
        return true;
    }
    using SessionOperation = BinarySession::Operation;
    using SessionStatus = BinarySession::Status;
    if (btt_load_ == BttLoad::RestoreBaseline && restart_restoring_) {
        BinaryPattern::State state;
        if (!BinaryPattern::ReadState(host, frame, state)) return false;
        complete();
        if (state.published != btt_current_state_[0] ||
            !BinaryPattern::ReconcileState(pattern_target_, state) || !RestartCandidateMatches()) {
            FailBttLoad("Restart candidate or live Pattern differs from the verified checkpoint", true);
            return true;
        }
        btt_load_ = BttLoad::RestartClaim;
        return true;
    }

    SessionOperation session_operation = SessionOperation::State;
    switch (btt_load_) {
    case BttLoad::RestartProof: session_operation = SessionOperation::Restart; break;
    case BttLoad::RestartClaim: session_operation = SessionOperation::Claim; break;
    case BttLoad::RecoveryInfo: session_operation = SessionOperation::RecoveryInfo; break;
    case BttLoad::RecoveryApply: session_operation = SessionOperation::RecoveryApply; break;
    case BttLoad::RecoveryCheck: session_operation = SessionOperation::RecoveryStatus; break;
    default: break;
    }
    if (session_operation != SessionOperation::State) {
        BinarySession::Reply reply;
        if (!BinarySession::ReadReply(host, frame, session_operation, reply)) return false;
        complete();
        btt_status_pending_ = false;
        if (session_operation == SessionOperation::Restart) {
            if ((reply.status == SessionStatus::Rejected || reply.status == SessionStatus::Busy) &&
                ++btt_restore_retries_ < 4) {
                btt_poll_ = now;
                return true;
            }
            BinarySession::Checkpoint proof;
            Bulk::Id lineage{};
            bool persisted = false;
            if (!BinarySession::ReadCheckpoint(reply, proof) ||
                !BinarySession::ReadLineage(reply, lineage, persisted) || !persisted) {
                FailBttLoad("No verified restart checkpoint for the stopped activation", true);
                return true;
            }
            char text[33];
            BttCommitHex(lineage, text);
            restart_read_ = {proof.sequence, proof.active.activation, proof.active.pattern,
                proof.active.revision, proof.generation, proof.bytes, proof.raw, proof.crc,
                proof.tempo, proof.mute, BinarySession::Scope(host)};
            const auto* state = pattern_target_.State();
            if (std::strcmp(text, session_lineage_) || !RestartProofMatches() || !state ||
                proof.published != state->published || !btt_restore_snapshot_.Snapshot()) {
                FailBttLoad("Restart proof differs from verified live Pattern or lineage", true);
                return true;
            }
            btt_current_state_[0] = proof.published;
            btt_load_ = BttLoad::Context;
        } else if (session_operation == SessionOperation::Claim) {
            if (reply.status != SessionStatus::Completed || !RestartCandidateMatches())
                FailBttLoad("Restart claim unconfirmed; prior host work retained", true);
            else InstallBtt(restart_read_.bytes, restart_read_.crc);
        } else if (session_operation == SessionOperation::RecoveryInfo) {
            BinarySession::Offer offer;
            const auto* state = pattern_target_.State();
            if (!BinarySession::ReadOffer(reply, offer) || !state || state->context != offer.context) {
                FailBttLoad("Saved checkpoint unavailable for current activation", true);
                return true;
            }
            saved_recovery_offer_ = {SessionScope(), offer.context, offer.stamp, offer.pattern,
                                     offer.ordinal, offer.bytes, offer.crc, std::string(offer.destination)};
            btt_load_ = BttLoad::RecoveryConfirm;
        } else if (session_operation == SessionOperation::RecoveryApply && reply.status == SessionStatus::Pending) {
            binary_recovery_apply_ = request;
            btt_load_ = BttLoad::RecoveryCheck;
            btt_poll_ = now;
        } else if (session_operation == SessionOperation::RecoveryStatus && reply.status == SessionStatus::Pending) {
            btt_poll_ = now;
        } else if (session_operation == SessionOperation::RecoveryStatus && reply.status == SessionStatus::Completed) {
            binary_recovery_apply_ = 0;
            btt_restoring_ = true;
            btt_boot_matched_ = false;
            binary_startup_ = BinaryStartup::Metadata;
            boot_status_known_ = false;
            btt_load_ = BttLoad::Context;
        } else FailBttLoad("Saved checkpoint application rejected or unconfirmed", true);
        return true;
    }
    if (btt_load_ == BttLoad::Context || btt_load_ == BttLoad::RestoreCheck) {
        CurrentTune context;
        if (!ReadTuneContext(host, frame, request, context)) return false;
        complete();
        const std::string_view expected_destination = BttWorkReserved(btt_pending_path_)
            ? std::string_view{} : std::string_view{btt_pending_path_};
        if (!btt_restoring_ && !saved_recovery_) {
            if (context.status != BinaryStorage::Status::Ok || context.generation != btt_generation_ ||
                context.pattern != btt_pattern_ || context.destination != expected_destination) {
                FailBttLoad("Device Tune context differs from the completed replacement", true);
                return true;
            }
            btt_context_path_ = context.destination;
            btt_status_pending_ = false;
            btt_map_.fill(0);
            btt_map_offset_ = 0;
            btt_load_ = BttLoad::Map;
            return true;
        }
        ApplyBttContext(context);
        return true;
    }
    if (btt_load_ == BttLoad::Map) {
        InstrumentMapPage map;
        if (!ReadTuneMap(host, frame, request, map)) return false;
        complete();
        ApplyBttMap(map, now);
        return true;
    }
    if (btt_load_ != BttLoad::BootDigest) return false;
    BinarySession::Reply reply;
    if (!BinarySession::ReadReply(host, frame, BinarySession::Operation::CheckCurrent, reply)) return false;
    complete();
    uint32_t fields[5]{};
    if (!BinarySession::ReadIntegrity(reply, fields) || !fields[4] ||
        (!btt_restoring_ && fields[3] != fields[4])) {
        FailBttLoad("Binary BTT context changed or unavailable; prior work retained", true);
        return true;
    }
    btt_current_state_ = {fields[1], fields[2], fields[3], fields[4]};
    btt_current_check_ = true;
    VerifyBttDigest(fields[0], btt_restoring_);
    if (!BttLoading() && pattern_load_state_ == PatternLoadState::Succeeded) {
        binary_startup_ = BinaryStartup::PatternState;
        if (btt_new_tune_) checkpoint_on_stop_ = true;
    }
    return true;
}

bool BringUpSerial::ServiceBinaryBttRestore(uint32_t now) {
    using namespace BroTracker;
    if (!BttLoading()) return false;
    const bool replacing = !btt_restoring_ && !saved_recovery_;
    if (replacing && btt_load_ != BttLoad::Waiting && btt_load_ != BttLoad::Device && btt_load_ != BttLoad::Context &&
        btt_load_ != BttLoad::Map && btt_load_ != BttLoad::Download && btt_load_ != BttLoad::BootDigest)
        return false;
    if (btt_load_ == BttLoad::RecoveryConfirm) return true;
    auto& host = bulk_->BinaryHost();
    if (now - btt_at_ >= kBttRestoreTimeoutMs) {
        if (binary_btt_restore_request_) host.FinishPattern(binary_btt_restore_request_);
        binary_btt_restore_request_ = 0;
        bulk_->CancelDownload();
        FailBttLoad("Binary BTT restoration deadline; prior work retained", true);
        return true;
    }
    if (binary_btt_restore_request_) return true;
    if (btt_load_ == BttLoad::Download) {
        const auto result = bulk_->DownloadResult();
        if (result == BttBulkTransport::Result::Failed) FailBttLoad(bulk_->DownloadError(), true);
        else if (result == BttBulkTransport::Result::Ready) {
            btt_received_ = bulk_->TakeVerifiedCandidate();
            btt_load_ = restart_restoring_ ? BttLoad::RestoreBaseline : BttLoad::BootDigest;
            btt_status_pending_ = false;
        }
        return true;
    }

    if (btt_load_ == BttLoad::Waiting && btt_private_pending_ && now - btt_poll_ < 250) return true;
    if (btt_load_ == BttLoad::RecoveryCheck && now - btt_poll_ < 50) return true;
    if (btt_load_ == BttLoad::RestartProof && btt_restore_retries_ && now - btt_poll_ < 250) return true;
    if (saved_recovery_ && btt_load_ != BttLoad::RecoveryInfo &&
        SessionScope() != saved_recovery_offer_.link) {
        FailBttLoad("Saved checkpoint offer connection expired", true);
        return true;
    }
    const auto id = host.IssuePattern();
    if (!id) return true;
    auto& packet = bulk_->BinaryPacket();
    bool encoded = false;
    switch (btt_load_) {
    case BttLoad::Waiting: {
        BinaryStorage::Query query;
        if (btt_private_pending_) query.operation = BinaryStorage::Operation::CleanupState;
        else {
            query.operation = btt_new_tune_ ? BinaryStorage::Operation::NewTune : BinaryStorage::Operation::LoadTune;
            query.directory = btt_pending_path_;
            query.new_tune = btt_new_identity_;
        }
        encoded = BinaryStorage::WriteQuery(host, packet, id, query);
        if (encoded) {
            btt_poll_ = now;
            if (!btt_private_pending_) {
                btt_submitted_ = true;
                btt_load_ = BttLoad::Device;
            }
        }
        break;
    }
    case BttLoad::Context:
    case BttLoad::RestoreCheck:
        encoded = BinaryStorage::WriteQuery(host, packet, id, {BinaryStorage::Operation::TuneContext});
        break;
    case BttLoad::Map: {
        BinaryStorage::Query query{BinaryStorage::Operation::TuneMap};
        query.offset = btt_map_offset_;
        encoded = BinaryStorage::WriteQuery(host, packet, id, query);
        break;
    }
    case BttLoad::RestartProof:
        encoded = BinarySession::WriteCommand(host, packet, id, {BinarySession::Operation::Restart});
        break;
    case BttLoad::RestoreBaseline:
        BinaryPattern::WriteQuery(packet, id, 0);
        encoded = host.StampPattern(packet.frame);
        break;
    case BttLoad::RestartClaim:
        encoded = RestartCandidateMatches() && BinarySession::WriteCommand(host, packet, id,
            {BinarySession::Operation::Claim, restart_read_.sequence});
        break;
    case BttLoad::RecoveryInfo:
        encoded = BinarySession::WriteCommand(host, packet, id, {BinarySession::Operation::RecoveryInfo});
        break;
    case BttLoad::RecoveryApply:
        encoded = BinarySession::WriteCommand(host, packet, id, {BinarySession::Operation::RecoveryApply,
            saved_recovery_offer_.context, saved_recovery_offer_.stamp});
        if (encoded) btt_submitted_ = true;
        break;
    case BttLoad::RecoveryCheck:
        encoded = binary_recovery_apply_ && BinarySession::WriteCommand(host, packet, id,
            {BinarySession::Operation::RecoveryStatus, binary_recovery_apply_});
        break;
    case BttLoad::BootDigest:
        encoded = BinarySession::WriteCommand(host, packet, id,
            {BinarySession::Operation::CheckCurrent, btt_generation_, btt_pattern_});
        break;
    default:
        break;
    }
    if (!encoded) {
        packet.frame = {};
        host.FinishPattern(id);
        FailBttLoad("Could not encode binary BTT restoration request", true);
        return true;
    }
    binary_btt_restore_request_ = id;
    btt_status_pending_ = true;
    return true;
}

#ifndef BROTRACKER_BTX_BINARY_ONLY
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
            if(btt_new_tune_) {
                char identity[33];
                BroTracker::BttCommitHex(btt_new_identity_,identity);
                tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 NEW 1 %u %s\n",btt::kNativeRows,identity);
            }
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
#ifndef BROTRACKER_BTX_BINARY_ONLY
#endif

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
#endif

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
    if (!HashRuntimeInstruments(document, btt_map_, used, slots, digest)) { rejected(); return; }
    const auto verified_tempo = bulk_->UsesBinaryUsb() ? btt_current_state_[3] : btt_current_state_[2];
    if(digest.Value()!=value || (boot && btt_current_check_ && verified_tempo!=document.bpm)){
        rejected();return;
    }
    if(boot && !bulk_->UsesBinaryUsb() && !btt_boot_matched_){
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
        Log(boot?(btt_current_check_?(bulk_->UsesBinaryUsb()?"BTT saved working context confirmed":
                   "BTT current context confirmed; published and working baselines agree"):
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
    if(bulk_->UsesBinaryUsb() && btt_received_->major!=btt::kNativeVersion) {
        FailBttLoad("BTT version unsupported; migrate the Tune to BTT v2",true);return;
    }
    const auto expected_raw=restart_restoring_?std::optional<uint32_t>{restart_read_.raw}:std::nullopt;
    if(btt_working_.AdoptCandidate(btt_received_->backing,expected_raw)!=btt::Result::Ok){
        FailBttLoad("Host BTT adoption failed; prior host draft retained",true);return;
    }
    const bool restored=btt_restoring_;
    // An explicitly verified replacement establishes a new document lifetime.
    // A disconnected visit candidate is owned by the previous document.
    if (!restored || saved_recovery_) {
        visit_sample_edit_ = {};
        visit_sample_staged_ = visit_keep_uncertain_ = false;
        visit_verify_pending_ = visit_context_only_ = false;
    }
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
    if (bulk_->UsesBinaryUsb() && (restored || !btt_pending_path_.empty() || btt_new_tune_)) {
        live_edit_supported_ = retained_edit_cap_ = true;
        direct_cap_ = true;
        contextual_checkpoint_cap_ = true;
        if (!restart_restoring_) {
            target_client_.Capability();
            pattern_export_cap_ = true;
        }
        bulk_->AllowDirect(true);
    }
    if(btt_restoring_){
        btt_restore_pending_=btt_restore_hold_=btt_restoring_=false;btt_restore_install_=true;
        startup_decided_=true;initial_sync_ready_=true;
        if(direct_cap_ && session_lineage_persisted_){checkpoint_revision_=btt_working_.Revision();checkpoint_lifetime_=btt_document_lifetime_;
            checkpoint_pattern_=btt_pattern_;checkpoint_mute_=CheckpointMute();checkpoint_destination_=btt_context_path_;
            checkpoint_view_=bulk_->UsesBinaryUsb() && restore_view_pending_?restored_view_:host_view_;host_checkpoint_failed_=false;}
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
