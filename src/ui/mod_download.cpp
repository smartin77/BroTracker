#include "mod_download.h"
#include "bringup/mod_import_protocol.h"
#include <algorithm>
#include <cstring>
#include <utility>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace BroTracker {
namespace fs=std::filesystem;
using Bulk::Outcome;

ModDownload::ModDownload(std::shared_ptr<BttCandidateIo> io)
    :io_(io?std::move(io):std::make_shared<BttCandidateIo>()){}
ModDownload::~ModDownload(){Discard();}

bool ModDownload::Probe(BinaryUsb::Host& host,BinaryPattern::Packet& packet,uint32_t now) {
    if(!host.ReadyEpoch() || packet.frame.message!=BinaryUsb::Message::Invalid ||
       epoch_==host.ReadyEpoch() || active_)return false;
    const auto request=host.IssueStorage();
    if(!request)return false;
    if(!BinaryStorage::WriteQuery(host,packet,request,{BinaryStorage::Operation::ModCaps})) {
        host.FinishStorage(request);
        packet.frame={};
        return false;
    }
    epoch_=host.ReadyEpoch();
    probe_=request;
    probe_at_=now;
    return true;
}

bool ModDownload::Receive(BinaryUsb::Host& host,const BinaryUsb::Frame& frame) {
    if(!probe_ || !BinaryStorage::ReadModCaps(host,frame,probe_,max_source_,features_))return false;
    host.FinishStorage(probe_);
    probe_=0;
    return true;
}

bool ModDownload::Supported(const BinaryUsb::Host& host) const {
    return max_source_ && epoch_==host.ReadyEpoch();
}

bool ModDownload::StagingSupported(const BinaryUsb::Host& host) const {
    return Supported(host) && (features_&ModImport::kPublication);
}

void ModDownload::Poll(BinaryUsb::Host& host,BinaryBtt::Link& link,BinaryPattern::Packet& packet,uint32_t now) {
    if(epoch_ && epoch_!=host.ReadyEpoch())Disconnected();
    if(probe_ && uint32_t(now-probe_at_)>=2000) {
        if(packet.frame.request==probe_)packet.frame={};
        host.FinishStorage(probe_);
        probe_=0;
    }
    if(active_ && link.Transfer().OperationPhase()==Bulk::Phase::Retained && !cancelling_) {
        if(error_.empty())Fail("MOD download rejected or interrupted");
        RequestCancel(link);
    }
    if(active_ && cancelling_) {
        if(!cancel_timed_){cancel_at_=now;cancel_timed_=true;}
        else if(uint32_t(now-cancel_at_)>=3000) {
            Fail("MOD cancellation unconfirmed; reconnect before retrying");
            link.Disconnect(*this);
        }
    }
}

bool ModDownload::Begin(BinaryUsb::Host& host,BinaryBtt::Link& link,const Bulk::Id& id,std::string_view path,
                        const fs::path& root,uint32_t now,Bulk::Endpoint& router,const Bulk::Id& import_id) {
    if(active_)return false;
    error_.clear();
    if(!Supported(host))return Fail("MOD download capability unavailable");
    const bool scoped=import_id!=Bulk::Id{};
    if(scoped && !StagingSupported(host))return Fail("MOD import capability unavailable");
    if(!ModSource::PathValid(path) || !root.is_absolute() || id==Bulk::Id{})
        return Fail("Invalid MOD source path, temporary root or operation ID");
    try {
        std::string name="mod-";
        constexpr char hex[]="0123456789abcdef";
        for(auto byte:id){name+=hex[byte>>4];name+=hex[byte&15];}
        const auto dir=root/name;
        fs::create_directories(root);
#ifdef _WIN32
        if(!fs::create_directory(dir))return Fail("MOD temporary directory collision");
#else
        if(::mkdir(dir.c_str(),0700)!=0)return Fail("Cannot create private MOD temporary directory");
#endif
        directory_=dir;
        pending_.file=directory_/std::string(ModSource::Basename(path));
        pending_.source=std::string(path);
        pending_.boot=host.Boot();
        selector_.assign(1,scoped?'\1':'\0');
        if(scoped)selector_.append(reinterpret_cast<const char*>(import_id.data()),import_id.size());
        selector_.append(path);
        file_=io_->CreateExclusive(pending_.file);
        if(!file_) {
            Discard();
            return Fail("Cannot create exclusive temporary MOD file");
        }
        owns_file_=true;
        active_=true;
        if(link.Open(id,Bulk::Direction::Download,Describe(),router,now))return true;
        Discard();
        return Fail("MOD bulk link not ready");
    } catch(const std::exception&) {
        Discard();
        return Fail("MOD temporary-file preparation failed");
    }
}

