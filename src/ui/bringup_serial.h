#pragma once
#include "document_title.h"
#include "channel_meters.h"
#include "bringup/btt_runtime_digest.h"
#include "bringup/binary_storage.h"
#include "bringup/btt_target_protocol.h"
#include "bringup/session_lineage.h"
#include "host_wall_clock.h"
#include "binary_waveform_client.h"
#include "host_logging.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include "serial_transport.h"
#include "bringup/pattern_directory.h"
#include "bringup/pattern_target.h"
#include "bringup/wav_directory.h"
#include "bringup/audio_output_selection.h"
#include "bringup/device_facts.h"
#include "bringup/host_midi_note_delay.h"
#include "bringup/development_pattern_selection.h"
#include "live_playback_view.h"
#include "local_pattern_editor.h"
#include "bringup/host_pattern_publication.h"
#include "bringup/host_pattern_preview.h"
#include "bringup/host_pattern_target.h"
#include "bringup/host_channel_gains.h"
#include "bringup/host_channel_mute.h"
#include "bringup/host_master_volume.h"
#include "bringup/host_tempo.h"
#include "midi_health.h"
#include "sample_waveform.h"
#include "waveform_disk_cache.h"
#include "btt_candidate.h"
#include "btt_working_tune.h"
#include "btt_bulk_transport.h"
#include "bulk/binary_btt.h"
namespace BroTracker { struct SessionView; }

