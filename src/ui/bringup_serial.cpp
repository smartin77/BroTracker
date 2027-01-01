#include "bringup/wav_audition_protocol.h"
#include <random>
#include <chrono>
#include "bringup_serial.h"
#include "host_logging.h"
#include "bringup/instrument_identity.h"
#include "bringup/binary_session.h"
#include "bringup/binary_storage.h"
#include "bringup/pattern_target_usb.h"
#include "bringup/working_session.h"
#include <cstring>

BringUpSerial::BringUpSerial(FILE* log, const char* test_device)
    : transport_(std::make_unique<BttBulkTransport>(MakeSerialTransport(), ReceiveBinaryFrame, this)), log_(log), test_device_(test_device)
{
    bulk_=static_cast<BttBulkTransport*>(transport_.get());
    Log("waiting for Teensy USB CDC 16c0:048a");
}

BringUpSerial::BringUpSerial(FILE* log, std::unique_ptr<SerialTransport> transport,
                             std::shared_ptr<BttCandidateIo> candidate_io, bool binary_usb)
    : export_receiver_(std::move(candidate_io)),
      transport_(std::make_unique<BttBulkTransport>(std::move(transport),
          binary_usb ? ReceiveBinaryFrame : nullptr, this)), log_(log), test_device_(nullptr) {
    bulk_ = static_cast<BttBulkTransport*>(transport_.get());
}
BringUpSerial::~BringUpSerial() = default;
bool BringUpSerial::RecoverRetainedWork(std::uint32_t now) {
    LocalPatternEditor unused;
    return Publish(unused,now);
}
bool BringUpSerial::EnsureInstrumentProcess() {
    if(instrument_process_!=std::array<std::uint32_t,4>{})return true;
    try {
        std::random_device random;
        for(auto& word:instrument_process_)word=uint32_t(random());
    } catch(...) {
        instrument_process_={};
    }
    return instrument_process_!=std::array<std::uint32_t,4>{};
}
#ifndef BROTRACKER_BTX_BINARY_ONLY
unsigned BringUpSerial::FormatInstrumentVisit(const char* verb) {
    if(!visit_scoped_)return std::snprintf(tx_,sizeof(tx_),"BTINS1 VISIT %s 1 %lu\n",verb,(unsigned long)visit_id_);
    return std::snprintf(tx_,sizeof(tx_),"BTINS1 VISIT %s 2 %lu %lu %lu %lu %lu\n",verb,
        (unsigned long)visit_id_,(unsigned long)instrument_process_[0],(unsigned long)instrument_process_[1],
        (unsigned long)instrument_process_[2],(unsigned long)instrument_process_[3]);
}
bool BringUpSerial::QueueInstrumentCommand(std::uint32_t now,bool rollback_only) {
    if(!connected_ || pattern_assembler_.Active())return false;
    const bool visit_boot_verified=!visit_scoped_ || ScopedVisitSameBoot();
    if(visit_boot_verified && visit_begin_queued_ && !visit_ending_) {
        tx_size_=FormatInstrumentVisit("BEGIN");tx_offset_=0;visit_begin_queued_=false;visit_sent_at_=now;
    }
    else if(visit_boot_verified && cancel_live_queued_) {
        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTINS1 CANCEL 1 %lu\n",(unsigned long)cancel_live_id_);tx_offset_=0;cancel_live_queued_=false;
    }
    else if(visit_boot_verified && visit_end_queued_) {
        tx_size_=FormatInstrumentVisit("END");tx_offset_=0;visit_end_queued_=false;visit_sent_at_=now;
        visit_keep_uncertain_ = visit_sample_staged_ &&
            std::any_of(visit_definition_changed_.begin(), visit_definition_changed_.end(),
                        [](bool value) { return value; });
    }
    else if(visit_boot_verified && define_queued_ && (!rollback_only || define_restore_)) {
        if(define_restore_)tx_size_=std::snprintf(tx_,sizeof(tx_),"BTINS1 RESTORE 1 %u %u\n",define_id_,define_slot_);
        else if(define_edit_ && define_tuning_.Valid())tx_size_=std::snprintf(tx_,sizeof(tx_),
            "BTINS1 EDIT 4 %u %u 1 %u %u\n",define_id_,define_slot_,define_tuning_.root,define_tuning_.cents);
        else if(define_edit_ && define_midi_channel_)tx_size_=std::snprintf(tx_,sizeof(tx_),
            "BTINS1 EDIT 3 %u %u 2 %u\n",define_id_,define_slot_,define_midi_channel_);
        else {
            char path[BroTracker::kPathProtocolCapacity];
            if(path_supported_)BroTracker::EncodePathToken(define_resource_,path,sizeof(path));
            else std::strcpy(path,define_resource_);
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTINS1 %s %u %u %u %u %s\n",
                define_edit_?"EDIT":define_replace_?"REPLACE":define_relink_?"RELINK":"DEFINE",
                path_supported_?2:1,define_id_,(define_relink_ || define_replace_)?define_slot_:define_expected_,define_type_,path);
        }
        tx_offset_=0;define_queued_=false;
    }
    else if(collection_supported_ && collection_request_) {
        std::strcpy(tx_,"BTINS1 COLLECTION GET 1\n");tx_size_=std::strlen(tx_);tx_offset_=0;collection_request_=false;
    }
    else return false;
    return true;
}
#endif

void BringUpSerial::TraceRejectionFlags() {
    if(!BroTracker::HostDebugLogging())return;
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace admission","rejected/noop guards connected=%u user_blocked=%u stopped=%u file_pending=%u publication_busy=%u transport_pending=%u instrument_pending=%u btt_loading=%u btt_saving=%u; cached status is not a per-branch rejection reason",
        unsigned(connected_),unsigned(UserActionsBlocked()),unsigned(MidiRecoveryStopped()),unsigned(FilePending()),unsigned(PublicationBusy()),unsigned(TransportPending()),unsigned(define_pending_),unsigned(BttLoading()),unsigned(BttSaveInProgress()));
}

void BringUpSerial::TraceAdmitted(const char* request,std::uint64_t id) {
    if(!BroTracker::HostDebugLogging())return;
    const std::string_view n(request);
    unsigned slot=7;
    if(n=="Start" || n=="Stop" || n=="QueueTransport")slot=0;
    else if(n.find("BttSave")!=n.npos || n.find("BttUpload")!=n.npos || n.find("BttTarget")!=n.npos)slot=1;
    else if(n=="RequestPatternLoad" || n=="RequestNewTune")slot=2;
    else if(n=="RequestFile" || n=="RequestPatternSaveAs")slot=3;
    else if(n.find("Wav")!=n.npos || n=="RequestPatternList")slot=4;
    else if(n.find("Instrument")!=n.npos || n.find("Live")!=n.npos)slot=5;
    else if(n.find("Tempo")!=n.npos || n.find("Mute")!=n.npos || n.find("Volume")!=n.npos || n.find("Gains")!=n.npos)slot=6;
    dev_intents_[slot]=id;
}
#ifndef BROTRACKER_BTX_BINARY_ONLY
void BringUpSerial::TraceTxBegin() {
    if(!BroTracker::HostDebugLogging() || dev_tx_id_)return;
    unsigned slot=8;const std::string_view command(tx_,tx_size_);
    // The completed CELL record identifies the transfer and index. Avoid
    // flushing adapter progress for every cell in a PAT target.
    if(command.rfind("BTTARGET1 CELL ",0)==0) {dev_tx_completed_id_=0;return;}
    if(command=="BTTEST1 START\n" || command=="BTTEST1 STOP\n" || command=="BTTEST1 PAUSE\n" || command=="BTTEST1 CONTINUE\n")slot=0;
    else if(command.rfind("BTBTT1 ",0)==0)slot=BttSaveInProgress()?1:BttLoading()?2:8;
    else if(command.rfind("BTSTORE1 SAVE ",0)==0 || command.rfind("BTSTORE1 READY ",0)==0)slot=3;
    else if(command.rfind("BTSTORE1 LOAD",0)==0)slot=2;
    else if(command.rfind("BTINS1 VISIT ",0)==0 || command.rfind("BTINS1 EDIT ",0)==0 || command.rfind("BTINS1 CANCEL ",0)==0 || command.rfind("BTINS1 RESTORE ",0)==0)slot=5;
    else if(command.rfind("BTTEMPO1",0)==0 || command.rfind("BTMUTE1",0)==0 || command.rfind("BTVOL1",0)==0 || command.rfind("BTGAIN1",0)==0)slot=6;
    dev_tx_id_=BroTracker::NextHostTraceId();dev_tx_blocked_=false;
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace protocol","tx_id=%llu stage=queued-to-adapter family_request=%llu correlation=%s bytes=%u",
        (unsigned long long)dev_tx_id_,(unsigned long long)(slot<8?dev_intents_[slot]:0),slot<8?"latest-admitted-family; use wire IDs for exact result":"automatic/unattributed",unsigned(tx_size_));
}
void BringUpSerial::TraceTxProgress(int n) {
    if(!BroTracker::HostDebugLogging() || !dev_tx_id_)return;
    if(!n){if(!dev_tx_blocked_)BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace protocol","tx_id=%llu stage=backpressured-or-asynchronous-pending",(unsigned long long)dev_tx_id_);dev_tx_blocked_=true;return;}
    const bool complete=n>0 && tx_offset_+unsigned(n)>=tx_size_;
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace protocol","tx_id=%llu stage=%s accepted=%d offset=%u total=%u",
        (unsigned long long)dev_tx_id_,n<0?"failed":complete?"adapter-completed":"adapter-accepted-partial",n,unsigned(tx_offset_),unsigned(tx_size_));
    dev_tx_blocked_=false;if(n<0 || complete){dev_tx_completed_id_=dev_tx_id_;dev_tx_id_=0;}
}

#endif

void BringUpSerial::Log(const char* message, const char* detail)
{
    if (!log_) return;
    BroTracker::HostTraceScope trace(BroTracker::HostDebugLogging() && !std::strcmp(message,"TX complete:")?dev_tx_completed_id_:BroTracker::HostTraceCause());
    char text[2048];
    const int n=std::snprintf(text,sizeof(text),"[host_ms=%" PRIu32 "] %s %s",diagnostic_now_,message,detail);
    if(n<0 || static_cast<std::size_t>(n)>=sizeof(text)) return;
    const auto level=BroTracker::ClassifyHostDiagnostic("USB bring-up",std::string_view(message));
    const auto payload_level=BroTracker::ClassifyHostDiagnostic("USB bring-up",std::string_view(detail));
    BroTracker::HostLog(log_, level==BroTracker::HostLogLevel::Basic || payload_level==BroTracker::HostLogLevel::Basic ? BroTracker::HostLogLevel::Basic : BroTracker::HostLogLevel::Debug,"USB bring-up",text);
}

