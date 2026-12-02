#include "bringup_serial.h"
#include <sstream>
#include <algorithm>

void BringUpSerial::FailBttLoad(const char* why,bool mismatch){
    btt_mismatch_|=mismatch;btt_load_=BttLoad::Idle;pattern_load_state_=PatternLoadState::Failed;btt_received_.reset();
    std::snprintf(file_status_,sizeof(file_status_),"%.150s",why);Log("BTT LOAD:",file_status_);
    preview_.Suspend(btt_mismatch_);
}
void BringUpSerial::CancelBttLoad(){
    if(!BttLoading())return;
    bulk_->CancelDownload();
    // A transmitted LOAD is never replayed/rolled back. Its cancellation may
    // race publication; keep the prior host model locked until explicit reload.
    FailBttLoad("BTT LOAD cancelled; prior host draft retained",btt_submitted_);
}
bool BringUpSerial::BttLine(uint32_t now){
    const std::string_view line(line_,used_);
    if(line=="BTBTT1 LOADCAP 1"){btt_cap_=connected_;return true;}
    if(line=="BTBULK1 DOWNLOADCAP 1 1 current"){download_cap_=connected_;return true;}
    if(line.rfind("BTBTT1 PRIVATE 1 ",0)==0){
        uint32_t f[4]{};if(BroTracker::SnapshotFields(line_,used_,"BTBTT1 PRIVATE ",f,4) && f[0]==1){
            btt_status_pending_=false;btt_private_pending_=f[1]!=0 || f[2]!=0;
            if(f[1]==5 && BttLoading())FailBttLoad("Private/session cleanup I/O; prior host draft retained",btt_submitted_);
        }return true;
    }
    if(line.rfind("BTBTT1 STATE 1 ",0)==0){
        if(btt_load_==BttLoad::Device){
            unsigned phase,pattern,bpm,omitted,retained;char reason[80];int n=0;
            if(std::sscanf(line_,"BTBTT1 STATE 1 %u %79s %u %u %u %u%n",&phase,reason,&pattern,&bpm,&omitted,&retained,&n)!=6 || line_[n]){FailBttLoad("Malformed BTT LOAD result",true);return true;}
            if(phase==11 && !std::strcmp(reason,"ok") && retained && pattern){
                btt_pattern_=pattern;btt_map_.fill(0);btt_map_offset_=0;btt_generation_=0;btt_status_pending_=false;btt_load_=BttLoad::Map;
                std::strcpy(file_status_,"BTT loaded on device; receiving complete tune into host RAM");
            }else if(phase==12)FailBttLoad(reason,false);
        }return true;
    }
    if(line.rfind("BTBTT1 MAP 1 ",0)==0){
        if(btt_load_!=BttLoad::Map || !btt_status_pending_)return true;
        std::istringstream input(std::string(line.substr(13)));uint32_t generation,pattern,offset;
        if(!(input>>generation>>pattern>>offset) || !generation || pattern!=btt_pattern_ || offset!=btt_map_offset_ || (btt_generation_ && generation!=btt_generation_)){
            FailBttLoad("BTT stable identity/generation mismatch",true);return true;
        }
        const auto count=std::min(8u,99u-offset);bool end=false;
        for(unsigned i=0;i<count;++i){uint32_t id;if(!(input>>id)){FailBttLoad("Incomplete BTT stable map",true);return true;}btt_map_[offset+i]=id;end|=!id;}
        std::string extra;if(input>>extra){FailBttLoad("Malformed BTT stable map",true);return true;}
        btt_generation_=generation;btt_map_offset_+=count;btt_status_pending_=false;
        if(end || btt_map_offset_==99){
            if(!bulk_->Download(device_facts_.boot,btt_generation_,now)){FailBttLoad("Binary download admission failed; prior host draft retained",true);return true;}
            btt_load_=BttLoad::Download;
        }return true;
    }
    if(BttLoading() && line.rfind("BTBTT1 ERROR ",0)==0){FailBttLoad("Device BTT LOAD/map rejected; prior host draft retained",btt_load_!=BttLoad::Device);return true;}
    return false;
}
void BringUpSerial::ServiceBttLoad(uint32_t now){
    if(now-btt_at_>=60000){CancelBttLoad();return;}
    if(tx_offset_!=tx_size_ || pending_!=Command::None)return;
    auto queue=[&](const char* command){tx_size_=std::snprintf(tx_,sizeof(tx_),"%s\n",command);tx_offset_=0;tx_write_attempted_=false;btt_poll_=now;};
    if(btt_load_==BttLoad::Waiting){
        if(!btt_private_pending_){
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 LOAD 0 %s\n",btt_pending_path_.c_str());tx_offset_=0;tx_write_attempted_=false;
            btt_load_=BttLoad::Device;btt_submitted_=true;btt_poll_=now;
        }else if(!btt_status_pending_ || now-btt_poll_>=1000){queue("BTBTT1 STATUS");btt_status_pending_=true;}
    }else if(btt_load_==BttLoad::Device && now-btt_poll_>=1000)queue("BTBTT1 STATUS");
    else if(btt_load_==BttLoad::Map && !bulk_->Framed()){
        if(!bulk_->Negotiate(device_facts_.boot,now))FailBttLoad("Binary link negotiation failed; prior host draft retained",true);
    }else if(btt_load_==BttLoad::Map && !btt_status_pending_){
        tx_size_=std::snprintf(tx_,sizeof(tx_),"BTBTT1 MAP 1 %u\n",btt_map_offset_);tx_offset_=0;tx_write_attempted_=false;btt_status_pending_=true;
    }else if(btt_load_==BttLoad::Download){
        if(bulk_->DownloadResult()==BttBulkTransport::Result::Failed){FailBttLoad(bulk_->Error(),true);return;}
        if(bulk_->DownloadResult()==BttBulkTransport::Result::Ready){
            btt_received_=bulk_->TakeCandidate();btt_load_=BttLoad::Readback;
            pattern_assembler_.Clear();preview_.FileLoaded();preview_.Suspend(true);
            if(!next_snapshot_id_){FailBttLoad("Pattern readback identity exhausted",true);return;}
            const auto id=next_snapshot_id_++;pattern_assembler_.Request(id,now,2);
            tx_size_=std::snprintf(tx_,sizeof(tx_),"BTPATTERN1 GET 2 %u\n",id);tx_offset_=0;tx_write_attempted_=false;
        }
    }else if(btt_load_==BttLoad::Readback){
        const auto* snapshot=pattern_assembler_.Snapshot();if(!snapshot)return;
        btt::Document document;btt::Workspace work;btt::Pattern pattern;
        if(btt::Validate(btt_received_,document,work)!=btt::Result::Ok || btt::Materialize(document,btt_pattern_,pattern,work)!=btt::Result::Ok ||
           pattern.rows!=snapshot->pattern.active_rows || pattern.channels!=snapshot->pattern.active_channels || document.bpm!=snapshot->tempo_hundredths){FailBttLoad("BTT/editor readback mismatch; prior host draft retained",true);return;}
        bool ended=false;for(unsigned i=0;i<99;++i){const auto id=btt_map_[i];if(!id){ended=true;continue;}
            if(ended || !btt::Find(document,"INST",id) || std::find(btt_map_.begin(),btt_map_.begin()+i,id)!=btt_map_.begin()+i){FailBttLoad("BTT instrument identity map invalid",true);return;}}
        for(unsigned r=0;r<pattern.rows;++r)for(unsigned c=0;c<pattern.channels;++c){
            const auto cell=pattern.At(r*pattern.channels+c);const auto got=snapshot->pattern.cells[r][c];
            const auto stable=got.instrument==BroTracker::kNoInstrumentUpdate?0:got.instrument<99?btt_map_[got.instrument]:0;
            if(cell.note!=got.note || cell.instrument!=stable || cell.timing!=uint8_t(snapshot->pattern.note_off_timing[r][c])){FailBttLoad("BTT stable cell/readback mismatch; prior host draft retained",true);return;}
        }
        if(btt_working_.AdoptCandidate(btt_received_)!=btt::Result::Ok){FailBttLoad("Host BTT adoption failed; prior host draft retained",true);return;}
        const auto bytes=document.saved_bytes,crc=document.whole_crc;
        btt_received_.reset();btt_adopted_revision_=btt_working_.Revision();btt_destination_=btt_pending_path_;
        btt_load_=BttLoad::Idle;btt_mismatch_=false;btt_editor_install_=true;pattern_load_state_=PatternLoadState::Succeeded;
        continuity_pending_=continuity_ready_=continuity_auto_=false;
        pattern_source_=btt_destination_;preview_session_=false;preview_.FileLoaded();preview_.Suspend(false);
        snapshot_requested_=true;snapshot_failed_=false;tempo_.Refresh();next_refresh_=true;collection_request_=true;collection_ready_=false;
        std::snprintf(file_status_,sizeof(file_status_),"BTT loaded | pattern %u | host RAM | Save/upload unavailable",btt_pattern_);
        char evidence[180];std::snprintf(evidence,sizeof(evidence),"bytes=%u raw_crc=%u embedded_crc=%u generation=%u pattern=%u patterns=%u instruments=%u",bytes,bulk_->VerifiedRawCrc(),crc,btt_generation_,btt_pattern_,unsigned(btt_working_.PatternIds().size()),unsigned(btt_working_.InstrumentIds().size()));Log("BTT host adoption validated:",evidence);
    }
}
bool BringUpSerial::ModelEdits(const LocalPatternEditor& editor){
    const auto* draft=editor.Draft();if(!draft)return true;
    if(!editor_seen_ || !BroTracker::SamePattern(*draft,observed_editor_))for(unsigned r=0;r<draft->active_rows;++r)for(unsigned c=0;c<draft->active_channels;++c){
        if(editor_seen_ && draft->cells[r][c].note==observed_editor_.cells[r][c].note && draft->cells[r][c].instrument==observed_editor_.cells[r][c].instrument && draft->note_off_timing[r][c]==observed_editor_.note_off_timing[r][c])continue;
        const auto cell=draft->cells[r][c];const uint32_t stable=cell.instrument==BroTracker::kNoInstrumentUpdate?0:cell.instrument<99?btt_map_[cell.instrument]:0;
        if((cell.instrument!=BroTracker::kNoInstrumentUpdate && !stable) || btt_working_.EditCell(btt_pattern_,r,c,cell.note,stable,uint8_t(draft->note_off_timing[r][c]))!=btt::Result::Ok){
            std::strcpy(file_status_,"Host BTT edit rejected/allocation failed; playback publication blocked");btt_mismatch_=true;return false;
        }
    }
    return true;
}