// Temporary BTTEST1 hardware-test exchange, NOT BroTracker's final protocol.
// Shared command ordering, parser and timeouts; platform transport owns I/O.
class BringUpSerial
{
public:
    explicit BringUpSerial(FILE* log, const char* test_device = nullptr);
    BringUpSerial(FILE* log, std::unique_ptr<SerialTransport> transport, std::shared_ptr<BttCandidateIo> candidate_io={},
                  bool binary_usb=false);
    ~BringUpSerial();
    BringUpSerial(const BringUpSerial&) = delete;
    BringUpSerial& operator=(const BringUpSerial&) = delete;
    void Tick(std::uint32_t now);
    bool BttExportSupported()const {return connected_ && export_supported_;}
    bool RequestBttExport(std::uint32_t now,const std::filesystem::path& root=BttCandidateReceiver::UserPath());
    void CancelBttExport(){ BroTracker::DevTraceRequest trace(log_,"CancelBttExport");export_receiver_.Cancel();}
    bool BttExportActive()const{return export_receiver_.Active();}
    const std::string& BttExportStatus()const{return export_receiver_.Status();}
    const btt::ReaderOwner& BttCandidate()const{return export_receiver_.Candidate();}
    void EnableWaveformDiskCache(std::uint64_t budget) {
        waveform_.EnableDiskCache(BroTracker::WaveformDiskCache::UserCachePath(),budget,log_);
    }
    const BroTracker::SampleWaveformCache& SelectWaveform(unsigned number,std::string_view acknowledged_path) {
        const bool source_unconfirmed=define_source_unconfirmed_ || (define_pending_ && !define_preserves_source_);
        waveform_.Select(number,source_unconfirmed?std::string_view{}:acknowledged_path,
            connected_ && waveform_supported_ && SdStatus()!=SdAvailability::Unavailable);
        return waveform_.View();
    }
    const BroTracker::WaveformFingerprint* WaveformFingerprint() const { return waveform_.Fingerprint(); }
    std::string_view SessionLineage() const { return session_lineage_; }
    bool SessionLineagePersisted() const { return session_lineage_persisted_; }
    bool WaveformDeferred() const { return waveform_.Deferred(); }
    std::string_view AcknowledgedSamplePath(unsigned number)const {
        return InspectedSample(number) && std::strcmp(identity_resource_,"-")?identity_resource_:"";
    }
    void InspectInstrument(unsigned number) {
        if(number<1 || number>255 || (number>99 && !InstrumentCollectionSupported()) || number==identity_number_)return;
        identity_number_=number;identity_midi_channel_=0;identity_tuning_={};identity_ready_=identity_facts_ready_=false;identity_request_=number<=99;identity_resource_[0]=0;
    }
    unsigned InspectedMidiChannel(unsigned number)const {
        return MidiInstrumentChannelSupported() && InspectedType(number)==2?identity_midi_channel_:0;
    }
    bool SampleTuningSupported() const {return connected_ && sample_tuning_supported_;}
    BroTracker::SampleTuning InspectedSampleTuning(unsigned number) const {
        return SampleTuningSupported() && InspectedType(number)==1?identity_tuning_:BroTracker::SampleTuning{};
    }
    bool MidiInstrumentChannelSupported()const{return connected_ && midi_instrument_channel_supported_;}
    std::string InstrumentIdentity() const {
        if(!connected_)return "Unknown (identity unavailable)";
        if(collection_ready_ && identity_number_>collection_count_)return "Not defined yet";
        if(!identity_supported_)return "Unknown (identity unavailable)";
        if(!identity_ready_)return "Unknown (awaiting device)";
        return identity_type_==0?(identity_facts_ready_?"Not defined yet":"Unbound (legacy binding only)"):identity_type_==1?"Sample":identity_type_==2?"MIDI":identity_type_==3?"Sine Synth":"Unknown";
    }
    std::string InstrumentAvailabilityText() const {
        if(!connected_)return "Unknown (device unavailable)";
        if(collection_ready_ && identity_number_>collection_count_)return "Not defined yet";
        if(!identity_supported_)return "Unknown (device unavailable)";
        if(!identity_ready_)return "Unknown (awaiting device)";
        if(!identity_facts_ready_)return "Unknown (legacy firmware)";
        switch(identity_availability_) {
        case 0:return "Not defined yet";case 1:return identity_type_==1?"Prepared":"Ready";
        case 2:return "No sample selected";case 3:return "Resource unavailable";
        case 4:return "Preparation failed";case 5:return "Not prepared";
        case 6:return "SD unavailable";case 7:return "External MIDI device unknown";
        }return "Unknown";
    }
    std::string InstrumentResource() const {
        if(connected_ && collection_ready_ && identity_number_>collection_count_)return "None";
        if(!connected_ || !identity_facts_ready_)return "Unknown";
        return !std::strcmp(identity_resource_,"-")?"None":identity_resource_;
    }
    unsigned InspectedType(unsigned number)const{return connected_ && identity_number_==number && identity_facts_ready_?identity_type_:0;}
    bool ReplaceSupported()const{return connected_ && replace_supported_;}
    bool InspectedSample(unsigned number)const{return connected_ && identity_number_==number && identity_facts_ready_ && identity_type_==1;}
    bool RelinkSupported()const{return connected_ && relink_supported_;}
    bool RelinkInstrument(unsigned number,const char* resource,std::uint32_t now) {
        BroTracker::DevTraceRequest trace(log_,"RelinkInstrument");
        trace.Detail("number=%u resource=%s",number,resource?resource:"-");
        const bool trace_result=[&]() -> bool {
        if(!ResourceWireAvailable(resource))return false;
        if(define_reconcile_required_ || !RelinkSupported() || !InspectedSample(number) || !InstrumentCollectionKnown() || number>collection_count_ ||
           UserActionsBlocked() || !MidiRecoveryStopped() || FilePending() || PublicationBusy() || TransportPending() || define_pending_ || define_id_==UINT32_MAX) {
            define_error_="Sample relink unavailable: synchronize/reconnect and STOP before retry";return false;
        }
        define_edit_=define_restore_=define_cancelled_=false;++define_id_;define_expected_=collection_count_;define_slot_=number-1;define_type_=1;define_relink_=true;define_replace_=false;
        define_preserves_source_=false;
        std::snprintf(define_resource_,sizeof(define_resource_),"%s",resource);
        define_pending_=define_queued_=true;define_success_=false;define_started_=now;define_error_.clear();return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,define_error_.c_str());
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RelinkInstrument",trace.Id());
        return trace_result;
    }
    // Zero holds navigation/confirmation until this connection supplies its count.
    // Older firmware retains the original 01-99 selector after snapshot readback.
    bool InstrumentCollectionSupported() const {return connected_ && collection_supported_;}
    bool InstrumentCollectionKnown() const {return connected_ && collection_supported_ && collection_ready_;}
    unsigned InstrumentCollectionSize() const {return collection_count_;}
    unsigned InstrumentCollectionLimit() const {
        return !connected_?0:collection_supported_?(collection_ready_?BroTracker::InstrumentSelectionMaximum(collection_count_):0):pattern_assembler_.Snapshot()?99:0;
    }
    bool CommitInstrument(unsigned type,const char* resource,std::uint32_t now) {
        BroTracker::DevTraceRequest trace(log_,"CommitInstrument");
        trace.Detail("type=%u resource=%s",type,resource?resource:"-");
        const bool trace_result=[&]() -> bool {
        if(type==1 && !ResourceWireAvailable(resource))return false;
        if(define_reconcile_required_) {
            define_error_="Definition commit unconfirmed; reconnect for a fresh collection count before retry";return false;
        }
        if(!define_supported_ || !InstrumentCollectionKnown() || collection_count_>=99 || UserActionsBlocked() || !MidiRecoveryStopped() || FilePending() || PublicationBusy() || TransportPending() || define_pending_) {
            define_error_="Definition commit unavailable: STOP, synchronize and use capable firmware";return false;
        }
        if(define_id_==UINT32_MAX){define_error_="Reconnect before definition commit";return false;}
        define_edit_=define_restore_=define_cancelled_=false;++define_id_;define_expected_=collection_count_;define_type_=type;define_relink_=false;define_replace_=false;
        define_preserves_source_=false;
        std::snprintf(define_resource_,sizeof(define_resource_),"%s",resource?resource:"-");
        define_pending_=define_queued_=true;define_success_=false;define_started_=now;define_error_.clear();return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,define_error_.c_str());
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("CommitInstrument",trace.Id());
        return trace_result;
    }
    bool ReplaceInstrument(unsigned number,unsigned type,const char* resource,std::uint32_t now) {
        BroTracker::DevTraceRequest trace(log_,"ReplaceInstrument");
        trace.Detail("number=%u type=%u resource=%s",number,type,resource?resource:"-");
        const bool trace_result=[&]() -> bool {
        if(type==1 && !ResourceWireAvailable(resource))return false;
        if(define_reconcile_required_ || !ReplaceSupported() || !InspectedType(number) || !InstrumentCollectionKnown() || number>collection_count_ ||
           UserActionsBlocked() || !MidiRecoveryStopped() || FilePending() || PublicationBusy() || TransportPending() || define_pending_ || define_id_==UINT32_MAX) {
            define_error_="Instrument update unavailable: synchronize/reconnect and STOP before retry";return false;
        }
        if(type<1 || type>3 || (type==1 && !BroTracker::InstrumentDefinitions::ValidResource(resource))) {define_error_="WAV reference unavailable or invalid";return false;}
        define_edit_=define_restore_=define_cancelled_=false;++define_id_;define_expected_=collection_count_;define_slot_=number-1;define_type_=type;define_relink_=false;define_replace_=true;
        define_preserves_source_=false;
        std::snprintf(define_resource_,sizeof(define_resource_),"%s",type==1?resource:"-");
        define_pending_=define_queued_=true;define_success_=false;define_started_=now;define_error_.clear();return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,define_error_.c_str());
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("ReplaceInstrument",trace.Id());
        return trace_result;
    }
    bool InstrumentCommitPending() const {return define_pending_;}
    bool LiveTypeSupported()const{return connected_ && live_type_supported_;}
    bool LiveEditSupported()const{return connected_ && live_edit_supported_;}
    bool InstrumentVisitReady()const{return LiveEditSupported() && visit_id_ && visit_ready_ && (!visit_scoped_ || ScopedVisitSameBoot());}
    bool InstrumentVisitActive()const{return visit_id_!=0;}
    bool TakeInstrumentVisitBootLost(){return std::exchange(visit_boot_lost_,false);}
    const std::string& InstrumentVisitError()const{return visit_error_;}
    bool BeginInstrumentVisit(std::uint32_t now) {
        BroTracker::DevTraceRequest trace(log_,"BeginInstrumentVisit");
        const bool trace_result=[&]() -> bool {
        if(!LiveEditSupported() || UserActionsBlocked())return false;
        if(visit_id_)return true;
        if(visit_sequence_==UINT32_MAX)return false;
        visit_scoped_=retained_edit_cap_ && btt_working_.Ready();
        if(visit_scoped_ && (!device_facts_valid_ || !*device_facts_.board || !*device_facts_.boot || !EnsureInstrumentProcess()))return false;
        if(visit_scoped_)visit_device_=device_facts_;
        if(bulk_->UsesBinaryUsb()) {
            binary_visit_generation_=0;
            visit_pattern_activation_=binary_pattern_context_.activation;
        }
        visit_source_changed_.fill(false);visit_definition_changed_.fill(false);visit_error_.clear();
        visit_id_=++visit_sequence_;visit_established_=visit_ready_=false;visit_begin_queued_=true;visit_end_queued_=visit_ending_=false;visit_sent_at_=now;return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,define_error_.c_str());
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("BeginInstrumentVisit",trace.Id());
        return trace_result;
    }
    void EndInstrumentVisit(){ BroTracker::DevTraceRequest trace(log_,"EndInstrumentVisit");if(visit_id_){visit_ending_=true;visit_end_queued_=true;}}
    void CancelLiveDefinition(){ BroTracker::DevTraceRequest trace(log_,"CancelLiveDefinition");if(define_pending_ && define_edit_){cancel_live_id_=define_id_;cancel_live_queued_=true;}}
    bool InstrumentCommitCancelled()const{return define_cancelled_;}
    unsigned InstrumentCommitResult()const{return define_result_;}
    bool InstrumentCommitPreservesSource()const{return define_preserves_source_;}
    bool ReplaceLiveDefinition(unsigned number,unsigned type,const char* resource,std::uint32_t now,bool restore=false,unsigned midi_channel=0,
        BroTracker::SampleTuning tuning={}) {
        BroTracker::DevTraceRequest trace(log_,"ReplaceLiveDefinition");
        trace.Detail("number=%u type=%u resource=%s restore=%u midi=%u root=%u cents=%u",number,type,resource?resource:"-",unsigned(restore),midi_channel,tuning.root,tuning.cents);
        const bool trace_result=[&]() -> bool {
        if(tuning.root && (type!=1 || !SampleTuningSupported() || !tuning.Valid() || restore))return false;
        if(type==1 && !tuning.root && !restore && !ResourceWireAvailable(resource))return false;
        if(!InstrumentVisitReady() || visit_ending_ || (define_reconcile_required_ && !restore) || !number || number>collection_count_ ||
            (UserActionsBlocked() && !(visit_scoped_ && restore && ScopedVisitSameBoot() && !BttLoading() && !BttSaveInProgress())) ||
            FilePending() || PublicationBusy() || TransportPending() || define_pending_ || define_id_==UINT32_MAX ||
            type<1 || type>3 || (midi_channel && (type!=2 || midi_channel>16 || !MidiInstrumentChannelSupported())) || (!restore && type==1 && !tuning.root && !BroTracker::InstrumentDefinitions::ValidResource(resource))) {
            define_error_="Live instrument update unavailable: synchronize the retained Instrument visit";return false;
        }
        prepared_sample_edit_={};
        if(visit_scoped_) {
            if(type!=1 || tuning.Valid() || midi_channel || !resource || !btt_map_[number-1] ||
               btt_working_.PrepareSampleEdit(btt_map_[number-1],resource,prepared_sample_edit_,
                   visit_sample_staged_ ? &visit_sample_edit_ : nullptr)!=btt::Result::Ok) {
                define_error_="Retained Tune accepts WAV replacement for an existing Sample only";return false;
            }
        }
        ++define_id_;define_expected_=collection_count_;define_slot_=number-1;define_type_=type;
        define_relink_=false;define_replace_=true;define_edit_=true;define_midi_channel_=midi_channel;define_restore_=restore;define_cancelled_=false;
        define_applied_channel_=0;
        define_tuning_=tuning;define_applied_tuning_={};
        define_preserves_source_=tuning.Valid() || (restore && type==1 && !visit_source_changed_[define_slot_]);
        std::snprintf(define_resource_,sizeof(define_resource_),"%s",type==1 && resource?resource:"-");
        define_pending_=define_queued_=true;define_success_=false;define_started_=now;define_error_.clear();return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,define_error_.c_str());
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("ReplaceLiveDefinition",trace.Id());
        return trace_result;
    }
    bool ReplaceLiveType(unsigned number,unsigned type,std::uint32_t now) {
        BroTracker::DevTraceRequest trace(log_,"ReplaceLiveType");
        trace.Detail("number=%u type=%u",number,type);
        const bool trace_result=[&]() -> bool {
        if(!LiveTypeSupported() || define_reconcile_required_ || !InstrumentCollectionKnown() || !number || number>collection_count_ ||
            (type!=2 && type!=3) || UserActionsBlocked() || FilePending() || PublicationBusy() || TransportPending() || define_pending_ || define_id_==UINT32_MAX) {
            define_error_="Live Type update unavailable: synchronize/reconnect with LIVETYPECAP firmware";return false;
        }
        define_edit_=define_restore_=define_cancelled_=false;++define_id_;define_expected_=collection_count_;define_slot_=number-1;define_type_=type;
        define_preserves_source_=false;
        define_relink_=false;define_replace_=true;std::strcpy(define_resource_,"-");
        define_pending_=define_queued_=true;define_success_=false;define_started_=now;define_error_.clear();return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,define_error_.c_str());
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("ReplaceLiveType",trace.Id());
        return trace_result;
    }
    bool InstrumentCommitSucceeded() const {return define_success_;}
    unsigned InstrumentCommitMidiChannel() const {return define_success_ && define_edit_?define_applied_channel_:0;}
    BroTracker::SampleTuning InstrumentCommitTuning() const {return define_success_ && define_edit_?define_applied_tuning_:BroTracker::SampleTuning{};}
    const std::string& InstrumentCommitError() const {return define_error_;}
    const BroTracker::HostPatternTarget& PatternTarget() const { return pattern_target_; }
    bool PrepareTunePatternTarget(std::uint32_t pattern,const LocalPatternEditor& editor,
                                  std::uint32_t now,BroTracker::RealtimePattern* selected=nullptr);
    bool ReadTuneTarget(std::uint32_t pattern,BroTracker::RealtimePattern& snapshot) const {
        return btt_working_.TransitionPattern(pattern,btt_map_.data(),unsigned(btt_map_.size()),snapshot);
    }
    bool TuneEditorOwnsActivation() const {
        return tune_activation_.pattern && pattern_target_.Matches(tune_activation_.activation) && !tune_reconnect_;
    }
    bool TunePatternHandoffPending() const {
        const auto* state=pattern_target_.State();
        return connected_ && !tune_reconnect_ && !continuity_pending_ && tune_activation_.pattern &&
            state && (!pattern_target_.Settled() ||
                (state->protected_preview && state->context>tune_activation_.activation.context));
    }
    std::uint32_t OwnedTunePattern() const { return tune_activation_.pattern; }
    struct TuneOutgoingEdit {
        std::uint32_t pattern=0, context=0, confirmed_edit=0, uncertain_edit=0;
    };
    const TuneOutgoingEdit& LastTuneOutgoingEdit() const { return tune_outgoing_; }
    bool QueryPatternTarget(std::uint32_t request) { return pattern_target_.Query(request); }
    bool PreparePatternTarget(const BroTracker::PatternActivation& activation,std::uint32_t pattern,unsigned entry,
                              const BroTracker::RealtimePattern& draft,std::uint32_t now);
    bool EditPatternContext(const BroTracker::PatternActivation& activation,const BroTracker::RealtimePattern& draft,
                            std::uint32_t now,bool full=false);
    const BroTracker::RealtimePattern* ReadPatternContext(const BroTracker::PatternActivation& activation) const;
    bool Publish(LocalPatternEditor& editor, std::uint32_t now);
    void SyncEditor(LocalPatternEditor& editor, std::uint32_t now);
    bool PublicationBusy() const { return publish_queued_ || publication_.Blocking(); }
    bool ReconnectRecoveryPending() const { return continuity_pending_; }
    // Internal compatibility helper restores the retained local published baseline, without device writes.
    bool RestoreReconnectDraft(LocalPatternEditor& editor, std::uint32_t now);
    const char* PublicationStatus() const {
        if(btt_restore_pending_)return Playing() || Paused()?"Current BTT restoration deferred until STOP; playback unchanged":"Restoring complete current BTT; editing/checkpoint paused";
        if(btt_restore_hold_)return file_status_;
        if(btt_mismatch_)return "Device/host mismatch: prior host draft retained; publication blocked; explicitly reload to reconcile";
        if(btt_working_.Ready() && BttModelDirty() && !BttLoading()) {
            std::snprintf(btt_status_,sizeof(btt_status_),"BTT unsaved | %.120s",btt_working_.Bpm()!=tempo_.State().tempo?"BPM differs from device; pending/rejected/unconfirmed":preview_.Status());return btt_status_;
        }
        if(continuity_pending_) {
            if(publication_.Blocking() || publication_.Phase()==BroTracker::HostPublicationPhase::Rejected ||
                publication_.Phase()==BroTracker::HostPublicationPhase::Mismatch) return publication_.Status();
            if(snapshot_failed_) return "Reconnect readback failed: local work retained; reconnect to retry";
            if(continuity_auto_) return preview_.Phase()==BroTracker::HostPreviewPhase::Rejected ?
                "Reconnect recovery rejected: host draft retained; STOP available; see preview/log" :
                "Reconnect: recovering retained host edits; waiting for verified working readback; STOP available";
            return continuity_ready_ ? "Reconnect differs: host work retained. Open Load/Save for explicit recovery" :
                "Reconnect unconfirmed: host work retained; waiting for safe stopped readback; STOP available";
        }

        if(file_status_[0]) return file_status_;
        if(tempo_.Supported() && !tempo_.Synchronized() && !PublicationBusy()) {
            if(tempo_.Phase()==BroTracker::HostTempoPhase::Uncertain) return "Tempo uncertain; reading device state";
            std::snprintf(tempo_status_,sizeof(tempo_status_),"Tempo applied %u.%02u | desired %u.%02u (pending)",
                unsigned(tempo_.State().tempo/100),unsigned(tempo_.State().tempo%100),unsigned(tempo_.Desired()/100),unsigned(tempo_.Desired()%100));
            return tempo_status_;
        }
        if(publish_queued_) return "Publication queued; waiting for preview";
        if(PublicationBusy() || publication_.Phase()==BroTracker::HostPublicationPhase::Rejected ||
            publication_.Phase()==BroTracker::HostPublicationPhase::Mismatch) return publication_.Status();
        return preview_.Supported() ? preview_.Status() : publication_.Status();
    }
    // Shared explicit request API. No editor, UI, dirty state or history mutation.
    bool VolumeAvailable() const {return !UserActionsBlocked() && volume_.Available();}
    bool StepVolume(int direction) {
        BroTracker::DevTraceRequest trace(log_,"StepVolume");
        trace.Detail("direction=%d",direction);
        const bool trace_result=[&]() -> bool {return !UserActionsBlocked() && volume_.Step(direction);
        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("StepVolume",trace.Id());
        return trace_result;
    }
    const char* VolumeStatus() const {
        if(!connected_)return "Vol --";
        if(!volume_.Supported())return "Vol -- (unsupported)";
        if(!volume_.Available())return "Vol ? (synchronizing)";
        std::snprintf(volume_status_,sizeof(volume_status_),"Vol %u%%",volume_.Percent());return volume_status_;
    }
    bool TempoAvailable() const { return !UserActionsBlocked() && tempo_.Available() && !PublicationBusy() && !TransportPending(); }
    bool StepTempo(int amount) {
        BroTracker::DevTraceRequest trace(log_,"StepTempo");
        trace.Detail("amount=%d",amount);
        const bool trace_result=[&]() -> bool {
        if(!TempoAvailable())return false;
        const auto desired=BroTracker::StepTempo(tempo_.Desired(),amount);
        if(btt_working_.Ready() && btt_working_.EditBpm(desired)!=btt::Result::Ok)return false;
        return tempo_.Request(desired);

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("StepTempo",trace.Id());
        return trace_result;
    }
    bool RestoreTempo() {
        BroTracker::DevTraceRequest trace(log_,"RestoreTempo");
        const bool trace_result=[&]() -> bool {
        const auto* published=pattern_assembler_.Snapshot();
        return TempoAvailable() && published && (!btt_working_.Ready() || btt_working_.EditBpm(published->tempo_hundredths)==btt::Result::Ok) && tempo_.Request(published->tempo_hundredths);

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RestoreTempo",trace.Id());
        return trace_result;
    }
    const BroTracker::HostTempo& Tempo() const { return tempo_; }
    bool ToggleChannelMute(unsigned channel) {
        BroTracker::DevTraceRequest trace(log_,"ToggleChannelMute");
        trace.Detail("channel=%u",channel);
        const bool trace_result=[&]() -> bool { return !UserActionsBlocked() && mute_.Toggle(channel);
        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("ToggleChannelMute",trace.Id());
        return trace_result;
    }
    bool MuteAvailable() const {return !UserActionsBlocked() && mute_.Available();}
    bool RequestChannelGains(const BroTracker::Pcm16ChannelGains& gains) {
        BroTracker::DevTraceRequest trace(log_,"RequestChannelGains");
        const bool trace_result=[&]() -> bool {
        return !UserActionsBlocked() && gains_.Request(gains);

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestChannelGains",trace.Id());
        return trace_result;
    }
    bool ChannelGainsSupported() const { return connected_ && gains_.Supported(); }
    bool ChannelGainsAvailable() const { return connected_ && gains_.Available(); }
    const BroTracker::HostGainState* ChannelGains() const { return connected_ ? gains_.Authoritative() : nullptr; }
    const BroTracker::Pcm16ChannelGains* DesiredChannelGains() const { return gains_.Desired(); }
    BroTracker::HostGainPhase ChannelGainPhase() const { return gains_.Phase(); }
    bool ChannelGainsSynchronized() const { return connected_ && gains_.Synchronized(); }
    const char* ChannelGainStatus() const { return gains_.Status(); }
    // Set once at host startup, before the first Tick. Default sends no override.
    // App config resolution always calls this, including missing/empty => None.
    // Standalone protocol clients may omit startup initialization entirely.
    void SetStartupPattern(std::string_view value) { startup_configured_=true;startup_pattern_valid_=startup_pattern_.Assign(value); }
    void SetStartupPattern(const BroTracker::DevelopmentPattern& value) { SetStartupPattern(std::string_view(value.stem)); }
    void ConfigureStartupFallback() {startup_fallback_enabled_=true;}
    bool RecoverRetainedWork(std::uint32_t now);
    bool RecoveryMenuAvailable()const{return SavedRecoveryAvailable() || ReconnectRecoveryActionsAvailable() || PublicationReadbackRetryAvailable();}
    bool SavedRecoveryAvailable() const;
    bool BeginSavedRecovery(uint32_t);
    bool ConfirmSavedRecovery(uint32_t);
    void CancelSavedRecovery();
    std::string SavedRecoveryText() const;
    bool StartupPatternReady() const {return startup_selection_enabled_ ? (startup_editor_ready_ || load_rejected_) : (!startup_configured_ || initial_sync_ready_);}
    enum class FileAction { None, Save, Load, Test, Session, Pattern, PatternSave };
    enum class PatternLoadState { Idle, Pending, Succeeded, Failed };
    enum class LoadPath { LegacyFilename, SdRelative };
    bool RequestPatternLoad(std::string_view name,std::uint32_t now,LoadPath path=LoadPath::LegacyFilename);
    bool RequestNewTune(std::uint32_t now);
    bool RequestBttUpload(LocalPatternEditor&,std::uint32_t now);
    // Default mode commits only the named artifact. complete_context additionally
    // requests integrity-bound same-document Load/ACK/checkpoint; pattern_export
    // uses the standalone checked Pattern writer. Result facts stay independent.
    enum class BttSaveState { Idle, Pending, Saved, Rejected, Failed, Unconfirmed };
    struct BttSaveFacts {
        BttSaveState state=BttSaveState::Idle;
        std::string target,reason;
        uint64_t revision=0;
        uint32_t length=0,raw_crc=0,btt_crc=0;
        BroTracker::BttTargetFacts base;
        BroTracker::BttCommitFacts commit;
        bool file_saved=false,device_applied=false,session_persisted=false;
    };
    bool RequestBttSave(LocalPatternEditor&,const char* target,std::uint32_t now,bool complete_context=false,bool pattern_export=false);
    bool CompleteTuneSaveAvailable()const{return direct_cap_?!*CompleteTuneSaveBlocker():
        connected_ && handoff_cap_ && upload_cap_ && target_client_.Supported() && bulk_->NamedCommitSupported() && btt_working_.Ready();}
    const char* CompleteTuneSaveBlocker()const{return BttNamedSaveBlocker(false);}
    const char* NamedPatternSaveBlocker()const{return BttNamedSaveBlocker(true);}
    void CancelBttSave();
    bool BttSaveInProgress()const{return btt_save_phase_!=BttSavePhase::Idle;}
    const BttSaveFacts& BttSaveResult()const{return btt_save_;}
    struct BttNamedSaveBaseline {
        bool known=false;
        std::string target;
        uint64_t revision=0;
        uint32_t length=0,raw_crc=0,btt_crc=0;
    };
    // Historical named-file proof for this host document, not adoption/session
    // state or a fresh check of the file. Observe editor edits via SyncEditor first.
    const BttNamedSaveBaseline& NamedSaveBaseline()const{return btt_named_save_;}
    bool BttNamedSaveUnsaved()const {
        return btt_working_.Ready() && (!btt_named_save_.known || btt_named_save_.revision!=btt_working_.Revision());
    }
    void ReleaseBttUpload(){bulk_->ReleaseUpload();}
    BttBulkTransport::Result BttUploadResult()const{return bulk_->UploadResult();}
    bool BttUploadSupported()const{return upload_cap_;}
    bool RequestBttCommit(uint32_t id,const char* path,const BroTracker::BttTargetFacts& base,uint32_t now){return !BttSaveInProgress() && connected_ && MidiRecoveryStopped() && bulk_->CommitUpload(id,path,base,now);}
    const BroTracker::BttCommitFacts& BttCommitResult()const{return bulk_->CommitResult();}
    bool RequestBttTarget(const char*,std::uint32_t now);
    bool BttTargetSupported()const{return target_client_.Supported();}
    const BroTracker::BttTargetFacts& BttTargetResult()const{return target_client_.Facts();}
    const char* BttTargetPath()const{return target_client_.Path();}
    uint64_t BttUploadRevision()const{return bulk_->UploadRevision();}
    uint32_t BttUploadLength()const{return bulk_->UploadLength();}
    uint32_t BttUploadRawCrc()const{return bulk_->UploadRawCrc();}
    uint32_t BttUploadEmbeddedCrc()const{return bulk_->UploadBttCrc();}
    bool NewTuneAvailable()const{return connected_ && new_tune_supported_ && TuneLoadAvailable();}
    bool RequestPatternSaveAs(std::string_view name,std::uint32_t now,LoadPath path=LoadPath::LegacyFilename);
    bool PatternPathsSupported()const{return pattern_path_cap_;}
    bool NamedPatternSaveAvailable()const{return connected_ && (btt_working_.Ready()?
        pattern_export_cap_ && (direct_cap_?!*NamedPatternSaveBlocker():upload_cap_):pattern_save_supported_);}
    bool TuneLoadAvailable()const{return connected_ && btt_cap_ && download_cap_;}
    bool FileBrowserAvailable()const{return connected_ && file_browser_supported_ && path_supported_;}
    const BroTracker::BttWorkingTune& WorkingTune()const{return btt_working_;}
    bool ProtectedTuneUnavailable() const {
        const auto* target=pattern_target_.State();
        return connected_ && target && target->protected_preview && !btt_working_.Ready();
    }
    BroTracker::TuneTitleState TuneTitleStatus() const;
    bool BttModelDirty()const{return btt_working_.Ready() && btt_working_.Revision()!=btt_adopted_revision_;}
    bool BttMismatch()const{return btt_mismatch_;}
    bool BttLoadInProgress()const{return BttLoading();}
    uint32_t BttPatternId()const{return btt_pattern_;}
    // BTX accepted named target: initialized by Load/context restoration, then
    // updated by same-document confirmed Save/As. Not the device's active_path_.
    const std::string& BttDestination()const{return btt_destination_;}
    void CancelBttLoad();
    PatternLoadState PatternLoadResult()const {return pattern_load_state_==PatternLoadState::Pending && startup_failed_?PatternLoadState::Failed:pattern_load_state_;}
    const char* PatternLoadStatus()const{return file_status_;}
    bool RequestPatternList(std::uint32_t offset,std::uint32_t now,bool wav=false);
    bool RequestWavAudition(const std::string& path) {
        BroTracker::DevTraceRequest trace(log_,"RequestWavAudition");
        trace.Detail("path=%s",path.c_str());
        const bool trace_result=[&]() -> bool {
        if(!ResourceWireAvailable(path.c_str()) || !connected_ || !audition_supported_ || (!MidiRecoveryStopped() && !(audition_live_supported_ && (Playing() || Paused()))) || UserActionsBlocked() ||
            FilePending() || PublicationBusy() || TransportPending() || InstrumentCommitPending() ||
            !BroTracker::InstrumentDefinitions::ValidResource(path.c_str()) || audition_id_==UINT32_MAX)return false;
        ++audition_id_;audition_path_=path;audition_queued_=true;audition_waiting_=false;audition_error_.clear();return true;

        }();
        if(!trace_result)TraceRejectionFlags();
        trace.Result(trace_result,file_status_);
        if(trace_result && BroTracker::HostDebugLogging())TraceAdmitted("RequestWavAudition",trace.Id());
        return trace_result;
    }
    void CancelWavAudition() { BroTracker::DevTraceRequest trace(log_,"CancelWavAudition");
        audition_queued_=audition_waiting_=false;audition_path_.clear();audition_error_.clear();
        if(audition_supported_) audition_cancel_id_ = bulk_->UsesBinaryUsb() ? binary_audition_start_ : audition_id_;
    }
    bool LiveWavAuditionSupported()const{return audition_live_supported_;}
    const std::string& WavAuditionError()const{return audition_error_;}
    bool ResourceWireAvailable(const char* path) {
        if(path && (!BroTracker::InstrumentDefinitions::ValidResource(path) ||
            (!path_supported_ && (std::strlen(path)>63 || std::strchr(path,' '))))) {
            define_error_="Invalid sample path or long-path firmware required";return false;
        }
        return true;
    }
    bool LongSamplePathsSupported()const{return path_supported_;}
    unsigned WavDirectoryVersion()const {
        return path_supported_?(wav_lq_supported_?8:wav_pcm8_supported_?7:wav_rates_supported_?6:wav_stereo_supported_?5:4):3;
    }
    bool WavPickerAvailable()const{return connected_ && wav_browser_supported_;}
    void CancelWavDirectory();
    bool RequestWavDirectory(const std::string& path,std::uint32_t offset,bool fallback,std::uint32_t now,bool files=false);
    const BroTracker::WavBrowsePage& WavDirectoryPage()const{return wav_page_;}
    BroTracker::WavDirectoryResult WavDirectoryError()const{return wav_error_;}
    bool PatternListBusy()const{return list_queued_ || list_pending_;}
    bool PatternListReady()const{return list_ready_;}
    const BroTracker::PatternDirectoryPage& PatternFiles()const{return list_page_;}
    const char* PatternListStatus()const{return list_status_;}
    bool RequestFile(FileAction action, std::uint32_t now, bool wait_for_storage=false,const EditCursor* view=nullptr,std::string_view pattern_destination={},LoadPath path=LoadPath::LegacyFilename);
    bool Done() const {return connected_ && !std::strcmp(state_,"DONE");}
    void CancelQueuedScreenSave() { BroTracker::DevTraceRequest trace(log_,"CancelQueuedScreenSave");if(file_action_==FileAction::Session && pending_!=Command::File && pending_!=Command::StorageReady) {file_action_=FileAction::None;session_save_succeeded_=session_save_recovery_required_=false;}}
    bool FilePending() const {return file_action_!=FileAction::None;}
    const char* PatternSource()const{return pattern_source_.c_str();}
    bool PatternSaveAvailable()const{return !btt_working_.Ready() && pattern_save_supported_ && !pattern_source_.empty();}
    bool PatternSaveSucceeded()const{return pattern_save_succeeded_;}
    bool SessionSnapshotAvailable() const {return connected_ && snapshot_metadata_supported_;}
    bool SessionSaveSucceeded() const {return session_save_succeeded_;}
    bool SessionSaveRecoveryRequired() const {return session_save_recovery_required_;}
    void BeginExit(std::uint32_t now);
    bool ExitReady() const {return exit_done_;}
    bool ExitWarningVisible(std::uint32_t now) const {return exit_requested_ && !exit_done_ && now-exit_requested_at_>=1000;}
    bool ExitSaving() const {return exit_requested_ && !exit_done_ && exit_phase_==ExitPhase::Saving && ((pending_==Command::File && tx_offset_==tx_size_) || (direct_cap_ && btt_save_session_ && BttSaveInProgress()));}
    const std::string& ExitStatus()const{return exit_status_;}
    BroTracker::HostMidiHealth MidiHealth(std::uint32_t now) const {
        BroTracker::HostMidiHealth h;h.connected=connected_;h.supported=midi_supported_;
        if(midi_output_state_!=UINT32_MAX) {
            h.age_ms=now-midi_health_at_;h.known=connected_ && h.age_ms<=3000;
            h.configured=midi_output_state_&1;h.fault=midi_output_state_&2;
            h.cleanup=midi_output_state_&4;h.reason=midi_output_state_>>3;
        }
        return h;
    }
    const char* MidiStatus() const {
        if(connected_ && midi_supported_ && midi_output_state_==UINT32_MAX)
            return "MIDI endpoint health unknown";
        BroTracker::FormatMidiHealth(MidiHealth(diagnostic_now_),MidiRecoveryStopped(),midi_output_status_,sizeof(midi_output_status_));
        return midi_output_status_;
    }
    bool MidiRecoveryStopped() const {return connected_ && !std::strcmp(state_,"IDLE") && !TransportPending();}
    void SetAudioOutputPreference(BroTracker::AudioOutputChoice value) { audio_preference_=value; }
    void SetSwapChannelsPreference(bool value) { swap_channels_preference_=value; }
    bool AudioOutputConfirmed() const { return audio_confirmed_; }
    void SetMidiNoteDelay(unsigned ms,bool invalid=false){midi_delay_.Configure(ms,invalid);}
    bool MidiDelayReady()const{return midi_delay_.Ready();}
    const char* MidiDelayStatus()const{return midi_delay_.Status();}
    bool DeviceFactsSupported() const {return device_facts_supported_;}
    const BroTracker::DeviceFacts* DeviceFacts() const {return device_facts_valid_?&device_facts_:nullptr;}
    bool AudioTransportReady() const {
        return !AudioConfigurationRequired() || audio_confirmed_;
    }
    const char* AudioReadinessStatus() const;
    // Diagnostic-only read: close only at a complete-line, command-idle boundary.
    bool DiagnosticReleaseReady() const {
        return tx_offset_==tx_size_ && pending_==Command::None && !TransportPending()
            && !PublicationBusy() && !pattern_assembler_.Active();
    }
    // Last device-reported route, including ERROR active=. Confirmation is separate.
    const char* ActiveAudioOutput() const { return audio_active_; }
    // Optional host observer of confirmed transport replies; no serial ownership.
    void SetTransportObserver(void (*fn)(void*,const char*,std::uint32_t),void* context) {observer_=fn;observer_context_=context;}
    bool Start();
    bool Stop();
    bool RequestBinaryStop(BroTracker::BinaryBtt::Link&, std::uint32_t now);
    bool Pause();
    bool Continue();
    bool SupportsPatternTransport() const { return transport_supported_; }
    bool Paused() const;
    bool Playing() const;
    bool TransportPending() const;
    bool Connected() const { return connected_; }
    enum class SdAvailability { Unknown, Available, Unavailable };
    SdAvailability SdStatus() const {return connected_ ? sd_status_ : SdAvailability::Unknown;}
    // Unknown/legacy status is never converted into a card failure.
    bool UserActionsBlocked(bool wait_for_session_checkpoint=false) const {
        // A screen transition can wait for its own checkpoint. Every other
        // storage, restoration, connection and synchronization guard still wins.
        const bool checkpoint=wait_for_session_checkpoint && btt_save_session_ && BttSaveInProgress();
        return visit_keep_uncertain_ || visit_verify_pending_ || ContextEditorHeld() || ((!checkpoint) && (BttSaveInProgress() || bulk_->UploadActive())) || target_client_.Active() || btt_restore_pending_ || btt_restore_hold_ || btt_mismatch_ || BttLoading() || export_receiver_.Active() || !connected_ || SdStatus()==SdAvailability::Unavailable || !StartupPatternReady() ||
            (!startup_selection_enabled_ && !initial_sync_ready_) || (!pattern_assembler_.Snapshot() && !HasOwnedContext()) || continuity_pending_;
    }
    bool StopAvailable() const {return connected_ && SdStatus()!=SdAvailability::Unavailable;}
    bool LivePatternEditingAvailable() const {
        return !UserActionsBlocked() && preview_.Supported() && !FilePending() && !PublicationBusy() && !TransportPending();
    }
    bool WorkingPatternApplied(const BroTracker::RealtimePattern& pattern) const {
        const auto* remote=preview_.VerifiedWorking();
        return !UserActionsBlocked() && preview_.Phase()==BroTracker::HostPreviewPhase::Synchronized &&
            remote && BroTracker::SamePattern(pattern,*remote);
    }
    const char* WorkingPatternStatus()const{return preview_.Status();}
    // Only re-arm GET for an uncertain publication; never authorize host writes.
    bool PublicationReadbackRetryAvailable() const {
        return StopAvailable() && publication_.Phase()==BroTracker::HostPublicationPhase::Uncertain &&
            snapshot_version_==2 && !pattern_assembler_.Active();
    }
    // Explicit existing recovery operations only, never ordinary editing/transport.
    bool ReconnectRecoveryActionsAvailable() const {
        return StopAvailable() && continuity_pending_ && continuity_frozen_ &&
            pattern_assembler_.Snapshot() && (!preview_.Supported() || preview_.VerifiedWorking());
    }
    bool Stopped() const { return stopped_; }
    bool Finished() const;
    bool StartCancelled() const { return start_cancelled_; }
    // Read-only UI state: queued or transmitted START still awaiting a response.
    bool StartPending() const { return start_queued_ || pending_ == Command::Start; }
    const char* Status() const;
    // No live view when disconnected. A connected legacy peer is represented
    // explicitly with telemetry_available=false; controls remain usable.
    std::optional<LivePlaybackView> PlaybackView(std::uint32_t now) const;

private:
    friend struct BtxBusyRegression;
    std::uint64_t dev_intents_[8]{},dev_tx_id_=0,dev_tx_completed_id_=0;
    bool dev_tx_blocked_=false;
    void TraceAdmitted(const char*,std::uint64_t);
    void TraceRejectionFlags();
    void TraceTxBegin();
    void TraceTxProgress(int);
    enum class BttLoad {Idle,Waiting,Device,Map,Download,Digest,BootDigest,Readback,Context,RestoreBaseline,RestoreCheck,PatternImport,RestartProof,RestartClaim,RecoveryInfo,RecoveryConfirm,RecoveryApply,RecoveryCheck};
    enum class PatternImport {Context,Read,Upload,Adopt,Wait};
    PatternImport pattern_import_phase_=PatternImport::Read;
    bool pattern_import_cap_=false;
    uint32_t pattern_import_id_=0;
    unsigned pattern_import_next_=0,pattern_import_cells_=0;
    uint32_t pattern_import_cancel_=0;
    BroTracker::PatternSnapshotAssembler pattern_import_read_;
    BroTracker::BinaryPattern::Reader binary_import_reader_{pattern_import_read_};
    BroTracker::BinaryUsb::RequestId binary_import_request_ = 0;
    bool ReceiveBinaryPatternImport(const BroTracker::BinaryUsb::Frame&,uint32_t);
    bool ServiceBinaryPatternImport(uint32_t);
    bool ServiceBinaryLoadCancel(uint32_t);
    bool ReceiveBinaryLoadCancel(const BroTracker::BinaryUsb::Frame&);
    BroTracker::BinaryUsb::RequestId binary_cancel_request_ = 0, binary_cancel_target_ = 0;
    BroTracker::BinaryStorage::Operation binary_cancel_operation_{};
    uint32_t binary_cancel_at_ = 0;
    bool binary_cancel_sent_ = false;
    BroTracker::BttWorkingSnapshot pattern_import_snapshot_;
    BroTracker::DevicePatternSnapshot pattern_import_runtime_;
    bool RequestPatternImport(std::string_view,uint32_t);
    void ServicePatternImport(uint32_t);
    bool PatternImportLine(std::string_view,uint32_t);
    BttLoad btt_load_=BttLoad::Idle;
    bool btt_readonly_retry_=false;uint32_t btt_readonly_retry_at_=0;
    bool QueueBttReplacement(const std::string& destination,std::uint32_t now,bool fresh);
    bool BttLoading()const{return btt_load_!=BttLoad::Idle;}
    bool new_tune_supported_=false,btt_new_tune_=false;
    BroTracker::Bulk::Id btt_new_identity_{};
    bool btt_cap_=false,download_cap_=false,upload_cap_=false,btt_mismatch_=false,btt_submitted_=false,btt_status_pending_=false,btt_editor_install_=false;
    mutable char btt_status_[160]{};
    bool btt_private_pending_=true,btt_restore_readiness_=false;
    bool btt_context_cap_=false,btt_restore_pending_=false,btt_restore_offered_=false;
    bool btt_restoring_=false,btt_restore_hold_=false,btt_restore_survived_=false,btt_restore_dirty_=false;
    bool btt_restore_verified_=false,btt_restore_install_=false;
    unsigned btt_restore_retries_=0;
    uint32_t btt_restore_read_id_=0;bool btt_restore_label_=false;
    std::string btt_context_path_;
    BroTracker::PatternSnapshotAssembler btt_restore_snapshot_; // Host-only working readback.
    static constexpr uint32_t kBttRestoreTimeoutMs=60000;
    uint32_t btt_restore_elapsed_=0,btt_restore_tick_=0;
    void ServiceBttRestoreDeadline(uint32_t);
    void StartBttRestore(uint32_t);
    bool RestartProofMatches() const;
    bool RestartCandidateMatches() const;
    BroTracker::Bulk::Id SessionScope() const;
    BroTracker::BinaryUsb::RequestId binary_recovery_apply_ = 0;
    void FinishSessionExit();
    struct RestartReadProof {
        uint32_t sequence=0,context=0,pattern=0,edit=0,generation=0,bytes=0,raw=0,crc=0,bpm=0,mute=0;
        BroTracker::Bulk::Id link{};
    } restart_read_;
    bool restart_cap_=false,restart_restoring_=false;
    bool saved_recovery_cap_=false,saved_recovery_=false;
    struct SavedRecoveryOffer {
        BroTracker::Bulk::Id link{};
        uint32_t context=0,stamp=0,pattern=0,ordinal=0,bytes=0,crc=0;
        std::string destination;
    } saved_recovery_offer_;
    uint32_t checkpoint_context_=0,checkpoint_edit_=0,checkpoint_crc_=0,exit_release_at_=0,btt_save_edit_=0;
    uint32_t checkpoint_tempo_id_=0,checkpoint_mute_next_=0;

    uint32_t btt_at_=0,btt_poll_=0,btt_pattern_=0,btt_generation_=0,btt_map_offset_=0;
    std::array<uint32_t,99> btt_map_{};
    std::string btt_pending_path_,btt_destination_;
    BroTracker::BttWorkingTune btt_working_;
    BroTracker::BttTargetClient target_client_;
    enum class BttSavePhase { Idle, Inspect, Upload, Commit, Release, PatternRequest, PatternWait, ContextRequest, ContextWait, HandoffRequest, HandoffWait };
    BttSavePhase btt_save_phase_=BttSavePhase::Idle;
    BttSaveFacts btt_save_;
    BttNamedSaveBaseline btt_named_save_;
    uint64_t btt_document_lifetime_=0,btt_save_lifetime_=0;
    BroTracker::BttWorkingSnapshot btt_save_snapshot_;
    std::string btt_save_boot_;
    bool direct_cap_=false,btt_save_session_=false,host_checkpoint_failed_=false,checkpoint_on_stop_=false;
    uint64_t checkpoint_revision_=0,checkpoint_lifetime_=0,checkpoint_observed_=0;
    uint32_t checkpoint_changed_at_=0;
    unsigned checkpoint_mute_=0,checkpoint_observed_mute_=0;
    std::string checkpoint_destination_;
    EditCursor checkpoint_view_{};
    bool contextual_checkpoint_cap_=false;
    uint32_t checkpoint_pattern_=0,btt_save_pattern_id_=0;
    bool ContextCheckpointReady()const;
    bool StartDirectCheckpoint(uint32_t);
    bool StartDirectTransfer(uint32_t);
    void ServiceHostCheckpoint(uint32_t);
    bool BinaryCheckpointReady() const;
    bool ServiceBinaryCheckpoint(uint32_t);
    bool ServiceBinaryNamedSave(uint32_t);
    bool ServiceBinaryStandaloneSave(uint32_t);
    bool binary_standalone_save_ = false;
    bool ReceiveBinaryNamedSave(const BroTracker::BinaryUsb::Frame&, uint32_t);
    BroTracker::BinaryUsb::RequestId binary_named_request_ = 0;
    bool binary_named_inspection_ = false;
    bool ReceiveBinaryCheckpoint(const BroTracker::BinaryUsb::Frame&, uint32_t);
    unsigned CheckpointMute() const;
    enum class BinaryCheckpointPhase { Ready, WaitingForStorage, Context, Release };
    BinaryCheckpointPhase binary_checkpoint_phase_ = BinaryCheckpointPhase::Ready;
    BroTracker::BinaryUsb::RequestId binary_checkpoint_request_ = 0;
    bool binary_checkpoint_state_current_ = false;
    bool handoff_cap_=false,btt_save_complete_=false;
    bool pattern_export_cap_=false,btt_save_export_=false;
    uint32_t btt_pattern_export_id_=0;
    uint32_t btt_save_at_=0,btt_save_context_=0;
    BroTracker::DevicePatternSnapshot btt_save_pattern_;
    bool BttSaveLine(uint32_t);
    bool BttSaveSettled()const;
    const char* BttNamedSaveBlocker(bool pattern_export)const;
    void ServiceBttSave(uint32_t now);
    void FinishBttSave(BttSaveState,const char*);
    void FailBttSave(BttSaveState,const char*);
    void DisconnectBttSave();
    uint64_t btt_adopted_revision_=0;
    std::unique_ptr<const btt::Document> btt_received_;
    BttBulkTransport* bulk_=nullptr;
    bool btt_digest_cap_=false;
    BroTracker::BttLoadIdentity btt_digest_request_{};
    unsigned btt_digest_polls_=0;
    bool btt_boot_cap_=false,btt_boot_matched_=false,btt_current_cap_=false,btt_current_check_=false;
    std::array<uint32_t,4> btt_current_state_{}; // published ID, working ID, published BPM, working BPM
    std::array<char,33> btt_restore_boot_{};
    BroTracker::BttLoadIdentity btt_boot_request_{};
    void ConfirmBttDigest(std::string_view reply,bool boot);
    void VerifyBttDigest(uint32_t value,bool boot);
    void AdoptBtt(const btt::Document& document);
    void InstallBtt(uint32_t bytes, uint32_t crc);
    unsigned btt_readback_retries_=0;
    uint32_t btt_readback_id_=0,btt_readback_retry_at_=0;
    bool btt_readback_retry_pending_=false;
    bool BttPatternReadback()const;
    void BttReadbackFailed(uint32_t);
    void RequestBttReadback(uint32_t);
    void ServiceBttLoad(uint32_t);
    bool ServiceBinaryBttRestore(uint32_t);
    bool ReceiveBinaryBttRestore(const BroTracker::BinaryUsb::Frame&, uint32_t);
    BroTracker::BinaryUsb::RequestId binary_btt_restore_request_ = 0;
    void ApplyBttMap(const BroTracker::BinaryStorage::InstrumentMapPage&, uint32_t now);
    void ApplyBttContext(const BroTracker::BinaryStorage::CurrentTune&);
    void ApplyBttCleanup(const BroTracker::BinaryStorage::CleanupFacts&);
    void ApplyBootSessionResult(BroTracker::PatternFileResult);
    void ApplyRestoredView(BroTracker::SessionView);
    bool BttLine(uint32_t);
    void FailBttLoad(const char*,bool mismatch);
    bool ModelEdits(const LocalPatternEditor&);
    BttCandidateReceiver export_receiver_;
    bool export_supported_=false;uint32_t export_request_=0;
    bool midi_instrument_channel_supported_=false;
    unsigned identity_midi_channel_=0,define_midi_channel_=0,define_applied_channel_=0;
    bool sample_tuning_supported_=false;
    BroTracker::SampleTuning identity_tuning_{},define_tuning_{},define_applied_tuning_{};
    BroTracker::HostMidiNoteDelay midi_delay_;
    char logged_midi_delay_[256]{};
    bool device_facts_supported_=false,device_facts_valid_=false;
    BroTracker::DeviceFacts device_facts_;
    bool sd_status_supported_=false;
    SdAvailability sd_status_=SdAvailability::Unknown;
    void (*observer_)(void*,const char*,std::uint32_t)=nullptr;
    void* observer_context_=nullptr;
    void Observe(const char* event,std::uint32_t now){if(observer_)observer_(observer_context_,event,now);}
    enum class Command { None, List, Hello, Status, Start, Stop, Pause, Continue, Audio, StorageReady, Storage, File };
    BroTracker::DevelopmentPattern startup_pattern_;
    bool startup_pattern_valid_=true,load_rejected_=false,startup_configured_=false,initial_sync_ready_=false,draft_deferred_=false;
    BroTracker::DevelopmentPattern file_pattern_;
    PatternLoadState pattern_load_state_=PatternLoadState::Idle;
    BroTracker::PatternDirectoryPage list_page_{},list_staging_{};
    bool path_supported_=false;
    unsigned wav_list_version_=3;
    std::string pattern_save_destination_;
    bool file_browser_supported_=false;
    bool wav_browser_supported_=false,wav_stereo_supported_=false,wav_rates_supported_=false,
        wav_pcm8_supported_=false,wav_lq_supported_=false,list_browser_=false;std::string wav_request_path_;
    bool wav_fallback_=false,wav_dir_received_=false,wav_info_received_=false;
    BroTracker::WavBrowsePage wav_page_{},wav_staging_{};
    BroTracker::WavDirectoryResult wav_error_=BroTracker::WavDirectoryResult::ReadError;
    bool wav_supported_=false,list_wav_=false;
    BroTracker::HostWallClock wall_clock_;
    bool clock_submission_=false;
    bool waveform_supported_=false;
    char session_lineage_[BroTracker::kSessionLineageSize+1]{};
    bool session_lineage_persisted_=false;
    bool session_lineage_claim_=false;
    bool session_lineage_claim_sent_=false;
    BroTracker::SampleWaveformTransfer waveform_;
    BroTracker::BinaryWaveformClient binary_waveform_{waveform_};
    bool list_supported_=false,list_queued_=false,list_pending_=false,list_ready_=false;
    unsigned list_version_=1;
    std::uint32_t list_id_=0,list_offset_=0,list_started_=0;
    char list_status_[96]{};
    FileAction file_action_=FileAction::None;
    std::string pattern_source_;
    bool pattern_save_supported_=false,pattern_save_succeeded_=false;
    bool pattern_path_cap_=false,pattern_load_path_=false,pattern_save_path_=false,pattern_source_path_=false;
    uint32_t pattern_next_request_=1,pattern_request_=0;
    std::string pattern_pending_path_;
    bool session_save_succeeded_=false,session_save_recovery_required_=false,session_storage_ready_=false,session_ready_required_=false;
    uint32_t session_retry_at_=0;
    char file_status_[160]{};
    static constexpr uint32_t kCloseDeadlineMs=5000;
    enum class ExitPhase { Idle, Stopping, Readiness, Synchronizing, Saving, Releasing, Saved, Failed };
    void ServiceExit(std::uint32_t now);
    void FailExit(const std::string& reason);
    ExitPhase exit_phase_=ExitPhase::Idle;std::string exit_status_;
    std::uint32_t exit_requested_at_=0,exit_tempo_=0;bool exit_tempo_pending_=false,exit_tempo_uncertain_=false,session_save_uncertain_=false;
    bool exit_requested_=false,exit_done_=false;
    std::uint32_t file_requested_at_=0;
    bool FileIdle() const;
    const char* LoadLabel() const;
    char load_label_[40]{};
    bool working_storage_supported_=false;
    bool storage_supported_=false,startup_attempted_=false,startup_applied_=false,startup_done_=false,startup_failed_=false;
    bool storage_ready_supported_=false,startup_stop_sent_=false,startup_ready_sent_=false,startup_storage_ready_=false;
    bool startup_context_cleared_=false,startup_editor_ready_=false;
    bool startup_selection_enabled_=false;
    bool startup_fallback_enabled_=false,startup_decided_=false,startup_fallback_=false,boot_status_known_=false,boot_session_valid_=false,boot_fallback_allowed_=false,new_pattern_supported_=false;
    std::uint32_t startup_revision_=0;
    bool QueueTransport(Command command);
    void PrepareStop();
    void RetireUnsubmittedBinary(BroTracker::BinaryUsb::RequestId id, bool refused = false);
    void AcknowledgeStop(std::uint32_t now);
    void BinaryStopCompleted(BroTracker::BinaryBtt::Link::StopToken, BroTracker::BinaryUsb::Result,
                             std::uint32_t now);
    BroTracker::BinaryBtt::Link::StopToken binary_stop_{};
    const char* PublicationUnavailable(const LocalPatternEditor& editor) const;
    Command transport_queued_ = Command::None;
    bool transport_supported_ = false;
    void Log(const char* message, const char* detail = "");
    void Disconnect(const char* reason);
    void Send(Command command, std::uint32_t now);
    void OnLine(std::uint32_t now);
    void ServiceSerial(std::uint32_t now);
    void ServiceBinarySerial(std::uint32_t now);
    static void ReceiveBinaryFrame(void*, const BroTracker::BinaryUsb::Frame&);
    void OnBinaryFrame(const BroTracker::BinaryUsb::Frame&);
    bool ReceiveBinaryStartup(const BroTracker::BinaryUsb::Frame&);
    bool ReceiveBinaryDiagnostics(const BroTracker::BinaryUsb::Frame&);
    void ServiceBinaryDiagnostics(uint32_t now);
    BroTracker::BinaryUsb::RequestId binary_diagnostics_request_=0;
    uint32_t binary_diagnostics_at_=0;
    bool binary_diagnostics_sent_=false;
    bool ReceiveBinaryMidiDelay(const BroTracker::BinaryUsb::Frame&,uint32_t);
    bool ServiceBinaryMidiDelay(uint32_t);
    BroTracker::BinaryUsb::RequestId binary_midi_delay_request_ = 0;
    BroTracker::BinaryTransport::Operation binary_midi_delay_operation_{};
    uint32_t binary_midi_delay_at_ = 0;
    bool ReceiveBinaryBrowse(const BroTracker::BinaryUsb::Frame&);
    BroTracker::BinaryStorage::ListReceiver binary_list_;
    void ServiceBinaryBrowse(uint32_t now);
    bool ReceiveBinaryInstrument(const BroTracker::BinaryUsb::Frame&);
    void ServiceBinaryInstrument(uint32_t now);
    BroTracker::BinaryInstrument::VisitRequest BinaryVisitCommand(BroTracker::BinaryInstrument::Operation) const;
    bool ReceiveBinaryVisit(const BroTracker::BinaryUsb::Frame&);
    bool ServiceBinaryVisit(uint32_t now);
    BroTracker::BinaryUsb::RequestId binary_visit_request_ = 0;
    BroTracker::BinaryInstrument::Operation binary_visit_operation_{};
    uint32_t binary_visit_generation_ = 0;
    uint32_t visit_pattern_activation_ = 0;
    BroTracker::BinaryUsb::RequestId binary_instrument_request_ = 0;
    BroTracker::BinaryInstrument::Operation binary_instrument_operation_{};
    uint32_t binary_instrument_at_ = 0;
    unsigned binary_instrument_slot_ = 0;
    bool binary_instrument_parameters_ = false;
    BroTracker::BinaryInstrument::AuditionClient binary_audition_;
    BroTracker::BinaryUsb::RequestId binary_audition_start_ = 0, binary_audition_cancel_ = 0;
    BroTracker::BinaryUsb::RequestId binary_audition_target_ = 0;
    uint32_t binary_audition_cancel_at_ = 0;
    bool ReceiveBinaryAudition(const BroTracker::BinaryUsb::Frame&);
    void ServiceBinaryAudition(uint32_t now);
    bool RequestBinaryStartup(std::uint32_t now);
    bool ServiceBinaryPublication(uint32_t now);
    bool ReceiveBinaryPublication(const BroTracker::BinaryUsb::Frame&, uint32_t now);
    BroTracker::BinaryUsb::RequestId binary_publication_request_ = 0;
    unsigned binary_publication_cells_ = 0;
    uint32_t binary_publication_hash_ = 0;
    bool binary_publication_open_ = false, binary_publication_commit_ = false;
    BroTracker::BinaryPattern::Kind binary_publication_kind_ = BroTracker::BinaryPattern::Kind::Publication;
    BroTracker::BinaryUsb::RequestId binary_target_query_ = 0;
    uint32_t binary_target_queried_ = 0, binary_target_query_at_ = 0;
    void RejectBinaryRuntimePattern(const char* reason);
    enum class BinaryStartup { Audio, Metadata, Lineage, SdStatus, PatternState, PatternRead, RuntimePattern, Ready };
    BinaryStartup binary_startup_ = BinaryStartup::Audio;
    BroTracker::BinaryUsb::RequestId binary_startup_request_ = 0;
    BroTracker::BinaryUsb::RequestId binary_browse_request_ = 0;
    BroTracker::BinaryStorage::BrowseReceiver binary_browse_;
    BroTracker::BinaryPattern::Context binary_pattern_context_{};
    std::uint32_t binary_startup_at_ = 0;
    BroTracker::BinaryUsb::RequestId binary_transport_request_ = 0;
    BroTracker::BinaryTransport::Operation binary_transport_operation_ = BroTracker::BinaryTransport::Operation::Query;
    std::uint32_t binary_activation_ = 0;
    bool binary_transport_superseded_ = false;
    void SnapshotFailed(std::uint32_t now);
    bool write_backpressure_=false;
    void ClearPosition();
    BroTracker::PatternSnapshotAssembler pattern_assembler_;
    BroTracker::BinaryPattern::Reader binary_pattern_reader_{btt_restore_snapshot_};
    uint32_t binary_pattern_published_ = 0, binary_pattern_pending_ = 0;
    unsigned snapshot_version_ = 1;
    bool snapshot_supported_ = false, snapshot_requested_ = false, snapshot_failed_ = false;
    unsigned snapshot_retries_=0;
    bool snapshot_retry_pending_=false;
    std::uint32_t snapshot_retry_at_=0;
    std::uint32_t next_snapshot_id_ = 1; // Never reused/wrapped within this host instance.
    LivePlaybackView live_;
    HostChannelMeters channel_meters_;
    bool position_received_ = false;
    std::uint32_t position_at_ = 0;
    std::uint64_t position_tick_floor_=0;
    unsigned position_entry_=0;
    bool position_needs_activation_=false;
    std::uint32_t performance_at_ = 0;
    std::unique_ptr<SerialTransport> transport_;
    bool opened_ = false;
    FILE* log_;
    std::uint32_t diagnostic_now_=0;
    char logged_preview_status_[96]{};
    char logged_publication_status_[192]{},logged_gain_status_[192]{};
    const char* test_device_;
    BroTracker::AudioOutputChoice audio_preference_=BroTracker::AudioOutputChoice::Default;
    bool swap_channels_preference_=false;
    bool audio_swap_supported_=false;
    bool audio_request_v2_=false;
    bool AudioConfigurationRequired() const {
        return audio_supported_ || audio_swap_supported_ || swap_channels_preference_ ||
            audio_preference_!=BroTracker::AudioOutputChoice::Default;
    }
    mutable char midi_output_status_[192]{};
    std::uint32_t midi_health_at_=0;
    unsigned midi_output_state_=UINT32_MAX;
    bool midi_supported_=false;
    bool audio_supported_=false, audio_sent_=false, audio_confirmed_=false, audio_failed_=false;
    char audio_active_[16]="unknown";
    const char* audio_failure_reason_="rejected";
    mutable char audio_status_[256]{};
    bool connected_ = false;
    bool stopped_ = false;
    Command pending_ = Command::None;
    // At most one START followed by one STOP; STOP must never replace START.
    bool start_queued_ = false;
    bool stop_queued_ = false;
    bool start_cancelled_ = false;
    bool start_unconfirmed_ = false;
    bool start_write_attempted_ = false;
    bool priority_stop_pending_=false,priority_stop_queued_=false;
    uint32_t priority_stop_at_=0;
    unsigned connection_attempt_=0;
    std::uint32_t connection_first_at_=0;
    std::uint32_t last_attempt_ = 0;
    std::uint32_t sent_at_ = 0;
    bool attempted_ = false;
    bool port_opening_ = false;
    bool editor_ready_logged_ = false;
    BroTracker::HostPatternPublication publication_;
    struct TuneActivation {
        BroTracker::PatternActivation activation;
        std::uint32_t pattern=0;
        bool protected_preview=false;
    };
    struct TuneTarget {
        std::uint32_t request=0, pattern=0;
        std::uint64_t revision=0;
    };
    TuneActivation tune_activation_;
    TuneTarget tune_target_, tune_pending_;
    TuneOutgoingEdit tune_outgoing_;
    struct TuneReconciliation {
        BroTracker::PatternActivation activation;
        std::uint64_t revision=0;
        std::uint32_t target=0, edit=0;
        bool armed=false;
    };
    TuneReconciliation tune_reconciliation_;
    enum class TuneBootProof { None, Checking, Verified, Failed };
    TuneBootProof tune_boot_proof_=TuneBootProof::None;
    bool tune_reconnect_=false;
    bool binary_stopped_target_=false;
    bool StartPatternTarget(const BroTracker::PatternActivation&,std::uint32_t,unsigned,
                            const BroTracker::RealtimePattern&,std::uint32_t,bool stopped=false);
    bool SyncTuneActivation(LocalPatternEditor&,std::uint32_t now);
    bool VerifyTuneReboot(const BroTracker::PatternActivation&,std::uint32_t now);
    void RetainTuneOutgoing(std::uint32_t edit);
    bool HasOwnedContext() const {
        return tune_activation_.protected_preview && tune_activation_.pattern &&
            pattern_target_.Matches(tune_activation_.activation);
    }
    bool ContextEditorHeld() const {
        const auto* state=pattern_target_.State();
        return pattern_target_.supported && (!state || explicit_context_edit_ ||
            (binary_stopped_target_ && (pattern_target_.Busy() ||
                pattern_target_.Request().phase==BroTracker::TargetPhase::Accepted)) ||
            (state->protected_preview && (!tune_activation_.pattern ||
                !pattern_target_.Matches(tune_activation_.activation))));
    }
    BroTracker::HostPatternTarget pattern_target_;
    BroTracker::HostPatternPreview preview_;
    bool QueuePatternPreview(std::uint32_t now,bool explicit_context);
    bool tx_pattern_target_=false, contextual_full_=false, explicit_context_edit_=false;
    std::uint32_t target_status_at_=0;
    // Host RAM only. Frozen across disconnect, including reset/different dimensions.
    BroTracker::DevicePatternSnapshot continuity_baseline_{};
    BroTracker::RealtimePattern continuity_draft_{};
    BroTracker::DeviceFacts continuity_device_{};
    bool continuity_contextual_=false;
    std::uint32_t continuity_tempo_=0;
    bool continuity_pending_=false,continuity_ready_=false,continuity_frozen_=false,continuity_auto_=false;

    BroTracker::HostChannelGains gains_;
    mutable char tempo_status_[96]{};
    BroTracker::HostTempo tempo_; bool tx_tempo_=false, tempo_publication_=false;
    BroTracker::HostMasterVolume volume_;bool tx_volume_=false;mutable char volume_status_[48]{};
    bool replace_supported_=false,define_replace_=false,relink_supported_=false,define_relink_=false;unsigned define_slot_=0;
    bool define_supported_=false,define_pending_=false,define_queued_=false,define_success_=false;
    bool live_type_supported_=false;
    bool live_edit_supported_=false,define_edit_=false,define_restore_=false,define_cancelled_=false,cancel_live_queued_=false;
    unsigned define_result_=8;
    bool visit_established_=false,visit_ready_=false,visit_begin_queued_=false,visit_end_queued_=false,visit_ending_=false;
    std::string visit_error_;
    std::uint32_t visit_id_=0,visit_sequence_=0,visit_sent_at_=0,cancel_live_id_=0;
    std::array<std::uint32_t,4> instrument_process_{};
    bool retained_edit_cap_=false,visit_scoped_=false;
    BroTracker::DeviceFacts visit_device_;
    bool visit_boot_lost_=false;
    bool ScopedVisitSameBoot()const{return visit_scoped_ && visit_id_ && device_facts_valid_ &&
        BroTracker::CompareDeviceBoot(visit_device_,device_facts_)==BroTracker::BootComparison::SameBoot;}
    void RetireInstrumentVisitAfterBootChange();
    BroTracker::BttWorkingTune::PreparedSampleEdit prepared_sample_edit_;
    BroTracker::BttWorkingTune::PreparedSampleEdit visit_sample_edit_;
    bool visit_sample_staged_ = false, visit_keep_uncertain_ = false;
    bool ConfirmVisitSampleEdit(bool verified = false);
    bool ServiceVisitVerification(uint32_t now);
    bool ReceiveVisitVerification(const BroTracker::BinaryUsb::Frame&, uint32_t now);
    BroTracker::BinaryUsb::RequestId visit_verify_request_ = 0;
    uint32_t visit_verify_generation_ = 0, visit_verify_at_ = 0;
    unsigned visit_verify_attempts_ = 0;
    bool visit_verify_pending_ = false;
    bool visit_context_only_ = false;
    bool EnsureInstrumentProcess();
    unsigned FormatInstrumentVisit(const char* verb);
    bool QueueInstrumentCommand(std::uint32_t now,bool rollback_only=false);
    bool define_reconcile_required_=false; // Cleared only by a fresh count after disconnect.
    bool define_preserves_source_=false,define_source_unconfirmed_=false;
    // A restore is source-safe only until the device may have replaced this
    // slot's binding during the retained visit, even if its path matches.
    std::array<bool,99> visit_source_changed_{},visit_definition_changed_{};
    void MarkDefinitionUnconfirmed();
    unsigned define_expected_=0,define_type_=0;std::uint32_t define_id_=0,define_started_=0;char define_resource_[BroTracker::kSamplePathMaximum+1]{};std::string define_error_;
    bool collection_supported_=false,collection_request_=false,collection_ready_=false;unsigned collection_count_=0;
    bool identity_supported_=false,identity_request_=false,identity_ready_=false,identity_extended_=false,identity_facts_ready_=false;
    unsigned identity_availability_=0;char identity_resource_[BroTracker::kSamplePathMaximum+1]{};
    unsigned identity_number_=0,identity_type_=0;
    std::uint32_t identity_requested_at_=0;
    bool snapshot_metadata_supported_=false,restore_view_pending_=false,host_view_seen_=false;
    EditCursor host_view_{},restored_view_{},save_view_{};
    BroTracker::HostChannelMute mute_; bool tx_mute_=false;
    bool tx_gains_=false;
    bool publish_queued_=false, tx_preview_=false, editor_seen_=false, preview_session_=false;
    BroTracker::RealtimePattern observed_editor_;
    BroTracker::DevicePatternSnapshot queued_baseline_;
    BroTracker::RealtimePattern queued_publication_;
    bool paused_publication_supported_ = false;
    bool publication_supported_ = false, next_discovery_expected_ = false, next_fresh_ = false;
    std::uint32_t next_publication_id_ = 0;
    bool publication_readback_requested_ = false, next_refresh_ = false;
    bool tx_publication_ = false;
    // Zero reported bytes may still mean the asynchronous worker owns the line.
    bool tx_write_attempted_=false;
    bool audition_supported_=false,audition_live_supported_=false,audition_queued_=false,audition_waiting_=false;
    std::uint32_t audition_id_=0,audition_cancel_id_=0,audition_sent_at_=0;std::string audition_path_,audition_error_;
    char tx_[BroTracker::kPathProtocolCapacity]{};
    unsigned int tx_size_ = 0, tx_offset_ = 0;
    char line_[BroTracker::kWaveformLineCapacity]{};
    unsigned int used_ = 0;
    bool overflow_ = false;
    char state_[16] = "UNKNOWN";
};
