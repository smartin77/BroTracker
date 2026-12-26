#pragma once
#include "btt_runtime_digest.h"
#include "audio_output_selection.h"
#include "instrument_identity.h"
#include "midi_note_delay_protocol.h"
#include "sample_waveform_protocol.h"
#include "session_lineage.h"
#include "wall_clock.h"
#include "btt_save_protocol.h"
#include "btt_export_protocol.h"
#include "pattern_storage_protocol.h"
#include "pattern_publication.h"
#include "wav_directory.h"
#include "wav_audition_protocol.h"
#include "new_tune_protocol.h"
#include "btt_target_protocol.h"
#include "btt_commit_protocol.h"
#include "btt_handoff_protocol.h"
#include "btt_pattern_export_protocol.h"
#include "pattern_import_protocol.h"

namespace BroTracker {
// Shared with the production dispatcher. A request is classified by its complete
// grammar, never by a protocol namespace prefix. Existing handlers still own
// readiness, identity, parameter-range and resource checks.
enum class BttSerialCommand { Unknown, Query, PatternRead, WaveformRead, Hello,
    Transport, AudioSetup, MidiDelaySetup, ClockSetup, LineageClaim, Load, LoadStatus, Cancel,
    Save, SaveStatus, Recover, Media, Export, SessionSave, StorageReady, MusicalEdit, LoadList, Browse, Mute, Visit, InstrumentEdit, CandidateAdopt, AuditionPlay, AuditionCancel };
enum class BttSerialDisposition { Dispatch, Reject, EphemeralLineage };
inline BttSerialCommand ClassifyBttSerialCommand(std::string_view line) noexcept {
    using C=BttSerialCommand;
    {uint32_t id;if(SnapshotFields(line.data(),line.size(),"BTBTT1 PREADCANCEL 1 ",&id,1))return C::PatternRead;}
    {uint32_t f[2];if(SnapshotFields(line.data(),line.size(),"BTBTT1 PREADNEXT 1 ",f,2) && f[1] && f[1]<512 && f[1]%16==0)return C::PatternRead;}
    {uint32_t id;char path[256];if(ParsePatternRead(line,id,path,sizeof(path)))return C::PatternRead;}
    {BttHandoff f;if(ParseBttHandoff(line,f,"PADOPT"))return C::CandidateAdopt;}
    NewTuneRequest fresh;if(ParseNewTune(line,fresh))return C::Load;
    {BttHandoff f;if(ParseBttHandoff(line,f))return C::Load;}
    {BttCommitFacts f;uint32_t pattern;char path[256];if(ParseBttPatternExport(line,f,pattern,path,sizeof(path)))return C::Query;}
    {BttCommitFacts f;char path[256];if(ParseBttBind(line,f,path,sizeof(path)))return C::Query;}
    {uint32_t id=0;char path[256];if(ParseBttTargetRequest(line,id,path,sizeof(path)))return C::Query;}
    if(line=="BTBTT1 CONTEXT 1")return C::Query;
    uint32_t digest[5]{};
    if(SnapshotFields(line.data(),line.size(),kBttCurrentQueryPrefix,digest,5) && digest[0]==1 &&
       (digest[1] || digest[2]) && digest[3] && digest[4])return C::Query;
    if(SnapshotFields(line.data(),line.size(),kBttBootQueryPrefix,digest,5) && digest[0]==1 &&
       (digest[1] || digest[2]) && digest[3] && digest[4])return C::Query;
    if(SnapshotFields(line.data(),line.size(),kBttDigestQueryPrefix,digest,5) && digest[0]==1 &&
       (digest[1] || digest[2]) && digest[3] && digest[4])return C::Query;
    BttLoadIdentity load_identity;std::string_view digest_path;
    if(ParseBttDigestLoad(line,load_identity,digest_path))return C::Load;
    if(line=="BTBTT1 STATUS")return C::LoadStatus;
    if(line=="BTBTT1 CANCEL")return C::Cancel;
    if(line=="BTBTT1 CLEANUP 1")return C::Recover;
    if(line=="BTBTT1 MEDIA 1")return C::Media;
    uint32_t audition_id;char audition_path[kSamplePathMaximum+1];
    if(ParseWavAuditionCancel(line,audition_id))return C::AuditionCancel;
    if(ParseWavAuditionPlay(line,audition_id,audition_path))return C::AuditionPlay;
    WavOpenRequest browse;
    if(ParseWavOpen(line.data(),line.size(),browse))return C::Browse;
    uint32_t view[4]{};
    if(SnapshotFields(line.data(),line.size(),"BTBTT1 MAP ",view,2) && view[0]==1 && view[1]<99)return C::Query;
    if(SnapshotFields(line.data(),line.size(),"BTSTORE1 LIST ",view,3) && view[0]==2 && view[1] && view[2]%32==0)return C::LoadList;
    if(line=="BTSTORE1 SAVE 1" || ParseSessionSnapshotSave(line.data(),line.size(),view))return C::SessionSave;
    if(line=="BTSTORE1 READY 1")return C::StorageReady;
    uint32_t request[2]{};
    if(SnapshotFields(line.data(),line.size(),"BTMUTE1 SET 1 ",request,2) && request[0] && request[1]<=255)return C::Mute;
    for(const auto verb:{"BTINS1 VISIT BEGIN ","BTINS1 VISIT END ","BTINS1 VISIT RECOVER "}) {
        uint32_t owner[6]{};
        if(SnapshotFields(line.data(),line.size(),verb,owner,6) && owner[0]==2 && owner[1] &&
           (owner[2] || owner[3] || owner[4] || owner[5]))return C::Visit;
        if(SnapshotFields(line.data(),line.size(),verb,request,2) && request[0]==1 && request[1])return C::Visit;
    }
    InstrumentDefineRequest instrument;
    uint32_t edit[3]{};
    if((ParseInstrumentEdit(line.data(),line.size(),instrument) && instrument.type==1 && !instrument.tuning.Valid()) ||
       (SnapshotFields(line.data(),line.size(),"BTINS1 RESTORE ",edit,3) && edit[0]==1 && edit[1] && edit[2]<99) ||
       (SnapshotFields(line.data(),line.size(),"BTINS1 CANCEL ",edit,2) && edit[0]==1 && edit[1]))
        return C::InstrumentEdit;
    PublicationMessage publication;SparsePreviewMessage sparse;uint32_t tempo[2]{};
    if(ParsePublication(line.data(),line.size(),publication,false) ||
       ParsePublication(line.data(),line.size(),publication,true) ||
       ParseSparsePreview(line.data(),line.size(),sparse) ||
       SnapshotFields(line.data(),line.size(),"BTTEMPO1 SET 1 ",tempo,2))return C::MusicalEdit;
    BttExportRequest export_request;
    if(ParseBttExportRequest(line,export_request))return C::Export;
    BttSaveRequest save;
    if(ParseBttSaveRequest(line,save))return save.action==BttSaveAction::Save?C::Save:
        save.action==BttSaveAction::Status?C::SaveStatus:C::Recover;
    if(line=="BTTEST1 HELLO")return C::Hello;
    if(line=="BTTEST1 START" || line=="BTTEST1 STOP" || line=="BTTEST1 PAUSE" || line=="BTTEST1 CONTINUE")return C::Transport;
    for(const auto query:{"BTTEST1 STATUS","BTSTREAM1 GET","BTDEVICE1 GET 1","BTTEMPO1 GET 1",
        "BTMUTE1 GET 1","BTVOL1 GET 1","BTGAIN1 GET 1","BTMIDI1 GET 1","BTINS1 COLLECTION GET 1"})
        if(line==query)return C::Query;
    unsigned slot=0,version=0;uint32_t id=0,f[6]{};
    if(ParseInstrumentIdentityRequest(line.data(),line.size(),slot) || ParseInstrumentFactsRequest(line.data(),line.size(),slot))return C::Query;
    if(ParseSnapshotRequest(line.data(),line.size(),id,version) ||
       (SnapshotFields(line.data(),line.size(),"BTPREVIEW1 GET 1 ",f,2) && f[0] && f[1]<=1))return C::PatternRead;
    if(ParseClockFields(line,"BTCLOCK1 GET ",f,2) && f[1])return C::Query;
    if(ParseClockFields(line,"BTCLOCK1 SET ",f,6) && f[1])return C::ClockSetup;
    MidiDelayRequest delay;
    if(ParseMidiDelayRequest(line.data(),line.size(),delay))return delay.set?C::MidiDelaySetup:C::Query;
    AudioOutputChoice route;bool swap=false;
    if(ParseAudioOutputRequest(line,route) || ParseAudioOutputRequestV2(line,route,swap))return C::AudioSetup;
    constexpr std::string_view claim="BTSESSION1 CLAIM 1 ";
    if(line.substr(0,claim.size())==claim && ValidSessionLineage(line.substr(claim.size())))return C::LineageClaim;
    // Readback transfer controls mutate only their own cursor/credits, not tune
    // state. Frozen publication and staging exclude these independent transfers.
    char path[kSamplePathMaximum+1];bool fingerprint=false;uint32_t waveform_slot=0;
    if(ParseWaveformGet(line,id,waveform_slot,path,&fingerprint))return C::WaveformRead;
    if((SnapshotFields(line.data(),line.size(),"BTWAVE1 NEXT ",f,3) ||
        SnapshotFields(line.data(),line.size(),"BTWAVE1 RESUME ",f,3)) && f[0]==1 && f[1])return C::WaveformRead;
    if(SnapshotFields(line.data(),line.size(),"BTWAVE1 RANGE ",f,4) && f[0]==1 && f[1])return C::WaveformRead;
    if(SnapshotFields(line.data(),line.size(),"BTWAVE1 CANCEL ",f,2) && f[0]==1 && f[1])return C::WaveformRead;
    constexpr std::string_view load="BTBTT1 LOAD ";
    if(line.substr(0,load.size())==load) {
        const auto split=line.find(' ',load.size());
        if(split!=line.npos && line[load.size()]>='0' && line[load.size()]<='9' && ((SnapshotFields(line.data(),split,load.data(),&id,1) && id) || line.substr(load.size(),split-load.size())=="0") &&
           ValidSamplePath(line.substr(split+1)))return C::Load;
    }
    return C::Unknown;
}
inline BttSerialDisposition BttSerialPolicy(std::string_view line,bool busy,bool retained,
    bool recovery=false,bool settled=true,bool exporting=false,bool playback_blocked=false,bool binary_export=false,bool private_cleanup=false,bool boot_audio_setup=false,bool instrument_edits=false) noexcept {
    using D=BttSerialDisposition;using C=BttSerialCommand;
    uint32_t audition_id;
    if(ParseWavAuditionCancel(line,audition_id))return D::Dispatch;
    // Boot working-pair promotion needs the audio core to become idle first.
    // Permit only discovery and audio activation through that circular wait.
    if(boot_audio_setup && retained && private_cleanup && !recovery && !exporting && !playback_blocked) {
        const auto command=ClassifyBttSerialCommand(line);
        if(command==C::Hello || command==C::AudioSetup)return D::Dispatch;
    }
    // Read-only directory work can pause the cooperative private-file sweep.
    // Its per-step SD lease is released between turns; musical mutations still wait.
    if(private_cleanup && ClassifyBttSerialCommand(line)!=C::Browse)busy=true;
    if(playback_blocked && (line=="BTTEST1 START" || line=="BTTEST1 CONTINUE"))return D::Reject;
    if(exporting) {
        const auto c=ClassifyBttSerialCommand(line);
        if(c==C::CandidateAdopt)return binary_export && !busy && !recovery && settled?D::Dispatch:D::Reject;
        return (!binary_export && c==C::Export) || c==C::Query || c==C::LoadStatus || c==C::SaveStatus ||
            line=="BTTEST1 STOP" || line=="BTTEST1 STATUS"?D::Dispatch:D::Reject;
    }
    if(!busy && !retained && !recovery)return D::Dispatch; // Ordinary dispatcher retains its full grammar.
    const auto command=ClassifyBttSerialCommand(line);
    if(recovery) {
        switch(command) {
        case C::Query:case C::LoadStatus:case C::SaveStatus:case C::Save:case C::Recover:return D::Dispatch;
        case C::Hello:case C::AudioSetup:case C::MidiDelaySetup:case C::ClockSetup:
            return !busy && settled?D::Dispatch:D::Reject;
        case C::LineageClaim:return !busy && settled?D::EphemeralLineage:D::Reject;
        default:return D::Reject;
        }
    }
    switch(command) {
    case C::Mute:case C::Visit:return busy?D::Reject:D::Dispatch;
    case C::InstrumentEdit:return busy || playback_blocked || !instrument_edits?D::Reject:D::Dispatch;
    case C::AuditionPlay:case C::MusicalEdit:return busy || playback_blocked?D::Reject:D::Dispatch;
    case C::SessionSave:case C::StorageReady:return !busy && settled?D::Dispatch:D::Reject;
    case C::Export:case C::Query:case C::LoadStatus:case C::Cancel:case C::Save:case C::SaveStatus:case C::Recover:case C::Media:return D::Dispatch;
    // LOAD still goes through the real stopped/admission guard. It cannot
    // overwrite a submitted owner's storage or silently stop transport.
    case C::Load:return busy?D::Reject:D::Dispatch;
    case C::CandidateAdopt:return !busy && settled?D::Dispatch:D::Reject;
    case C::Browse:case C::LoadList:case C::PatternRead:case C::WaveformRead:case C::Hello:case C::Transport:
    case C::AudioSetup:case C::MidiDelaySetup:case C::ClockSetup:return busy?D::Reject:D::Dispatch;
    // A retained tune can now checkpoint on SD. Claims still do not write SD.
    case C::LineageClaim:return busy?D::Reject:D::Dispatch;
    default:return D::Reject;
    }
}
// Correlated rejection lets clients settle the rejected request without an ACK.
// Keep unknown/mutation rejections generic; never manufacture a success reply.
inline unsigned FormatBttSerialRejection(std::string_view line,char* out,unsigned capacity) noexcept {
    if(const auto size=FormatLiveInstrumentRejection(line,out,capacity))return size;
    {BttHandoff f;if(ParseBttHandoff(line,f,"PADOPT"))
        return std::snprintf(out,capacity,"BTBTT1 PADOPTED 1 %lu 1 0 0 0 %lu %lu %lu 5\n",
            (unsigned long)f.id,(unsigned long)f.length,(unsigned long)f.raw,(unsigned long)f.btt);}
    {uint32_t id;char path[256];if(ParsePatternRead(line,id,path,sizeof(path)))
        return std::snprintf(out,capacity,"BTBTT1 PREADERROR 1 %lu busy\n",(unsigned long)id);}
    uint32_t f[2]{};const auto command=ClassifyBttSerialCommand(line);
    if(command==BttSerialCommand::AuditionPlay) {
        uint32_t id;char path[kSamplePathMaximum+1];
        if(ParseWavAuditionPlay(line,id,path))
            return std::snprintf(out,capacity,"BTWAV1 RESULT 1 %lu 3\n",(unsigned long)id);
    }
    if(command==BttSerialCommand::Browse) {
        WavOpenRequest request;
        if(ParseWavOpen(line.data(),line.size(),request))return std::snprintf(out,capacity,"BTSTORE1 WAVERROR %u %lu 4\n",request.version,(unsigned long)request.request);
    }
    if(command==BttSerialCommand::StorageReady)
        return std::snprintf(out,capacity,"BTSTORE1 NOTREADY 1 busy\n");
    if(command==BttSerialCommand::Mute && SnapshotFields(line.data(),line.size(),"BTMUTE1 SET 1 ",f,2))
        return std::snprintf(out,capacity,"BTMUTE1 REJECTED 1 %lu\n",(unsigned long)f[0]);
    if(command==BttSerialCommand::Visit) {
        for(const auto verb:{"BTINS1 VISIT BEGIN ","BTINS1 VISIT END ","BTINS1 VISIT RECOVER "}) {
            uint32_t owner[6]{};
            if(SnapshotFields(line.data(),line.size(),verb,owner,6))
                return std::snprintf(out,capacity,"BTINS1 VISIT %s 1 %lu\n",
                    std::string_view(verb)=="BTINS1 VISIT RECOVER "?"ABANDONED":"BUSY",(unsigned long)owner[1]);
            if(SnapshotFields(line.data(),line.size(),verb,f,2))
                return std::snprintf(out,capacity,"BTINS1 VISIT BUSY 1 %lu\n",(unsigned long)f[1]);
        }
    }
    return std::snprintf(out,capacity,"BTBTT1 ERROR retained-tune-or-load-busy\n");
}
}
