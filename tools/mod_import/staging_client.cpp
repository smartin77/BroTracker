#include "staging_client.h"
#include <algorithm>
#include <utility>

namespace mod_import {
using namespace BroTracker;
namespace I=BroTracker::ModImport;
using Bulk::Outcome;

StagingClient::StagingClient(NextId next):next_id_(std::move(next)){}
StagingClient::~StagingClient(){CleanupSource();}

bool StagingClient::Begin(const Id& id,const Id& media,std::string destination,std::string sd_source,
                          std::filesystem::path root,const BinaryUsb::Host& host) {
    if(phase_!=Phase::Idle || !source_.StagingSupported(host) || id==Id{} || media==Id{} ||
       !next_id_ || !I::DestinationValid(destination) || !ModSource::PathValid(sd_source) ||
       !root.is_absolute())return false;
    id_=id;
    media_=media;
    boot_=host.Boot();
    epoch_=host.ReadyEpoch();
    destination_=std::move(destination);
    sd_source_=std::move(sd_source);
    temp_root_=std::move(root);
    phase_=Phase::Begin;
    return true;
}

bool StagingClient::Send(BinaryUsb::Host& host,BinaryPattern::Packet& packet,uint8_t op,uint32_t now) {
    if(request_ || packet.frame.message!=BinaryUsb::Message::Invalid)return false;
    const auto request=host.IssueStorage();
    if(!request)return false;
    I::Command command;
    command.operation=op;
    command.id=id_;
    if(op==I::kBegin) {
        command.name=destination_;
        command.media=media_;
    } else if(op==I::kDeclare)command.declaration={declaration_,sizeof(declaration_)};
    if(!I::WriteCommand(host,packet,request,command)) {
        host.FinishStorage(request);
        packet.frame={};
        return false;
    }
    request_=request;
    request_epoch_=host.ReadyEpoch();
    request_at_=now;
    operation_=op;
    if(op==I::kStatus)status_at_=now;
    return true;
}

bool StagingClient::Receive(BinaryUsb::Host& host,const BinaryUsb::Frame& frame) {
    if(source_.Receive(host,frame))return true;
    if(!request_ || frame.epoch!=request_epoch_ || host.Boot()!=boot_)return false;
    I::Command command;
    command.operation=operation_;
    command.id=id_;
    if(!I::ReadReply(host,frame,request_,command,status_))return false;
    host.FinishStorage(std::exchange(request_,0));
    if(phase_==Phase::Failed || phase_==Phase::Aborted)return true;
    if(status_.state==State::Aborted) {
        if(cancel_ && status_.error==I::Error::Ok)phase_=Phase::Aborted;
        else Fail("Import aborted");
        return true;
    }
    if(status_.error!=I::Error::Ok || status_.state==State::Failed) {
        Fail("Device refused or failed import staging");
        return true;
    }
    if(phase_==Phase::ReadyObserved) {
        if(!MatchesReady())Fail("Staging reservation is no longer Ready");
        else ready_at_=request_at_;
        return true;
    }
    if(operation_==I::kBegin && status_.state==State::Declaring)phase_=Phase::Source;
    if(operation_==I::kDeclare)phase_=Phase::Reserve;
    if(phase_==Phase::Reserve || phase_==Phase::Confirm) {
        const auto crc=Bulk::Crc(0xffffffffu,declaration_,sizeof(declaration_))^0xffffffffu;
        if(status_.expected!=expected_ || status_.declaration_crc!=crc)Fail("Device manifest facts differ");
        else if(phase_==Phase::Reserve && status_.state==State::Receiving)phase_=Phase::Upload;
        else if(phase_==Phase::Confirm && MatchesReady()) {
            phase_=Phase::ReadyObserved;
            completed_staging_=true;
            ready_at_=request_at_;
        }
    }
    return true;
}

void StagingClient::Poll(BinaryUsb::Host& host,BinaryBtt::Link& link,BinaryPattern::Packet& packet,uint32_t now) {
    source_.Poll(host,link,packet,now);
    const bool reset=epoch_ && host.ReadyEpoch() && host.Boot()!=boot_;
    if(request_ && (request_epoch_!=host.ReadyEpoch() || reset)) {
        if(packet.frame.epoch==request_epoch_ && packet.frame.request==request_)packet.frame={};
        request_=0;
    }
    if(epoch_ && (epoch_!=host.ReadyEpoch() || reset) && phase_!=Phase::Aborted && phase_!=Phase::Failed) {
        status_={};
        Fail("Staging connection changed");
    }
    if(!source_.Supported(host))source_.Probe(host,packet,now);
    if(request_ && uint32_t(now-request_at_)>=2000) {
        if(packet.frame.request==request_)packet.frame={};
        host.FinishStorage(std::exchange(request_,0));
        if(phase_!=Phase::Failed && phase_!=Phase::Aborted) {
            status_={};
            Fail("Import storage reply unconfirmed");
        }
    }
    if(phase_==Phase::ReadyObserved && uint32_t(now-ready_at_)>=3000) {
        status_={};
        Fail("Ready status could not be refreshed");
    }
    if(!source_.StagingSupported(host) || (boot_!=BinaryUsb::BootId{} && host.Boot()!=boot_))return;
    if(inspect_ && id_!=Id{} && Send(host,packet,I::kStatus,now))inspect_=false;
    const auto& transfer=link.Transfer();
    if(cancel_ && epoch_==host.ReadyEpoch() && phase_!=Phase::Idle && phase_!=Phase::Failed && phase_!=Phase::Aborted) {
        if(transfer.Active()) {
            if(!cancel_sent_)cancel_sent_=phase_==Phase::Source?source_.RequestCancel(link):link.Cancel();
            if(transfer.OperationPhase()==Bulk::Phase::Retained && !cancel_sent_)Fail("File outcome unconfirmed");
            return;
        }
        phase_=Phase::Aborting;
        if(operation_!=I::kAbort)Send(host,packet,I::kAbort,now);
        return;
    }
    switch(phase_) {
    case Phase::Begin: Send(host,packet,I::kBegin,now);break;
    case Phase::Source:
        if(!source_opened_ && !transfer.Active() && transfer.WireIdle()) {
            source_opened_=true;
            if(!source_.Begin(host,link,next_id_(),sd_source_,temp_root_,now,*this,id_)) {
                error_=source_.Error();
                cancel_=true;
            }
        }
        break;
    case Phase::Declare: Send(host,packet,I::kDeclare,now);break;
    case Phase::Reserve:
    case Phase::Confirm:
        if(uint32_t(now-status_at_)>=20)Send(host,packet,I::kStatus,now);
        break;
    case Phase::ReadyObserved:
        if(uint32_t(now-status_at_)>=1000)Send(host,packet,I::kStatus,now);
        break;
    case Phase::Upload:
        if(transfer.Active()) {
            if(transfer.OperationPhase()==Bulk::Phase::Verified)link.Commit();
            if(transfer.OperationPhase()==Bulk::Phase::Retained) {
                if(link.Cancel()) {
                    cancel_sent_=true;
                    cancel_=true;
                } else Fail("File completion unconfirmed");
            }
        } else if(!asset_opened_ && transfer.WireIdle()) {
            while(index_<I::kEntries && !manifest_.entries[index_].length)++index_;
            if(index_==I::kEntries)phase_=Phase::Confirm;
            else {
                selector_[0]=index_==0?0:index_==I::kReport?2:1;
                selector_[1]=selector_[0]==1?uint8_t(index_):0;
                std::memcpy(selector_+2,id_.data(),id_.size());
                if(!link.Open(next_id_(),Bulk::Direction::Upload,Describe(),*this,now)) {
                    error_="Cannot open the staged asset upload";
                    cancel_=true;
                }
            }
        }
        break;
    default: break;
    }
}

bool StagingClient::MatchesReady() const {
    return status_.state==State::Ready && status_.expected==expected_ && status_.completed==expected_ &&
        status_.declaration_crc==(Bulk::Crc(0xffffffffu,declaration_,sizeof(declaration_))^0xffffffffu);
}

bool StagingClient::Prepare() {
    const auto result=PrepareImport(source_.Candidate().file,"BroTracker/"+destination_,prepared_);
    if(!result) {error_=result.detail;return false;}
    const auto& converted=prepared_.Converted();
    manifest_.entries[0].length=converted.btt->size();
    manifest_.entries[I::kReport].length=uint32_t(converted.report.size());
    for(unsigned i=1;i<I::kReport;++i)manifest_.entries[i].length=uint32_t(converted.waves[i-1].size());
    if(manifest_.Check(expected_)!=I::Error::Ok) {error_="Prepared assets exceed the staging profile";return false;}
    uint8_t block[Bulk::kPayload];
    if(ReadAsset(0,0,block,32)!=32)return false;
    manifest_.btt_crc=I::Read32(block+20);
    for(unsigned i=0;i<I::kEntries;++i) {
        auto& entry=manifest_.entries[i];
        uint32_t crc=0xffffffffu;
        for(uint32_t at=0;at<entry.length;) {
            const auto n=std::min<uint32_t>(sizeof(block),entry.length-at);
            if(ReadAsset(i,at,block,n)!=int(n))return false;
            crc=Bulk::Crc(crc,block,n);
            at+=n;
        }
        entry.crc=crc^0xffffffffu;
        I::Put(declaration_+i*8,entry.length,4);
        I::Put(declaration_+i*8+4,entry.crc,4);
    }
    I::Put(declaration_+I::kEntries*8,manifest_.btt_crc,4);
    return true;
}

int StagingClient::ReadAsset(unsigned entry,uint32_t at,uint8_t* out,unsigned n) const {
    if(entry>=I::kEntries || at>manifest_.entries[entry].length || n>manifest_.entries[entry].length-at)return -1;
    const auto& converted=prepared_.Converted();
    if(!entry)return int(converted.btt->read(at,out,n));
    if(entry==I::kReport)std::memcpy(out,converted.report.data()+at,n);
    else std::memcpy(out,converted.waves[entry-1].data()+at,n);
    return int(n);
}

bool StagingClient::Open(const Bulk::Descriptor& d,bool sender) {
    if(phase_==Phase::Source)return source_.Open(d,sender);
    asset_opened_=phase_==Phase::Upload && sender && I::AssetImportId(d.path)==id_ && manifest_.Matches(d);
    return asset_opened_;
}

Bulk::Descriptor StagingClient::Describe() const {
    if(phase_==Phase::Source)return source_.Describe();
    Bulk::Descriptor d;
    if(index_>=I::kEntries)return d;
    d.object=I::kAssetObject;
    d.path={selector_,sizeof(selector_)};
    d.total=manifest_.entries[index_].length;
    d.raw_crc=manifest_.entries[index_].crc;
    d.btt_crc=index_==0?manifest_.btt_crc:0;
    return d;
}

bool StagingClient::Accepted(const Bulk::Descriptor& d) {
    if(phase_==Phase::Source)return source_.Accepted(d);
    return asset_opened_ && manifest_.Matches(d) && !std::memcmp(selector_,d.path.data,sizeof(selector_));
}

int StagingClient::Source(uint32_t at,uint8_t* bytes,unsigned n) {
    return asset_opened_?ReadAsset(index_,at,bytes,n):-1;
}
int StagingClient::Sink(uint32_t at,const uint8_t* bytes,unsigned n) {return source_.Sink(at,bytes,n);}
Outcome StagingClient::Verify(uint32_t length,uint32_t crc) {return source_.Verify(length,crc);}
Outcome StagingClient::Cancel() {
    cancel_=true;
    if(source_.Active())return source_.Cancel();
    asset_opened_=false;
    return Outcome::Ok;
}

void StagingClient::Finished(Outcome result) {
    if(phase_==Phase::Source) {
        source_.Finished(result);
        if(result!=Outcome::Ok || source_.Candidate().file.empty())cancel_=true;
        else if(Prepare())phase_=Phase::Declare;
        else cancel_=true;
        return;
    }
    if(asset_opened_) {
        asset_opened_=false;
        if(result==Outcome::Ok)++index_;
        else cancel_=true;
    }
}

void StagingClient::Abandoned() {
    source_.Abandoned();
    asset_opened_=false;
    if(phase_!=Phase::Idle && phase_!=Phase::Aborted && phase_!=Phase::Failed) {
        status_={};
        Fail("Transfer disconnected");
    }
}

void StagingClient::Fail(const char* reason) {
    if(error_.empty())error_=reason;
    phase_=Phase::Failed;
}

void StagingClient::CleanupSource() {
    const auto& candidate=source_.Candidate().file;
    if(candidate.empty())return;
    std::error_code error;
    std::filesystem::remove(candidate,error);
    std::filesystem::remove(candidate.parent_path(),error);
}
}