const char* BringUpSerial::LoadLabel() const {
    return load_label_;
}
bool BringUpSerial::RequestBttExport(uint32_t now,const std::filesystem::path& root) {
        BroTracker::DevTraceRequest trace(log_,"RequestBttExport");
        const bool trace_result=[&]() -> bool {
    if(!BttExportSupported() || !device_facts_valid_ ||
        !MidiRecoveryStopped() || TransportPending() || !FileIdle() || FilePending() || PatternListBusy() ||
        UserActionsBlocked() || exit_requested_ || export_request_==UINT32_MAX)return false;
    return export_receiver_.Begin(root,++export_request_,*device_facts_.boot?device_facts_.boot:"unavailable",now);

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestBttExport",trace.Id());
        return trace_result;
    }
bool BringUpSerial::FileIdle() const {
    return connected_ && !PublicationBusy() && !TransportPending() &&
        !pattern_assembler_.Active() && (!preview_.Supported() || !preview_.TransferBusy());
}
bool BringUpSerial::RequestFile(FileAction action,std::uint32_t now,bool wait_for_storage,const EditCursor* view,std::string_view pattern_destination,LoadPath path) {
        BroTracker::DevTraceRequest trace(log_,"RequestFile");
        trace.Detail("action=%u path_mode=%u target=%.*s wait_storage=%u",unsigned(action),unsigned(path),int(pattern_destination.size()),pattern_destination.empty()?"":pattern_destination.data(),unsigned(wait_for_storage));
        const bool trace_result=[&]() -> bool {
    diagnostic_now_=now;
    if(const auto* state=pattern_target_.State(); state && state->protected_preview &&
       (action==FileAction::Save || action==FileAction::PatternSave ||
        (action==FileAction::Session && !ContextCheckpointReady()))) {
        std::strcpy(file_status_,"Contextual Pattern active; device storage is protected");
        return false;
    }
    if(btt_mismatch_ || (btt_working_.Ready() && (action==FileAction::PatternSave || action==FileAction::Save))){std::strcpy(file_status_,"Host BTT retained/unsaved; upload/Save or mismatch reconciliation unavailable");return false;}
    if(SdStatus()==SdAvailability::Unavailable)return false;
    const bool early_test=action==FileAction::Test && !attempted_;
    if(!early_test && UserActionsBlocked())return false;
    if((!early_test && (!connected_ || !storage_supported_)) || file_action_!=FileAction::None || (!early_test && !StartupPatternReady()) || continuity_pending_) {
        std::strcpy(file_status_,"File action unavailable: connect/synchronize first");Log("File action rejected:",file_status_);return false;
    }
    const bool relative=pattern_destination.empty()?pattern_source_path_:path==LoadPath::SdRelative;
    if(action==FileAction::PatternSave && (!NamedPatternSaveAvailable() ||
        (relative?(!pattern_path_cap_ || !pattern_next_request_ || !BroTracker::ValidPatternTarget(pattern_destination.empty()?pattern_source_:pattern_destination)):
        (pattern_destination.empty()?!PatternSaveAvailable():!BroTracker::CompatiblePatternName(pattern_destination))) || !MidiRecoveryStopped() || PatternListBusy())) {
        std::strcpy(file_status_,"Pattern Save unavailable: known source and PATTERNSAVECAP firmware required");return false;
    }
    if(action==FileAction::PatternSave){pattern_save_succeeded_=false;pattern_save_destination_=pattern_destination.empty()?pattern_source_:std::string(pattern_destination);
        pattern_save_path_=relative;if(relative)pattern_request_=pattern_next_request_++;}
    if(action==FileAction::Save && draft_deferred_) {
        std::strcpy(file_status_,"Tune Save already pending in device RAM; Pause/Stop to finish");return false;
    }
    if(action!=FileAction::Test && !working_storage_supported_) {
        std::strcpy(file_status_,"Working-session/tune storage unsupported: update Teensy firmware");return false;
    }
    if(action==FileAction::Load || action==FileAction::Test || action==FileAction::Pattern) {
        if((!early_test && !FileIdle()) || Playing() || Paused() || (action==FileAction::Test && !startup_pattern_valid_)) {
            std::strcpy(file_status_,"Load unavailable: STOP and wait for synchronization; check filename");Log("File action rejected:",file_status_);return false;
        }
        load_rejected_=false;startup_selection_enabled_=true;startup_attempted_=startup_applied_=startup_done_=startup_failed_=false;
        startup_stop_sent_=startup_ready_sent_=startup_storage_ready_=false;
        startup_context_cleared_=startup_editor_ready_=false;startup_revision_=0;
        if(action==FileAction::Pattern)startup_stop_sent_=true;
        if(action==FileAction::Load) std::strcpy(load_label_,"draft-load");
        else if(action==FileAction::Pattern && pattern_load_path_)BroTracker::PatternPathLabel(false,pattern_request_,load_label_,sizeof(load_label_));
        else std::snprintf(load_label_,sizeof(load_label_),"load-%s",BroTracker::DevelopmentPatternName(action==FileAction::Pattern?file_pattern_:startup_pattern_));
        preview_.Suspend(true);
    }
    if(action==FileAction::Session && (direct_cap_ || bulk_->UsesBinaryUsb()) && !btt_working_.Ready()) {
        session_save_succeeded_=false;session_save_recovery_required_=true;
        std::strcpy(file_status_,"Session not saved: complete RAM Tune unavailable; current work retained; native Tune Load required");
        if(exit_requested_){FailExit(file_status_);return false;}
        return true; // Existing read-only browse result; no fallback/projection write or guard clearing.
    }
    if(action==FileAction::Session) {
        if(wait_for_storage && !storage_ready_supported_) {std::strcpy(file_status_,"Session save readiness unsupported");return false;}
        save_view_=view?*view:host_view_;session_save_succeeded_=session_save_recovery_required_=session_storage_ready_=false;session_ready_required_=wait_for_storage && !ContextCheckpointReady();
    }
    file_action_=action;file_requested_at_=now;
    std::strcpy(file_status_,action==FileAction::PatternSave?"Pattern Save queued; synchronizing working edits":action==FileAction::Save?"Save queued; synchronizing working edits":action==FileAction::Session?"Session save queued":"Load requested; current work retained until validation");
    Log("File action:",file_status_);return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestFile",trace.Id());
        return trace_result;
    }
bool BringUpSerial::RequestPatternList(std::uint32_t offset,std::uint32_t now,bool wav) {
        BroTracker::DevTraceRequest trace(log_,"RequestPatternList");
        trace.Detail("offset=%u wav=%u",offset,unsigned(wav));
        const bool trace_result=[&]() -> bool {
    if((UserActionsBlocked() && !(btt_mismatch_ && !BttLoading() && !wav)) || !MidiRecoveryStopped() || !(wav?wav_supported_:list_supported_) || PatternListBusy() || FilePending()) {
        std::strcpy(list_status_,wav?"WAV list unavailable: stopped, synchronized WAVCAP firmware required":"Pattern list unavailable: stopped, synchronized LISTCAP firmware required");return false;
    }
    if(list_id_==UINT32_MAX){std::strcpy(list_status_,"Reconnect to refresh pattern listing");return false;}
    list_browser_=false;list_wav_=wav;
    list_version_=!wav && btt_cap_?2:1;
    ++list_id_;list_offset_=offset;list_started_=now;list_queued_=true;list_ready_=false;list_staging_={};
    std::strcpy(list_status_,wav?"Reading WAV files...":"Reading pattern files...");return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestPatternList",trace.Id());
        return trace_result;
    }
void BringUpSerial::CancelWavDirectory() {
    BroTracker::DevTraceRequest trace(log_, "CancelWavDirectory");
    if (!list_browser_) return;
    list_queued_ = list_pending_ = list_ready_ = false;
    if (pending_ == Command::List) pending_ = Command::None;
    if (binary_browse_request_) {
        bulk_->BinaryHost().FinishStorage(binary_browse_request_);
        binary_browse_request_ = 0;
        binary_browse_ = {};
    }
}

bool BringUpSerial::RequestWavDirectory(const std::string& path,std::uint32_t offset,bool fallback,std::uint32_t now,bool files) {
        BroTracker::DevTraceRequest trace(log_,"RequestWavDirectory");
        trace.Detail("path=%s offset=%u fallback=%u files=%u",path.c_str(),offset,unsigned(fallback),unsigned(files));
        const bool trace_result=[&]() -> bool {
    if((!path_supported_ && (path.size()>63 || path.find(' ')!=std::string::npos)) || !(files?FileBrowserAvailable():WavPickerAvailable()) || (UserActionsBlocked() && !(files && btt_mismatch_ && !BttLoading())) || (!MidiRecoveryStopped() && !InstrumentVisitReady()) || PatternListBusy() || FilePending() ||
        !BroTracker::ValidWavDirectory(path) || offset%32 || (fallback && offset) || list_id_==UINT32_MAX)return false;
    wav_list_version_=files?9:WavDirectoryVersion();
    ++list_id_;list_offset_=offset;list_started_=now;list_queued_=true;list_ready_=false;list_wav_=list_browser_=true;
    wav_request_path_=path;wav_fallback_=fallback;wav_staging_={};wav_dir_received_=wav_info_received_=false;
    wav_error_=BroTracker::WavDirectoryResult::ReadError;return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestWavDirectory",trace.Id());
        return trace_result;
    }
bool BringUpSerial::RequestPatternSaveAs(std::string_view name,std::uint32_t now,LoadPath path) {
        BroTracker::DevTraceRequest trace(log_,"RequestPatternSaveAs");
        trace.Detail("name=%.*s path_mode=%u",int(name.size()),name.empty()?"":name.data(),unsigned(path));
        const bool trace_result=[&]() -> bool {
    if(!NamedPatternSaveAvailable() || (path==LoadPath::SdRelative?!BroTracker::ValidPatternTarget(name):!BroTracker::CompatiblePatternName(name)))return false;
    return RequestFile(FileAction::PatternSave,now,false,nullptr,name,path);

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestPatternSaveAs",trace.Id());
        return trace_result;
    }
bool BringUpSerial::RequestNewTune(std::uint32_t now) {
        BroTracker::DevTraceRequest trace(log_,"RequestNewTune");
        const bool trace_result=[&]() -> bool {
    if(!NewTuneAvailable())return false;
    BroTracker::Bulk::Id identity{};
    try {
        std::random_device random;
        for(unsigned i=0;i<4;++i) {
            const auto word=uint32_t(random())|1u;
            for(unsigned byte=0;byte<4;++byte)
                identity[4*i+byte]=uint8_t(word>>(24-8*byte));
        }
    }
    catch(const std::exception&){return false;}
    if(!QueueBttReplacement({},now,true))return false;
    btt_new_identity_=identity;
    return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestNewTune",trace.Id());
        return trace_result;
    }
bool BringUpSerial::RequestPatternLoad(std::string_view name,std::uint32_t now,LoadPath path) {
        BroTracker::DevTraceRequest trace(log_,"RequestPatternLoad");
        trace.Detail("name=%.*s path_mode=%u",int(name.size()),name.empty()?"":name.data(),unsigned(path));
        const bool trace_result=[&]() -> bool {
    if(path==LoadPath::SdRelative && !BroTracker::ValidSamplePath(name))return false;
    const auto slash=name.rfind('/');
    const auto filename=slash==name.npos?name:name.substr(slash+1);
    if((BroTracker::BttFilename(filename) || BroTracker::BttWorkLoadPath(name)) && (slash==name.npos || BroTracker::ValidSamplePath(name))) {
        return QueueBttReplacement(path==LoadPath::LegacyFilename && slash==name.npos?
            std::string(BroTracker::kDevelopmentDirectory+1)+std::string(name):std::string(name),now,false);
    }
    if(path==LoadPath::SdRelative) {
        if(!pattern_path_cap_ || !pattern_next_request_ || !BroTracker::ValidPatternTarget(name))return false;
    }
    if(btt_working_.Ready())return RequestPatternImport(path==LoadPath::LegacyFilename?
        std::string(BroTracker::kDevelopmentDirectory+1)+std::string(name):std::string(name),now);
    if(FilePending() || PatternLoadResult()==PatternLoadState::Pending || !MidiRecoveryStopped() || PatternListBusy())return false;
    if(path==LoadPath::LegacyFilename && (!BroTracker::CompatiblePatternName(name) || !file_pattern_.Assign(name)))return false;
    pattern_load_path_=path==LoadPath::SdRelative;pattern_pending_path_=name;
    if(pattern_load_path_)pattern_request_=pattern_next_request_++;
    if(!RequestFile(FileAction::Pattern,now))return false;
    pattern_load_state_=PatternLoadState::Pending;return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestPatternLoad",trace.Id());
        return trace_result;
    }
bool BringUpSerial::QueueBttReplacement(const std::string& destination,std::uint32_t now,bool fresh) {
        if(BttSaveInProgress())return false;
        if(!btt_cap_ || !download_cap_ || !device_facts_valid_ || !AudioTransportReady() || !MidiDelayReady() || !MidiRecoveryStopped() || !FileIdle() || FilePending() || PatternListBusy() || BttLoading() || tx_offset_!=tx_size_ || pending_!=Command::None || (tempo_.Supported()&&!tempo_.Synchronized()) || (mute_.Supported()&&!mute_.Synchronized()))return false;
        btt_digest_request_={};
        if(btt_digest_cap_ && !fresh) {
            try {
                std::random_device random;
                btt_digest_request_={uint32_t(random()),uint32_t(random())};
            } catch(const std::exception&) { return false; }
            if(!btt_digest_request_)return false;
        }
        btt_new_tune_=fresh;
        if (bulk_->UsesBinaryUsb()) {
            btt_boot_matched_ = btt_current_check_ = false;
            btt_current_state_ = {};
            binary_checkpoint_state_current_ = false;
        }
        btt_restore_offered_=true;btt_restore_pending_=false;
        btt_pending_path_=destination;
        btt_load_=BttLoad::Waiting;btt_at_=now;btt_poll_=now-250;btt_submitted_=btt_status_pending_=false;btt_private_pending_=true;
        pattern_load_state_=PatternLoadState::Pending;preview_.Suspend(true);
        std::strcpy(file_status_,"BTT LOAD: waiting for settled private/session recovery");return true;
}
void BringUpSerial::FailExit(const std::string& reason) {
    if(!exit_requested_ || exit_done_)return;
    exit_status_=reason;exit_phase_=ExitPhase::Failed;exit_done_=true;
    if(file_action_==FileAction::Session && pending_!=Command::File && pending_!=Command::StorageReady)file_action_=FileAction::None;
    BroTracker::HostLog(log_,BroTracker::HostLogLevel::Basic,"Session exit",(std::string("Latest edits NOT saved: ")+reason).c_str());
}
void BringUpSerial::BeginExit(std::uint32_t now) {
    BroTracker::DevTraceRequest trace(log_,"BeginExit");
    if(exit_requested_)return;
    const bool checkpoint_in_progress = btt_save_session_ && BttSaveInProgress();
    if(!checkpoint_in_progress && !binary_standalone_save_) {
        CancelBttSave();
        bulk_->ReleaseUpload();
    }
    // A pending checkpoint still needs its checked STOP state when the
    // storage reply arrives. A new close checkpoint checks STOP state afresh.
    if(!checkpoint_in_progress)binary_checkpoint_state_current_ = false;
    exit_requested_=true;exit_done_=false;exit_requested_at_=now;session_save_succeeded_=false;
    if(file_action_==FileAction::PatternSave && !binary_standalone_save_) {
        // A zero Write result may already own bytes in the Windows worker.
        // Cancel only before the first write attempt, never an uncertain prefix.
        if(pending_!=Command::File || (tx_offset_==0 && !tx_write_attempted_)) {
            if(pending_==Command::File){pending_=Command::None;tx_size_=tx_offset_=0;}
            file_action_=FileAction::None;
            std::strcpy(file_status_,"Queued Pattern Save cancelled on exit before transmission");
            BroTracker::HostLog(log_,BroTracker::HostLogLevel::Basic,"Session exit",file_status_);
        } else BroTracker::HostLog(log_,BroTracker::HostLogLevel::Basic,"Session exit",
            "Pattern Save transmission started; preserving framing and waiting for its result");
    }
    exit_tempo_=tempo_.Desired();exit_tempo_pending_=tempo_.Supported();exit_tempo_uncertain_=tempo_.Phase()==BroTracker::HostTempoPhase::Uncertain;
    start_queued_=false;transport_queued_=Command::None; // Whole unsent transport intent only; never abort a partially written line.
    exit_phase_=ExitPhase::Stopping;exit_status_="Stopping Teensy before saving latest edits...";
    if(!connected_){
        if(port_opening_){transport_->Close();port_opening_=false;}
        FailExit("Teensy is disconnected; latest edits cannot be saved.");return;
    }
    if(!MidiRecoveryStopped() && !priority_stop_pending_ && !stop_queued_ &&
       pending_!=Command::Stop && !Stop())FailExit("STOP is unavailable; latest edits cannot be saved.");
    else if(!bulk_->UsesBinaryUsb() && MidiRecoveryStopped() && tempo_.Supported())tempo_.Refresh();
}
void BringUpSerial::ServiceExit(std::uint32_t now) {
    if(!exit_requested_ || exit_done_)return;
    if(now-exit_requested_at_>=kCloseDeadlineMs){
        if(BttLoading())CancelBttLoad();
        else if(btt_restore_pending_)FailBttLoad("Exit deadline; current restoration unconfirmed",true);
        if(exit_phase_==ExitPhase::Releasing) {
            exit_done_=true;exit_status_="Session saved; restart release reply unconfirmed.";
            BroTracker::HostLog(log_,BroTracker::HostLogLevel::Basic,"Session exit",exit_status_.c_str());
        }else FailExit("Overall close deadline: SAVE was not performed or its outcome is uncertain; retained work is not replayed.");
        return;
    }
    if(!connected_){FailExit("Teensy disconnected; save outcome is unconfirmed.");return;}
    if(exit_phase_==ExitPhase::Releasing && !BttSaveInProgress()) {
        if (bulk_->UsesBinaryUsb()) return; // The binary scheduler owns the correlated release.
        if(tx_offset_==tx_size_ && pending_==Command::None && now-exit_release_at_>=250 &&
           ContextCheckpointReady()) {
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 RESTART RELEASE 1 %u %u %u\n",
                checkpoint_context_,checkpoint_edit_,checkpoint_crc_);
            tx_offset_=0;tx_write_attempted_=false;exit_release_at_=now;
        }
        return;
    }
    if(BttSaveInProgress()) {
        if(btt_save_session_)exit_status_="SAVE sent; waiting for acknowledgement...";
        else exit_status_="Waiting for named-save completion or private candidate release...";
        return;
    }
    if(btt_save_.state==BttSaveState::Unconfirmed || btt_save_.commit.state==BroTracker::BttCommitState::Recovery) {
        FailExit("Named-save outcome requires reconciliation; session SAVE was not sent.");return;
    }
    // Pending writes share the same close deadline; preserve their ownership.
    if(binary_standalone_save_) {
        exit_status_="Waiting for the standalone Pattern Save result...";
        return;
    }
    if(file_action_==FileAction::PatternSave && pending_==Command::File)return;
    if(exit_phase_==ExitPhase::Stopping) {
        if(!MidiRecoveryStopped())return;
        exit_phase_=ExitPhase::Readiness;exit_status_="STOP confirmed; waiting for storage readiness...";
    }
    if(exit_phase_==ExitPhase::Readiness && visit_id_) {
        if(!visit_ending_ && !define_pending_ && !define_reconcile_required_ &&
           std::none_of(visit_definition_changed_.begin(),visit_definition_changed_.end(),[](bool changed){return changed;}))
            EndInstrumentVisit();
        exit_status_="Waiting for Instrument visit settlement before session SAVE...";
        return;
    }
    if (bulk_->UsesBinaryUsb()) {
        // Only a checked complete Tune and a synchronized editor are eligible
        // for the direct checkpoint. The binary scheduler owns readiness and TX.
        if (!direct_cap_ || SdStatus() == SdAvailability::Unavailable ||
            session_save_uncertain_ || btt_restore_hold_) {
            FailExit("Checked binary session checkpoint unavailable; retained work needs reconciliation.");
        }
        return;
    }
    if(exit_phase_==ExitPhase::Readiness) {
        if(SdStatus()==SdAvailability::Unavailable){FailExit("Teensy SD is unavailable; SAVE was not sent.");return;}
        if(session_save_uncertain_){FailExit("Previous session SAVE outcome is uncertain; reconnect and verify before retrying.");return;}
        if(btt_restore_pending_ || btt_editor_install_){
            exit_status_="Restoring complete current BTT before session SAVE (bounded wait)";
            return;
        }
        if(btt_restore_hold_){FailExit(std::string("Current BTT restoration failed; session SAVE was not performed: ")+file_status_);return;}
        if(UserActionsBlocked()){FailExit("Device/session recovery is required before latest edits can be saved.");return;}
        if(!editor_seen_ || !StartupPatternReady()){FailExit("The working Pattern is not synchronized with Teensy.");return;}
        if(!storage_supported_ || !working_storage_supported_ || !storage_ready_supported_){FailExit("Firmware does not support confirmed working-session storage readiness.");return;}
        if(exit_tempo_uncertain_){FailExit("Tempo outcome is uncertain; session SAVE was not sent.");return;}
        if(exit_tempo_pending_ && tempo_.Available() && tempo_.Synchronized()) {
            exit_tempo_pending_=false;
            if(exit_tempo_ && exit_tempo_!=tempo_.State().tempo)(void)tempo_.Request(exit_tempo_);
        }
        if(file_action_==FileAction::None) {
            if(HasOwnedContext() && !ContextCheckpointReady()) {
                exit_status_="Waiting for canceled targets and working Pattern to settle...";
                return;
            }
            if(!RequestFile(FileAction::Session,now,true)){FailExit(file_status_);return;}
        }
        if(file_action_!=FileAction::Session)return;
        if(session_ready_required_ && !session_storage_ready_)return;
        exit_phase_=ExitPhase::Synchronizing;file_requested_at_=now;exit_status_="Storage ready; synchronizing latest edits...";
    }
    if(exit_phase_==ExitPhase::Synchronizing) {
        if(exit_tempo_uncertain_){FailExit("Tempo outcome is uncertain; session SAVE was not sent.");return;}
        if(exit_tempo_pending_ && tempo_.Available() && tempo_.Synchronized()) {
            exit_tempo_pending_=false;if(exit_tempo_ && exit_tempo_!=tempo_.State().tempo)(void)tempo_.Request(exit_tempo_);
        }
        const auto* remote=preview_.VerifiedWorking();
        const bool matching=editor_seen_ && (preview_.Supported()?remote && BroTracker::SamePattern(observed_editor_,*remote):
            pattern_assembler_.Snapshot() && BroTracker::SamePattern(observed_editor_,pattern_assembler_.Snapshot()->pattern));
        if(!matching) {
            if(!preview_.Supported())FailExit("Firmware cannot synchronize the latest working edits.");
            else if(preview_.Phase()==BroTracker::HostPreviewPhase::Rejected || preview_.IdentitiesExhausted())FailExit(preview_.Status());
        }
    }
}
void BringUpSerial::FinishSessionExit(){
    if(restart_cap_ && HasOwnedContext() && checkpoint_context_) {
        exit_phase_=ExitPhase::Releasing;exit_release_at_=diagnostic_now_-250;
        if (bulk_->UsesBinaryUsb()) binary_checkpoint_phase_ = BinaryCheckpointPhase::Release;
        exit_status_="Checkpoint confirmed; releasing restart ownership...";
    }else {
        exit_phase_=ExitPhase::Saved;exit_done_=true;exit_status_="Latest edits saved; closing.";
    }
}

void BringUpSerial::MarkDefinitionUnconfirmed()
{
    define_reconcile_required_=true;
    if(visit_id_ && define_edit_)visit_definition_changed_[define_slot_]=true;
    if(define_preserves_source_)return;
    define_source_unconfirmed_=true;
    if(visit_id_ && (define_replace_ || define_relink_))visit_source_changed_[define_slot_]=true;
}
bool BringUpSerial::ConfirmVisitSampleEdit(bool verified) {
    if (!visit_sample_staged_) return true;
    const bool changed = verified || std::any_of(visit_definition_changed_.begin(), visit_definition_changed_.end(),
                                     [](bool value) { return value; });
    if (changed && btt_working_.CommitSampleEdit(std::move(visit_sample_edit_)) != btt::Result::Ok)
        return false;
    visit_sample_edit_ = {};
    visit_sample_staged_ = visit_keep_uncertain_ = false;
    return true;
}

void BringUpSerial::RetireInstrumentVisitAfterBootChange() {
    visit_boot_lost_=true;
    visit_verify_pending_=visit_scoped_;
    visit_context_only_=false;
    visit_id_=0;
    visit_scoped_=visit_established_=visit_ready_=visit_begin_queued_=visit_ending_=visit_end_queued_=false;
    visit_definition_changed_.fill(false);
    visit_source_changed_.fill(false);
    visit_error_=visit_keep_uncertain_?"Instrument Keep outcome requires Tune verification":
        "Instrument visit ended on connection loss; unconfirmed changes discarded";
    define_pending_=define_queued_=define_success_=define_cancelled_=false;
    cancel_live_id_=0;
    cancel_live_queued_=false;
    define_result_=8;
    define_error_=visit_error_;
    prepared_sample_edit_={};
    if(!visit_keep_uncertain_) {
        visit_sample_edit_={};
        visit_sample_staged_=false;
    }
    waveform_.Select(0,{},false);
    identity_ready_=identity_facts_ready_=false;

    // Keep the surviving model and editor. The replacement boot owns its
    // own runtime state, which requires the existing explicit reconciliation.
    btt_mismatch_=btt_restore_hold_=btt_restore_offered_=true;
    btt_restore_pending_=false;
    std::snprintf(file_status_,sizeof(file_status_),"%s",visit_error_.c_str());
    Log(visit_error_.c_str());
}

void BringUpSerial::Disconnect(const char* reason)
{
    if(BroTracker::HostDebugLogging()){BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace protocol","disconnect active_tx=%llu reason=%s",(unsigned long long)dev_tx_id_,reason);dev_tx_id_=dev_tx_completed_id_=0;for(auto& id:dev_intents_)id=0;}
    channel_meters_.Clear();
    if(BttLoading())FailBttLoad("Disconnected during BTT LOAD; prior host draft retained",btt_submitted_);
    tune_boot_proof_=TuneBootProof::None;
    tune_reconciliation_.armed=false;
    if(connected_) {
        tune_reconnect_=tune_activation_.pattern && !btt_mismatch_ && !BttLoading() && !BttSaveInProgress();
        RetainTuneOutgoing(0);
    }
    if(btt_working_.Ready())btt_mismatch_=true;
    btt_restore_survived_=editor_seen_ || btt_working_.Ready();
    direct_cap_=contextual_checkpoint_cap_=false;
    btt_context_cap_=btt_restore_pending_=btt_restore_offered_=btt_restore_hold_=false;
    restart_cap_=restart_restoring_=false;restart_read_={};checkpoint_context_=0;
    saved_recovery_cap_=saved_recovery_=false;saved_recovery_offer_={};
    checkpoint_on_stop_=false;
    binary_checkpoint_request_ = 0;
    binary_checkpoint_phase_ = BinaryCheckpointPhase::Ready;
    binary_checkpoint_state_current_ = false;
    btt_restoring_=false;btt_restore_readiness_=false;btt_private_pending_=true;btt_restore_dirty_=false;btt_restore_snapshot_.Clear();
    pattern_import_cap_=false;pattern_import_cancel_=0;pattern_import_snapshot_={};pattern_import_read_.Clear();
    btt_cap_=download_cap_=btt_digest_cap_=btt_boot_cap_=btt_current_cap_=false;btt_digest_request_={};btt_boot_request_={};
    DisconnectBttSave();
    export_receiver_.Disconnect();export_supported_=false;upload_cap_=false;bulk_->AllowVerifiedUpload(false);bulk_->AllowNamedCommit(false);target_client_.Disconnect();
    waveform_.Disconnect();
    binary_waveform_.Disconnect();
    binary_instrument_request_ = 0;
    binary_instrument_parameters_ = false;
    binary_visit_request_ = 0;
    binary_named_request_ = 0;
    binary_standalone_save_ = false;
    binary_publication_request_ = 0;
    binary_target_query_ = 0;
    binary_publication_open_ = binary_publication_commit_ = false;
    binary_audition_.Disconnect();
    binary_audition_start_ = binary_audition_cancel_ = binary_audition_target_ = 0;
    waveform_supported_=false;
    wall_clock_.Disconnect();clock_submission_=false;
    binary_transport_request_ = 0;
    binary_diagnostics_request_=0;
    binary_diagnostics_sent_=false;
    binary_midi_delay_request_ = 0;
    binary_activation_ = 0;
    binary_startup_ = BinaryStartup::Audio;
    binary_startup_request_ = 0;
    binary_browse_request_ = 0;
    binary_browse_ = {};
    binary_list_ = {};
    binary_btt_restore_request_ = 0;
    binary_cancel_request_ = binary_cancel_target_ = 0;
    binary_cancel_sent_ = false;
    binary_pattern_reader_.Disconnect();
    binary_transport_superseded_ = false;
    session_lineage_[0]=0;session_lineage_persisted_=false;
    session_lineage_claim_=session_lineage_claim_sent_=false;
    if(file_action_==FileAction::Session && pending_==Command::File)session_save_uncertain_=true;
    if((startup_attempted_ || startup_ready_sent_ || startup_stop_sent_) && !startup_editor_ready_) startup_failed_=true; // Never replay an uncertain load on reconnect.
    if(editor_seen_ && StartupPatternReady()) {
        if(!continuity_pending_) {
            continuity_frozen_=false;
            continuity_contextual_=pattern_target_.supported;
            continuity_device_={};
            const auto* target=pattern_target_.State();
            const bool tune_target_unclear=tune_activation_.pattern && target &&
                (target->pending || pattern_target_.Busy() ||
                    (tune_target_.request && (pattern_target_.Request().phase==BroTracker::TargetPhase::Unknown ||
                     pattern_target_.Request().phase==BroTracker::TargetPhase::Accepted)));
            if(continuity_contextual_ && pattern_target_.Settled() && !ContextEditorHeld() &&
               !tune_target_unclear && device_facts_valid_) continuity_device_=device_facts_;
        }
        continuity_pending_=true; continuity_ready_=false;continuity_auto_=false;file_status_[0]=0;
    }
    if(pattern_load_state_==PatternLoadState::Pending)pattern_load_state_=PatternLoadState::Failed;
    new_tune_supported_=false;
    new_pattern_supported_=false;if(!startup_decided_)boot_status_known_=false;
    pattern_save_supported_=pattern_path_cap_=false;pattern_source_.clear();pattern_source_path_=false;
    file_browser_supported_=false;pattern_save_destination_.clear();wav_browser_supported_=false;wav_stereo_supported_=false;wav_rates_supported_=false;wav_pcm8_supported_=false;wav_lq_supported_=false;
    wav_supported_=false;
    list_supported_=list_queued_=list_pending_=list_ready_=false;std::strcpy(list_status_,"Disconnected; refresh pattern list after recovery");
    initial_sync_ready_=false;session_save_succeeded_=session_save_recovery_required_=false;
    if(file_action_!=FileAction::None) {
        std::strcpy(file_status_,"File outcome uncertain after disconnect; no automatic retry");
        file_action_=FileAction::None;
    }
    if(exit_requested_)FailExit(std::string(exit_phase_==ExitPhase::Stopping?
        "STOP was not acknowledged: ":exit_phase_==ExitPhase::Saving?
        "Session SAVE acknowledgement lost: ":"Teensy disconnected before session SAVE confirmation: ")+reason);
    sd_status_supported_=false;sd_status_=SdAvailability::Unknown;
    storage_supported_=false;working_storage_supported_=false;storage_ready_supported_=false;
    Observe("DISCONNECT",diagnostic_now_);
    Log("disconnected/error:", reason);
    midi_supported_=false;
    midi_output_status_[0]=0; midi_output_state_=UINT32_MAX;
    audio_supported_=audio_sent_=audio_confirmed_=audio_failed_=false;
    audio_swap_supported_=audio_request_v2_=false;
    device_facts_supported_=device_facts_valid_=false;device_facts_={};handoff_cap_=pattern_export_cap_=false;
    midi_delay_.Disconnect();logged_midi_delay_[0]=0;
    audio_failure_reason_="rejected";
    std::strcpy(audio_active_,"unknown");
    volume_.Disconnect();tx_volume_=false;
    mute_.Disconnect(); tx_mute_=false;
    gains_.Disconnect(); tx_gains_=false; tempo_.Disconnect(); tx_tempo_=false; tempo_publication_=false;
    publication_.Disconnect();
    pattern_target_.ResetConnection(); tx_pattern_target_=false;
    target_status_at_=0; contextual_full_=false; explicit_context_edit_=false;
    preview_.ClearContext();
    preview_.Disconnect(); if(continuity_pending_) preview_.Suspend(true); tx_preview_=false;
    if(publish_queued_) { publish_queued_=false; preview_.Suspend(continuity_pending_); }
    paused_publication_supported_=false;
    publication_supported_=next_discovery_expected_=next_fresh_=false;
    next_publication_id_=0; publication_readback_requested_=false; next_refresh_=false; tx_publication_=false;
    if (start_queued_ || (pending_ == Command::Start && !start_write_attempted_))
    {
        start_cancelled_ = true;
        Log("START cancelled before transmission; press again after reconnect");
    }
    else if (pending_ == Command::Start)
    {
        start_unconfirmed_ = true;
        Log("START transmission attempted; playback unconfirmed, not replaying");
    }
    transport_->Close();
    opened_ = false;
    port_opening_ = false;
    editor_ready_logged_ = false;
    connected_ = false;
    if(visit_id_)RetireInstrumentVisitAfterBootChange();
    else if(define_pending_)MarkDefinitionUnconfirmed();
    visit_verify_request_=visit_verify_generation_=0;
    visit_verify_attempts_=0;
    replace_supported_=relink_supported_=false;
    path_supported_=false;
    audition_live_supported_=audition_supported_=audition_queued_=audition_waiting_=false;audition_cancel_id_=0;audition_path_.clear();audition_error_.clear();
    retained_edit_cap_=false;
    define_supported_=define_pending_=define_queued_=define_success_=false;live_type_supported_=live_edit_supported_=false;visit_ready_=false;define_error_="Disconnected; definition outcome unconfirmed";
    collection_supported_=collection_request_=collection_ready_=false;collection_count_=0;
    identity_supported_=identity_ready_=identity_extended_=identity_facts_ready_=snapshot_metadata_supported_=false;identity_resource_[0]=0;
    midi_instrument_channel_supported_=false;identity_midi_channel_=0;
    sample_tuning_supported_=false;identity_tuning_={};
    identity_request_=identity_number_!=0 && identity_number_<=99;restore_view_pending_=false;
    stopped_ = false;
    pending_ = Command::None;
    priority_stop_pending_=priority_stop_queued_=false;
    binary_stop_ = {};
    start_queued_ = stop_queued_ = false;
    tx_size_ = tx_offset_ = used_ = 0;
    tx_write_attempted_=false;
    overflow_ = false;
    live_ = {};
    position_received_ = false;
    position_tick_floor_=0;
    position_needs_activation_=false;
    pattern_assembler_.Clear();
    snapshot_version_ = 1;
    snapshot_supported_ = snapshot_requested_ = snapshot_failed_ = false;
    snapshot_retries_=0;snapshot_retry_pending_=false;
    transport_supported_ = false; transport_queued_ = Command::None;
    std::strcpy(state_, "UNKNOWN");
}

void BringUpSerial::SyncEditor(LocalPatternEditor& editor, std::uint32_t now)
{
    diagnostic_now_=now;
    if(!connected_ && btt_restore_survived_ && editor.Ready() && editor.Dirty())btt_restore_dirty_=true;
    if(btt_restore_pending_ && tune_boot_proof_!=TuneBootProof::Checking && btt_restore_survived_ &&
       (BttModelDirty() || (editor.Ready() && editor.Dirty()))) {
        btt_restore_pending_=false;btt_restore_hold_=btt_mismatch_=true;
        std::strcpy(file_status_,"Current BTT differs or host draft is dirty; host work retained for explicit reconciliation");
    }
    if(btt_editor_install_){
        editor.ResetContext(btt_restore_install_);editor_seen_=false;btt_editor_install_=false;
        if(btt_restore_install_) {
            editor.Sync(PlaybackView(now));
            if(const auto* working=btt_restore_snapshot_.Snapshot())(void)editor.RecoverDraft(working->pattern);
            btt_restore_install_=false;
        }
    }
    if(!SyncTuneActivation(editor,now)) { editor.SetLocked(true); return; }
    if(ContextEditorHeld() || (continuity_pending_ && pattern_target_.supported && !pattern_target_.Settled())) {
        editor.SetLocked(true); return;
    }
    if(btt_restore_pending_ || btt_restore_hold_ || BttLoading() || btt_mismatch_) {editor.SetLocked(true);preview_.Suspend(true);return;}
    if(btt_working_.Ready() && editor.Ready() && !ModelEdits(editor)) {editor.SetLocked(true);preview_.Suspend(true);return;}
    editor.SetInstrumentCollection(InstrumentCollectionSupported(),InstrumentCollectionKnown(),collection_count_);
    if(SdStatus()==SdAvailability::Unavailable) {editor.SetLocked(true);preview_.Suspend(true);return;}
    if(continuity_pending_) {
        // Freeze the actual editor before its normal disconnected Sync can clear it.
        // This also captures a last edit made immediately before the failed I/O.
        if(!continuity_frozen_ && editor.Ready()) {
            continuity_baseline_=*editor.Baseline(); continuity_draft_=*editor.Draft();
            continuity_frozen_=true;
        }
        editor.SetLocked(true); preview_.Suspend(true);
        const auto* baseline=pattern_assembler_.Snapshot();
        if(baseline) preview_.SetBaseline(*baseline);
        if(tempo_.Available()) preview_.SetWorkingTempo(tempo_.State().tempo);
        const auto* working=preview_.VerifiedWorking();
        if(!preview_.Supported() && baseline) working=&baseline->pattern;
        if(connected_ && baseline && working && continuity_frozen_) {
            if(publication_.TakeConfirmed() && editor.Rebase(*baseline,publication_.FrozenTempo())) {
                if(tempo_.Supported()) tempo_.Refresh();
                preview_.SetBaseline(*baseline); preview_.Published(baseline->pattern);
                continuity_pending_=continuity_ready_=false;
                Log("Explicit reconnect recovery published and verified; no SD save or START");
            } else {
                const bool baseline_matches=BroTracker::SamePattern(continuity_baseline_.pattern,baseline->pattern) &&
                    continuity_baseline_.tempo_hundredths==baseline->tempo_hundredths;
                const bool tempo_matches=continuity_tempo_==(tempo_.Available()?tempo_.State().tempo:baseline->tempo_hundredths);
                const bool same=baseline_matches && BroTracker::SamePattern(continuity_draft_,*working) && tempo_matches;
                if(same && !preview_.TransferBusy() && !publication_.Blocking()) {
                    const auto cursor=editor.Cursor();
                    continuity_pending_=continuity_auto_=false;editor.ResetContext();editor.Sync(PlaybackView(now));
                    (void)editor.RecoverDraft(*working);editor.RestoreCursor(cursor);preview_.ConfirmMatchingWorking();
                    file_status_[0]=0;
                    Log("Reconnect working state verified; retained host edits available; no Publish or START; disk persistence not inferred");
                } else if(!continuity_ready_ && !publication_.Blocking()) {
                    // A reset revision namespace on the same contextual boot can
                    // also follow an unconfirmed attempt. Require a verified reboot.
                    const bool fresh_contextual_boot=continuity_contextual_ && pattern_target_.Settled() &&
                        preview_.Contextual() && device_facts_valid_ &&
                        BroTracker::CompareDeviceBoot(continuity_device_,device_facts_)==BroTracker::BootComparison::NewBoot;
                    const bool recovery_owner=(!continuity_contextual_ && !pattern_target_.supported) || fresh_contextual_boot;
                    if(recovery_owner && baseline_matches && preview_.Supported() && preview_.BootWorkingState() && !Playing() && !Paused() &&
                        !std::strcmp(state_,"IDLE") && (!tempo_.Supported() || tempo_.Synchronized()) &&
                        (tempo_matches || tempo_.Supported()) && preview_.RecoverRetained(continuity_draft_,now)) {
                        continuity_ready_=continuity_auto_=true;
                        if(fresh_contextual_boot) continuity_device_=device_facts_;
                        if(!tempo_matches)(void)tempo_.Request(continuity_tempo_);
                        Log("Reconnect: recovering retained host draft through working preview, published baseline unchanged; no START or draft-file save");
                    } else if(!recovery_owner || !baseline_matches || !preview_.Supported() || !preview_.BootWorkingState()) {
                        continuity_ready_=true;
                        Log("Reconnect continuity not established: ownership or verified state does not permit automatic recovery; host work retained; STOP available");
                    }
                }
            }
        }
        if(continuity_pending_) {
            preview_.Suspend(!continuity_auto_ || Playing() || Paused() || publication_.Blocking());
            return;
        }
        preview_.Suspend(false);
    }
    const bool startup_barrier=startup_selection_enabled_ && !StartupPatternReady();
    if(startup_barrier) {
        // An explicit SD selection establishes a new context. Discard pre-load
        // draft/captured edits once, before they can seed preview recovery.
        // Never repeat this on ordinary reconnect after startup synchronized.
        if(startup_applied_ && !startup_context_cleared_) {editor.ResetContext(file_action_==FileAction::Load);editor_seen_=false;startup_context_cleared_=true;}
        editor.SetLocked(true);
        preview_.Suspend(true);
        preview_.RetainLocal(false);
    }
    if(editor.Ready()) for(unsigned i=0;i<BroTracker::kSparsePreviewCellCapacity;++i) {
        BroTracker::SparsePreviewCell cell;
        if(editor.TakeCapturedCell(i,cell) && !startup_barrier && preview_session_ && !publish_queued_ && !publication_.Blocking())
            preview_.ObserveCell(cell,now);
    }
    if(editor_seen_ && editor.Ready() && !BroTracker::SamePattern(observed_editor_,*editor.Draft())) {
        const auto& draft=*editor.Draft();
        auto hash=BroTracker::PublicationHeaderHash(draft.active_rows,draft.active_channels);
        for(unsigned r=0;r<draft.active_rows;++r) for(unsigned c=0;c<draft.active_channels;++c) {
            hash=BroTracker::SnapshotHashByte(hash,draft.cells[r][c].note);
            hash=BroTracker::SnapshotHashByte(hash,draft.cells[r][c].instrument);
            hash=BroTracker::SnapshotHashByte(hash,static_cast<std::uint8_t>(draft.note_off_timing[r][c]));
        }
        char detail[96];
        std::snprintf(detail,sizeof(detail),"checksum=%" PRIu32 " row=%u channel=%u",hash,editor.Cursor().row,editor.Cursor().channel);
        Log("local draft changed:",detail);
    }
    // Capture edits before applying an asynchronously completed recovery readback.
    // A transport disconnect may already have cleared capability this frame.
    if(!startup_barrier && preview_session_ && editor_seen_ && editor.Ready() && !publish_queued_ &&
        !publication_.Blocking() && !BroTracker::SamePattern(observed_editor_,*editor.Draft()))
        preview_.Observe(*editor.Draft(),now);
    if(!startup_barrier || (startup_done_ && !startup_failed_)) editor.Sync(PlaybackView(now));
    if(preview_.Supported()) preview_session_=true;
    if(preview_.Supported() && editor.Ready()) {
        preview_.SetBaseline(*editor.Baseline());
        if(tempo_.Available()) preview_.SetWorkingTempo(tempo_.State().tempo);
        if(const auto* recovered=preview_.RecoveredDraft()) {
            if(publish_queued_ || editor.RecoverDraft(*recovered)) preview_.RecoveredInstalled();
        }
        if(!startup_barrier && !preview_.Recovering() && !publish_queued_ && !publication_.Blocking()) preview_.Observe(*editor.Draft(),now);
    }
    if(startup_barrier && startup_done_ && !startup_failed_ && editor.Ready() &&
        (!preview_.Supported() || (preview_.Phase()==BroTracker::HostPreviewPhase::Synchronized && !preview_.RecoveredDraft()))) {
        if(file_action_!=FileAction::Pattern)pattern_source_path_=false;
        if(file_action_==FileAction::Pattern) {
            pattern_load_state_=PatternLoadState::Succeeded;pattern_source_=pattern_load_path_?pattern_pending_path_:file_pattern_.stem;pattern_source_path_=pattern_load_path_;
        } else if(startup_fallback_ && file_action_==FileAction::Test && !startup_pattern_.IsNone()) {
            pattern_source_=startup_pattern_.stem;if(!BroTracker::DevelopmentHasExtension(pattern_source_))pattern_source_+=".btdev";
        } else pattern_source_.clear();
        startup_editor_ready_=true;file_action_=FileAction::None;std::strcpy(file_status_,"Load applied and verified; playback stopped");
        Log("SD startup editor/working-state recovery synchronized");
    }
    if(publication_.TakeConfirmed()) {
        if(tempo_.Supported()) tempo_.Refresh();
        if(const auto* snapshot=pattern_assembler_.Snapshot()) {
            if(editor.Rebase(*snapshot,publication_.FrozenTempo()) && preview_.Supported()) preview_.Published(snapshot->pattern);
        }
    }
    if(publish_queued_ && connected_ && !Playing() && preview_.CanPublish() && pending_==Command::None &&
        !TransportPending() && !pattern_assembler_.Active() && next_fresh_ && next_publication_id_ && tx_offset_==tx_size_) {
        if(publication_.Begin(next_publication_id_,queued_baseline_,queued_publication_,now,tempo_publication_?queued_baseline_.tempo_hundredths:0)) {
            publish_queued_=false; next_publication_id_=0; next_fresh_=false;
            next_refresh_=true; publication_readback_requested_=false;
        }
    }
    if(startup_fallback_enabled_ && !startup_decided_ && boot_status_known_ && connected_ && editor.Ready() &&
        pattern_assembler_.Snapshot() && (!preview_.Supported() || preview_.VerifiedWorking()) && !continuity_pending_) {
        startup_decided_=true;
        if(!boot_session_valid_ && boot_fallback_allowed_) {
            if(!startup_pattern_valid_) {startup_pattern_.Assign("none");startup_pattern_valid_=true;Log("Invalid startup filename; using configured blank-pattern defaults");}
            startup_fallback_=true;
            initial_sync_ready_=true;
            if(RequestFile(FileAction::Test,now)) {
                if(startup_pattern_.IsNone())std::strcpy(load_label_,"new");
                Log("No valid boot session: applying configured startup fallback once; no START");
            } else {startup_failed_=true;Log("Startup fallback unavailable; current device data retained");}
        }
    }
    if(!startup_selection_enabled_ && connected_ && editor.Ready() && (pattern_assembler_.Snapshot() || HasOwnedContext()) &&
        (!preview_.Supported() || preview_.VerifiedWorking())) initial_sync_ready_=true;
    if(StartupPatternReady() && !publish_queued_ && !publication_.Blocking()) preview_.Suspend(exit_requested_ && (exit_phase_==ExitPhase::Stopping || exit_phase_==ExitPhase::Readiness));
    if(editor.Ready()) {
        if(restore_view_pending_ && !host_view_seen_ && !continuity_pending_) {
            editor.RestoreCursor(restored_view_);restore_view_pending_=false;
        }
        host_view_=editor.Cursor();host_view_seen_=true;
    }
    editor.SetLocked(UserActionsBlocked() || exit_requested_ || file_action_==FileAction::Save || file_action_==FileAction::Session || file_action_==FileAction::PatternSave || !StartupPatternReady() || PublicationBusy());
    if(connected_ && editor.Ready() && !editor.Locked() && !editor_ready_logged_){
        editor_ready_logged_=true;
        BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Basic,"USB startup","editor ready host_ms=%u",now);
    }
    publication_.RefreshAvailability(PublicationUnavailable(editor));
    if(std::strcmp(logged_preview_status_,preview_.Status())) {
        std::snprintf(logged_preview_status_,sizeof(logged_preview_status_),"%s",preview_.Status());
        Log("preview status:",logged_preview_status_);
    }
    if(std::strcmp(logged_publication_status_,publication_.Status())) {
        std::snprintf(logged_publication_status_,sizeof(logged_publication_status_),"%s",publication_.Status());
        Log("publication status:",logged_publication_status_);
    }
    if(std::strcmp(logged_gain_status_,gains_.Status())) {
        std::snprintf(logged_gain_status_,sizeof(logged_gain_status_),"%s",gains_.Status());
        Log("gain status:",logged_gain_status_);
    }
    if(editor.Ready() && StartupPatternReady()) preview_.RetainLocal(editor.Dirty());
    editor_seen_=editor.Ready();
    if(editor_seen_) {
        observed_editor_=*editor.Draft();
        if(connected_ && tempo_.Available()) continuity_tempo_=tempo_.State().tempo;
        else if(!continuity_tempo_) continuity_tempo_=editor.Baseline()->tempo_hundredths;
    }
}

const char* BringUpSerial::PublicationUnavailable(const LocalPatternEditor& editor) const {
    if(const auto* target=pattern_target_.State(); target && target->protected_preview)
        return "Contextual Pattern active; legacy publication unavailable";
    if(btt_mismatch_ || BttLoading())return "BTT device/host mismatch or LOAD active; prior draft publication blocked";
    if(!StartupPatternReady()) return snapshot_failed_ ?
        "Device/session readback unconfirmed; available host work retained" : "Wait for device/session synchronization";
    if(!connected_) return "Connect Teensy to publish";
    if(!publication_supported_) return "Firmware does not support publication";
    if(tempo_.Supported() && !tempo_publication_) return "Tempo-aware publication unsupported";
    if(PublicationBusy()) return "Publication already in progress";
    if(Playing()) return "Pause or stop playback to publish";
    if(Paused() && !paused_publication_supported_) return "Stop playback: paused publication unsupported";
    if(!Paused() && std::strcmp(state_,"IDLE")) return "Playback state unavailable for publication";
    if(TransportPending() || pending_!=Command::None) return "Wait for transport reply";
    if(pattern_assembler_.Active() || !snapshot_requested_) return "Wait for device pattern";
    if(!editor.Baseline() || editor.Baseline()->version!=2 || snapshot_version_!=2) return "Timing-aware device pattern required";
    if(tempo_publication_ && !tempo_.Synchronized()) return "Wait for authoritative tempo";
    if(!editor.Dirty() && (!tempo_publication_ || tempo_.State().tempo==tempo_.State().published)) return "No changes to publish";
    if(!next_fresh_) return "Wait for publication identity refresh";
    if(!next_publication_id_) return "Publication identities exhausted";
    if(tx_offset_!=tx_size_) return "Wait for serial transmission";
    return nullptr;
}

bool BringUpSerial::RestoreReconnectDraft(LocalPatternEditor& editor, std::uint32_t now)
{
        BroTracker::DevTraceRequest trace(log_,"RestoreReconnectDraft");
        const bool trace_result=[&]() -> bool {
    // Internal local-baseline helper; no user-facing shortcut calls this.
    if(!ReconnectRecoveryActionsAvailable() || !editor.Ready() || PublicationBusy()) return false;
    editor.SetLocked(false);
    const bool restored=editor.Apply(EditorAction::Restore);
    editor.SetLocked(true);
    if(!restored) return false;
    continuity_draft_=*editor.Draft();
    continuity_tempo_=continuity_baseline_.tempo_hundredths;
    publication_=BroTracker::HostPatternPublication{};
    Log("Retained local baseline restored internally; device unchanged; explicit recovery remains separate");
    diagnostic_now_=now; return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RestoreReconnectDraft",trace.Id());
        return trace_result;
    }

bool BringUpSerial::Publish(LocalPatternEditor& editor, std::uint32_t now)
{
        BroTracker::DevTraceRequest trace(log_,"Publish");
        const bool trace_result=[&]() -> bool {
    if(const auto* state=pattern_target_.State(); state && state->protected_preview) return false;
    if(btt_mismatch_ || BttLoading())return false;
    if(SdStatus()==SdAvailability::Unavailable)return false;
    // Explicit recovery may resolve an uncertain outcome with GET, never resend publication.
    if(publication_.Phase()==BroTracker::HostPublicationPhase::Uncertain) {
        if(!PublicationReadbackRetryAvailable()) return false;
        publication_readback_requested_=false; snapshot_requested_=false; return true;
    }
    if(UserActionsBlocked() && !ReconnectRecoveryActionsAvailable())return false;
    if(continuity_pending_) {
        // Explicit recovery is RAM publication, not an automatic recovery or SD save.
        // Freeze the retained candidate directly: preview dimensions may differ
        // from the reboot fixture, so preview-before-publication is inappropriate.
        const auto* baseline=pattern_assembler_.Snapshot();
        if(!continuity_ready_ || !connected_ || !baseline || (preview_.Supported() && !preview_.VerifiedWorking()) ||
            !publication_supported_ || PublicationBusy() || Playing() || TransportPending() ||
            pending_!=Command::None || !next_fresh_ || !next_publication_id_ ||
            tx_offset_!=tx_size_ || pattern_assembler_.Active() ||
            (Paused() && !paused_publication_supported_) ||
            (tempo_.Supported() && (!tempo_publication_ || !tempo_.Synchronized()))) return false;
        // A fresh NEXT discovery supplies a non-reused ID. This explicit
        // choice replaces the old transaction coordinator, never replays it.
        publication_=BroTracker::HostPatternPublication{};
        if(!publication_.Begin(next_publication_id_,*baseline,continuity_draft_,now,
                tempo_publication_?continuity_tempo_:0)) return false;
        next_publication_id_=0;next_fresh_=false;next_refresh_=true;publication_readback_requested_=false;
        Log("Explicit reconnect recovery requested: retained draft publication to RAM; no SD save or START");
        return true;
    }

    if(tempo_.Supported() && !tempo_publication_) {publication_.Unavailable("Tempo-aware publication unsupported");return false;}
    if(tempo_publication_ && !tempo_.Synchronized()) return false;
    if(preview_.Supported() && editor.Ready() && editor.Dirty() && connected_ && publication_supported_ &&
        !Playing() && (Stopped() || !std::strcmp(state_,"IDLE") || (Paused() && paused_publication_supported_)) &&
        !PublicationBusy() && !TransportPending() && editor.Baseline()->version==2 && next_fresh_ && next_publication_id_) {
        queued_baseline_=*editor.Baseline(); if(tempo_publication_) queued_baseline_.tempo_hundredths=tempo_.State().tempo; queued_publication_=*editor.Draft(); publish_queued_=true;
        preview_.Observe(queued_publication_,now); preview_.Suspend(true); editor.SetLocked(true); next_refresh_=true;
        return true;
    }
    if(const auto* reason=PublicationUnavailable(editor)) { publication_.Unavailable(reason); return false; }
    const auto* baseline=editor.Baseline();
    if(!publication_.Begin(next_publication_id_,*baseline,*editor.Draft(),now,tempo_publication_?tempo_.State().tempo:0)) return false;
    next_publication_id_=0; next_fresh_=false; next_discovery_expected_=false;
    next_refresh_=true; publication_readback_requested_=false;
    editor.SetLocked(true); Log("publication frozen; explicit request"); return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("Publish",trace.Id());
        return trace_result;
    }

bool BringUpSerial::Start()
{
        BroTracker::DevTraceRequest trace(log_,"Start");
        const bool trace_result=[&]() -> bool {
    if(UserActionsBlocked())return false;
    if(file_action_!=FileAction::None || !StartupPatternReady() || continuity_pending_) return false;
    if (!connected_ || TransportPending() || PublicationBusy()) return false;
    if(!AudioTransportReady()) return false;
    if(!MidiDelayReady())return false;
    start_queued_ = true;
    ClearPosition();
    start_cancelled_ = start_unconfirmed_ = false;
    stopped_ = false;
    Log("START requested");
    return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("Start",trace.Id());
        return trace_result;
    }

void BringUpSerial::PrepareStop() {
    tempo_.StopRequested();
    publication_.StopRequested();
    pattern_target_.StopRequested();
    pattern_target_.Refresh();
    if(tx_publication_ && tx_offset_==0 && !tx_write_attempted_ && publication_.Phase()==BroTracker::HostPublicationPhase::Rejected) {
        tx_size_=0; tx_publication_=false; // Whole unattempted line may be dropped, never a partial line.
    }
    ClearPosition();
    stopped_ = false;
    Log("STOP requested");
}

bool BringUpSerial::Stop()
{
        BroTracker::DevTraceRequest trace(log_,"Stop");
        const bool trace_result=[&]() -> bool {
    if (bulk_->UsesBinaryUsb()) return RequestBinaryStop(bulk_->BinaryLink(), diagnostic_now_);
    if(!StopAvailable() || binary_stop_.request)return false;
    PrepareStop();
    if(bulk_->Framed()){priority_stop_pending_=true;priority_stop_queued_=false;priority_stop_at_=diagnostic_now_;}
    else stop_queued_ = true;
    return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("Stop",trace.Id());
        return trace_result;
    }

bool BringUpSerial::RequestBinaryStop(BroTracker::BinaryBtt::Link& link, std::uint32_t now) {
    if (!StopAvailable() || priority_stop_pending_ || stop_queued_ || pending_ == Command::Stop) return false;
    const auto complete = [](void* context, BroTracker::BinaryUsb::ConnectionSessionId epoch,
                             BroTracker::BinaryUsb::RequestId request, BroTracker::BinaryUsb::Result result) noexcept {
        auto& self = *static_cast<BringUpSerial*>(context);
        self.BinaryStopCompleted({epoch,request},result,self.diagnostic_now_);
    };
    if (!link.Stop(&binary_stop_,complete,this)) return false;
    if (bulk_->UsesBinaryUsb()) {
        binary_checkpoint_state_current_ = false;
        start_queued_ = false;
        transport_queued_ = Command::None;
        binary_transport_superseded_ = binary_transport_request_ != 0;
        const auto staged = bulk_->BinaryPacket().frame.request;
        bulk_->BinaryPacket().frame = {};
        RetireUnsubmittedBinary(staged);
    }
    PrepareStop();
    priority_stop_pending_ = priority_stop_queued_ = true;
    priority_stop_at_ = now;
    return true;
}

void BringUpSerial::RetireUnsubmittedBinary(BroTracker::BinaryUsb::RequestId staged, bool refused) {
    if (!staged) return;
    wall_clock_.CancelUnsentBinaryRequest(bulk_->BinaryHost(), staged);
    binary_waveform_.CancelUnsent(bulk_->BinaryHost(), staged);
    if (staged && staged == binary_audition_start_) {
        bulk_->BinaryHost().FinishInstrument(staged);
        binary_audition_start_ = 0;
        audition_waiting_ = false;
    }
    if (staged && staged == binary_audition_cancel_) {
        bulk_->BinaryHost().FinishInstrument(staged);
        binary_audition_cancel_ = 0;
        audition_cancel_id_ = binary_audition_target_;
    }
    if (binary_instrument_request_ && staged == binary_instrument_request_) {
        bulk_->BinaryHost().FinishInstrument(staged);
        binary_instrument_request_ = 0;
        if (binary_instrument_operation_ == BroTracker::BinaryInstrument::Operation::Collection)
            collection_request_ = true;
        else identity_request_ = true;
    }
    if (staged && staged == binary_visit_request_) {
        using Operation = BroTracker::BinaryInstrument::Operation;
        bulk_->BinaryHost().FinishInstrument(staged);
        binary_visit_request_ = 0;
        if (binary_visit_operation_ == Operation::Identity || binary_visit_operation_ == Operation::VisitBegin)
            visit_begin_queued_ = true;
        else if (binary_visit_operation_ == Operation::VisitKeep) {
            visit_end_queued_ = true;
            visit_keep_uncertain_ = false;
        } else define_queued_ = true;
    }
    if (binary_browse_request_ && staged == binary_browse_request_) {
        bulk_->BinaryHost().FinishStorage(staged);
        binary_browse_request_ = 0;
        binary_browse_ = {};
        binary_list_ = {};
        list_pending_ = false;
        list_queued_ = true;
    }
    if (binary_checkpoint_request_ && staged == binary_checkpoint_request_) {
        bulk_->BinaryHost().FinishStorage(binary_checkpoint_request_);
        binary_checkpoint_request_ = 0;
    }
    if (staged && staged == visit_verify_request_) {
        bulk_->BinaryHost().FinishPattern(staged);
        visit_verify_request_ = 0;
    }
    if (staged && staged == binary_import_request_) {
        bulk_->BinaryHost().FinishStorage(staged);
        binary_import_request_=0;
        binary_import_reader_.Disconnect();
    }
    if(staged && staged==binary_cancel_request_) {
        bulk_->BinaryHost().FinishStorage(staged);
        binary_cancel_request_=0;
        binary_cancel_sent_=false;
    }
    if (staged && staged == binary_midi_delay_request_) {
        bulk_->BinaryHost().FinishPattern(staged);
        binary_midi_delay_request_ = 0;
    }
    if(staged && staged==binary_diagnostics_request_) {
        bulk_->BinaryHost().FinishPattern(staged);
        binary_diagnostics_request_=0;
        binary_diagnostics_sent_=false;
    }
    if (binary_named_request_ && staged == binary_named_request_) {
        bulk_->BinaryHost().FinishStorage(staged);
        binary_named_request_ = 0;
        if (!binary_named_inspection_) btt_save_phase_ = BttSavePhase::ContextRequest;
    }
    if (staged && staged == binary_publication_request_) {
        bulk_->BinaryHost().FinishPattern(staged);
        binary_publication_request_ = 0;
        if (refused && binary_publication_kind_ == BroTracker::BinaryPattern::Kind::Publication)
            publication_.BinaryRejected(false);
        else publication_.StopRequested();
        if (binary_publication_kind_ == BroTracker::BinaryPattern::Kind::Target) {
            auto feedback = pattern_target_.Request();
            feedback.phase = BroTracker::TargetPhase::Busy;
            pattern_target_.AcceptFeedback(feedback);
        } else if (binary_publication_kind_ == BroTracker::BinaryPattern::Kind::Preview ||
            binary_publication_kind_ == BroTracker::BinaryPattern::Kind::Sparse)
            preview_.BinaryRejected(!refused);
        binary_publication_open_ = binary_publication_commit_ = false;
    }
    if (staged && staged == binary_target_query_) {
        bulk_->BinaryHost().FinishPattern(staged);
        binary_target_query_ = 0;
        pattern_target_.AcceptFeedback({BroTracker::TargetPhase::Unknown, binary_target_queried_});
    }
    if (binary_btt_restore_request_ && staged == binary_btt_restore_request_) {
        bulk_->BinaryHost().FinishPattern(binary_btt_restore_request_);
        binary_btt_restore_request_ = 0;
        btt_status_pending_ = false;
        if (btt_load_ == BttLoad::RecoveryApply || btt_load_ == BttLoad::Device)
            FailBttLoad("Tune replacement cancelled before device submission", true);
    }
    if (binary_startup_request_ && staged == binary_startup_request_) {
        bulk_->BinaryHost().FinishPattern(binary_startup_request_);
        binary_startup_request_ = 0;
        binary_pattern_reader_.Cancel();
        if (binary_startup_ == BinaryStartup::PatternRead) binary_startup_ = BinaryStartup::PatternState;
        if (binary_startup_ == BinaryStartup::RuntimePattern)
            RejectBinaryRuntimePattern("Pattern request cancelled before device submission");
    }
}

void BringUpSerial::BinaryStopCompleted(BroTracker::BinaryBtt::Link::StopToken token,
                                        BroTracker::BinaryUsb::Result result, std::uint32_t now) {
    if (!binary_stop_.request || binary_stop_.epoch != token.epoch || binary_stop_.request != token.request)
        return;
    if (result != BroTracker::BinaryUsb::Result::Completed) {
        Log("Binary STOP outcome unconfirmed");
        return; // Hold the pending transport gate until the existing deadline reconnects.
    }
    BroTracker::HostLogf(log_, BroTracker::HostLogLevel::Basic, "Binary STOP",
        "request=%u host_request_to_audio_confirmed_reply_ms=%u", unsigned(token.request),
        unsigned(now - priority_stop_at_));
    binary_stop_ = {};
    if (binary_transport_superseded_) {
        bulk_->BinaryHost().FinishPattern(binary_transport_request_);
        binary_transport_request_ = 0;
        binary_transport_superseded_ = false;
        pending_ = Command::None;
    }
    AcknowledgeStop(now);
}

void BringUpSerial::AcknowledgeStop(std::uint32_t now) {
    const bool acknowledged = priority_stop_pending_ || pending_ == Command::Stop;
    if (acknowledged && !exit_requested_ && btt_working_.Ready()) {
        checkpoint_on_stop_ = true;
        host_checkpoint_failed_ = false;
    }
    if (priority_stop_pending_) {
        priority_stop_pending_ = priority_stop_queued_ = false;
        Log("Priority STOP acknowledged");
    }
    if (pending_ == Command::Stop) pending_ = Command::None;
    if (acknowledged) stopped_ = true;
    channel_meters_.Clear();
    midi_delay_.StopAcknowledged(now);
    ClearPosition();
    std::strcpy(state_, "IDLE");
    Observe("STOP",now);
}

void BringUpSerial::ApplyBootSessionResult(BroTracker::PatternFileResult result) {
    if(boot_status_known_) return;
    using Result=BroTracker::PatternFileResult;
    boot_status_known_=true;
    boot_session_valid_=result==Result::Ok || result==Result::BackupRetained;
    boot_fallback_allowed_=result==Result::Missing || result==Result::Invalid || result==Result::Unsupported;
}

void BringUpSerial::ApplyRestoredView(BroTracker::SessionView view) {
    if(!connected_ || (host_view_seen_ && !saved_recovery_) || view.row>=64 ||
       view.channel>=8 || view.field>=2 || view.header>=2)return;
    restored_view_={view.row,view.channel,static_cast<EditField>(view.field),view.header!=0};
    restore_view_pending_=true;
}

bool BringUpSerial::TransportPending() const
{ return priority_stop_pending_ || start_queued_ || stop_queued_ || transport_queued_ != Command::None ||
    pending_ == Command::Start || pending_ == Command::Stop ||
    pending_ == Command::Pause || pending_ == Command::Continue; }
bool BringUpSerial::Paused() const { return connected_ && !std::strcmp(state_, "PAUSED"); }
bool BringUpSerial::Playing() const { return connected_ && !std::strcmp(state_, "PLAYING"); }
bool BringUpSerial::QueueTransport(Command command) {
        BroTracker::DevTraceRequest trace(log_,"QueueTransport");
        trace.Detail("command=%u",unsigned(command));
        const bool trace_result=[&]() -> bool {
    const auto* context=pattern_target_.State();
    const bool contextual_transport=context && (context->protected_preview || explicit_context_edit_) && !exit_requested_ &&
        !FilePending() && !BttLoading() && !BttSaveInProgress();
    if(UserActionsBlocked() && !contextual_transport)return false;
    if (!connected_ || !transport_supported_ || TransportPending() || PublicationBusy()) return false;
    if ((command == Command::Pause && !Playing()) || (command == Command::Continue && !Paused())) return false;
    if(command==Command::Continue && !contextual_transport && (continuity_pending_ || file_action_!=FileAction::None || !StartupPatternReady())) return false;
    if(command==Command::Continue && !AudioTransportReady()) return false;
    if(command==Command::Continue && !MidiDelayReady())return false;
    transport_queued_ = command; stopped_ = false; return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("QueueTransport",trace.Id());
        return trace_result;
    }
bool BringUpSerial::Pause() { return QueueTransport(Command::Pause); }
bool BringUpSerial::Continue() { return QueueTransport(Command::Continue); }

bool BringUpSerial::Finished() const
{
    return connected_ && !TransportPending() &&
        (std::strcmp(state_, "DONE") == 0 || std::strcmp(state_, "IDLE") == 0 ||
         std::strcmp(state_, "ERROR") == 0);
}

const char* BringUpSerial::AudioReadinessStatus() const
{
    if(AudioTransportReady()) return "Audio selection confirmed or not required";
    if(audio_failed_)std::snprintf(audio_status_,sizeof(audio_status_),
        "Audio selection failed: requested=%s active=%s; %s",
        BroTracker::AudioOutputName(audio_preference_),audio_active_,audio_failure_reason_);
    else std::snprintf(audio_status_,sizeof(audio_status_),
        "Audio selection waiting: requested=%s; awaiting Teensy acknowledgment",
        BroTracker::AudioOutputName(audio_preference_));
    return audio_status_;
}

BroTracker::TuneTitleState BringUpSerial::TuneTitleStatus() const
{
    using State=BroTracker::TuneTitleState;
    if(!connected_ || btt_working_.Ready())return State::Normal;
    const bool applying_checkpoint=saved_recovery_ && BttLoading() &&
        btt_load_!=BttLoad::RecoveryInfo && btt_load_!=BttLoad::RecoveryConfirm;
    const bool protected_context=ProtectedTuneUnavailable();
    const bool discovering=btt_restore_pending_ &&
        (!protected_context || (restart_cap_ && !btt_restore_survived_));
    if(discovering || btt_restoring_ || applying_checkpoint)return State::Loading;
    if(protected_context || btt_restore_hold_)return State::Unavailable;
    return State::Normal;
}

const char* BringUpSerial::Status() const
{
    if (!connected_)
    {
        if (transport_->AccessDenied()) return "Teensy serial access denied - see log";
        if (start_cancelled_) return "Waiting - START cancelled (not sent)";
        if (start_unconfirmed_) return "Waiting - START result unknown";
        return "Waiting for Teensy USB";
    }
    const auto tune_status=TuneTitleStatus();
    if(tune_status==BroTracker::TuneTitleState::Loading)return "Loading...";
    if(tune_status==BroTracker::TuneTitleState::Unavailable)return "Live Tune context unavailable; see recovery status and log.";
    if(!AudioTransportReady()) return AudioReadinessStatus();
    if(!MidiDelayReady())return MidiDelayStatus();
    if(startup_failed_) return "SD startup pattern failed/uncertain - see log; no automatic retry";
    if(!StartupPatternReady()) return "Loading SD development pattern (playback stopped)";
    if (stop_queued_ || pending_ == Command::Stop) return "Connected - stopping";
    if (start_queued_ || pending_ == Command::Start) return "Connected - starting";
    if (transport_queued_ == Command::Pause || pending_ == Command::Pause) return "Connected - pausing";
    if (transport_queued_ == Command::Continue || pending_ == Command::Continue) return "Connected - continuing";
    if (Paused()) return "Connected - PAUSED";
    if (std::strcmp(state_, "PLAYING") == 0) return "Connected - playing";
    if (std::strcmp(state_, "DONE") == 0) return "Connected - completed";
    if (std::strcmp(state_, "ERROR") == 0) return "Connected - playback ERROR";
    return midi_supported_ ? "Connected - idle" : "Connected - idle (MIDI unsupported)";
}

#ifndef BROTRACKER_BTX_BINARY_ONLY
void BringUpSerial::Send(Command command, std::uint32_t now)
{
    if(command==Command::File && file_action_==FileAction::Session && direct_cap_ && btt_working_.Ready()) {
        (void)StartDirectCheckpoint(now);return; // Preserve the established queued READY/synchronization path.
    }
    const char* verb = command == Command::Hello ? "HELLO" :
                       command == Command::Status ? "STATUS" :
                       command == Command::Start ? "START" :
                       command == Command::Pause ? "PAUSE" : command == Command::Continue ? "CONTINUE" : command == Command::Audio ? "AUDIO" : command == Command::Storage ? "SD LOAD" : command==Command::File ? "SD SAVE" : command==Command::StorageReady ? "SD READY" : "STOP";
    tx_size_ = std::snprintf(tx_, sizeof(tx_), "BTTEST1 %s\n", verb);
    if(command==Command::Audio) {
        audio_request_v2_=audio_swap_supported_ || swap_channels_preference_;
        if(audio_request_v2_)
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTAUDIO1 SET 2 %s %u\n",
                BroTracker::AudioOutputName(audio_preference_),unsigned(swap_channels_preference_));
        else
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTAUDIO1 SET 1 %s\n",BroTracker::AudioOutputName(audio_preference_));
        audio_sent_=true;
    }
    if(command==Command::StorageReady) {
        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSTORE1 READY 1\n");if(file_action_!=FileAction::Session)startup_ready_sent_=true;
    }
    if(command==Command::List) {
        if(list_browser_){char path[BroTracker::kPathProtocolCapacity];if(wav_list_version_>=4)BroTracker::EncodePathToken(wav_request_path_.c_str(),path,sizeof(path));else std::strcpy(path,wav_request_path_.c_str());
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSTORE1 WAVOPEN %u %" PRIu32 " %" PRIu32 " %u %s\n",wav_list_version_,list_id_,list_offset_,unsigned(wav_fallback_),path);}
        else tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSTORE1 %s %u %" PRIu32 " %" PRIu32 "\n",list_wav_?"WAVLIST":"LIST",list_version_,list_id_,list_offset_);
        list_queued_=false;list_pending_=true;
    }
    if(command==Command::Storage) {
        if(file_action_==FileAction::Pattern && pattern_load_path_) {
            char token[512];BroTracker::EncodePathToken(pattern_pending_path_.c_str(),token,sizeof(token));
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSTORE1 LOAD 2 %lu %s\n",(unsigned long)pattern_request_,token);
        }else if(startup_fallback_ && file_action_==FileAction::Test && startup_pattern_.IsNone())
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSTORE1 NEW 1 32\n");
        else tx_size_=std::snprintf(tx_,sizeof(tx_),file_action_==FileAction::Load?"BTSTORE1 DRAFTLOAD 1\n":"BTSTORE1 LOAD 1 %s\n",BroTracker::DevelopmentPatternName(file_action_==FileAction::Pattern?file_pattern_:startup_pattern_));
        startup_attempted_=true;
    }
    if(command==Command::File) {
        if(exit_requested_ && exit_phase_==ExitPhase::Synchronizing){exit_phase_=ExitPhase::Saving;exit_status_="SAVE sent; waiting for acknowledgement...";}
        if(file_action_==FileAction::PatternSave && pattern_save_path_) {
            char token[512];BroTracker::EncodePathToken(pattern_save_destination_.c_str(),token,sizeof(token));
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSTORE1 PATTERNSAVE 2 %lu %s\n",(unsigned long)pattern_request_,token);
        }else if(file_action_==FileAction::PatternSave)tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSTORE1 PATTERNSAVE 1 %s\n",pattern_save_destination_.c_str());
        else if(file_action_==FileAction::Session && snapshot_metadata_supported_)
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSTORE1 SAVE 2 %u %u %u %u\n",save_view_.row,save_view_.channel,unsigned(save_view_.field),unsigned(save_view_.header));
        else tx_size_=std::snprintf(tx_,sizeof(tx_),file_action_==FileAction::Save?"BTSTORE1 DRAFTSAVE 1\n":"BTSTORE1 SAVE 1\n");
    }
    tx_offset_ = 0; tx_publication_=false;
    if(command==Command::Hello || command==Command::Status) {
        next_discovery_expected_=true; next_refresh_=false; preview_.DiscoveryRequested();
    }
    pending_ = command;
    if (command == Command::Start) start_write_attempted_ = false;
    sent_at_ = now;
    Log("queued for TX:", verb);
}

#endif

void BringUpSerial::ClearPosition()
{
    position_tick_floor_=0;
    position_needs_activation_=false;
    position_received_ = false;
    live_.fresh = false;
    live_.position.running = live_.position.valid = live_.position.paused = false;
    live_.position.tick = live_.position.row = live_.position.loop = 0;
}

std::optional<LivePlaybackView> BringUpSerial::PlaybackView(std::uint32_t now) const
{
    if(continuity_pending_ && continuity_frozen_) {
        LivePlaybackView retained;
        retained.device_pattern=continuity_baseline_;
        retained.telemetry_available=true;
        retained.position.rows=continuity_draft_.active_rows;
        retained.position.channels=continuity_draft_.active_channels;
        retained.tempo_hundredths=continuity_tempo_;
        return retained; // No live highlight or implied device playback continuity.
    }
    if (!connected_) return std::nullopt;
    auto view = live_;
    view.device_playing = Playing();
    view.channel_meter_levels=channel_meters_.Levels(now);
    if(now-performance_at_>=kCallbackPerformanceStaleMs) view.callback_performance.reset();
    const auto* active=pattern_target_.State();
    if(tune_activation_.protected_preview || (active && active->protected_preview)) {
        if(HasOwnedContext()) {
            if(const auto* snapshot=preview_.WorkingReadback()) view.device_pattern=*snapshot;
        }
    } else if (const auto* snapshot = pattern_assembler_.Snapshot()) view.device_pattern = *snapshot;
    view.preview_supported=preview_.Supported();
    if(tempo_.Supported() && tempo_.Phase()!=BroTracker::HostTempoPhase::Unavailable) {
        view.tempo_hundredths=tempo_.State().tempo; view.desired_tempo=tempo_.Desired();
        view.tempo_pending=!tempo_.Synchronized();
    }
    if(mute_.Known()) view.mute_mask=mute_.Mask();
    view.mute_status=mute_.Status();
    view.gains_supported=gains_.Supported();
    view.gain_status=gains_.Status();
    if(const auto* applied=gains_.Authoritative()) view.channel_gains=*applied;
    if(const auto* desired=gains_.Desired()) view.desired_gains=*desired;
    view.pattern_loading = pattern_assembler_.Active();
    view.pattern_failed = snapshot_failed_;
    view.fresh = position_received_ && now - position_at_ < kLivePositionStaleMs;
    if (!view.fresh)
    {
        view.position.valid = false;
        view.position.tick = view.position.row = view.position.loop = 0;
    }
    if(view.device_playing && view.position.valid && view.position.running && !view.position.paused &&
       btt_working_.Ready() && !btt_mismatch_ && TuneEditorOwnsActivation() && active &&
       (!active->protected_preview || active->pattern==tune_activation_.pattern))
        view.playing_tune_pattern=tune_activation_.pattern;
    return view;
}

#ifndef BROTRACKER_BTX_BINARY_ONLY
void BringUpSerial::OnLine(std::uint32_t now)
{
    if(BroTracker::HostDebugLogging())Log("RX:",line_);
    if(!std::strncmp(line_,"BTMETER1 ",9)) {
        if(connected_)(void)channel_meters_.Response(line_,used_,now);
        return;
    }
    if(BttLine(now))return;
    if(btt_cap_ && pending_==Command::File && file_action_==FileAction::Session && !std::strcmp(line_,"BTBTT1 ERROR retained-tune-or-load-busy") && now-file_requested_at_<14000){
        pending_=Command::None;session_retry_at_=now+100;std::strcpy(file_status_,"Session checkpoint Busy; waiting for selected cleanup");return;
    }
    if(!std::strcmp(line_,"BTBTT1 EXPORTCAP 1 64")){export_supported_=true;return;}
    if(export_receiver_.Response({line_,used_},now)){Log("BTT export:",export_receiver_.Status().c_str());return;}
    if(!std::strncmp(line_,"BTCLOCK1 ",9)) {
        if(connected_) {
            if(!std::strcmp(line_,BroTracker::kWallClockCapability))wall_clock_.Advertise();
            else if(wall_clock_.Response({line_,used_}) || !std::strncmp(line_,"BTCLOCK1 ERROR ",15))
                Log("Wall clock:",line_);
        }
        return;
    }
    if(!std::strncmp(line_,"BTWAVE1 ",8)) {
        if(connected_ && !std::strcmp(line_,BroTracker::kWaveformCapability))waveform_supported_=true;
        else if(connected_ && waveform_supported_)waveform_.Response({line_,used_});
        return;
    }
    if(!BroTracker::HostDebugLogging())Log("RX:", line_);
    if(!std::strcmp(line_,"BTSTORE1 NEWCAP 1")){if(connected_)new_pattern_supported_=true;return;}
    if(!std::strcmp(line_,"BTSTORE1 PATTERNSAVECAP 1")){if(connected_)pattern_save_supported_=true;return;}
    if(!std::strcmp(line_,"BTSTORE1 PATTERNPATHCAP 1")){pattern_path_cap_=connected_;return;}
    if(!std::strcmp(line_,"BTPATH1 CAP 1 255 8192")){
        if(connected_ && !path_supported_){path_supported_=true;identity_ready_=identity_facts_ready_=false;identity_request_=identity_number_>0 && identity_number_<=99;}
        return;
    }
    if(!std::strcmp(line_,"BTSTORE1 BROWSECAP 1")){file_browser_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 WAVBROWSECAP 2")){wav_browser_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 WAVSTEREOCAP 1")){wav_stereo_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 WAVRATECAP 1")){wav_rates_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 WAVPCM8CAP 1")){wav_pcm8_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 WAVLQCAP 1")){wav_lq_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 WAVCAP 1")){wav_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTSTORE1 LISTCAP 1")){if(connected_)list_supported_=true;return;}
    if(list_pending_ && list_browser_ && !std::strcmp(line_,"BTBTT1 ERROR retained-tune-or-load-busy")) {
        list_pending_=false;pending_=Command::None;wav_error_=BroTracker::WavDirectoryResult::Busy;return;
    }
    if(list_pending_ && list_browser_) {
        char prefix[64];std::snprintf(prefix,sizeof(prefix),"BTSTORE1 WAVDIR %u %" PRIu32 " ",wav_list_version_,list_id_);
        if(!std::strncmp(line_,prefix,std::strlen(prefix))) {
            const auto path=std::string_view(line_+std::strlen(prefix));
            if(!wav_dir_received_ && BroTracker::DecodePathToken(path,wav_staging_.directory,sizeof(wav_staging_.directory),wav_list_version_>=4) && BroTracker::ValidWavDirectory(wav_staging_.directory)){wav_dir_received_=true;return;}
            list_pending_=false;pending_=Command::None;return;
        }
        std::snprintf(prefix,sizeof(prefix),"BTSTORE1 WAVITEM %u %" PRIu32 " ",wav_list_version_,list_id_);
        if(!std::strncmp(line_,prefix,std::strlen(prefix))) {
            const auto* item=line_+std::strlen(prefix);const auto length=std::strlen(item);
            const bool directory=length>=3 && item[0]=='D';
            if(wav_staging_.count<BroTracker::kPatternListPageSize && length>=3 && item[1]==' ' && (directory || item[0]=='F') && BroTracker::WavEntryName(item+2) && (directory || wav_list_version_==9 || BroTracker::WavFilename(item+2))) {
                auto& entry=wav_staging_.entries[wav_staging_.count++];entry.kind=directory?BroTracker::WavEntryKind::Directory:BroTracker::WavEntryKind::File;std::strcpy(entry.name,item+2);return;
            }
            list_pending_=false;pending_=Command::None;return;
        }
        std::uint32_t meta[8]{};
        if(BroTracker::SnapshotFields(line_,used_,"BTSTORE1 WAVMETA ",meta,8) && meta[0]==wav_list_version_ && meta[1]==list_id_) {
            if(meta[2]>=wav_staging_.count || wav_staging_.entries[meta[2]].kind!=BroTracker::WavEntryKind::File || wav_staging_.entries[meta[2]].facts.known || meta[3]>unsigned(BroTracker::WavBufferStatus::ChunkLimit) || meta[4]>65535 || meta[5]>65535 || meta[6]>65535) {list_pending_=false;pending_=Command::None;return;}
            auto& f=wav_staging_.entries[meta[2]].facts;f.known=true;f.status=static_cast<BroTracker::WavBufferStatus>(meta[3]);f.format=meta[4];f.channels=meta[5];f.bits=meta[6];f.sample_rate=meta[7];
            if(f.status==BroTracker::WavBufferStatus::Success && !BroTracker::WavBufferDetail::SupportsIntegerPcm(
                f.format,f.channels,f.bits,f.sample_rate,wav_list_version_>=5,wav_list_version_>=6,wav_list_version_>=7,
                wav_list_version_>=8)){list_pending_=false;pending_=Command::None;}
            return;
        }
        std::uint32_t fields[5]{};
        if(BroTracker::SnapshotFields(line_,used_,"BTSTORE1 WAVINFO ",fields,3) && fields[0]==wav_list_version_ && fields[1]==list_id_) {
            if(!wav_info_received_ && fields[2]<=2){wav_staging_.fallback=fields[2];wav_info_received_=true;return;}
            list_pending_=false;pending_=Command::None;return;
        }
        if(BroTracker::SnapshotFields(line_,used_,"BTSTORE1 WAVEND ",fields,5) && fields[0]==wav_list_version_ && fields[1]==list_id_) {
            list_pending_=false;pending_=Command::None;
            if(!wav_dir_received_ || !wav_info_received_ || fields[3]>1 || fields[2]%32 || (!fields[3] && fields[2]<=list_offset_) || fields[4]>64)return;
            for(unsigned i=0;wav_list_version_!=9 && i<wav_staging_.count;++i)if(wav_staging_.entries[i].kind==BroTracker::WavEntryKind::File && !wav_staging_.entries[i].facts.known)return;
            wav_staging_.next=fields[2];wav_staging_.done=fields[3];wav_staging_.scanned=fields[4];wav_page_=wav_staging_;list_ready_=true;return;
        }
        if(BroTracker::SnapshotFields(line_,used_,"BTSTORE1 WAVERROR ",fields,3) && fields[0]==wav_list_version_ && fields[1]==list_id_) {
            list_pending_=false;pending_=Command::None;if(fields[2]>0 && fields[2]<=5)wav_error_=static_cast<BroTracker::WavDirectoryResult>(fields[2]);return;
        }
    }
    if(list_pending_ && !list_browser_) {
        char prefix[64];std::snprintf(prefix,sizeof(prefix),"BTSTORE1 %s %u %" PRIu32 " ",list_wav_?"WAVFILE":"FILE",list_version_,list_id_);
        if(!std::strncmp(line_,prefix,std::strlen(prefix))) {
            const auto* name=line_+std::strlen(prefix);
            if(list_staging_.count>=BroTracker::kPatternListPageSize || !(list_wav_?BroTracker::CompatibleWavName(name):(BroTracker::CompatiblePatternName(name)||(list_version_==2 && BroTracker::BttFilename(name))))) {
                list_pending_=false;pending_=Command::None;std::strcpy(list_status_,"Invalid pattern list response");return;
            }
            std::strcpy(list_staging_.names[list_staging_.count++],name);return;
        }
        std::uint32_t fields[4]{};
        if(BroTracker::SnapshotFields(line_,used_,list_wav_?"BTSTORE1 WAVEND ":"BTSTORE1 LISTEND ",fields,4) && fields[0]==list_version_ && fields[1]==list_id_) {
            list_pending_=false;pending_=Command::None;
            if(fields[3]>1 || fields[2]%32 || (!fields[3] && fields[2]<=list_offset_)) {std::strcpy(list_status_,"Invalid pattern page cursor");return;}
            list_staging_.next=fields[2];list_staging_.done=fields[3];list_page_=list_staging_;list_ready_=true;
            std::strcpy(list_status_,list_page_.count?"Select a pattern file":"No compatible files on this page");return;
        }
        std::snprintf(prefix,sizeof(prefix),"BTSTORE1 %s %u %" PRIu32 " ",list_wav_?"WAVERROR":"LISTERROR",list_version_,list_id_);
        if(!std::strncmp(line_,prefix,std::strlen(prefix))) {
            list_pending_=false;pending_=Command::None;std::snprintf(list_status_,sizeof(list_status_),"%s list: %.70s",list_wav_?"WAV":"Pattern",line_+std::strlen(prefix));return;
        }
    }
    if(!std::strncmp(line_,"BTSTORE1 FILE ",14) || !std::strncmp(line_,"BTSTORE1 LISTEND ",17) || !std::strncmp(line_,"BTSTORE1 LISTERROR ",19))return;
    if(!std::strcmp(line_,"BTSTORE1 SDCAP 1")) {if(connected_)sd_status_supported_=true;return;}
    if(connected_ && sd_status_supported_) {
        if(!std::strcmp(line_,"BTSTORE1 SD 1 available")) {if(sd_status_==SdAvailability::Unknown)sd_status_=SdAvailability::Available;return;}
        if(!std::strcmp(line_,"BTSTORE1 SD 1 unavailable")) {
            sd_status_=SdAvailability::Unavailable;
            start_queued_=stop_queued_=false;transport_queued_=Command::None;
            preview_.Suspend(true);return;
        }
    }
    char pattern_save_prefix[100];std::snprintf(pattern_save_prefix,sizeof(pattern_save_prefix),"BTSTORE1 RESULT 1 pattern-save-%s ",pattern_save_destination_.c_str());
    if(pattern_save_path_) {char label[40];BroTracker::PatternPathLabel(true,pattern_request_,label,sizeof(label));
        std::snprintf(pattern_save_prefix,sizeof(pattern_save_prefix),"BTSTORE1 RESULT 1 %s ",label);}
    const bool pattern_save_result=!pattern_save_destination_.empty() && !std::strncmp(line_,pattern_save_prefix,std::strlen(pattern_save_prefix));
    const bool draft_result=!std::strncmp(line_,"BTSTORE1 RESULT 1 draft-save ",sizeof("BTSTORE1 RESULT 1 draft-save ")-1);
    const bool session_result=!std::strncmp(line_,"BTSTORE1 RESULT 1 save ",sizeof("BTSTORE1 RESULT 1 save ")-1);
    const bool command_reply=pending_==Command::File &&
        ((pattern_save_result && file_action_==FileAction::PatternSave) || (draft_result && file_action_==FileAction::Save) || (session_result && file_action_==FileAction::Session));
    if(command_reply || (draft_result && draft_deferred_)) {
        const auto* result=line_+(pattern_save_result?std::strlen(pattern_save_prefix):draft_result?sizeof("BTSTORE1 RESULT 1 draft-save ")-1:sizeof("BTSTORE1 RESULT 1 save ")-1);
        std::snprintf(file_status_,sizeof(file_status_),"%s: %.120s",pattern_save_result?"Pattern Save":draft_result?"Tune Save":"Session save",result);
        if(draft_result)draft_deferred_=!std::strncmp(result,"deferred-playing ",17);
        if(draft_result && draft_deferred_)std::strcpy(file_status_,"Tune Save pending in device RAM; will write after Pause/Stop (not yet saved)");
        Log("File result:",file_status_);
        if(command_reply) {
            if(session_result && !std::strncmp(result,"busy ",5) && now-file_requested_at_<14000) {
                pending_=Command::None;session_retry_at_=now+100;
                std::strcpy(file_status_,"Session checkpoint Busy: waiting for selected recovery cleanup");return;
            }
            if(pattern_save_result){pattern_save_succeeded_=!std::strncmp(result,"ok ",3);if(pattern_save_succeeded_){pattern_source_=pattern_save_destination_;pattern_source_path_=pattern_save_path_;}}
            if(session_result) {
                session_save_succeeded_=!std::strncmp(result,"ok ",3);
                session_save_recovery_required_=!std::strcmp(result,"recovery-required 0");
            }
            pending_=Command::None;file_action_=FileAction::None;
            if(exit_requested_ && session_result && exit_phase_==ExitPhase::Saving) {
                if(session_save_succeeded_) {
                    exit_phase_=ExitPhase::Saved;exit_done_=true;exit_status_="Latest edits saved; closing.";
                    BroTracker::HostLog(log_,BroTracker::HostLogLevel::Basic,"Session exit",exit_status_.c_str());
                } else FailExit(std::string("Session SAVE was not confirmed: ")+result);
            }
        }
        return;
    }
    if(!std::strncmp(line_,"BTSTORE1 RESULT 1 session-",25)) {
        constexpr std::string_view boot_prefix="BTSTORE1 RESULT 1 session-boot ";
        if(!boot_status_known_ && !std::strncmp(line_,boot_prefix.data(),boot_prefix.size())) {
            using Result=BroTracker::PatternFileResult;
            const std::string_view payload(line_+boot_prefix.size());
            const auto code=payload.substr(0,payload.find(' '));
            auto result=Result::Io;
            for(const auto candidate:{Result::Ok,Result::BackupRetained,Result::Missing,Result::Invalid,Result::Unsupported})
                if(code==BroTracker::PatternFileResultName(candidate))result=candidate;
            ApplyBootSessionResult(result);
        }
        Log("Session persistence:",line_);
        if(!std::strstr(line_," ok ") && !std::strstr(line_," missing "))
            std::snprintf(file_status_,sizeof(file_status_),"Session recovery/storage: %.115s",line_+18);
        return;
    }
    if(!std::strcmp(line_,"BTINS1 RETAINEDCAP 1")) {retained_edit_cap_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 DEFINECAP 1")) {define_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 RELINKCAP 1")){relink_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 REPLACECAP 1")){replace_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 LIVETYPECAP 1")){live_type_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTWAV1 CAP 1")){audition_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTWAV1 CAP 2")){audition_live_supported_=audition_supported_=connected_;return;}
    {std::uint32_t f[2]{};
        if(BroTracker::SnapshotFields(line_,std::strlen(line_),"BTWAV1 QUEUED ",f,2) && f[0]==1) {
            if(f[1]==audition_id_ && !audition_path_.empty()) {
                audition_waiting_=true; // Legacy firmware sent an optimistic RESULT before QUEUED.
                audition_error_="Audition waiting for SD headroom";
            }
            return;
        }
    }
    {std::uint32_t f[3]{};if(BroTracker::SnapshotFields(line_,std::strlen(line_),"BTWAV1 RESULT ",f,3) && f[0]==1) {
        if(f[1]==audition_id_ && !audition_path_.empty()) {
            audition_waiting_=false;
            audition_error_=f[2]==10?"Audition preparation timed out":f[2]==9?"Sample path storage full":f[2]==8?"Audition stopped for streaming headroom":f[2]==3?"Audition unavailable while device is busy":f[2]?"WAV audition unavailable or preparation failed":std::string{};
        }
        return;
    }}
    if(!std::strcmp(line_,"BTINS1 LIVEEDITCAP 1")){live_edit_supported_=connected_;return;}
    if(!std::strcmp(line_,"BTINS1 TUNINGCAP 1")) {
        if(connected_ && !sample_tuning_supported_) {
            sample_tuning_supported_=true;
            if(identity_number_ && identity_number_<=99 && !identity_tuning_.Valid())identity_request_=true;
        }
        return;
    }
    {
        std::uint32_t f[5]{};
        if(connected_ && BroTracker::SnapshotFields(line_,used_,"BTINS1 TUNING ",f,4) &&
            f[0]==1 && identity_number_ && f[1]==identity_number_-1 && BroTracker::SampleTuning{f[2],f[3]}.Valid()) {
            // TUNING 1 also identifies a peer with EDIT 4 support.
            sample_tuning_supported_=true;
            identity_tuning_={f[2],f[3]};
            return;
        }
        if(define_pending_ && define_edit_ && define_type_==1 && SampleTuningSupported() &&
            BroTracker::SnapshotFields(line_,used_,"BTINS1 APPLIEDTUNING ",f,5) && f[0]==1 &&
            f[1]==define_id_ && f[2]==define_slot_ && BroTracker::SampleTuning{f[3],f[4]}.Valid()) {
            define_applied_tuning_={f[3],f[4]};
            return;
        }
    }
    {std::uint32_t v[2]{};
        if(BroTracker::SnapshotFields(line_,used_,"BTINS1 VISIT BUSY ",v,2) && v[0]==1 && v[1]==visit_id_){
            visit_error_=visit_established_ || visit_ending_?"Instrument visit unresolved; retaining rollback ownership until device acknowledgement":"Instrument visit rejected by device; return to Pattern or retry entry";
            // No definition can be sent before READY. A rejected BEGIN acquired
            // no rollback ownership; an END rejection must retain that ownership.
            if((!visit_scoped_ || ScopedVisitSameBoot()) && !visit_established_ && !visit_ready_ && !visit_ending_){visit_id_=0;visit_begin_queued_=false;}
            return;
        }
        if(BroTracker::SnapshotFields(line_,used_,"BTINS1 VISIT READY ",v,2) && v[0]==1 && v[1] && v[1]==visit_id_){
            if(!visit_scoped_ || ScopedVisitSameBoot()){visit_established_=visit_ready_=true;visit_begin_queued_=false;}return;
        }
        if(BroTracker::SnapshotFields(line_,used_,"BTINS1 VISIT ENDED ",v,2) && v[0]==1 && v[1] && v[1]==visit_id_){
            if(!visit_scoped_ || ScopedVisitSameBoot()){
                if (!ConfirmVisitSampleEdit()) {
                    btt_mismatch_=btt_restore_hold_=true;
                    visit_error_="Keep applied; working Tune verification required";
                }
                visit_id_=0;visit_scoped_=visit_established_=visit_ready_=visit_ending_=visit_end_queued_=false;
            }return;
        }
    }
    {
        std::uint32_t fields[4]{};
        if(define_pending_ && define_edit_ && define_type_==2 && MidiInstrumentChannelSupported() &&
            BroTracker::SnapshotFields(line_,used_,"BTINS1 APPLIEDCHANNEL ",fields,4) &&
            fields[0]==1 && fields[1]==define_id_ && fields[2]==define_slot_ &&
            fields[3]>=1 && fields[3]<=16) {
            define_applied_channel_=fields[3];
            return;
        }
    }
    const bool replace_reply=!std::strncmp(line_,"BTINS1 REPLACED ",15);
    const bool relink_reply=!std::strncmp(line_,"BTINS1 RELINKED ",15);
    if(replace_reply || relink_reply || !std::strncmp(line_,"BTINS1 DEFINED ",14)) {
        unsigned request=0,result=0,count=0;bool parsed=false;
        if(relink_reply || replace_reply) {
            std::uint32_t fields[4]{};
            parsed=BroTracker::SnapshotFields(line_,used_,replace_reply?"BTINS1 REPLACED ":"BTINS1 RELINKED ",fields,4) && fields[0]==1 && fields[1] && (fields[2]<=7 || fields[2]==9) && fields[3]<=99;
            request=fields[1];result=fields[2];count=fields[3];
        } else parsed=BroTracker::ParseInstrumentDefined(line_,used_,request,result,count);
        if(connected_ && define_pending_ && define_relink_==relink_reply && define_replace_==replace_reply && parsed && request==define_id_) {
            if(!result && define_edit_ && define_type_==1 && SampleTuningSupported() &&
                (!define_applied_tuning_.Valid() || (define_tuning_.Valid() && define_tuning_!=define_applied_tuning_))) {
                define_pending_=define_success_=false;define_result_=8;MarkDefinitionUnconfirmed();
                define_error_="Sample tuning acknowledgement missing or mismatched";
                return;
            }
            define_pending_=false;define_cancelled_=result==7;define_result_=result;
            if(cancel_live_id_==request)cancel_live_queued_=false;
            if(!result && count==define_expected_+((relink_reply || replace_reply)?0:1)) {
                if (visit_scoped_ && define_edit_) {
                    visit_sample_edit_ = std::move(prepared_sample_edit_);
                    visit_sample_staged_ = true;
                }
                collection_count_=count;collection_ready_=true;define_success_=true;
                if(visit_id_ && define_edit_)visit_definition_changed_[define_slot_]=!define_restore_;
                if(define_edit_ && define_restore_)define_reconcile_required_=define_source_unconfirmed_=false;
                if(visit_id_ && (define_replace_ || define_relink_) && !define_preserves_source_)
                    visit_source_changed_[define_slot_]=!define_restore_;
                if(define_preserves_source_) {
                    if(identity_number_==define_slot_+1)identity_tuning_=define_applied_tuning_;
                } else {
                    // An acknowledgement can arrive before the next render.
                    waveform_.Select(0,{},false);
                    identity_midi_channel_=0;identity_tuning_={};identity_ready_=identity_facts_ready_=false;
                    identity_request_=identity_number_>0 && identity_number_<=99;
                }
            }
            else {
                if(!result){define_result_=8;MarkDefinitionUnconfirmed();}
                define_success_=false;define_error_=result==9?"Sample path storage full; previous binding retained":result==7?"Instrument preparation cancelled":result==4?"WAV reference unavailable or invalid":result==6?"WAV preparation failed: check format, file readability or source capacity":"Definition commit rejected (code "+std::to_string(result)+")";
            }
        }return;
    }
    if(!std::strcmp(line_,"BTINS1 COLLECTIONCAP 1")) {
        if(connected_ && !collection_supported_) {collection_supported_=true;collection_ready_=false;collection_count_=0;collection_request_=true;}
        return;
    }
    if(!std::strncmp(line_,"BTINS1 COLLECTION STATE ",24)) {
        unsigned count=0;if(connected_ && collection_supported_ && !collection_ready_ &&
            BroTracker::ParseInstrumentCollectionCount(line_,used_,count)) {collection_count_=count;collection_ready_=true;define_reconcile_required_=define_source_unconfirmed_=false;}
        return;
    }
    if(!std::strcmp(line_,"BTINS1 MIDICHANNELCAP 1")) {
        if(connected_ && !midi_instrument_channel_supported_) {
            midi_instrument_channel_supported_=true;identity_request_=identity_number_>0 && identity_number_<=99;
        }
        return;
    }
    if(!std::strncmp(line_,"BTINS1 CHANNEL ",15)) {
        std::uint32_t fields[3]{};
        if(MidiInstrumentChannelSupported() && BroTracker::SnapshotFields(line_,used_,"BTINS1 CHANNEL ",fields,3) &&
            fields[0]==1 && fields[1]<99 && fields[1]+1==identity_number_ && fields[2]>=1 && fields[2]<=16)
            identity_midi_channel_=fields[2];
        return;
    }
    if(!std::strcmp(line_,"BTINS1 CAP 2")) {
        if(connected_ && !identity_extended_) {
            identity_extended_=identity_supported_=true;
            identity_ready_=identity_facts_ready_=false;identity_resource_[0]=0;
            // CAP1 may already have consumed the request with GET1 in an earlier read.
            identity_request_=identity_number_!=0 && identity_number_<=99;
        }return;
    }
    if(!std::strncmp(line_,"BTINS1 STATE 2 ",15) || !std::strncmp(line_,"BTINS1 STATE 3 ",15)) {
        BroTracker::InstrumentFacts facts;
        if(connected_ && identity_extended_ && (!path_supported_ || !std::strncmp(line_,"BTINS1 STATE 3 ",15)) && BroTracker::ParseInstrumentFacts(line_,used_,facts) && facts.id+1==identity_number_) {
            identity_type_=facts.type;identity_availability_=unsigned(facts.availability);
            std::memcpy(identity_resource_,facts.resource,sizeof(identity_resource_));identity_ready_=identity_facts_ready_=true;
        }return;
    }
    if(!std::strcmp(line_,"BTINS1 CAP 1")) {identity_supported_=connected_;return;}
    if(!std::strncmp(line_,"BTINS1 STATE 1 ",15)) {
        unsigned id=0,type=0;
        if(connected_ && !identity_extended_ && BroTracker::ParseInstrumentIdentity(line_,used_,id,type) && id+1==identity_number_) {
            identity_type_=type;identity_ready_=true;
        }return;
    }
    constexpr std::string_view lineage_prefix="BTSESSION1 LINEAGE 1 ";
    const std::string_view line(line_,used_);
    if(line.substr(0,lineage_prefix.size())==lineage_prefix) {
        const auto value=line.substr(lineage_prefix.size());
        if(connected_ && value.size()==2+BroTracker::kSessionLineageSize &&
           (value[0]=='0' || value[0]=='1') && value[1]==' ' &&
           BroTracker::ValidSessionLineage(value.substr(2))) {
            std::memcpy(session_lineage_,value.data()+2,BroTracker::kSessionLineageSize);
            session_lineage_[BroTracker::kSessionLineageSize]=0;
            session_lineage_persisted_=value[0]=='1';
            session_lineage_claim_=false;
            waveform_.SetLineage(session_lineage_persisted_?std::string_view(session_lineage_):std::string_view{});
        } else if(connected_ && value=="0 -") {
            session_lineage_[0]=0;session_lineage_persisted_=false;
            session_lineage_claim_=true;
            waveform_.SetLineage({});
        }
        return;
    }
    if(!std::strcmp(line_,"BTSESSION1 CAP 1")) {snapshot_metadata_supported_=connected_;return;}
    if(!std::strncmp(line_,"BTSESSION1 VIEW 1 ",17)) {
        unsigned r=0,c=0,f=0,h=0;int n=0;
        if(std::sscanf(line_,"BTSESSION1 VIEW 1 %u %u %u %u%n",&r,&c,&f,&h,&n)==4 && !line_[n] && r<64 && c<8 && f<2 && h<2) {
            ApplyRestoredView({uint8_t(r),uint8_t(c),uint8_t(f),uint8_t(h)});
        }return;
    }
    if(!std::strcmp(line_,"BTSTORE1 SESSIONCAP 2")) {if(connected_)working_storage_supported_=true;return;}
    if(!std::strcmp(line_,"BTSTORE1 READYCAP 1")) {if(connected_)storage_ready_supported_=true;return;}
    if(pending_==Command::StorageReady && !std::strcmp(line_,"BTSTORE1 READY 1")) {
        if(file_action_==FileAction::Session)session_storage_ready_=true;else startup_storage_ready_=true;pending_=Command::None;return;
    }
    if(pending_==Command::StorageReady && !std::strncmp(line_,"BTSTORE1 NOTREADY 1 ",19)) {
        if(exit_requested_ && exit_phase_==ExitPhase::Readiness &&
            file_action_==FileAction::Session && !std::strcmp(line_,"BTSTORE1 NOTREADY 1 busy")) {
            pending_=Command::None;session_retry_at_=now+100;
            Log("Session storage readiness busy; retry queued");return;
        }
        if(file_action_==FileAction::Session) {
            std::snprintf(file_status_,sizeof(file_status_),"Session save readiness failed: %.105s",line_+19);
            pending_=Command::None;file_action_=FileAction::None;if(exit_requested_)FailExit(file_status_);return;
        }
        // READY rejection confirms that no file load was submitted. Retain the
        // existing editor/session and release the Load barrier; this is not an
        // uncertain applied-file outcome and must not require reconnect/Publish.
        load_rejected_=editor_seen_;startup_failed_=true;file_action_=FileAction::None;pending_=Command::None;
        std::snprintf(file_status_,sizeof(file_status_),"Load not attempted; current work retained: %.105s",line_+19);
        Log("SD startup readiness ERROR:",line_);return;
    }
    if(!std::strcmp(line_,"BTSTORE1 CAP 1")) {if(connected_)storage_supported_=true;return;}
    if(pending_==Command::Storage && !std::strncmp(line_,"BTSTORE1",8)) {
        char prefix[80];std::uint32_t id=0;
        std::snprintf(prefix,sizeof(prefix),"BTSTORE1 SUBMITTED 1 %s ",LoadLabel());
        if(BroTracker::SnapshotFields(line_,used_,prefix,&id,1)) {startup_revision_=id;return;}
        std::snprintf(prefix,sizeof(prefix),"BTSTORE1 RESULT 1 %s ",LoadLabel());
        if(std::strncmp(line_,prefix,std::strlen(prefix)))return; // Never accept another operation's result.
        std::snprintf(prefix,sizeof(prefix),"BTSTORE1 RESULT 1 %s ok ",LoadLabel());
        const bool ok=BroTracker::SnapshotFields(line_,used_,prefix,&id,1) && startup_revision_ && id==startup_revision_;
        pending_=Command::None;
        if(!ok) {startup_failed_=true;file_action_=FileAction::None;
            load_rejected_=(std::strstr(line_," missing ") || std::strstr(line_," invalid ") ||
                std::strstr(line_," unsupported ") || std::strstr(line_," io ") || std::strstr(line_," application-rejected ") ||
                std::strstr(line_," queue-full ") || std::strstr(line_," busy-or-identity-exhausted ") || std::strstr(line_," busy-or-not-ready ") || std::strstr(line_," sd-unavailable "));

            std::snprintf(file_status_,sizeof(file_status_),"Load failed/uncertain: %.110s",line_);Log("File load ERROR:",line_);return;}
        preview_.FileLoaded();
        preview_session_=false;pattern_assembler_.Clear();snapshot_failed_=false;editor_seen_=false;
        tempo_.Refresh();
        startup_applied_=true;snapshot_requested_=false;next_refresh_=true;
        Log("SD startup pattern applied; awaiting v2 baseline readback:",line_);return;
    }
    if(!std::strncmp(line_,"BTMIDI1 OUTPUT 1 ",17)) {
        // SnapshotFields requires its first field to be nonzero: parse version
        // explicitly so USB configured=0 remains valid health telemetry.
        std::uint32_t fields[5]{};const auto* f=fields+1;
        if(connected_ && BroTracker::SnapshotFields(line_,used_,"BTMIDI1 OUTPUT ",fields,5) &&
           fields[0]==1 && f[0]<=1 && f[1]<=1 && f[2]<=1 && f[3]<=8) {
            midi_health_at_=now; // Same-state replies renew evidence without log flooding.
            const unsigned state=f[0] | (f[1]<<1) | (f[2]<<2) | (f[3]<<3);
            if(state!=midi_output_state_) {
                midi_output_state_=state;
                Log("MIDI output:",line_);
            }
        }
        return;
    }
    if(!std::strcmp(line_,"BTMIDI1 CAP 1") || !std::strcmp(line_,"BTMIDI1 CAP 2")) {
        if(connected_)midi_supported_=true;
        return;
    }
    if(!std::strcmp(line_,"BTMIDIDELAY1 CAP 1")) {if(connected_)midi_delay_.Capability();return;}
    if(!std::strncmp(line_,"BTMIDIDELAY1 ",13)) {
        if(connected_){const auto accepted=midi_delay_.Response(line_,used_,now);BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"MIDI verification","correlated=%u decision=%s status=%s; read-only Busy retries after 250ms within 6000ms; uncertain mutations are not replayed",unsigned(accepted),accepted?"settle-or-bounded-read-only-retry":"ignore-stale-or-unrelated",midi_delay_.Status());}return;
    }
    if(!std::strcmp(line_,"BTDEVICE1 CAP 1")) {if(connected_)device_facts_supported_=true;return;}
    if(!std::strncmp(line_,"BTDEVICE1 FACTS",15)) {
        if(connected_ && device_facts_supported_) {
            const auto previous=device_facts_;
            device_facts_valid_=BroTracker::ParseDeviceFacts(std::string_view(line_,used_),device_facts_);
            if(pattern_target_.supported && device_facts_valid_ && previous.boot[0] &&
               device_facts_.boot[0] && std::strcmp(previous.boot,device_facts_.boot)) {
                device_facts_=previous;
                Disconnect("Teensy boot nonce changed; rediscovering Pattern context");
                return;
            }
            if(visit_scoped_ && visit_id_ && device_facts_valid_ &&
               BroTracker::CompareDeviceBoot(visit_device_,device_facts_)==BroTracker::BootComparison::NewBoot)
                RetireInstrumentVisitAfterBootChange();
        }
        return;
    }
    if(!std::strcmp(line_,"BTAUDIO1 CAP 1")) { if(connected_) audio_supported_=true; return; }
    if(!std::strcmp(line_,"BTAUDIO1 CAP 2")) {
        if(connected_ || pending_==Command::Hello) audio_swap_supported_=true;
        return;
    }
    if(pending_==Command::Audio && !std::strncmp(line_,"BTAUDIO1 SELECTED ",18)) {
        const std::string_view fields(line_+18);
        const auto payload=fields.size()>=2 ? fields.substr(2) : std::string_view{};
        const auto space=payload.find(' ');
        BroTracker::AudioOutputChoice active;
        const bool known=BroTracker::ParseAudioOutputName(payload.substr(0,space),active) &&
            active!=BroTracker::AudioOutputChoice::Default;
        const bool order_matches=audio_request_v2_ ?
            fields.substr(0,2)=="2 " && space!=payload.npos &&
                payload.substr(space+1)==(swap_channels_preference_?"1":"0") :
            fields.substr(0,2)=="1 " && space==payload.npos;
        const bool matches=known && order_matches &&
            (audio_preference_==BroTracker::AudioOutputChoice::Default || audio_preference_==active);
        audio_confirmed_=matches; audio_failed_=!matches;
        if(!matches)audio_failure_reason_="mismatched acknowledgment; audio configuration not confirmed";
        if(!matches) start_queued_=false;
        if(known) std::snprintf(audio_active_,sizeof(audio_active_),"%s",BroTracker::AudioOutputName(active));
        pending_=Command::None;
        Log(matches ? "audio selection confirmed:" : "audio selection ERROR mismatched acknowledgment:",line_);
        return;
    }
    if(pending_==Command::Audio && !std::strncmp(line_,"BTAUDIO1 ERROR ",15)) {
        // An ERROR may report the current route, but can never confirm our request.
        const auto* active=std::strstr(line_," active=");
        if(active) {
            active+=8;
            for(const char* route:{"bridge","pt8211","audio_shield","default"})
                if(!std::strcmp(active,route))std::snprintf(audio_active_,sizeof(audio_active_),"%s",route);
        }
        constexpr char restart[]="BTAUDIO1 ERROR 1 restart-required";
        const bool restart_required=!std::strncmp(line_,restart,sizeof(restart)-1) &&
            (line_[sizeof(restart)-1]==' ' || line_[sizeof(restart)-1]=='\0');
        audio_failure_reason_=restart_required ?
            "restart-required; restart Teensy to change route" : "rejected; audio configuration not confirmed (see log)";
        audio_confirmed_=false;audio_failed_=true;start_queued_=false;pending_=Command::None;
        Log("audio selection ERROR:",line_);Log(AudioReadinessStatus());return;
    }
    if (!std::strncmp(line_,"BTPATTERN1 PERF ",sizeof("BTPATTERN1 PERF ")-1)) {
        BroTracker::PatternPerformance report;
        if(connected_ && BroTracker::ParsePatternPerformance(line_,used_,report)) {
            live_.callback_performance=report; performance_at_=now;
        }
    }
    else if(!std::strncmp(line_,"BTVOL1",6)) {if(connected_)(void)volume_.Response(line_,used_);}
    else if (!std::strncmp(line_,"BTMUTE1",7)) { if(connected_) (void)mute_.Response(line_,used_); }
    else if (!std::strncmp(line_,"BTGAIN1",7)) {
        if(connected_) (void)gains_.Response(line_,used_,now);
    }
    else if (!std::strncmp(line_,"BTTARGET1 ",10)) {
        const auto* before=pattern_target_.State();
        const bool was_ready=before!=nullptr;
        if(!connected_ || !pattern_target_.Response(std::string_view(line_,used_))) return;
        const auto* state=pattern_target_.State();
        if(!state) return;
        const auto& outcome=pattern_target_.Latest();
        if(outcome.phase==BroTracker::TargetPhase::Canceled && outcome.context==state->context &&
           outcome.context==tune_activation_.activation.context) {
            const auto canceled=[&](const TuneTarget& target) {
                return target.request==outcome.request && target.pattern==outcome.pattern;
            };
            if(canceled(tune_target_))tune_target_={};
            if(canceled(tune_pending_))tune_pending_={};
        }
        if(!was_ready) pattern_target_.Refresh(); // OPEN supplies state. GET also supplies retained outcomes.
        const bool changed=!preview_.Contextual() || preview_.Context()!=state->context;
        if(changed) {
            if(was_ready) {
                ClearPosition();
                const auto& occurrence=pattern_target_.Occurrence();
                if(state->protected_preview && (Playing() || Paused())) {
                    position_needs_activation_=occurrence.context!=state->context;
                    if(!position_needs_activation_) {
                        position_tick_floor_=occurrence.tick;
                        position_entry_=occurrence.entry;
                    }
                }
                RetainTuneOutgoing(occurrence.context==state->context ? occurrence.outgoing_edit : 0);
            }
            const bool initial_baseline=!preview_.Contextual() && !state->protected_preview;
            preview_.BindContext(state->context,initial_baseline);
            contextual_full_=false;
            explicit_context_edit_=false;
        }
        // STATE can announce the activation before GET drains COMMITTED.
        if(position_needs_activation_ && !std::strncmp(line_,"BTTARGET1 COMMITTED ",20) &&
           pattern_target_.Occurrence().context==state->context) {
            const auto& occurrence=pattern_target_.Occurrence();
            position_tick_floor_=occurrence.tick;
            position_entry_=occurrence.entry;
            position_needs_activation_=false;
        }
        if(changed || !std::strncmp(line_,"BTTARGET1 STATE ",16))
            preview_.ContextState(state->published,state->working,state->pending_edit,now);
    }
    else if (!std::strncmp(line_,"BTPREVIEW2 ",11)) {
        std::uint32_t context=0;
        const auto* state=pattern_target_.State();
        std::size_t length=used_;
        if(connected_ && state && BroTracker::UnwrapContextualPreview(line_,length,context) &&
            context==state->context && preview_.Contextual() && preview_.Context()==context)
            (void)preview_.Response(line_,length,now);
    }
    else if (!std::strncmp(line_,"BTPREVIEW1",10)) {
        const std::string_view line(line_,used_);
        // Working snapshot frames are unwrapped on the wire. The assembler
        // requires a matching contextual READ label and unique snapshot ID.
        const bool discovery=line=="BTPREVIEW1 CAP 1" || line=="BTPREVIEW1 DELTACAP 1" ||
            line.substr(0,16)=="BTPREVIEW1 NEXT ";
        const bool snapshot=line.substr(0,17)=="BTPREVIEW1 BEGIN " ||
            line.substr(0,16)=="BTPREVIEW1 CELL " || line.substr(0,15)=="BTPREVIEW1 END " ||
            line.substr(0,19)=="BTPREVIEW1 SNAPERR ";
        if(connected_ && (!pattern_target_.supported || discovery || snapshot))
            (void)preview_.Response(line_,used_,now);
    }
    else if(!std::strncmp(line_,"BTTEMPO1",8)) { if(connected_) (void)tempo_.Response(line_,used_); }
    else if(!std::strcmp(line_,"BTPUBLISH1 TEMPOCAP 2")) {if(connected_) tempo_publication_=true;}
    else if (!std::strcmp(line_,BroTracker::kPausedPatternPublicationCapability))
    { if(connected_) paused_publication_supported_=true; }
    else if (!std::strcmp(line_,BroTracker::kPatternPublicationCapability))
    { if(connected_) publication_supported_=true; }
    else if (!std::strncmp(line_,"BTPUBLISH1 NEXT",14)) {
        std::uint32_t values[2]{};
        if(connected_ && next_discovery_expected_ &&
            BroTracker::SnapshotFields(line_,used_,"BTPUBLISH1 NEXT ",values,2) && values[0]==1) {
            next_publication_id_=values[1];
            if(next_publication_id_ && next_publication_id_<=publication_.LastIdentity())
                next_publication_id_=publication_.LastIdentity()==UINT32_MAX ? 0 : publication_.LastIdentity()+1;
            if(next_publication_id_ && next_publication_id_<=pattern_target_.HighWater())
                next_publication_id_=pattern_target_.HighWater()==UINT32_MAX ? 0 : pattern_target_.HighWater()+1;
            next_fresh_=true; next_discovery_expected_=false;
        }
    }
    else if (!std::strncmp(line_,"BTPUBLISH1",10)) {
        const auto before=publication_.Phase();
        if(connected_ && publication_.Response(line_,used_,now)) {
            if(publication_.NeedsReadback() && before!=publication_.Phase()) {
                publication_readback_requested_=false; snapshot_requested_=false;
                pattern_target_.Refresh();
            }
        }
    }
    else if (!std::strcmp(line_, "BTPATTERN1 TRANSPORTCAP 1"))
    { if (connected_) transport_supported_ = true; }
    else if (!std::strcmp(line_, BroTracker::kPatternSnapshotCapability) || !std::strcmp(line_, "BTPATTERN1 SNAPCAP 2"))
    {
        if (connected_) { snapshot_supported_ = true;
            if (!std::strcmp(line_, "BTPATTERN1 SNAPCAP 2")) snapshot_version_ = 2; }
    }
    else if (!std::strncmp(line_, "BTPATTERN1 BEGIN", 15) ||
        !std::strncmp(line_, "BTPATTERN1 CELL", 14) ||
        !std::strncmp(line_, "BTPATTERN1 END", 13) ||
        !std::strncmp(line_, "BTPATTERN1 SNAPERR", 17))
    {
        // Old transfer tails cannot satisfy or reject a correlated readback.
        if(BttPatternReadback() || (btt_load_==BttLoad::PatternImport && publication_.NeedsReadback())){
            unsigned version=0,id=0;char kind[16]{};
            if(btt_readback_retry_pending_ || (std::sscanf(line_,"BTPATTERN1 %15s %u %u",kind,&version,&id)==3 && id!=btt_readback_id_))return;
        }
        const auto result = pattern_assembler_.Accept(line_, used_, now);
        if (result == BroTracker::SnapshotAssemblyStatus::Rejected ||
            result == BroTracker::SnapshotAssemblyStatus::Timeout) SnapshotFailed(now);
        if(result==BroTracker::SnapshotAssemblyStatus::Complete) {
            snapshot_failed_=false;snapshot_retry_pending_=false;
        }
        if(result==BroTracker::SnapshotAssemblyStatus::Complete && publication_.NeedsReadback())
            (void)publication_.Verify(*pattern_assembler_.Snapshot());
        // Only the original startup transaction's awaited baseline completes startup.
        // Later snapshots (including reconnect recovery) do not establish a file load.
        if(result==BroTracker::SnapshotAssemblyStatus::Complete && startup_applied_ && !startup_done_ && !startup_failed_) {
            startup_done_=true;Log("SD startup pattern loaded and baseline readback verified:",BroTracker::DevelopmentPatternName(file_action_==FileAction::Pattern?file_pattern_:startup_pattern_));
        }
    }
    else if (std::strncmp(line_, "BTPATTERN1 POS", 14) == 0)
    {
        BroTracker::PatternTelemetry value;
        const auto* context=pattern_target_.State();
        const bool contextual=context && context->protected_preview;
        // Telemetry cannot acknowledge a command or revive an error. Ignore
        // positions in flight during START/restart/STOP, until their applied ACK.
        if (connected_ && !TransportPending() &&
            std::strcmp(state_, "ERROR") && std::strcmp(state_, "DONE") &&
            BroTracker::ParsePatternTelemetry(line_, used_, value,contextual) &&
            value.running == Playing() && value.paused == Paused() &&
            (!value.valid || (!position_needs_activation_ &&
               (!position_tick_floor_ || BroTracker::MatchesPatternActivation(value,position_tick_floor_,position_entry_)))))
        {
            live_.telemetry_available = live_.fresh = true;
            live_.position = value;
            position_received_ = true;
            position_at_ = now;
        }
    }
    else if (std::strncmp(line_, "BTTEST1 STATE ", 14) == 0)
    {
        const char* value = line_ + 14;
        if (std::strcmp(value, "PLAYING") && std::strcmp(value, "DONE") &&
            std::strcmp(value, "IDLE") && std::strcmp(value, "ERROR") && std::strcmp(value, "PAUSED")) return;
        // A superseded STATUS reply cannot acknowledge or override transport.
        if ((transport_queued_ != Command::None || pending_ == Command::Pause ||
             pending_ == Command::Continue) && std::strcmp(value, "ERROR")) return;
        if(std::strcmp(state_,value)) Observe(!std::strcmp(value,"PLAYING")?"RECONNECT":!std::strcmp(value,"PAUSED")?"PAUSE":!std::strcmp(value,"ERROR")?"ERROR":"STOP",now);
        std::snprintf(state_, sizeof(state_), "%s", value);
        if (std::strcmp(value, "PLAYING") && std::strcmp(value, "PAUSED")) ClearPosition();
        if (!std::strcmp(value, "ERROR")) transport_queued_ = Command::None;
        if (pending_ == Command::Hello || pending_ == Command::Status)
        {
            if (!connected_) Log("connected: BTTEST1 handshake accepted");
            if(!connected_)session_save_uncertain_=false;
            connected_ = true;
            pending_ = Command::None;
        }
    }
    else if (std::strcmp(line_, "BTTEST1 STARTED") == 0)
    {
        std::strcpy(state_, "PLAYING");
        Observe("START",now);
        if (pending_ == Command::Start) pending_ = Command::None;
    }
    else if (std::strcmp(line_, "BTTEST1 PAUSED") == 0 || std::strcmp(line_, "BTTEST1 CONTINUED") == 0)
    {
        const auto expected = !std::strcmp(line_, "BTTEST1 PAUSED") ? Command::Pause : Command::Continue;
        if (pending_ != expected) return;
        std::strcpy(state_, expected == Command::Pause ? "PAUSED" : "PLAYING");
        Observe(expected==Command::Pause?"PAUSE":"CONTINUE",now);
        pending_ = Command::None;
        // Do not relabel pre-command telemetry as the applied position. Firmware
        // follows this ACK with a coherent fresh snapshot; wait for that barrier.
        position_received_ = false;
    }
    else if (std::strcmp(line_, "BTTEST1 STOPPED") == 0)
    {
        if (!binary_stop_.request) AcknowledgeStop(now);
    }
    else if (std::strcmp(line_, "BTTEST1 DONE") == 0)
    {
        ClearPosition();
        std::strcpy(state_, "DONE");
        Observe("STOP",now);
    }
    else if(!std::strncmp(line_,"BTTEST1 STATUSREJECTED 1 ",sizeof("BTTEST1 STATUSREJECTED 1 ")-1)) {
        if(pending_==Command::Status && tx_offset_==tx_size_){pending_=Command::None;sent_at_=now;Log("STATUS explicitly rejected; retain transport state; bounded next read-only poll",line_);}
        else Log("Unrelated STATUS rejection ignored",line_);
    }
    else if(!std::strncmp(line_,"BTTEST1 REJECTED 1 ",sizeof("BTTEST1 REJECTED 1 ")-1)) {
        const std::string_view reply(line_);constexpr auto prefix=sizeof("BTTEST1 REJECTED 1 ")-1;const auto verb=reply.substr(prefix,reply.find(' ',prefix)-prefix);
        const bool matches=(pending_==Command::Start && verb=="START") || (pending_==Command::Pause && verb=="PAUSE") || (pending_==Command::Continue && verb=="CONTINUE");
        if(matches && tx_offset_==tx_size_){pending_=Command::None;Log("Transport explicitly unexecuted; no automatic retry",line_);}
        else Log("Unrelated transport rejection ignored",line_);
    }
    else if (std::strncmp(line_, "BTTEST1 ERROR ", 14) == 0)
    {
        // A qualified realtime pattern fault invalidates playback telemetry, but
        // is not a correlated rejection of an unrelated pending mutation.
        if(std::string_view(line_).rfind("BTTEST1 ERROR pattern fault=",0)==0) {
            std::strcpy(state_,"ERROR");Observe("ERROR",now);ClearPosition();return;
        }
        if(pending_==Command::Status && tx_offset_==tx_size_) {pending_=Command::None;sent_at_=now;Log("Read-only STATUS rejected by generic error; retain transport state",line_);return;}
        Log("Uncorrelated generic error; pending mutations remain unconfirmed",line_);
        return;
    }
}

#endif

void BringUpSerial::Tick(std::uint32_t now)
{
    diagnostic_now_=now;
    if(exit_requested_) {
        if(exit_done_)return;
        // Expire before polling/reading: a late direct or textual ACK cannot
        // relabel an expired close as saved or replay an owned mutation.
        if(now-exit_requested_at_>=kCloseDeadlineMs){ServiceExit(now);return;}
    }
    // Run before reads: silence and replies arriving at/after the deadline cannot
    // keep a commit pending or confirm an automatic assignment. Keep the cached
    // count ready so only Disconnect + fresh collection readback clears the guard.
    if(visit_id_ && connected_ && live_edit_supported_ && (!visit_scoped_ || ScopedVisitSameBoot()) && now-visit_sent_at_>=1000) {
        if(visit_ending_)visit_end_queued_=true;
        else if(!visit_ready_ && !visit_established_ && now-visit_sent_at_>=3000) {
            visit_error_="Instrument entry unconfirmed; ending visit before return";
            EndInstrumentVisit(); // Idempotent END reconciles even a lost READY.
        }
    }
    if(define_pending_ && now-define_started_>=(define_edit_?30000u:6000u)) {
        if(define_edit_){cancel_live_id_=define_id_;cancel_live_queued_=true;}define_result_=8;
        define_pending_=define_queued_=define_success_=false;MarkDefinitionUnconfirmed();
        define_error_="Definition commit unconfirmed; reconnect to reconcile before retry";
    }
    // Fixed burst: ready transfers do not pay one UI/render interval per cell.
    // Each pass rechecks transport priority and retains partial-line ownership.
    // No waiting for I/O completion; asynchronous/backpressured writes stay pending.
    const auto service_started=std::chrono::steady_clock::now();
    for (unsigned pass = 0; pass < 64; ++pass) {
        write_backpressure_=false;
        ServiceSerial(now);
        if (exit_done_ || !opened_ || !connected_ || write_backpressure_ || std::chrono::steady_clock::now()-service_started>=std::chrono::milliseconds(4)) break;
    }
}

void BringUpSerial::SnapshotFailed(std::uint32_t now)
{
    if(BttPatternReadback()){BttReadbackFailed(now);return;}
    snapshot_failed_=true;
    // Read-only initial/reconnect recovery. Never retry an uncertain file load
    // or publication, or replace the retained editor/draft as a side effect.
    const bool file_readback_pending=startup_selection_enabled_ && !startup_editor_ready_ && !load_rejected_;
    if(!file_readback_pending && !initial_sync_ready_ && !publish_queued_ &&
        !publication_.Blocking() && !publication_.NeedsReadback() && !snapshot_retry_pending_) {
        if(snapshot_retries_<2) {
            ++snapshot_retries_;snapshot_retry_pending_=true;snapshot_retry_at_=now;
            Log("Device pattern readback unconfirmed; retry in 1000 ms (at most three attempts per connection); host work retained");
        } else Log("Device pattern readback retries exhausted; recovery unconfirmed, host work retained; STOP remains available");
    }
    publication_.ReadbackFailed();
    if(startup_applied_ && !startup_done_)startup_failed_=true;
}

void BringUpSerial::ReceiveBinaryFrame(void* owner, const BroTracker::BinaryUsb::Frame& frame) {
    static_cast<BringUpSerial*>(owner)->OnBinaryFrame(frame);
}

void BringUpSerial::OnBinaryFrame(const BroTracker::BinaryUsb::Frame& frame) {
    using namespace BroTracker;
    using namespace BinaryTransport;
    auto& host = bulk_->BinaryHost();
    if (frame.message == BinaryUsb::Message::ApplicationBusy) {
        if (frame.epoch != host.ReadyEpoch()) return;
        uint32_t last = 0;
        for (unsigned i = 0; i < 4; ++i) last |= uint32_t(frame.body.data[i]) << (8 * i);
        for (const auto id : host.PendingRequests()) {
            if (id < frame.request || id > last || id == bulk_->BinaryLink().Handle()) continue;
            Log("Binary request refused before submission due to device TX backpressure");
            if (bulk_->BinaryPacket().frame.request == id) bulk_->BinaryPacket().frame = {};
            RetireUnsubmittedBinary(id, true);
            if (id == binary_transport_request_) {
                if (binary_transport_operation_ >= Operation::Tempo &&
                    binary_transport_operation_ <= Operation::Gains && transport_queued_ == Command::None)
                    transport_queued_ = Command::Status;
                binary_transport_request_ = 0;
                binary_transport_superseded_ = false;
                pending_ = Command::None;
            }
            host.FinishPattern(id);
        }
        return;
    }
    if (wall_clock_.BinaryResponse(host, frame) || ReceiveBinaryStartup(frame) || ReceiveBinaryBrowse(frame) ||
        ReceiveBinaryInstrument(frame) || ReceiveBinaryVisit(frame) ||
        ReceiveBinaryAudition(frame) || binary_waveform_.Receive(host, frame) ||
        ReceiveBinaryBttRestore(frame, diagnostic_now_) || ReceiveBinaryCheckpoint(frame, diagnostic_now_) ||
        ReceiveBinaryNamedSave(frame, diagnostic_now_) || ReceiveVisitVerification(frame, diagnostic_now_) ||
        ReceiveBinaryPatternImport(frame, diagnostic_now_) || ReceiveBinaryLoadCancel(frame) ||
        ReceiveBinaryMidiDelay(frame, diagnostic_now_) || ReceiveBinaryDiagnostics(frame) ||
        ReceiveBinaryPublication(frame, diagnostic_now_)) return;
    if (binary_transport_request_ && frame.message == BinaryUsb::Message::TransportReply) {
        Reply reply;
        if (!ReadReply(host, frame, binary_transport_request_, binary_transport_operation_, reply)) return;
        binary_transport_request_ = 0;
        pending_ = Command::None;
        if (binary_transport_superseded_) {
            binary_transport_superseded_ = false;
            return;
        }
        const auto operation = binary_transport_operation_;
        const bool query = operation == Operation::Query;
        tempo_.BinaryState(reply.tempo,reply.published_tempo,query || operation == Operation::Tempo);
        mute_.BinaryState(reply.mute,query || operation == Operation::Mute);
        volume_.BinaryState(reply.volume,query || operation == Operation::Volume);
        gains_.BinaryState(reply.gains,query || operation == Operation::Gains);
        tempo_publication_ = tempo_.Supported();
        if ((query || operation == Operation::Tempo) && btt_working_.Ready() &&
            tempo_.Synchronized() && BroTracker::ValidInteractiveTempo(reply.tempo))
            (void)btt_working_.EditBpm(reply.tempo);
        if (operation >= Operation::Tempo && operation <= Operation::Gains)
            binary_checkpoint_state_current_ = false;
        if (reply.admission != PatternRequestStatus::Accepted ||
            reply.application != PatternPlayerStatus::Success) {
            Log("Binary transport command rejected");
            return;
        }
        if (!connected_) {
            connected_ = true;
            transport_supported_ = true;
            session_save_uncertain_ = false;
            Log("Binary USB transport confirmed");
        }
        const auto& position = reply.position;
        binary_activation_ = position.activation;
        live_.tempo_hundredths = reply.tempo;
        live_.mute_mask = reply.mute;
        // A checked transport reply carries geometry even while optional
        // position telemetry is waiting behind reliable application traffic.
        live_.position.rows = position.rows;
        live_.position.channels = position.channels;
        live_.telemetry_available = position.rows && position.channels;
        binary_checkpoint_state_current_ = binary_transport_operation_ == Operation::Query &&
            position.transport == PatternTransportState::Stopped && position.fault == PatternFault::None;
        const char* state = position.fault != PatternFault::None ? "ERROR" :
            position.transport == PatternTransportState::Playing ? "PLAYING" :
            position.transport == PatternTransportState::Paused ? "PAUSED" : "IDLE";
        if (std::strcmp(state_, state)) {
            std::strcpy(state_, state);
            ClearPosition();
            const char* event = binary_transport_operation_ == Operation::Continue ? "CONTINUE" :
                Playing() ? binary_transport_operation_ == Operation::Start ? "START" : "RECONNECT" :
                Paused() ? "PAUSE" : position.fault == PatternFault::None ? "STOP" : "ERROR";
            Observe(event, diagnostic_now_);
        }
        stopped_ = position.transport == PatternTransportState::Stopped && position.fault == PatternFault::None;
        return;
    }
    if (connected_) {
        BroTracker::BinaryTransport::Event event;
        if (ReadEvent(host,frame,event)) {
            midi_supported_=true;
            midi_health_at_=diagnostic_now_;
            midi_output_state_=event.midi_output;
            return;
        }
        Meter meter;
        if (ReadMeter(host, frame, meter)) {
            channel_meters_.Apply(meter.peaks, meter.midi_activity, diagnostic_now_);
            return;
        }
        PatternPerformance performance;
        if (ReadPerformance(host, frame, performance)) {
            live_.callback_performance = performance;
            performance_at_ = diagnostic_now_;
            return;
        }
    }
    Position position;
    if (!connected_ || TransportPending() || binary_transport_request_ ||
        !ReadPosition(host, frame, binary_activation_, position_tick_floor_, position_entry_, position)) return;
    const bool playing = position.transport == PatternTransportState::Playing;
    const bool paused = position.transport == PatternTransportState::Paused;
    if (playing != Playing() || paused != Paused() || position.fault != PatternFault::None) return;
    const auto& consumed = position.consumed;
    live_.position = {playing, consumed.valid, consumed.absolute_tick, consumed.pattern_row,
        consumed.loop_index, position.rows, position.channels, paused, 2, position_tick_floor_ != 0};
    live_.telemetry_available = live_.fresh = position_received_ = true;
    position_at_ = diagnostic_now_;
}

namespace {
BroTracker::BinaryStorage::Query BinaryRuntimePatternQuery(bool explicit_path, std::string_view selection) {
    using namespace BroTracker::BinaryStorage;
    Query query;
    query.operation = explicit_path ? Operation::ApplyPatternFile :
        (selection.empty() || selection == "none") ? Operation::BlankRuntimePattern : Operation::LoadDevelopmentPattern;
    if (query.operation != Operation::BlankRuntimePattern) query.directory = selection;
    return query;
}
}

void BringUpSerial::RejectBinaryRuntimePattern(const char* reason) {
    startup_failed_ = true;
    load_rejected_ = true;
    if (file_action_ == FileAction::Pattern) pattern_load_state_ = PatternLoadState::Failed;
    file_action_ = FileAction::None;
    binary_startup_ = BinaryStartup::Ready;
    std::snprintf(file_status_, sizeof(file_status_), "%s", reason);
    preview_.Suspend(false);
}

bool BringUpSerial::ReceiveBinaryAudition(const BroTracker::BinaryUsb::Frame& frame) {
    using namespace BroTracker::BinaryInstrument;
    auto& host = bulk_->BinaryHost();
    AuditionResult result;
    if (binary_audition_cancel_ && frame.request == binary_audition_cancel_) {
        if (!binary_audition_.Receive(host, frame, binary_audition_cancel_,
                Operation::AuditionCancel, binary_audition_target_, result)) return false;
        binary_audition_cancel_ = binary_audition_target_ = 0;
        if (result.status == Status::Ok) binary_audition_start_ = 0;
        return true;
    }
    if (!binary_audition_start_ || frame.request != binary_audition_start_ ||
        !binary_audition_.Receive(host, frame, binary_audition_start_,
            Operation::AuditionStart, binary_audition_start_, result)) return false;
    if (audition_waiting_) {
        audition_waiting_ = false;
        if (result.status != Status::Ok)
            audition_error_ = result.detail == 10 ? "Audition preparation timed out" :
                result.detail == 9 ? "Sample path storage full" :
                result.detail == 8 ? "Audition stopped for streaming headroom" :
                result.status == Status::Busy ? "Audition unavailable while device is busy" :
                "WAV audition unavailable or preparation failed";
    }
    return true;
}

void BringUpSerial::ServiceBinaryAudition(uint32_t now) {
    using namespace BroTracker::BinaryInstrument;
    auto& host = bulk_->BinaryHost();
    if (audition_waiting_ && now - audition_sent_at_ >= BroTracker::kWavAuditionTimeoutMs) {
        CancelWavAudition();
        audition_error_ = "Audition preparation timed out";
    }
    if (binary_audition_cancel_) {
        if (now - binary_audition_cancel_at_ < 6000) return;
        host.FinishInstrument(binary_audition_cancel_);
        host.FinishInstrument(binary_audition_target_);
        binary_audition_cancel_ = binary_audition_target_ = 0;
    }
    if (!audition_cancel_id_ && !audition_queued_) return;
    const auto id = host.IssueInstrument();
    if (!id) return;
    auto& packet = bulk_->BinaryPacket();
    if (audition_cancel_id_) {
        if (WriteCommand(host, packet, id, {Operation::AuditionCancel, 0, audition_cancel_id_})) {
            binary_audition_target_ = audition_cancel_id_;
            binary_audition_cancel_ = id;
            binary_audition_cancel_at_ = now;
            audition_cancel_id_ = 0;
            return;
        }
    } else if (binary_audition_.Start(host, packet, id, {Operation::AuditionStart, 0, 0, 0, 0, audition_path_})) {
        binary_audition_start_ = id;
        audition_waiting_ = true;
        audition_queued_ = false;
        audition_sent_at_ = now;
        return;
    }
    host.FinishInstrument(id);
}

BroTracker::BinaryInstrument::VisitRequest BringUpSerial::BinaryVisitCommand(
    BroTracker::BinaryInstrument::Operation operation) const {
    using namespace BroTracker::BinaryInstrument;
    if (operation >= Operation::Define && operation <= Operation::Replace) {
        VisitRequest command{operation};
        command.slot = uint8_t(operation == Operation::Define ? define_expected_ : define_slot_);
        command.type = uint8_t(define_type_);
        if (command.type == 1) command.path = define_resource_;
        return command;
    }
    VisitRequest command{operation, binary_visit_generation_, visit_id_, 0, instrument_process_};
    if (operation == Operation::VisitReplace || operation == Operation::VisitRestore) {
        command.slot = uint8_t(define_slot_);
        command.stable = btt_map_[define_slot_];
        if (operation == Operation::VisitReplace) {
            command.type = uint8_t(define_type_);
            command.path = define_resource_;
        }
    }
    return command;
}

bool BringUpSerial::ReceiveBinaryVisit(const BroTracker::BinaryUsb::Frame& frame) {
    using namespace BroTracker::BinaryInstrument;
    if (!binary_visit_request_ || frame.request != binary_visit_request_) return false;
    auto& host = bulk_->BinaryHost();
    if (binary_visit_operation_ == Operation::Identity) {
        BroTracker::BinaryStorage::CurrentTune context;
        if (!BroTracker::BinaryStorage::ReadTuneContext(host, frame, binary_visit_request_, context))
            return false;
        host.FinishStorage(binary_visit_request_);
        binary_visit_request_ = 0;
        if (context.status == BroTracker::BinaryStorage::Status::Ok && context.pattern == btt_pattern_ &&
            context.destination == btt_context_path_) binary_visit_generation_ = context.generation;
        else {
            visit_id_ = 0;
            visit_begin_queued_ = false;
            visit_error_ = "Instrument visit requires verified Tune context";
        }
        return true;
    }
    const auto command = BinaryVisitCommand(binary_visit_operation_);
    unsigned result, count = 0;
    if (!ReadVisitResult(host, frame, binary_visit_request_, command, command.tune, command.stable, result, &count))
        return false;
    host.FinishInstrument(binary_visit_request_);
    binary_visit_request_ = 0;
    if (command.operation == Operation::VisitBegin) {
        visit_established_ = visit_ready_ = !result;
        if (result) {
            visit_id_ = 0;
            visit_error_ = "Instrument visit admission rejected";
        }
    } else if (command.operation == Operation::VisitKeep) {
        if (!result) {
            const bool changed = visit_keep_uncertain_;
            if (!ConfirmVisitSampleEdit()) {
                btt_mismatch_ = btt_restore_hold_ = true;
                visit_error_ = "Keep applied; working Tune verification required";
            } else if (changed) {
                visit_verify_pending_ = visit_context_only_ = true;
                visit_verify_attempts_ = 0;
                visit_verify_at_ = diagnostic_now_ - 1000;
            }
            visit_id_ = 0;
            visit_scoped_ = visit_established_ = visit_ready_ = visit_ending_ = visit_end_queued_ = false;
        } else {
            visit_keep_uncertain_ = false;
            visit_ending_ = visit_end_queued_ = false;
            visit_error_ = "Instrument Keep rejected; visit remains open";
        }
    } else {
        define_pending_ = false;
        define_success_ = !result;
        define_result_ = result;
        cancel_live_queued_ = false;
        if (command.operation >= Operation::Define && command.operation <= Operation::Replace) {
            if (!result && count != define_expected_ + (command.operation == Operation::Define)) {
                define_success_ = false;
                define_result_ = 8;
                MarkDefinitionUnconfirmed();
            } else if (!result) {
                collection_count_ = count;
                collection_ready_ = true;
                waveform_.Select(0,{},false);
                identity_ready_ = identity_facts_ready_ = false;
                identity_request_ = identity_number_ && identity_number_ <= 99;
            } else define_error_ = "Instrument update rejected (code " + std::to_string(result) + ")";
        } else if (!result) {
            visit_sample_edit_ = std::move(prepared_sample_edit_);
            visit_sample_staged_ = true;
            visit_definition_changed_[define_slot_] = visit_source_changed_[define_slot_] = !define_restore_;
            btt::SavedInstrument instrument;
            if (btt_working_.ReadInstrument(command.stable, instrument) == btt::Result::Ok)
                define_applied_tuning_ = {instrument.present & 1 ? instrument.root : BroTracker::kSampleRootDefault,
                    instrument.present & 2 ? instrument.fine : 0u};
            waveform_.Select(0,{},false);
            identity_ready_ = identity_facts_ready_ = false;
            identity_request_ = identity_number_ && identity_number_ <= 99;
        } else define_error_ = "Instrument update rejected (code " + std::to_string(result) + ")";
    }
    return true;
}

bool BringUpSerial::ServiceBinaryVisit(uint32_t now) {
    using namespace BroTracker::BinaryInstrument;
    if (visit_id_ && !ScopedVisitSameBoot()) return false;
    if (binary_visit_request_) {
        const auto limit = binary_visit_operation_ == Operation::VisitReplace ? 30000u : 6000u;
        if (now - visit_sent_at_ >= limit) Disconnect("Instrument visit result unconfirmed");
        return false;
    }
    const auto operation = visit_begin_queued_ ? Operation::VisitBegin :
        visit_end_queued_ && !define_pending_ ? Operation::VisitKeep :
        define_queued_ ? (define_edit_ ? (define_restore_ ? Operation::VisitRestore : Operation::VisitReplace) :
            define_relink_ ? Operation::Relink : define_replace_ ? Operation::Replace : Operation::Define) :
        Operation::Identity;
    if (operation == Operation::Identity) return false;
    auto& host = bulk_->BinaryHost();
    if (operation == Operation::VisitBegin && !binary_visit_generation_) {
        const auto id = host.IssueStorage();
        if (!id) return false;
        if (!BroTracker::BinaryStorage::WriteQuery(host, bulk_->BinaryPacket(), id,
            {BroTracker::BinaryStorage::Operation::TuneContext})) {
            host.FinishStorage(id);
            return false;
        }
        binary_visit_request_ = id;
        binary_visit_operation_ = Operation::Identity;
        visit_sent_at_ = now;
        return true;
    }
    const auto id = host.IssueInstrument();
    if (!id) return false;
    if (!WriteVisit(host, bulk_->BinaryPacket(), id, BinaryVisitCommand(operation))) {
        host.FinishInstrument(id);
        return false;
    }
    binary_visit_request_ = id;
    binary_visit_operation_ = operation;
    visit_sent_at_ = now;
    visit_begin_queued_ = visit_end_queued_ = define_queued_ = false;
    if (operation == Operation::VisitKeep)
        visit_keep_uncertain_ = visit_sample_staged_ &&
            std::any_of(visit_definition_changed_.begin(), visit_definition_changed_.end(),
                        [](bool value) { return value; });
    return true;
}

bool BringUpSerial::ReceiveBinaryInstrument(const BroTracker::BinaryUsb::Frame& frame) {
    using namespace BroTracker::BinaryInstrument;
    const auto id = binary_instrument_request_;
    if (!id || frame.request != id) return false;
    auto& host = bulk_->BinaryHost();
    const auto slot = binary_instrument_slot_;
    if (binary_instrument_operation_ == Operation::Collection) {
        unsigned count;
        if (!ReadVisitResult(host, frame, id, VisitRequest{Operation::Collection}, 0, 0,
                             count)) return false;
        collection_count_ = count;
        collection_ready_ = true;
    } else if (binary_instrument_operation_ == Operation::Identity) {
        BroTracker::InstrumentFacts facts;
        if (!ReadIdentity(host, frame, id, slot, facts)) return false;
        if (identity_number_ == slot + 1 && !identity_request_) {
            identity_type_ = facts.type;
            identity_availability_ = unsigned(facts.availability);
            std::memcpy(identity_resource_, facts.resource, sizeof(identity_resource_));
            identity_ready_ = identity_facts_ready_ = true;
            binary_instrument_parameters_ = facts.type == 1 || facts.type == 2;
        }
    } else {
        Parameters parameters;
        if (!ReadParameters(host, frame, id, slot, parameters)) return false;
        if (identity_number_ == slot + 1 && !identity_request_) {
            if (identity_type_ != parameters.type) identity_request_ = true;
            else {
                identity_midi_channel_ = parameters.midi_channel;
                identity_tuning_ = parameters.tuning;
            }
        }
    }
    host.FinishInstrument(id);
    binary_instrument_request_ = 0;
    return true;
}

void BringUpSerial::ServiceBinaryInstrument(uint32_t now) {
    using namespace BroTracker::BinaryInstrument;
    auto& host = bulk_->BinaryHost();
    if (binary_instrument_request_) {
        if (now - binary_instrument_at_ < 6000) return;
        host.FinishInstrument(binary_instrument_request_);
        binary_instrument_request_ = 0;
    }
    if (!identity_supported_) return;
    if (identity_request_) binary_instrument_parameters_ = false;
    const bool inspect = identity_number_ && identity_number_ <= 99 &&
        (identity_request_ || binary_instrument_parameters_);
    if (!inspect && !collection_request_) return;
    const auto id = host.IssueInstrument();
    if (!id) return;
    auto& packet = bulk_->BinaryPacket();
    const auto operation = !inspect ? Operation::Collection :
        identity_request_ ? Operation::Identity : Operation::Parameters;
    const auto slot = inspect ? identity_number_ - 1 : 0;
    const bool encoded = inspect ? WriteCommand(host, packet, id, {operation, uint8_t(slot)}) :
        WriteVisit(host, packet, id, VisitRequest{operation});
    if (!encoded) {
        host.FinishInstrument(id);
        return;
    }
    binary_instrument_request_ = id;
    binary_instrument_operation_ = operation;
    binary_instrument_slot_ = slot;
    binary_instrument_at_ = now;
    if (inspect) identity_request_ = binary_instrument_parameters_ = false;
    else collection_request_ = false;
}

bool BringUpSerial::ReceiveBinaryBrowse(const BroTracker::BinaryUsb::Frame& frame) {
    using namespace BroTracker::BinaryStorage;
    BroTracker::BinaryStorage::Status status = Status::Io;
    if(!list_browser_) {
        const auto result=binary_list_.Receive(bulk_->BinaryHost(),frame,list_staging_,status);
        if(result==ReceiveResult::Ignored)return false;
        if(result==ReceiveResult::Pending)return true;
        binary_browse_request_=0;
        list_pending_=false;
        if(result==ReceiveResult::Complete && status==Status::Ok && list_staging_.next%32==0 &&
           (list_staging_.done || list_staging_.next>list_offset_)) {
            list_page_=list_staging_;
            list_ready_=true;
            list_status_[0]=0;
        } else std::strcpy(list_status_,status==Status::Busy?"Directory busy":"Directory read failed");
        return true;
    }
    const auto result = binary_browse_.Receive(bulk_->BinaryHost(), frame, wav_staging_, status);
    if (result == ReceiveResult::Ignored) return false;
    if (result == ReceiveResult::Pending) return true;
    binary_browse_request_ = 0;
    list_pending_ = false;
    if (result == ReceiveResult::Failed) return true;
    using Error = BroTracker::WavDirectoryResult;
    switch (status) {
    case Status::Ok:
        if (wav_staging_.next % 32 || (!wav_staging_.done && wav_staging_.next <= list_offset_)) break;
        wav_page_ = wav_staging_;
        wav_error_ = Error::Ok;
        list_ready_ = true;
        break;
    case Status::Busy: wav_error_ = Error::Busy; break;
    case Status::Missing: wav_error_ = Error::Missing; break;
    case Status::NotDirectory: wav_error_ = Error::NotDirectory; break;
    case Status::InvalidPath: wav_error_ = Error::InvalidPath; break;
    default: break;
    }
    return true;
}

void BringUpSerial::ServiceBinaryBrowse(uint32_t now) {
    if (!PatternListBusy()) return;
    if (now - list_started_ >= 10000) {
        if(list_browser_)CancelWavDirectory();
        else {
            if(binary_browse_request_)bulk_->BinaryHost().FinishStorage(binary_browse_request_);
            binary_browse_request_=0;
            binary_list_={};
            list_pending_=list_queued_=false;
            std::strcpy(list_status_,"Directory read timed out");
        }
        return;
    }
    if (!list_queued_) return;
    using namespace BroTracker::BinaryStorage;
    auto& host = bulk_->BinaryHost();
    const auto id = host.IssueStorage();
    if (!id) return;
    const auto operation=list_browser_?Operation::SampleBrowse:
        list_wav_?Operation::SampleList:list_version_==2?Operation::TuneList:Operation::PatternList;
    Query query{operation,list_offset_};
    if(list_browser_) {
        query.fallback=wav_fallback_;
        query.sample_metadata=wav_list_version_!=9;
        query.directory=wav_request_path_;
    }
    if (!WriteQuery(host, bulk_->BinaryPacket(), id, query)) {
        host.FinishStorage(id);
        list_queued_ = false;
        return;
    }
    binary_browse_request_ = id;
    if(list_browser_)binary_browse_.Begin(host,id);
    else binary_list_.Begin(host,id,operation);
    list_queued_ = false;
    list_pending_ = true;
}

bool BringUpSerial::ReceiveBinaryStartup(const BroTracker::BinaryUsb::Frame& frame) {
    using namespace BroTracker;
    const auto request = binary_startup_request_;
    if (!request || frame.request != request) return false;
    auto& host = bulk_->BinaryHost();
    const auto complete = [&](BinaryStartup next) {
        host.FinishPattern(request);
        binary_startup_request_ = 0;
        binary_startup_ = next;
    };
    switch (binary_startup_) {
    case BinaryStartup::Audio: {
        BinaryTransport::DeviceStatus status;
        if (!BinaryTransport::ReadDeviceStatus(host, frame, request, BinaryTransport::Operation::AudioSelect, status))
            return false;
        audio_supported_ = audio_swap_supported_ = true;
        binary_checkpoint_state_current_ = false;
        const auto result = BinaryTransport::AudioSelectionResult(status.condition);
        audio_confirmed_ = result == BinaryTransport::AudioSelectionResult::Selected &&
            status.initialization == AudioInitialization::Initialized &&
            status.swap_channels == swap_channels_preference_ &&
            (audio_preference_ == AudioOutputChoice::Default || audio_preference_ == status.route);
        audio_failed_ = !audio_confirmed_;
        if (audio_failed_) {
            audio_failure_reason_ = result == BinaryTransport::AudioSelectionResult::RestartRequired ?
                "restart-required; restart Teensy to change route" : "Binary audio selection unconfirmed";
            start_queued_ = false;
        }
        std::snprintf(audio_active_, sizeof(audio_active_), "%s", AudioOutputName(status.route));
        if (status.route == AudioOutputChoice::Bridge) midi_delay_.Capability();
        std::copy(status.board.begin(), status.board.end(), device_facts_.board);
        BttCommitHex(host.Boot(), device_facts_.boot);
        device_facts_.route = status.route;
        device_facts_.audio = status.initialization;
        midi_supported_=true;
        midi_health_at_=diagnostic_now_;
        midi_output_state_=status.midi_output;
        device_facts_valid_ = device_facts_supported_ = true;
        complete(BinaryStartup::Metadata);
        return true;
    }
    case BinaryStartup::Metadata: {
        BinarySession::Reply reply;
        PatternFileResult result;
        SessionView view;
        if (!BinarySession::ReadReply(host, frame, BinarySession::Operation::StartupMetadata, reply) ||
            !BinarySession::ReadStartupMetadata(reply, result, view)) return false;
        ApplyBootSessionResult(result);
        ApplyRestoredView(view);
        complete(BinaryStartup::Lineage);
        return true;
    }
    case BinaryStartup::Lineage: {
        BinarySession::Reply reply;
        Bulk::Id lineage{};
        bool persisted = false;
        if (!BinarySession::ReadReply(host, frame, BinarySession::Operation::State, reply) ||
            !BinarySession::ReadLineage(reply, lineage, persisted)) return false;
        if (lineage != Bulk::Id{}) BttCommitHex(lineage, session_lineage_);
        session_lineage_persisted_ = persisted;
        waveform_.SetLineage(persisted ? std::string_view(session_lineage_) : std::string_view{});
        complete(BinaryStartup::SdStatus);
        return true;
    }
    case BinaryStartup::SdStatus: {
        BinaryStorage::PageReader reader;
        if (!reader.Open(host, frame, request, BinaryStorage::Operation::SdStatus) ||
            !reader.first || !reader.last) return false;
        storage_supported_ = working_storage_supported_ = storage_ready_supported_ = true;
        list_supported_=wav_supported_=true;
        sd_status_ = reader.page.status == BinaryStorage::Status::Unavailable ?
            SdAvailability::Unavailable : SdAvailability::Available;
        complete(BinaryStartup::PatternState);
        return true;
    }
    case BinaryStartup::PatternState: {
        BinaryPattern::State pattern;
        if (!BinaryPattern::ReadState(host, frame, pattern)) return false;
        if (!pattern_target_.BindBinary(device_facts_.boot) ||
            !BinaryPattern::ReconcileState(pattern_target_, pattern)) return false;
        pattern_target_.BinaryRefreshed();
        if (pattern.contextual) {
            restart_cap_ = saved_recovery_cap_ = btt_current_cap_ = true;
        } else if (saved_recovery_) {
            preview_.ClearContext();
        }
        if (!pattern.contextual) {
            btt_cap_ = download_cap_ = new_tune_supported_ = true;
            pattern_path_cap_ = true;
        } else btt_cap_ = download_cap_ = new_tune_supported_ = false;
        pattern_import_cap_ = !pattern.contextual && btt_working_.Ready() && direct_cap_;
        define_supported_ = relink_supported_ = replace_supported_ =
            !pattern.contextual && !boot_session_valid_ && !btt_working_.Ready() && !pattern.active.pattern;
        pattern_save_supported_=define_supported_;
        if(pattern_save_supported_)bulk_->AllowDirect(true);
        if (!(binary_pattern_context_ == pattern.active)) binary_checkpoint_state_current_ = false;
        binary_pattern_context_ = pattern.active;
        binary_pattern_published_ = pattern.published;
        binary_pattern_pending_ = pattern.pending_edit;
        preview_.BindContext(pattern.active.activation, false);
        preview_.BinaryIdentity(pattern.next_preview);
        snapshot_supported_ = true;
        snapshot_version_ = 2;
        publication_supported_ = paused_publication_supported_ = true;
        const auto used = std::max(publication_.LastIdentity(), pattern_target_.HighWater());
        next_publication_id_ = !pattern.next_publication || used == UINT32_MAX ? 0 :
            std::max(pattern.next_publication, used + 1);
        next_fresh_ = true;
        next_refresh_ = false;
        file_browser_supported_ = path_supported_ = true;
        waveform_supported_ = identity_supported_ = identity_extended_ = true;
        audition_supported_ = audition_live_supported_ = true;
        midi_instrument_channel_supported_ = sample_tuning_supported_ = true;
        if (!collection_supported_) collection_supported_ = collection_request_ = true;
        wav_browser_supported_ = wav_stereo_supported_ = wav_rates_supported_ =
            wav_pcm8_supported_ = wav_lq_supported_ = true;
        binary_activation_ = pattern.active.activation;
        if (pattern.contextual && !btt_working_.Ready()) {
            btt_restore_hold_ = true;
            std::strcpy(file_status_, "Active Tune requires same-boot checkpoint reconciliation");
        }
        complete(BinaryStartup::PatternRead);
        return true;
    }
    case BinaryStartup::PatternRead: {
        const auto result = binary_pattern_reader_.Receive(host, frame, diagnostic_now_);
        if (result == SnapshotAssemblyStatus::Ignored) return false;
        if (result == SnapshotAssemblyStatus::Complete) {
            if (const auto* snapshot = binary_pattern_reader_.VerifiedFor(host, binary_pattern_context_)) {
                if (!binary_pattern_context_.revision || !pattern_assembler_.Snapshot() ||
                    publication_.NeedsReadback())
                    pattern_assembler_.InstallConfirmed(*snapshot);
                preview_.BinaryReadback(*snapshot, binary_pattern_published_,
                                        binary_pattern_context_.revision, binary_pattern_pending_);
            }
            snapshot_failed_ = false;
            snapshot_requested_ = true;
            if (publication_.NeedsReadback())
                if (const auto* snapshot = binary_pattern_reader_.VerifiedFor(host, binary_pattern_context_))
                    publication_.Verify(*snapshot);
            if (startup_applied_ && !startup_failed_) startup_done_ = true;
            complete(BinaryStartup::Ready);
        } else if (result != SnapshotAssemblyStatus::Receiving) {
            snapshot_failed_ = true;
            complete(BinaryStartup::PatternState);
        }
        return true;
    }
    case BinaryStartup::RuntimePattern: {
        const auto query = file_action_ == FileAction::Load ?
            BinaryStorage::Query{BinaryStorage::Operation::RestoreRuntimePattern} :
            file_action_ == FileAction::Pattern ?
            BinaryRuntimePatternQuery(pattern_load_path_,
                pattern_load_path_ ? std::string_view(pattern_pending_path_) : file_pattern_.stem) :
            BinaryRuntimePatternQuery(false, startup_pattern_.stem);
        BinaryStorage::RuntimePatternReply reply;
        if (!BinaryStorage::ReadRuntimePatternReply(host, frame, request, query.operation, reply)) return false;
        if (reply.state == BinaryStorage::RuntimePatternState::Submitted) return true;
        if (reply.state == BinaryStorage::RuntimePatternState::Applied) {
            startup_applied_ = true;
            startup_revision_ = reply.publication;
            pattern_assembler_.Clear();
            complete(BinaryStartup::PatternState);
        } else {
            complete(BinaryStartup::Ready);
            RejectBinaryRuntimePattern(PatternFileResultName(reply.result));
        }
        return true;
    }
    case BinaryStartup::Ready:
        return false;
    }
    return false;
}

bool BringUpSerial::ReceiveBinaryDiagnostics(const BroTracker::BinaryUsb::Frame& frame) {
    using namespace BroTracker::BinaryTransport;
    auto& host=bulk_->BinaryHost();
    if(binary_diagnostics_request_ && frame.request==binary_diagnostics_request_) {
        Diagnostics diagnostics;
        if(!ReadDiagnostics(host,frame,binary_diagnostics_request_,diagnostics))return false;
        binary_diagnostics_request_=0;
        midi_health_at_=diagnostic_now_;
        midi_supported_=true;
        midi_output_state_=diagnostics.midi_output;
        BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Teensy diagnostics",
            "SD reads=%u errors=%u p99_us=%u max_us=%u audio_blocks=%u peak_audio_blocks=%u MIDI queued=%u late=%u overflow=%u",
            diagnostics.reads,diagnostics.io_errors,diagnostics.p99_us,diagnostics.max_read_us,
            diagnostics.audio_blocks,diagnostics.peak_audio_blocks,
            diagnostics.midi_queued,diagnostics.midi_late,diagnostics.midi_overflow);
        return true;
    }
    if(frame.message!=BroTracker::BinaryUsb::Message::StartupReport)return false;
    Preparation preparation;
    Inspection inspection;
    InspectionTotal total;
    if(ReadPreparation(host,frame,preparation)) {
        BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Teensy WAV preparation",
            "path=%.*s status=%u validation=%u frames=%" PRIu64 " rate=%u",
            int(preparation.path.size()),preparation.path.data(),unsigned(preparation.status),
            unsigned(preparation.validation),preparation.frames,preparation.sample_rate);
        return true;
    }
    if(ReadInspection(host,frame,inspection)) {
        BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Teensy WAV inspection",
            "path=%.*s status=%u validation=%u frames=%" PRIu64 " rate=%u",
            int(inspection.path.size()),inspection.path.data(),unsigned(inspection.open_status),
            unsigned(inspection.validation),inspection.metadata.frames,inspection.metadata.sample_rate);
        return true;
    }
    if(!ReadInspectionTotal(host,frame,total))return false;
    BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Teensy WAV inspection",
        "total_valid=%u pcm_bytes=%" PRIu64,unsigned(total.valid),total.bytes);
    return true;
}

void BringUpSerial::ServiceBinaryDiagnostics(uint32_t now) {
    using namespace BroTracker::BinaryTransport;
    if(!log_ || !BroTracker::HostDebugLogging())return;
    auto& host=bulk_->BinaryHost();
    if(binary_diagnostics_request_) {
        if(now-binary_diagnostics_at_>=5000) {
            host.FinishPattern(binary_diagnostics_request_);
            binary_diagnostics_request_=0;
        }
        return;
    }
    if(binary_diagnostics_sent_)return;
    const auto id=host.IssuePattern();
    if(!id)return;
    if(!WriteCommand(host,bulk_->BinaryPacket(),id,{Operation::Diagnostics})) {
        host.FinishPattern(id);
        return;
    }
    binary_diagnostics_request_=id;
    binary_diagnostics_at_=now;
    binary_diagnostics_sent_=true;
}

bool BringUpSerial::ReceiveBinaryMidiDelay(const BroTracker::BinaryUsb::Frame& frame,uint32_t now) {
    using namespace BroTracker::BinaryTransport;
    const auto id=binary_midi_delay_request_;
    if(!id || frame.request!=id)return false;
    auto& host=bulk_->BinaryHost();
    DeviceStatus state;
    if(!ReadDeviceStatus(host,frame,id,binary_midi_delay_operation_,state))return false;
    binary_midi_delay_request_=0;
    if(!priority_stop_pending_)
        midi_delay_.BinaryResponse(state.midi_delay_intent,state.midi_delay_effective,state.condition,now);
    return true;
}

bool BringUpSerial::ServiceBinaryMidiDelay(uint32_t now) {
    using namespace BroTracker;
    midi_delay_.Tick(now);
    auto& host=bulk_->BinaryHost();
    if(binary_midi_delay_request_) {
        if(now-binary_midi_delay_at_<6000)return false;
        host.FinishPattern(binary_midi_delay_request_);
        binary_midi_delay_request_=0;
    }
    if(midi_delay_.Ready() || !AudioTransportReady())return false;
    const auto id=host.IssuePattern();
    if(!id)return false;
    const auto route=!std::strcmp(audio_active_,"bridge")?AudioOutputChoice::Bridge:AudioOutputChoice::Default;
    if(!midi_delay_.Begin(now,true,route,MidiRecoveryStopped())) {
        host.FinishPattern(id);
        return false;
    }
    using namespace BinaryTransport;
    const auto operation=midi_delay_.BinarySet()?Operation::MidiDelaySet:Operation::MidiDelayGet;
    if(!WriteCommand(host,bulk_->BinaryPacket(),id,{operation,midi_delay_.BinarySet()?midi_delay_.BinaryIntent():0})) {
        host.FinishPattern(id);
        return false;
    }
    binary_midi_delay_request_=id;
    binary_midi_delay_operation_=operation;
    binary_midi_delay_at_=now;
    return true;
}

bool BringUpSerial::RequestBinaryStartup(std::uint32_t now) {
    using namespace BroTracker;
    if (binary_startup_ == BinaryStartup::Ready) {
        if (!startup_attempted_ && MidiRecoveryStopped() &&
            (file_action_ == FileAction::Test || file_action_ == FileAction::Pattern || file_action_ == FileAction::Load))
            binary_startup_ = BinaryStartup::RuntimePattern;
        else if ((next_refresh_ || pattern_target_.BinaryRefreshRequested() || preview_.NeedsStatus()) &&
                 !binary_publication_request_ && !preview_.TransferBusy() &&
                 !pattern_target_.Sending())
            binary_startup_ = BinaryStartup::PatternState;
        else return false;
    }
    auto& host = bulk_->BinaryHost();
    if (binary_startup_request_) {
        if (now - binary_startup_at_ < kPatternSnapshotTimeoutMs) return true;
        if (binary_startup_ == BinaryStartup::Audio) {
            host.FinishPattern(binary_startup_request_);
            binary_startup_request_ = 0;
            audio_supported_ = audio_failed_ = true;
            audio_failure_reason_ = "Audio selection result unconfirmed";
            binary_startup_ = BinaryStartup::Metadata;
            return true;
        }
        host.FinishPattern(binary_startup_request_);
        binary_startup_request_ = 0;
        binary_pattern_reader_.Cancel();
        if (binary_startup_ == BinaryStartup::RuntimePattern) {
            // Admission may already have reached the audio owner.
            Disconnect("Binary runtime Pattern result timed out; application unconfirmed");
            return true;
        }
        if (binary_startup_ == BinaryStartup::PatternRead) binary_startup_ = BinaryStartup::PatternState;
    }
    const auto id = host.IssuePattern();
    if (!id) return true;
    auto& packet = bulk_->BinaryPacket();
    bool written = false;
    switch (binary_startup_) {
    case BinaryStartup::Audio:
        written = BinaryTransport::WriteCommand(host, packet, id,
            {BinaryTransport::Operation::AudioSelect,
             uint32_t(audio_preference_) | (swap_channels_preference_ ? 4u : 0u)});
        break;
    case BinaryStartup::Metadata:
        written = BinarySession::WriteCommand(host, packet, id, {BinarySession::Operation::StartupMetadata});
        break;
    case BinaryStartup::Lineage:
        written = BinarySession::WriteCommand(host, packet, id, {BinarySession::Operation::State});
        break;
    case BinaryStartup::SdStatus:
        written = BinaryStorage::WriteQuery(host, packet, id, {BinaryStorage::Operation::SdStatus});
        break;
    case BinaryStartup::PatternState:
        BinaryPattern::WriteQuery(packet, id, 0);
        written = host.StampPattern(packet.frame);
        break;
    case BinaryStartup::PatternRead:
        if (binary_pattern_reader_.BeginRead(host, id, binary_pattern_context_, now)) {
            BinaryPattern::WriteRead(packet, id, binary_pattern_context_);
            written = host.StampPattern(packet.frame);
            if (!written) binary_pattern_reader_.Cancel();
        }
        break;
    case BinaryStartup::RuntimePattern: {
        const auto query = file_action_ == FileAction::Load ?
            BinaryStorage::Query{BinaryStorage::Operation::RestoreRuntimePattern} :
            file_action_ == FileAction::Pattern ?
            BinaryRuntimePatternQuery(pattern_load_path_,
                pattern_load_path_ ? std::string_view(pattern_pending_path_) : file_pattern_.stem) :
            BinaryRuntimePatternQuery(false, startup_pattern_.stem);
        written = BinaryStorage::WriteQuery(host, packet, id, query);
        if (written) startup_attempted_ = true;
        else RejectBinaryRuntimePattern("Invalid runtime Pattern request");
        break;
    }
    case BinaryStartup::Ready:
        break;
    }
    if (written) {
        binary_startup_request_ = id;
        binary_startup_at_ = now;
    } else {
        packet.frame = {};
        host.FinishPattern(id);
    }
    return true;
}

bool BringUpSerial::ReceiveBinaryPublication(const BroTracker::BinaryUsb::Frame& frame, uint32_t now) {
    using namespace BroTracker;
    auto& host = bulk_->BinaryHost();
    BinaryPattern::Notice notice;
    if (BinaryPattern::ReadNotice(host, frame, notice)) {
        if (notice.phase == PatternRequest::Preview || notice.phase == PatternRequest::PreviewApplied ||
            notice.phase == PatternRequest::PreviewSuperseded || notice.phase == PatternRequest::PreviewOutgoing) {
            if ((!notice.activation || notice.activation == preview_.Context()) &&
                notice.identity == preview_.RequestIdentity()) {
                if (notice.result != PatternPlayerStatus::Success) {
                    preview_.BinaryRejected(true);
                    next_refresh_ = true;
                } else if (notice.phase == PatternRequest::Preview)
                    preview_.BinaryAccepted(notice.identity, now);
                else {
                    preview_.BinaryApplied(notice.identity);
                    next_refresh_ = true;
                }
            }
            if (notice.phase != PatternRequest::PreviewOutgoing) return true;
        }
        if (notice.phase == PatternRequest::Replace && notice.identity == publication_.Identity()) {
            if (notice.result == PatternPlayerStatus::Success) {
                if (publication_.Applied(notice.identity, now)) next_refresh_ = true;
            } else publication_.BinaryRejected(true);
            return true;
        }
        if (frame.request && (frame.request != binary_target_query_ || notice.identity != binary_target_queried_))
            return false;
        if (BinaryPattern::ReconcileTarget(pattern_target_, notice)) {
            if (frame.request) {
                host.FinishPattern(frame.request);
                binary_target_query_ = 0;
            }
            if (notice.phase == PatternRequest::TransitionCommitted && !notice.historical_done)
                binary_checkpoint_state_current_ = false;
            return true;
        }
    }
    if (binary_target_query_ && frame.request == binary_target_query_) {
        BinaryUsb::Result result;
        BroTracker::PublicationStatus status;
        if (!BinaryPattern::ReadStatus(host, frame, binary_target_queried_, result, status)) return false;
        pattern_target_.AcceptFeedback({TargetPhase::Unknown, binary_target_queried_});
        host.FinishPattern(binary_target_query_);
        binary_target_query_ = 0;
        return true;
    }
    if (!binary_publication_request_ || frame.request != binary_publication_request_) return false;
    BinaryUsb::Result result;
    BroTracker::PublicationStatus status;
    const bool target = binary_publication_kind_ == BinaryPattern::Kind::Target;
    const bool preview = binary_publication_kind_ == BinaryPattern::Kind::Preview ||
        binary_publication_kind_ == BinaryPattern::Kind::Sparse;
    auto feedback = pattern_target_.Request();
    if (!BinaryPattern::ReadStatus(host, frame,
            target ? feedback.request : preview ? preview_.RequestIdentity() : publication_.Identity(),
                                   result, status)) return false;
    if (result == BinaryUsb::Result::Accepted && status == PublicationStatus::Receiving &&
        !binary_publication_commit_) {
        binary_publication_open_ = true;
        if (target) {
            feedback.phase = TargetPhase::Receiving;
            pattern_target_.AcceptFeedback(feedback);
        }
        return true;
    }
    if (binary_publication_commit_) {
        if (target) pattern_target_.BinaryCommitQueued();
        else if (preview) preview_.BinaryCommitQueued();
        else publication_.BinaryCommitQueued();
    }
    host.FinishPattern(binary_publication_request_);
    binary_publication_request_ = 0;
    const bool submitted = result == BinaryUsb::Result::Completed && status == PublicationStatus::Ready &&
        binary_publication_commit_;
    if (target) {
        feedback.phase = submitted ? TargetPhase::Submitted :
            result == BinaryUsb::Result::Busy ? TargetPhase::Busy :
            result == BinaryUsb::Result::OutcomeUnknown ? TargetPhase::Unknown : TargetPhase::Rejected;
        pattern_target_.AcceptFeedback(feedback);
        if (!submitted) next_refresh_ = true;
    } else if (preview) {
        if (submitted) preview_.BinarySubmitted();
        else {
            preview_.BinaryRejected(result == BinaryUsb::Result::OutcomeUnknown ||
                status == PublicationStatus::StaleBase);
            next_refresh_ = true;
        }
    } else if (submitted)
        publication_.Submitted(publication_.Identity());
    else {
        publication_.BinaryRejected(result == BinaryUsb::Result::OutcomeUnknown);
        next_refresh_ = true;
    }
    binary_publication_commit_ = false;
    return true;
}

bool BringUpSerial::ServiceBinaryPublication(uint32_t now) {
    using namespace BroTracker;
    using namespace BinaryPattern;
    auto& host = bulk_->BinaryHost();
    auto& packet = bulk_->BinaryPacket();
    if (binary_publication_commit_) {
        if (binary_publication_kind_ == Kind::Target) pattern_target_.BinaryCommitQueued();
        else if (binary_publication_kind_ == Kind::Preview || binary_publication_kind_ == Kind::Sparse)
            preview_.BinaryCommitQueued();
        else publication_.BinaryCommitQueued();
    }
    const auto previous = publication_.Phase();
    publication_.Tick(now);
    if (previous != publication_.Phase() && publication_.NeedsReadback()) next_refresh_ = true;
    pattern_target_.BinaryTick(now);
    const auto previous_preview = preview_.Phase();
    preview_.Tick(now);
    if (previous_preview != preview_.Phase() && preview_.Recovering()) next_refresh_ = true;
    if (binary_target_query_ && now - binary_target_query_at_ >= kHostPublicationTimeoutMs) {
        host.FinishPattern(binary_target_query_);
        binary_target_query_ = 0;
    }
    const bool target = binary_publication_request_ ? binary_publication_kind_ == Kind::Target :
        pattern_target_.Sending();
    if (!binary_publication_request_ && !target && !publication_.Blocking() && !exit_requested_ &&
        StartupPatternReady() && !publish_queued_ && !BttLoading() && !BttSaveInProgress()) {
        const auto* baseline = btt_restore_snapshot_.Snapshot();
        const bool reconciliation = tune_reconciliation_.armed &&
            pattern_target_.Matches(tune_reconciliation_.activation);
        const bool allowed = explicit_context_edit_ || reconciliation ||
            (!ContextEditorHeld() && !btt_mismatch_ && (!continuity_pending_ || continuity_auto_));
        if (baseline && allowed && !binary_pattern_pending_ &&
            preview_.TryBegin(*baseline, now, contextual_full_)) {
            contextual_full_ = false;
            if (reconciliation) {
                tune_reconciliation_.edit = preview_.RequestIdentity();
                tune_reconciliation_.armed = false;
            }
        }
    }
    const bool preview = binary_publication_request_ ?
        binary_publication_kind_ == Kind::Preview || binary_publication_kind_ == Kind::Sparse :
        !target && preview_.Sending() && !publication_.Blocking();
    const bool sending = target ? pattern_target_.Sending() :
        preview ? preview_.Sending() :
        publication_.Phase() == HostPublicationPhase::Sending;
    if (!sending) {
        const bool waiting = target ? pattern_target_.Busy() :
            preview ? preview_.TransferBusy() :
            publication_.Phase() == HostPublicationPhase::Waiting;
        if (binary_publication_request_ && !waiting) {
            host.FinishPattern(binary_publication_request_);
            binary_publication_request_ = 0;
            binary_publication_commit_ = false;
            next_refresh_ = true;
        }
        const auto target_query = pattern_target_.BinaryQuery();
        if (!binary_target_query_ && target_query && !binary_publication_request_) {
            const auto id = host.IssuePattern();
            if (!id) return false;
            WriteQuery(packet, id, target_query);
            if (!host.StampPattern(packet.frame)) {
                packet.frame = {};
                host.FinishPattern(id);
                return false;
            }
            pattern_target_.BinaryQuerySent(now);
            binary_target_query_ = id;
            binary_target_queried_ = target_query;
            binary_target_query_at_ = now;
            return true;
        }
        return false;
    }
    const auto& pattern = target ? pattern_target_.Frozen() :
        preview ? preview_.BinaryFrozen() : publication_.Frozen();
    const unsigned sparse = preview ? preview_.BinarySparseCount() : 0;
    if (!binary_publication_request_) {
        const auto id = host.IssuePattern();
        if (!id) return true;
        Begin begin;
        begin.base = binary_pattern_context_;
        begin.identity = target ? pattern_target_.Request().request :
            preview ? preview_.RequestIdentity() : publication_.Identity();
        begin.rows = pattern.active_rows;
        begin.channels = pattern.active_channels;
        begin.tempo = target || preview ? 0 : publication_.FrozenTempo();
        if (target) {
            begin.kind = Kind::Target;
            begin.target_pattern = pattern_target_.Request().pattern;
            begin.entry = uint8_t(pattern_target_.Entry());
            if (binary_stopped_target_) begin.tempo = kActivateStopped;
        } else if (preview) {
            begin.kind = sparse ? Kind::Sparse : Kind::Preview;
            if (sparse) {
                begin.rows = begin.channels = 0;
                begin.count = uint16_t(sparse);
            }
        }
        WriteBegin(packet, id, begin);
        binary_publication_request_ = id;
        binary_publication_kind_ = begin.kind;
        binary_publication_hash_ = BeginHash(begin);
        binary_publication_cells_ = 0;
        binary_publication_open_ = false;
    } else {
        if (!binary_publication_open_) return true;
        const unsigned total = sparse ? sparse : unsigned(pattern.active_rows) * pattern.active_channels;
        if (binary_publication_cells_ < total) {
            if (sparse) {
                SparsePreviewCell cells[kCellsPerBlock];
                const auto count = std::min(kCellsPerBlock, total - binary_publication_cells_);
                for (unsigned i = 0; i < count; ++i)
                    cells[i] = preview_.BinarySparseCell(binary_publication_cells_ + i);
                if (WriteSparse(packet, binary_publication_request_, cells, binary_publication_cells_,
                                count, binary_publication_hash_)) binary_publication_cells_ += count;
            } else binary_publication_cells_ += WriteBlock(packet, binary_publication_request_, pattern,
                binary_publication_cells_, Message::PatternBlock, binary_publication_hash_);
        } else {
            WriteCommit(packet, binary_publication_request_, binary_publication_hash_);
            binary_publication_commit_ = true;
            if(btt_load_==BttLoad::PatternImport)btt_submitted_=true;
        }
    }
    if (!host.StampPattern(packet.frame)) {
        packet.frame = {};
        host.FinishPattern(binary_publication_request_);
        binary_publication_request_ = 0;
        binary_publication_commit_ = false;
        if (target) pattern_target_.StopRequested();
        else if (preview) preview_.BinaryRejected(false);
        else publication_.BinaryRejected(false);
        next_refresh_ = true;
    }
    return true;
}

void BringUpSerial::ServiceBinarySerial(std::uint32_t now) {
    using namespace BroTracker::BinaryTransport;
    if (!opened_) {
        using OpenState = SerialTransport::OpenState;
        OpenState state;
        if (port_opening_) state = transport_->OpenProgress();
        else {
            if (attempted_ && now - last_attempt_ < 1000) return;
            attempted_ = true;
            state = transport_->RequestOpen(log_, test_device_);
        }
        port_opening_ = state == OpenState::Opening;
        if (port_opening_) return;
        last_attempt_ = now;
        if (state == OpenState::Failed) return;
        opened_ = true;
    }
    bulk_->Poll(now);
    if (!transport_->Healthy()) { Disconnect(transport_->Error()); return; }
    if (!bulk_->Framed()) return;
    waveform_.Tick(now, Playing());
    if (priority_stop_pending_ && now - priority_stop_at_ >= 6000) {
        Disconnect("Priority STOP acknowledgment timeout; execution unconfirmed");
        return;
    }
    if (binary_transport_request_ && now - sent_at_ >= 6000) {
        Disconnect("Binary transport result timeout");
        return;
    }
    ServiceExit(now);
    if (priority_stop_pending_ || binary_transport_request_ || !bulk_->BinaryTxIdle()) return;
    auto& host = bulk_->BinaryHost();
    auto& packet = bulk_->BinaryPacket();
    const bool checkpoint_status_due = direct_cap_ && !binary_checkpoint_state_current_ &&
        (checkpoint_on_stop_ || file_action_==FileAction::Session ||
         (exit_requested_ && !exit_done_ && exit_phase_ == ExitPhase::Readiness));
    if (!checkpoint_status_due && !checkpoint_on_stop_ && !exit_requested_ &&
        connected_ && (wall_clock_.BinaryRequestPending() || wall_clock_.NeedsSet())) {
        wall_clock_.BinaryCommand(host, packet, now, BroTracker::ReadOsClock);
        return;
    }
    if (connected_ && !exit_requested_ && RequestBinaryStartup(now)) return;
    if (connected_ && !exit_requested_ && ServiceBinaryMidiDelay(now)) return;
    if (connected_ && ServiceVisitVerification(now)) return;
    if (connected_ && ServiceBinaryVisit(now)) return;
    const bool may_restart = restart_cap_ && ProtectedTuneUnavailable() &&
        session_lineage_persisted_ && btt_restore_snapshot_.Snapshot();
    if (connected_ && !exit_requested_ && !btt_restore_offered_ && !btt_restore_survived_ &&
        !btt_working_.Ready() && !BttLoading() &&
        ((boot_session_valid_ && !btt_restore_hold_) || may_restart) &&
        binary_checkpoint_state_current_ && AudioTransportReady() && MidiRecoveryStopped()) {
        btt_restore_offered_ = true;
        StartBttRestore(now);
    }
    if (ServiceBinaryLoadCancel(now)) return;
    if (ServiceBinaryBttRestore(now)) return;
    if (ServiceBinaryPatternImport(now)) return;
    if (ServiceBinaryCheckpoint(now)) return;
    if (ServiceBinaryNamedSave(now)) return;
    if (ServiceBinaryStandaloneSave(now)) return;
    if (ServiceBinaryPublication(now)) return;
    Command next = transport_queued_;
    if (start_queued_) next = Command::Start;
    const bool restart_status_due = connected_ && !exit_requested_ && !btt_restore_offered_ &&
        !btt_restore_survived_ && !btt_working_.Ready() && !binary_checkpoint_state_current_ &&
        (may_restart || (boot_session_valid_ && !btt_restore_hold_));
    if (next == Command::None && (!connected_ || checkpoint_status_due ||
        restart_status_due || tempo_.NeedsRead(now) || mute_.NeedsRead(now) ||
        volume_.NeedsRead(now) || gains_.NeedsRead(now) || now - sent_at_ >= 1000))
        next = Command::Status;
    if (next == Command::None) {
        if (connected_ && !PublicationBusy() && !BttLoading() && !BttSaveInProgress()) {
            BroTracker::BinaryTransport::Command setting;
            if (!exit_requested_ && (volume_.Sending() || volume_.Begin()))
                setting = {Operation::Volume,volume_.BinaryValue()};
            else if (tempo_.Sending() || tempo_.Begin())
                setting = {Operation::Tempo,tempo_.BinaryValue()};
            else if (mute_.Sending() || mute_.Begin())
                setting = {Operation::Mute,mute_.BinaryValue()};
            else if (!exit_requested_ && (gains_.Sending() || gains_.Begin(now))) {
                setting.operation = Operation::Gains;
                setting.gains = gains_.BinaryValue();
            }
            if (setting.operation != Operation::Query) {
                const auto request = host.IssuePattern();
                if (!request) return;
                if (WriteCommand(host, packet, request, setting)) {
                    switch(setting.operation) {
                    case Operation::Volume: volume_.BeforeWrite(now); volume_.LineComplete(); break;
                    case Operation::Tempo: tempo_.BeforeWrite(now); tempo_.LineComplete(); break;
                    case Operation::Mute: mute_.BeforeWrite(now); mute_.LineComplete(); break;
                    case Operation::Gains: gains_.BeforeWrite(now); gains_.LineComplete(); break;
                    default: break;
                    }
                    binary_transport_request_ = request;
                    binary_transport_operation_ = setting.operation;
                    sent_at_ = now;
                    return;
                }
                host.FinishPattern(request);
            }
        }
        if (connected_ && !exit_requested_) {
            ServiceBinaryAudition(now);
            if (!bulk_->BinaryTxIdle()) return;
            ServiceBinaryBrowse(now);
            if (!bulk_->BinaryTxIdle()) return;
            ServiceBinaryInstrument(now);
            if (!bulk_->BinaryTxIdle() || binary_waveform_.Next(host, packet, now)) return;
            ServiceBinaryDiagnostics(now);
            if (!bulk_->BinaryTxIdle()) return;
            wall_clock_.BinaryCommand(host, packet, now, BroTracker::ReadOsClock);
        }
        return;
    }
    const auto operation = next == Command::Start ? Operation::Start :
        next == Command::Pause ? Operation::Pause :
        next == Command::Continue ? Operation::Continue : Operation::Query;
    const auto id = host.IssuePattern();
    if (!id) return;
    if (!WriteCommand(host, packet, id, {operation})) {
        host.FinishPattern(id);
        return;
    }
    binary_transport_operation_ = operation;
    binary_transport_request_ = id;
    pending_ = next;
    sent_at_ = now;
    start_queued_ = false;
    transport_queued_ = Command::None;
    if (next == Command::Start) start_write_attempted_ = true;
}

void BringUpSerial::ServiceSerial(std::uint32_t now)
{
#ifdef BROTRACKER_BTX_BINARY_ONLY
    ServiceBinarySerial(now);
#else
    if (bulk_->UsesBinaryUsb()) {
        ServiceBinarySerial(now);
        return;
    }
    if(priority_stop_pending_ && !priority_stop_queued_ && bulk_->PriorityStop()) {
        priority_stop_queued_=true;Log("Priority STOP queued to existing bulk control lane; owned TEXT preserved");
    }
    bulk_->Poll(now);
    if(priority_stop_pending_ && now-priority_stop_at_>=6000){Disconnect("priority STOP acknowledgment timeout; execution unconfirmed");return;}
    if(export_receiver_.Tick(now))
        BroTracker::HostLog(log_,BroTracker::HostLogLevel::Basic,"BTT export",export_receiver_.Status().c_str());
    waveform_.Tick(now,Playing());
    tempo_.Tick(now);
    mute_.Tick(now);
    volume_.Tick(now);
    gains_.Tick(now);
    publication_.Tick(now);
    preview_.Tick(now);
    if (pattern_assembler_.Tick(now) == BroTracker::SnapshotAssemblyStatus::Timeout) {
        SnapshotFailed(now);
    }
    if(snapshot_retry_pending_ && now-snapshot_retry_at_>=1000) {
        snapshot_retry_pending_=false;snapshot_requested_=false;
    }
    if(publication_.NeedsReadback() && !publication_readback_requested_ && connected_ && snapshot_version_==2)
        snapshot_requested_=false;
    if (!opened_)
    {
        using OpenState = SerialTransport::OpenState;
        OpenState state;
        if (port_opening_) {
            state = transport_->OpenProgress();
        } else {
            if (attempted_ && now - last_attempt_ < 1000) return;
            attempted_ = true;
            if(!connection_attempt_)connection_first_at_=now;
            ++connection_attempt_;
            BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Recovery attempt","trigger=%s attempt=%u elapsed_ms=%u deadline_ms=6000 operation=connect decision=attempt",btt_working_.Ready()?"retained-host-reconnect":"startup",connection_attempt_,now-connection_first_at_);
            state = transport_->RequestOpen(log_, test_device_);
        }
        port_opening_ = state == OpenState::Opening;
        if (port_opening_) return;
        last_attempt_ = now;
        if (state == OpenState::Failed) {
            BroTracker::HostLog(log_,BroTracker::HostLogLevel::Debug,"Recovery attempt","operation=connect result=unavailable decision=retry-after-1000ms; no mutation replay");
            return;
        }
        opened_ = true;
        BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Basic,"USB startup","host recognized open port host_ms=%u",now);
        Send(Command::Hello, now);
    }
    if (!transport_->Healthy()) { Disconnect(transport_->Error()); return; }
    if(tx_publication_ && tx_offset_==0 && !tx_write_attempted_ && publication_.Phase()!=BroTracker::HostPublicationPhase::Sending) {
        tx_size_=0; tx_publication_=false;
    }
    if(tx_pattern_target_ && tx_offset_==0 && !tx_write_attempted_ &&
       (!pattern_target_.Sending() || TransportPending())) {
        tx_size_=0; tx_pattern_target_=false;
    }
    if(tx_preview_ && tx_offset_==0 && !tx_write_attempted_ && (!preview_.Sending() || TransportPending())) { tx_size_=0; tx_preview_=false; }
    if(tx_tempo_ && tx_offset_==0 && !tx_write_attempted_ && TransportPending()) { tx_size_=0; tx_tempo_=false; }
    if(tx_mute_ && tx_offset_==0 && !tx_write_attempted_ && TransportPending()) { tx_size_=0; tx_mute_=false; }
    if(tx_gains_ && tx_offset_==0 && !tx_write_attempted_ && TransportPending()) { tx_size_=0; tx_gains_=false; }
    if(clock_submission_) {
        clock_submission_=false;
        if(tx_offset_==tx_size_ && pending_==Command::None && !TransportPending() && !exit_requested_ && !export_receiver_.Active()) {
            if(const auto size=wall_clock_.Command(tx_,sizeof(tx_),now,BroTracker::ReadOsClock)) {
                tx_size_=size;tx_offset_=0;
            }
        }
    }
    if (tx_offset_ < tx_size_)
    {
        TraceTxBegin();
        // An asynchronous transport may attempt transmission before reporting
        // completion. A later disconnect must conservatively report UNKNOWN.
        if (pending_ == Command::Start) start_write_attempted_ = true;
        if(tx_publication_) publication_.BeforeWrite();
        if(tx_preview_) preview_.BeforeWrite();
        if(tx_pattern_target_) pattern_target_.BeforeWrite();
        if(tx_mute_) mute_.BeforeWrite(now);
        if(tx_volume_)volume_.BeforeWrite(now);
        if(tx_gains_) gains_.BeforeWrite(now);
        if(tx_tempo_) tempo_.BeforeWrite(now);
        tx_write_attempted_=true;
        const auto count = transport_->Write(tx_ + tx_offset_, tx_size_ - tx_offset_);
        TraceTxProgress(count);
        write_backpressure_=count >= 0 && static_cast<unsigned>(count) < tx_size_ - tx_offset_;
        if (count > 0)
        {
            tx_offset_ += count;
            if (tx_offset_ == tx_size_) {
                tx_write_attempted_=false;
                if(BroTracker::HostDebugLogging() || std::strncmp(tx_,"BTWAVE1 ",8))Log("TX complete:", tx_);
                if(tx_publication_) { publication_.LineComplete(); tx_publication_=false; }
                if(tx_preview_) { preview_.LineComplete(); tx_preview_=false; }
                if(tx_pattern_target_) { pattern_target_.LineComplete(); tx_pattern_target_=false; }
                if(tx_mute_) {mute_.LineComplete();tx_mute_=false;}
                if(tx_volume_){volume_.LineComplete();tx_volume_=false;}
                if(tx_gains_) { gains_.LineComplete(); tx_gains_=false; }
                if(tx_tempo_) { tempo_.LineComplete(); tx_tempo_=false; }
            }
        }
        else if (count < 0)
        { Disconnect(transport_->Error()); return; }
    }
    // One full CAP 3 reply fits in this service budget. Framing state
    // survives short reads and the budget boundary.
    // A small RX quantum also bounds synchronous Debug log work per pass.
    char received[256];
    for (unsigned remaining = sizeof(received); remaining;) {
        const int count = transport_->Read(received, remaining);
        if (count < 0) { Disconnect(transport_->Error()); return; }
        if (count == 0) break;
        remaining -= static_cast<unsigned>(count);
        for (int i = 0; i < count; ++i) {
            const char c = received[i];
            if (c == '\n')
            {
                // Permit CRLF, but preserve embedded CR for strict field rejection.
                if (used_ && line_[used_ - 1] == '\r') --used_;
                line_[used_] = '\0';
                // WAV items may exceed the established 255-byte RX limit. Correlation
                // happens in OnLine so late items from cancelled lists are harmless;
                // preserve malformed snapshot/preview handling for every other line.
                if(used_>=256) {
                    if(std::strncmp(line_,"BTWAVE1 ",8) && (used_>=BroTracker::kPathProtocolCapacity ||
                        (std::strncmp(line_,"BTBTT1 CONTEXT 1 ",17) && std::strncmp(line_,"BTSTORE1 WAVITEM ",16) && std::strncmp(line_,"BTSTORE1 WAVDIR ",15) &&
                        std::strncmp(line_,"BTINS1 STATE 3 ",15))))overflow_=true;
                }
                if (overflow_)
                {
                    Log("RX error: overlong line discarded");
                    if(!std::strncmp(line_,"BTBTT1 EXPORT",13))export_receiver_.Cancel();
                    // Conservatively cancel staging, but never touch applied transport,
                    // position or a previously committed snapshot.
                    if(std::strncmp(line_,"BTGAIN1",7) && std::strncmp(line_,"BTWAVE1 ",8)) {
                        if(preview_.Supported()) preview_.ReadFailure();
                        if (pattern_assembler_.Active())
                        { pattern_assembler_.Cancel(); snapshot_failed_ = true; publication_.ReadbackFailed(); }
                    }
                }
                else OnLine(now);
                if(!opened_) return;
                used_ = 0;
                overflow_ = false;
            }
            else if (c == '\0') overflow_ = true;
            else if (used_ + 1 < sizeof(line_)) line_[used_++] = c;
            else overflow_ = true;
        }
    }
    if(audition_waiting_ && now-audition_sent_at_>=BroTracker::kWavAuditionTimeoutMs) {
        CancelWavAudition();
        audition_error_="Audition preparation timed out";
    }
    waveform_.Tick(now,Playing()); // Apply new transport acknowledgements before granting a credit.
    ServiceBttRestoreDeadline(now);
    ServiceExit(now);
    if(BttLoading()){
        // Priority STOP must not wait behind restoration/download control traffic.
        if(stop_queued_ && pending_==Command::Status && tx_offset_==tx_size_)pending_=Command::None;
        if(stop_queued_ && pending_==Command::None && tx_offset_==tx_size_){Send(Command::Stop,now);stop_queued_=false;}
        else ServiceBttLoad(now);
        return;
    }
    if(pattern_import_cancel_ && pending_==Command::None && tx_offset_==tx_size_) {
        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 PREADCANCEL 1 %u\n",pattern_import_cancel_);
        tx_offset_=0;tx_write_attempted_=false;pattern_import_cancel_=0;return;
    }
    // Transport outranks informational STATUS. Finish its line, but do not wait
    // for its reply. STATE received during transport is ignored above; ACKs differ.
    if (pending_ == Command::Status && (transport_queued_ != Command::None || stop_queued_ || start_queued_) && tx_offset_ == tx_size_)
        pending_ = Command::None;

    if(pending_==Command::Audio && now-sent_at_>=6000 && tx_offset_==tx_size_) {
        audio_confirmed_=false;audio_failed_=true;audio_failure_reason_="acknowledgment timeout; not retrying this connection";
        start_queued_=false;pending_=Command::None;Log("audio selection ERROR: acknowledgment timeout; not retrying this session");
    }
    if((pending_==Command::Storage || pending_==Command::StorageReady) &&
        !(exit_requested_ && file_action_==FileAction::Session && pending_==Command::StorageReady) &&
        now-sent_at_>=15000) {
        if(pending_==Command::StorageReady)load_rejected_=editor_seen_;
        if(exit_requested_)FailExit("Storage readiness timed out; SAVE was not sent.");
        else startup_failed_=true;
        file_action_=FileAction::None;pending_=Command::None;Log("SD startup pattern ERROR: timeout; not retrying");
        if(tx_offset_!=tx_size_) {Disconnect("partial storage command; outcome unknown");return;}
    }
    if((file_action_==FileAction::Save || file_action_==FileAction::Session || file_action_==FileAction::PatternSave) && pending_!=Command::File && !(btt_save_session_ && BttSaveInProgress()) && now-file_requested_at_>=15000) {
        const char* reason="Save not sent: working edits/tempo could not be verified; current work retained";
        if(exit_requested_) {
            if(tempo_.Supported() && !tempo_.Synchronized())reason="SAVE not sent: latest tempo was not acknowledged.";
            else if(exit_phase_==ExitPhase::Readiness && session_ready_required_ && !session_storage_ready_)
                reason="Storage readiness timed out; SAVE was not sent.";
            else if(mute_.Supported() && !mute_.Synchronized())reason="SAVE not sent: channel mute state was not acknowledged.";
            else reason=preview_.Supported()?preview_.Status():"SAVE not sent: working Pattern could not be verified.";
        }
        std::snprintf(file_status_,sizeof(file_status_),"%s",reason);
        if(pending_==Command::StorageReady) {
            if(tx_offset_!=tx_size_) {Disconnect("partial session readiness command; save not confirmed");return;}
            pending_=Command::None;
        }
        Log("File ERROR:",file_status_);file_action_=FileAction::None;
        if(exit_requested_)FailExit(file_status_);
    }
    if(pending_==Command::File && now-sent_at_>=15000) {
        if(file_action_==FileAction::Session)session_save_uncertain_=true;
        std::strcpy(file_status_,file_action_==FileAction::PatternSave?
            "Pattern Save outcome uncertain: timed out; inspect device files before retry":
            "Save outcome uncertain: timed out; inspect device files before retry");
        Log("File ERROR:",file_status_);file_action_=FileAction::None;pending_=Command::None;
        if(exit_requested_)FailExit(file_status_);
    }
    if(PatternListBusy() && now-list_started_>=10000) {
        list_queued_=list_pending_=false;list_ready_=false;std::strcpy(list_status_,"Pattern list timed out; refresh to retry");
        if(pending_==Command::List) {pending_=Command::None;if(tx_offset_!=tx_size_){Disconnect("partial list command");return;}}
    }
    midi_delay_.Tick(now);
    if (pending_ != Command::None && pending_!=Command::List && pending_!=Command::File && pending_!=Command::Storage && pending_!=Command::StorageReady && now - sent_at_ >= 6000)
    { Disconnect("command/handshake timeout; execution unconfirmed"); return; }
    ServiceHostCheckpoint(now);
    ServiceBttSave(now);
    if(BttSaveInProgress()) {
        // Keep priority STOP and the existing serial owner; do not interleave
        // preview/session/file mutations with this explicit named-save workflow.
        if(pending_==Command::None && tx_offset_==tx_size_) {
            if(stop_queued_){Send(Command::Stop,now);stop_queued_=false;}
            else if(target_client_.Active()) {
                if(const auto n=target_client_.Command(tx_,sizeof(tx_))){tx_size_=n;tx_offset_=0;tx_write_attempted_=false;}
            }
        }
        return;
    }
    if(export_receiver_.Active() && pending_==Command::None && tx_offset_==tx_size_) {
        if(stop_queued_){Send(Command::Stop,now);stop_queued_=false;}
        else if(const auto n=export_receiver_.Command(tx_,sizeof(tx_),now)){tx_size_=n;tx_offset_=0;}
        return;
    }
    if(connected_ && pattern_target_.supported && !TransportPending() && pending_==Command::None &&
       tx_offset_==tx_size_ && !publication_.Blocking()) {
        if(preview_.NeedsContextState()) pattern_target_.Refresh();
        if(now-target_status_at_>=1000) { pattern_target_.Refresh(); target_status_at_=now; }
        if(device_facts_valid_) {
            if(const auto size=pattern_target_.Command(device_facts_.boot,tx_,sizeof(tx_),now,bulk_->Framed())) {
                tx_size_=static_cast<unsigned>(size); tx_offset_=0;
                tx_pattern_target_=pattern_target_.Sending();
                return;
            }
        }
    }
    const auto* target_state=pattern_target_.State();
    if(target_state && pattern_target_.Settled() && (target_state->protected_preview || explicit_context_edit_) &&
       !TransportPending() && pending_==Command::None && tx_offset_==tx_size_ && !pattern_assembler_.Active()) {
        if(QueuePatternPreview(now,true)) return;
    }
    if(btt_mismatch_ && !btt_restore_pending_ && AudioTransportReady() && MidiDelayReady()) {
        if(pending_==Command::None && tx_offset_==tx_size_) {
            if(stop_queued_){Send(Command::Stop,now);stop_queued_=false;}
            else if(ScopedVisitSameBoot() && SdStatus()!=SdAvailability::Unavailable &&
                    QueueInstrumentCommand(now,true)) {}
            else if(list_queued_ && FileIdle())Send(Command::List,now);
            else if(next_refresh_ || now-sent_at_>=1000)Send(Command::Status,now);
        }
        return; // Only the verified original visit can settle here.
    }
    if(connected_ && stop_queued_ && !start_queued_ && pending_==Command::None && tx_offset_==tx_size_) {
        Send(Command::Stop,now);stop_queued_=false;return;
    }
    if (pending_ == Command::None && tx_offset_ == tx_size_)
    {
        if(std::strcmp(logged_midi_delay_,MidiDelayStatus())) {
            std::snprintf(logged_midi_delay_,sizeof(logged_midi_delay_),"%s",MidiDelayStatus());Log(logged_midi_delay_);
        }
        // Confirmed boot SD failure permits communication only. In particular an
        // early queued test load or retained preview must never pass this barrier.
        if(SdStatus()==SdAvailability::Unavailable) {
            if(now-sent_at_>=1000)Send(Command::Status,now);
            return;
        }
        if(connected_ && (audition_cancel_id_ || audition_queued_)) {
            if(audition_cancel_id_) {
                tx_size_=std::snprintf(tx_,sizeof(tx_),"BTWAV1 CANCEL 1 %lu\n",(unsigned long)audition_cancel_id_);
                audition_cancel_id_=0;
            }
            else {
                audition_sent_at_=now;
                audition_waiting_=true;
                char path[BroTracker::kPathProtocolCapacity];if(path_supported_)BroTracker::EncodePathToken(audition_path_.c_str(),path,sizeof(path));else std::strcpy(path,audition_path_.c_str());
                tx_size_=std::snprintf(tx_,sizeof(tx_),"BTWAV1 PLAY %u %lu %s\n",path_supported_?2:1,(unsigned long)audition_id_,path);
                audition_queued_=false;
            }
            tx_offset_=0;
        }
        else if(connected_ && !audio_sent_ && AudioConfigurationRequired()) {
            Send(Command::Audio,now);
        }
        else if(connected_ && !stop_queued_ && transport_queued_==Command::None &&
            midi_delay_.Begin(now,audio_confirmed_ || (!midi_delay_.Supported() && AudioTransportReady()),!std::strcmp(audio_active_,"bridge")?BroTracker::AudioOutputChoice::Bridge:BroTracker::AudioOutputChoice::Default,MidiRecoveryStopped())) {
            std::size_t size=0;if(midi_delay_.FormatLine(tx_,sizeof(tx_),size)){tx_size_=size;tx_offset_=0;}
        }
        else if(btt_restore_pending_ && (!target_state || !target_state->protected_preview ||
            (restart_cap_ && !btt_working_.Ready() && !btt_restore_survived_)) && !stop_queued_ && transport_queued_==Command::None && btt_context_cap_ && download_cap_ && device_facts_valid_ && AudioTransportReady() && MidiDelayReady()) {
            if(MidiRecoveryStopped() && !pattern_assembler_.Active()){
                if(!btt_restore_readiness_ || btt_private_pending_){
                    if(now-btt_poll_>=1000){
                        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 STATUS\n");
                        tx_offset_=0;tx_write_attempted_=false;btt_poll_=now;btt_status_pending_=true;
                    }
                }else if((!pattern_target_.supported || pattern_target_.Settled()) && !FilePending() && !PatternListBusy() &&
                          (!preview_.Supported() || !preview_.TransferBusy()))StartBttRestore(now);
            }else if(now-sent_at_>=1000)Send(Command::Status,now);
        }
        else if(connected_ && MidiDelayReady() && startup_selection_enabled_ && !startup_attempted_ && !startup_failed_) {
            if((startup_fallback_ && startup_pattern_.IsNone() && !new_pattern_supported_) || !storage_supported_ || !storage_ready_supported_ || !audio_confirmed_ || snapshot_version_!=2) {
                startup_failed_=true;Log("SD startup pattern ERROR: readiness-capable storage, setup and stopped v2 firmware required");
            } else if(!startup_stop_sent_) {
                startup_stop_sent_=true;stopped_=false;Send(Command::Stop,now);
            } else if(!startup_ready_sent_) Send(Command::StorageReady,now);
            else if(startup_storage_ready_) Send(Command::Storage,now);
        }
        else if(exit_requested_ && exit_phase_==ExitPhase::Readiness && file_action_==FileAction::Session && session_ready_required_ && !session_storage_ready_ && FileIdle() && MidiRecoveryStopped() && (!tempo_.Supported() || tempo_.Synchronized()) && int32_t(now-session_retry_at_)>=0)Send(Command::StorageReady,now);
        else if((file_action_==FileAction::Save || file_action_==FileAction::Session || file_action_==FileAction::PatternSave) && FileIdle() &&
            (!exit_requested_ || exit_phase_==ExitPhase::Synchronizing) && editor_seen_ && (!preview_.Supported() || (preview_.VerifiedWorking() &&
                BroTracker::SamePattern(observed_editor_,*preview_.VerifiedWorking()))) &&
            (!tempo_.Supported() || tempo_.Synchronized()) && (!mute_.Supported() || mute_.Synchronized())) {
            // STOPPED does not imply MIDI/SD readiness. Keep this Session request
            // pending through the existing bounded READY negotiation, then save
            // the synchronized current work; unsolicited autosave is not its ACK.
            if(file_action_==FileAction::Session && session_ready_required_ && !session_storage_ready_)Send(Command::StorageReady,now);
            else if(int32_t(now-session_retry_at_)>=0)Send(Command::File,now);
        }
        else if(list_queued_ && FileIdle()) {Send(Command::List,now);}
        else if (start_queued_)
        {
            Send(Command::Start, now);
            start_queued_ = false;
        }
        else if (transport_queued_ != Command::None)
        {
            const auto command = transport_queued_; transport_queued_ = Command::None; Send(command, now);
            // Queue the write in this same service, before a host render/present.
            tx_write_attempted_=true;
            TraceTxBegin();
            const auto count = transport_->Write(tx_,tx_size_);
            TraceTxProgress(count);
            if (count > 0) { tx_offset_ = count; if(tx_offset_ == tx_size_) {tx_write_attempted_=false; Log("TX complete:",tx_);} }
            else if (count < 0) { Disconnect(transport_->Error()); return; }
        }
        else if (stop_queued_)
        {
            Send(Command::Stop, now);
            stop_queued_ = false;
        }
        else if(target_client_.Active()) {
            target_client_.Tick(now);
            if(const auto n=target_client_.Command(tx_,sizeof(tx_))){tx_size_=n;tx_offset_=0;tx_write_attempted_=false;}
        }
        else if (publication_.Phase()==BroTracker::HostPublicationPhase::Sending) {
            std::size_t length=0;
            if(publication_.FormatLine(tx_,sizeof(tx_),length)) {
                tx_size_=static_cast<unsigned>(length); tx_offset_=0; tx_publication_=true;
            }
        }
        else if (connected_ && snapshot_supported_ && !snapshot_requested_ && !restart_restoring_)
        {
            snapshot_requested_ = true;
            if(publication_.NeedsReadback()) publication_readback_requested_=true;
            if (next_snapshot_id_ == 0) snapshot_failed_ = true;
            else
            {
                const auto id = next_snapshot_id_;
                next_snapshot_id_ = id == UINT32_MAX ? 0 : id + 1;
                (void)pattern_assembler_.Request(id, now, snapshot_version_);
                static_assert(sizeof(tx_) >= sizeof("BTPATTERN1 GET 1 ") + 10 + 1,
                    "GET must fit maximum uint32 identity plus LF/NUL");
                const int written = std::snprintf(tx_, sizeof(tx_), "BTPATTERN1 GET %u %" PRIu32 "\n", snapshot_version_, id);
                if (written < 0 || static_cast<std::size_t>(written) >= sizeof(tx_))
                { pattern_assembler_.Cancel(); snapshot_failed_ = true; tx_size_ = 0; }
                else tx_size_ = static_cast<unsigned>(written);
                tx_offset_ = 0; // Independent request: never replaces a BTTEST1 ACK wait.
            }
        }
        else if(QueueInstrumentCommand(now)) {}
        else if(connected_ && identity_supported_ && !pattern_assembler_.Active() &&
            (identity_request_ || (SampleTuningSupported() && InspectedSample(identity_number_) &&
                !identity_tuning_.Valid() && !define_pending_ && now-identity_requested_at_>=1000))) {
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTINS1 GET %u %u\n",path_supported_?3u:identity_extended_?2u:1u,identity_number_-1);tx_offset_=0;identity_request_=false;
            identity_requested_at_=now;
        }
        else if(connected_ && volume_.Supported() && !pattern_assembler_.Active() &&
            (volume_.NeedsRead(now) || volume_.Sending() || volume_.Begin())) {
            if(volume_.NeedsRead(now) && !volume_.Sending()) {
                std::strcpy(tx_,"BTVOL1 GET 1\n");tx_size_=std::strlen(tx_);tx_offset_=0;volume_.ReadSent(now);
            } else {std::size_t n=0;if(volume_.FormatLine(tx_,sizeof(tx_),n)){tx_size_=n;tx_offset_=0;tx_volume_=true;}}
        }
        else if(connected_ && tempo_.Supported() && !PublicationBusy() && !pattern_assembler_.Active() &&
            (tempo_.NeedsRead(now) || tempo_.Sending() || tempo_.Begin())) {
            if(tempo_.NeedsRead(now) && !tempo_.Sending()) {
                std::strcpy(tx_,"BTTEMPO1 GET 1\n"); tx_size_=static_cast<unsigned>(std::strlen(tx_)); tx_offset_=0; tempo_.ReadSent(now);
            } else {
                std::size_t size=0; if(tempo_.FormatLine(tx_,sizeof(tx_),size)) {tx_size_=size;tx_offset_=0;tx_tempo_=true;}
            }
        }
        else if(connected_ && !PublicationBusy() && !pattern_assembler_.Active() &&
            (mute_.NeedsRead(now) || mute_.Sending() || mute_.Begin())) {
            if(mute_.NeedsRead(now) && !mute_.Sending()) {
                std::strcpy(tx_,"BTMUTE1 GET 1\n");tx_size_=std::strlen(tx_);tx_offset_=0;mute_.ReadSent(now);
            } else {
                std::size_t size=0;if(mute_.FormatLine(tx_,sizeof(tx_),size)) {tx_size_=size;tx_offset_=0;tx_mute_=true;}
            }
        }
        else if (connected_ && gains_.Supported() && !PublicationBusy() &&
            !pattern_assembler_.Active() && (!preview_.Supported() || (!preview_.TransferBusy() && !preview_.Recovering())) &&
            (gains_.NeedsRead(now) || gains_.Sending() || gains_.Begin(now))) {
            if(gains_.NeedsRead(now) && !gains_.Sending()) {
                std::strcpy(tx_,"BTGAIN1 GET 1\n"); tx_size_=static_cast<unsigned>(std::strlen(tx_));
                tx_offset_=0; gains_.ReadSent(now);
            } else {
                std::size_t length=0;
                if(gains_.FormatLine(tx_,sizeof(tx_),length)) {
                    tx_size_=static_cast<unsigned>(length); tx_offset_=0; tx_gains_=true;
                }
            }
        }
        else if (connected_ && preview_.Supported() && !publication_.Blocking() && !pattern_assembler_.Active() &&
                 (!pattern_target_.supported || (target_state && !ContextEditorHeld()))) {
            if(!QueuePatternPreview(now,false) && now-sent_at_>=1000) Send(Command::Status,now);
        }
        else if (connected_ && (next_refresh_ || now - sent_at_ >= 1000)) Send(Command::Status, now);
        if(tx_offset_==tx_size_ && pending_==Command::None && connected_ &&
           !exit_requested_ && !pattern_assembler_.Active()) {
            if(session_lineage_claim_ && !session_lineage_claim_sent_ && !Playing()) {
                session_lineage_claim_sent_=true;
                try {
                    std::random_device random;
                    char id[BroTracker::kSessionLineageSize+1];
                    for(unsigned i=0;i<4;++i)
                        std::snprintf(id+8*i,9,"%08lx",(unsigned long)std::uint32_t(random()));
                    if(BroTracker::ValidSessionLineage(id)) {
                        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTSESSION1 CLAIM 1 %s\n",id);
                        tx_offset_=0;
                    }
                } catch(const std::exception&) {
                    Log("Session lineage entropy unavailable");
                }
            } else if(wall_clock_.NeedsSet()) {
                clock_submission_=true;
            } else if(const auto size=wall_clock_.Command(tx_,sizeof(tx_),now,BroTracker::ReadOsClock)) {
                tx_size_=size;tx_offset_=0;
            } else if(const auto size=waveform_supported_?waveform_.Command(tx_,sizeof(tx_),now):0) {
                tx_size_=size;tx_offset_=0;
            }
        }
    }
#endif
}