Bulk::Descriptor ModDownload::Describe() const {
    Bulk::Descriptor d;
    d.object=ModSource::kObject;
    d.path={reinterpret_cast<const uint8_t*>(selector_.data()),uint16_t(selector_.size())};
    return d;
}

bool ModDownload::Open(const Bulk::Descriptor& d,bool sender) {
    return active_ && !sender && ModSource::DescriptorValid(d,true) && d.path.size==selector_.size() &&
        !std::memcmp(d.path.data,selector_.data(),d.path.size);
}

bool ModDownload::Accepted(const Bulk::Descriptor& d) {
    if(!active_ || !ModSource::DescriptorValid(d,false) || d.total>max_source_ ||
       d.path.size!=selector_.size() || std::memcmp(d.path.data,selector_.data(),d.path.size))
        return Fail("MOD transfer descriptor mismatch");
    pending_.size=d.total;
    return true;
}

int ModDownload::Sink(uint32_t at,const uint8_t* bytes,unsigned n) {
    if(!file_ || reading_ || at!=offset_ || !n || n>Bulk::kPayload || n>pending_.size-offset_) {
        Fail("MOD transfer offset or length mismatch");
        return -1;
    }
    if(io_->Write(file_,bytes,n)!=n) {
        Fail("Temporary MOD write failed");
        return -1;
    }
    offset_+=n;
    return int(n);
}

Outcome ModDownload::Verify(uint32_t length,uint32_t raw_crc) {
    const auto fail=[this](const char* reason){Fail(reason);return Outcome::Failed;};
    if(!file_ || !length || length!=pending_.size || offset_!=length)
        return fail("Temporary MOD length mismatch");
    if(!reading_) {
        auto* output=std::exchange(file_,nullptr);
        const bool flushed=io_->Flush(output);
        const bool closed=io_->Close(output);
        if(!flushed || !closed)return fail("Temporary MOD flush or close failed");
        file_=io_->OpenRead(pending_.file);
        if(!file_)return fail("Cannot reopen temporary MOD for verification");
        reading_=true;
        return Outcome::Pending;
    }
    uint8_t block[16384];
    const auto size=std::min<unsigned>(sizeof(block),length-checked_);
    if(std::fread(block,1,size,file_)!=size)return fail("Temporary MOD readback failed");
    crc_=Bulk::Crc(crc_,block,size);
    checked_+=size;
    if(checked_!=length)return Outcome::Pending;

    const bool matches=std::fgetc(file_)==EOF && !std::ferror(file_) && (crc_^0xffffffffu)==raw_crc;
    const bool closed=io_->Close(std::exchange(file_,nullptr));
    if(!matches || !closed)return fail("Temporary MOD readback CRC, length or close failed");
    pending_.raw_crc=raw_crc;
    verified_=true;
    return Outcome::Ok;
}

bool ModDownload::Fail(const char* reason) {
    error_=reason;
    return false;
}

void ModDownload::Discard() {
    if(file_)io_->Close(std::exchange(file_,nullptr));
    if(!directory_.empty()) {
        std::error_code ec;
        if(owns_file_)io_->Remove(pending_.file,ec);
        if(!ec)io_->Remove(directory_,ec);
        if(ec)io_->Report("MOD artifact retained at "+directory_.string());
    }
    directory_.clear();
    pending_={};
    active_=reading_=verified_=owns_file_=cancelling_=cancel_timed_=false;
    offset_=checked_=0;
    crc_=0xffffffffu;
}

bool ModDownload::RequestCancel(BinaryBtt::Link& link) {
    if(!active_ || cancelling_ || !link.Cancel())return false;
    cancelling_=true;
    if(error_.empty())Fail("MOD download cancelled");
    return true;
}

Outcome ModDownload::Cancel() {
    if(error_.empty())Fail("MOD download cancelled");
    Discard();
    return Outcome::Ok;
}

void ModDownload::Finished(Outcome outcome) {
    if(outcome==Outcome::Ok && verified_ && !cancelling_) {
        candidate_=std::move(pending_);
        directory_.clear();
    } else if(error_.empty())Fail("MOD download did not verify");
    Discard();
}

void ModDownload::Abandoned() {
    if(active_ && error_.empty())Fail("MOD download disconnected");
    Discard();
}

void ModDownload::Disconnected() {
    Abandoned();
    probe_=0;
    epoch_=0;
    max_source_=0;
    features_=0;
}
}