bool BringUpSerial::RequestBttUpload(LocalPatternEditor& editor,uint32_t now) {
        BroTracker::DevTraceRequest trace(log_,"RequestBttUpload");
        const bool trace_result=[&]() -> bool {
    SyncEditor(editor,now); // Include the latest host draft before freezing bytes.
    if(!upload_cap_ || !device_facts_valid_ || !btt_working_.Ready() || UserActionsBlocked() ||
       !MidiRecoveryStopped() || !FileIdle() || FilePending() || PatternListBusy() ||
       pending_!=Command::None || tx_offset_!=tx_size_ || InstrumentCommitPending() ||
       audition_queued_ || audition_cancel_id_ || exit_requested_)return false;
    BroTracker::BttWorkingSnapshot snapshot;
    if(btt_working_.Snapshot(snapshot)!=btt::Result::Ok)return false;
    if(!bulk_->Upload(std::move(snapshot),device_facts_.boot,now))return false;
    std::strcpy(file_status_,"Uploading private BTT candidate; VERIFIED is not saved");return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestBttUpload",trace.Id());
        return trace_result;
    }
bool BringUpSerial::RequestBttTarget(const char* path,uint32_t now) {
        BroTracker::DevTraceRequest trace(log_,"RequestBttTarget");
        trace.Detail("target=%s",path?path:"(null)");
        const bool trace_result=[&]() -> bool {
    if(!target_client_.Supported() || UserActionsBlocked() || !MidiRecoveryStopped() || !FileIdle() || FilePending() ||
       PatternListBusy() || pending_!=Command::None || tx_offset_!=tx_size_ || PublicationBusy() || TransportPending() ||
       InstrumentCommitPending() || audition_queued_ || audition_cancel_id_ || exit_requested_)return false;
    return target_client_.Request(path,now);

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestBttTarget",trace.Id());
        return trace_result;
    }

bool BringUpSerial::PreparePatternTarget(const BroTracker::PatternActivation& activation,std::uint32_t pattern,unsigned entry,
                                         const BroTracker::RealtimePattern& draft,std::uint32_t now) {
    return !btt_working_.Ready() && StartPatternTarget(activation,pattern,entry,draft,now);
}

bool BringUpSerial::StartPatternTarget(const BroTracker::PatternActivation& activation,std::uint32_t pattern,unsigned entry,
                                      const BroTracker::RealtimePattern& draft,std::uint32_t now,bool stopped) {
    if(bulk_->UsesBinaryUsb() && (draft.active_rows!=32 || entry)) return false;
    const auto* state=pattern_target_.State();
    if(!pattern_target_.Matches(activation) || (!stopped && !Playing() && !Paused()) || TransportPending() ||
       PublicationBusy() || FilePending() || BttLoading() || BttSaveInProgress() || exit_requested_) return false;
    const auto used=std::max(publication_.LastIdentity(),pattern_target_.HighWater());
    if(used==UINT32_MAX || !state->next) return false;
    if(!pattern_target_.Begin(std::max(state->next,used+1),pattern,entry,draft,now)) return false;
    binary_stopped_target_=stopped;
    next_fresh_=false; next_refresh_=true;
    return true;
}

const BroTracker::RealtimePattern* BringUpSerial::ReadPatternContext(const BroTracker::PatternActivation& activation) const {
    return pattern_target_.Matches(activation) && preview_.Contextual() && preview_.Context()==activation.context ?
        preview_.VerifiedWorking() : nullptr;
}

bool BringUpSerial::EditPatternContext(const BroTracker::PatternActivation& activation,const BroTracker::RealtimePattern& draft,
                                      std::uint32_t now,bool full) {
    const auto* working=ReadPatternContext(activation);
    if(btt_working_.Ready() || !working || working->active_rows!=draft.active_rows || working->active_channels!=draft.active_channels ||
       PublicationBusy() || FilePending() || BttLoading() || BttSaveInProgress() ||
       TransportPending() || exit_requested_) return false;
    explicit_context_edit_=true;
    contextual_full_=full;
    preview_.Observe(draft,now);
    return true;
}

#ifndef BROTRACKER_BTX_BINARY_ONLY
bool BringUpSerial::QueuePatternPreview(std::uint32_t now,bool explicit_context) {
    if(preview_.NeedsStatus() || next_refresh_) {
        Send(Command::Status,now);
        return true;
    }
    std::size_t length=0;
    if(preview_.Recovering()) {
        // The working snapshot itself supplies the tempo and dimensions.
        if(!next_snapshot_id_ || !preview_.BeginRead(next_snapshot_id_,now,tx_,sizeof(tx_),length) ||
           !preview_.FormatContext(tx_,sizeof(tx_),length)) return false;
        next_snapshot_id_=next_snapshot_id_==UINT32_MAX ? 0 : next_snapshot_id_+1;
    } else {
        BroTracker::DevicePatternSnapshot contextual_baseline{};
        contextual_baseline.version=2;
        const auto* baseline=explicit_context ? &contextual_baseline : pattern_assembler_.Snapshot();
        if(explicit_context) {
            const auto* state=pattern_target_.State();
            if(tune_reconciliation_.armed && (!state || state->working || state->pending_edit || state->pending ||
                SdStatus()==SdAvailability::Unavailable)) tune_reconciliation_.armed=false;
            const bool reconcile=tune_reconciliation_.target &&
                pattern_target_.Matches(tune_reconciliation_.activation) &&
                (tune_reconciliation_.armed || preview_.Sending());
            const bool held=ContextEditorHeld() || btt_mismatch_ || continuity_pending_;
            if(!explicit_context_edit_ && held && !reconcile) return false;
            preview_.Suspend(exit_requested_ || publish_queued_);
            if(exit_requested_ || publish_queued_) return false;
        } else {
            if(!StartupPatternReady() && !continuity_auto_) return false;
            if(!preview_.Sending() && ((continuity_pending_ && (!continuity_auto_ || Playing() || Paused())) ||
                publish_queued_)) return false;
        }
        if(!preview_.Sending()) {
            if(!baseline || !preview_.TryBegin(*baseline,now,contextual_full_)) return false;
            contextual_full_=false;
            if(explicit_context && tune_reconciliation_.armed &&
               pattern_target_.Matches(tune_reconciliation_.activation)) {
                tune_reconciliation_.edit=preview_.RequestIdentity();
                tune_reconciliation_.armed=false;
            }
        }
        if(!preview_.FormatLine(tx_,sizeof(tx_),length) || !preview_.FormatContext(tx_,sizeof(tx_),length))
            return false;
        tx_preview_=true;
    }
    tx_size_=static_cast<unsigned>(length); tx_offset_=0;
    return true;
}

#endif

void BringUpSerial::RetainTuneOutgoing(std::uint32_t edit) {
    if(!tune_activation_.pattern) return;
    if(tune_outgoing_.pattern!=tune_activation_.pattern ||
       tune_outgoing_.context!=tune_activation_.activation.context) {
        tune_outgoing_={tune_activation_.pattern,tune_activation_.activation.context};
    }
    const auto pending=preview_.Contextual() && preview_.Context()==tune_activation_.activation.context ?
        preview_.UnsettledEdit() : 0;
    if(pending && pending!=edit) tune_outgoing_.uncertain_edit=pending;
    if(edit) {
        tune_outgoing_.confirmed_edit=edit;
        if(tune_outgoing_.uncertain_edit==edit) tune_outgoing_.uncertain_edit=0;
    }
}

bool BringUpSerial::SyncTuneActivation(LocalPatternEditor& editor,std::uint32_t now) {
    if(!btt_working_.Ready() || !pattern_target_.supported) return true;
    const auto* state=pattern_target_.State();
    const auto activation=pattern_target_.Activation();
    if(!state || !activation) return false;

    if(state->pending && state->pending==tune_target_.request &&
       state->pending_pattern==tune_target_.pattern) tune_pending_=tune_target_;

    if(!tune_activation_.pattern) {
        if(state->protected_preview) return false;
        if(!btt_mismatch_ && !BttLoading() && editor.Ready() && ReadPatternContext(*activation))
            tune_activation_={*activation,btt_pattern_,false};
        return true;
    }

    const bool same_boot=activation->boot==tune_activation_.activation.boot;
    const bool same_activation=same_boot && activation->context==tune_activation_.activation.context;
    if(same_activation && state->protected_preview && state->pattern!=tune_activation_.pattern) {
        std::strcpy(file_status_,"Tune Pattern identity differs from active context; local edits retained");
        return false;
    }
    if(same_activation && !tune_reconnect_) return true;
    if(!same_boot && !state->protected_preview && !tune_activation_.protected_preview &&
       VerifyTuneReboot(*activation,now)) return true;
    if(!same_boot || (btt_mismatch_ && !tune_reconnect_)) {
        if(tune_boot_proof_!=TuneBootProof::None) return false;
        std::strcpy(file_status_,"Tune Pattern ownership unresolved; local edits retained");
        return false;
    }

    if(!state->protected_preview && !tune_activation_.protected_preview && !tune_reconnect_) {
        // An ordinary publication can establish a fresh single-Pattern context.
        tune_activation_={*activation,btt_pattern_,false};
        return true;
    }

    // Consume every last local cell under the old stable ID before changing the
    // editor, even if a notification arrived in the same service burst.
    if(!ModelEdits(editor)) { tune_reconnect_=false; return false; }
    if(editor.Ready()) { observed_editor_=*editor.Draft(); editor_seen_=true; }
    const auto& occurrence=pattern_target_.Occurrence();
    const auto next_pattern=same_activation?tune_activation_.pattern:state->pattern;
    const TuneTarget* submitted=nullptr;
    if(!same_activation) {
        const auto request=occurrence.target.request;
        submitted=request && tune_target_.request==request?&tune_target_:
            request && tune_pending_.request==request?&tune_pending_:nullptr;
        if(!state->protected_preview || !submitted || submitted->pattern!=next_pattern ||
           occurrence.target.pattern!=next_pattern || occurrence.target.context!=tune_activation_.activation.context ||
           occurrence.context!=activation->context) {
            std::strcpy(file_status_,"Waiting for authoritative Tune Pattern transition; local edits retained");
            return false;
        }
        RetainTuneOutgoing(occurrence.outgoing_edit);
    }

    const auto* working=ReadPatternContext(*activation);
    if(!working) return false;
    BroTracker::RealtimePattern current;
    if(same_activation && editor.Ready()) {
        current=*editor.Draft();
    } else if(!btt_working_.TransitionPattern(next_pattern,btt_map_.data(),unsigned(btt_map_.size()),current)) {
        return false;
    }
    if(!BroTracker::SamePattern(current,*working)) {
        const auto revision=btt_working_.PatternRevision(next_pattern);
        const bool newer=submitted && revision>submitted->revision;
        // Working revision zero is the committed target image, before any incoming edit.
        if(newer && !tune_reconciliation_.target && !state->working && !state->pending_edit &&
           !state->pending && !TransportPending() && !PublicationBusy() && !FilePending() &&
           !BttLoading() && !BttSaveInProgress() && !exit_requested_ &&
           SdStatus()!=SdAvailability::Unavailable && preview_.WorkingReadback() &&
           preview_.RecoverRetained(current,now)) {
            tune_reconciliation_={*activation,revision,occurrence.target.request,0,true};
        }
        const bool reconciling=newer && tune_reconciliation_.target==occurrence.target.request &&
            preview_.Phase()!=BroTracker::HostPreviewPhase::Rejected;
        std::strcpy(file_status_,reconciling?"Synchronizing newer Tune Pattern revision":
            "Tune Pattern readback differs from retained edits; ownership unresolved");
        return false;
    }

    if(!same_activation) {
        const auto* verified=preview_.WorkingReadback();
        if(!verified || state->pending_edit) return false;
        if(tune_reconciliation_.target &&
           (tune_reconciliation_.target!=occurrence.target.request || !tune_reconciliation_.edit ||
            tune_reconciliation_.edit!=state->working || tune_reconciliation_.revision!=btt_working_.PatternRevision(next_pattern)))
            return false;
        auto view=live_;
        view.device_playing=Playing();
        view.device_pattern=*verified;
        if(!position_received_ || view.position.rows!=working->active_rows ||
           view.position.channels!=working->active_channels) view.position.valid=false;
        view.telemetry_available=true;
        view.position.rows=working->active_rows;
        view.position.channels=working->active_channels;
        const auto cursor=editor.Cursor();
        editor.ResetContext(true);
        editor.Sync(view);
        if(!editor.Ready()) return false;
        editor.RestoreCursor(cursor);
        observed_editor_=*editor.Draft(); editor_seen_=true;
        if(tune_target_.request==occurrence.target.request) tune_target_={};
        if(tune_pending_.request==occurrence.target.request) tune_pending_={};
        tune_reconciliation_={};
        BroTracker::HostLogf(log_, BroTracker::HostLogLevel::Debug, "Tune Pattern",
            "transition adopted: pattern=%u context=%u", unsigned(next_pattern), unsigned(activation->context));
    }
    tune_activation_={*activation,next_pattern,state->protected_preview!=0};
    tune_reconnect_=false;
    btt_mismatch_=btt_restore_hold_=false;
    continuity_pending_=continuity_ready_=continuity_auto_=false;
    preview_.ConfirmMatchingWorking();
    file_status_[0]=0;
    return true;
}

bool BringUpSerial::PrepareTunePatternTarget(std::uint32_t pattern,const LocalPatternEditor& editor,
                                             std::uint32_t now,BroTracker::RealtimePattern* selected) {
    if(!TuneEditorOwnsActivation() || UserActionsBlocked() || editor.Locked() || !editor.Ready() ||
       !BroTracker::SamePattern(observed_editor_,*editor.Draft())) return false;
    const auto* state=pattern_target_.State();
    const auto& prior=pattern_target_.Request();
    using Phase=BroTracker::TargetPhase;
    // Allow a replacement only after the prior acceptance is reconciled with
    // the live pending record. During handoff or uncertainty, ignore the input.
    if(tune_target_.request && (prior.phase==Phase::Sending || prior.phase==Phase::Receiving ||
       prior.phase==Phase::Submitted || prior.phase==Phase::Unknown ||
       (prior.phase==Phase::Accepted && state->pending!=tune_target_.request))) return false;
    const bool stopped=Stopped();
    if(stopped && (!bulk_->UsesBinaryUsb() || pattern==tune_activation_.pattern ||
       state->pending || state->pending_edit || !preview_.VerifiedWorking() ||
       !BroTracker::SamePattern(*preview_.VerifiedWorking(),*editor.Draft()))) return false;
    BroTracker::RealtimePattern draft;
    if(!ReadTuneTarget(pattern,draft) ||
       !StartPatternTarget(tune_activation_.activation,pattern,0,draft,now,stopped)) return false;
    if(state->pending && state->pending==tune_target_.request) tune_pending_=tune_target_;
    tune_target_={pattern_target_.Request().request,pattern,btt_working_.PatternRevision(pattern)};
    if(selected) *selected=draft;
    return true;
}

bool BringUpSerial::VerifyTuneReboot(const BroTracker::PatternActivation& activation,std::uint32_t now) {
    if(!tune_reconnect_ || !continuity_pending_ || !continuity_contextual_ || !device_facts_valid_ ||
       BroTracker::CompareDeviceBoot(continuity_device_,device_facts_)!=BroTracker::BootComparison::NewBoot ||
       !MidiRecoveryStopped() || PublicationBusy() || TransportPending() || exit_requested_) return false;

    if(tune_boot_proof_==TuneBootProof::None && !BttLoading() && btt_context_cap_ && download_cap_) {
        // Use the ordinary read-only retained-Tune validation, with adoption
        // disabled so the host model, stable slots and editor draft survive.
        tune_boot_proof_=TuneBootProof::Checking;
        btt_restore_pending_=btt_restore_offered_=true;
        btt_restore_readiness_=false;btt_status_pending_=false;
        btt_restore_elapsed_=0;btt_restore_tick_=now;btt_poll_=now-1000;
    }
    if(tune_boot_proof_!=TuneBootProof::Verified) return false;

    tune_activation_={activation,tune_activation_.pattern,false};
    tune_target_={};tune_pending_={};
    tune_reconnect_=false;
    btt_mismatch_=btt_restore_hold_=false;
    // The existing continuity path still checks the exact baseline, zero
    // working revisions, complete contextual readback, tempo and IDLE.
    return true;
}
