#pragma once
#include "bulk/bulk.h"
#include "code_placement.h"
#include <algorithm>
#include <cstring>
namespace btt {
// Production receive-only BTT endpoint. Storage is borrowed from StoppedLoad;
// no additional frame bank, filesystem writer, Document or complete tune buffer.
class VerifiedBttUpload final:public BroTracker::Bulk::Endpoint {
public:
    struct Storage {
        virtual ~Storage()=default;
        virtual bool Begin()=0;
        virtual bool Begin(const BroTracker::Bulk::Descriptor&){return Begin();}
        virtual bool Ready()=0;
        virtual int Write(uint32_t,const uint8_t*,unsigned)=0;
        virtual bool Seal()=0;
        virtual bool RawStep(uint32_t,unsigned,uint32_t&)=0;
        virtual bool Validate(uint32_t,uint32_t)=0;
        virtual void Release()=0; // Schedule guarded cleanup, never IO in disconnect.
        virtual bool Owned()const=0;
        virtual uint32_t Micros()=0;
        virtual bool CanCommit()const{return false;}
        virtual BroTracker::Bulk::Outcome Commit(){return BroTracker::Bulk::Outcome::Failed;}
    };
private:
    Storage& storage_;
    BroTracker::Bulk::Descriptor descriptor_{};
    BroTracker::Bulk::Fault fault_=BroTracker::Bulk::Fault::Unsupported;
    uint32_t offset_=0,checked_=0,crc_=0xffffffffu,max_step_us_=0;
    uint8_t phase_=0;
#ifdef BTT_RAM_SESSION
    uint8_t path_[329]{};
#endif
    void Timed(uint32_t start){const auto elapsed=uint32_t(storage_.Micros()-start);if(elapsed>max_step_us_)max_step_us_=elapsed;}
public:
    explicit VerifiedBttUpload(Storage& s):storage_(s){}
    static constexpr char kCapability[]="BTBULK1 UPLOADCAP 1 1 candidate verified";
    uint32_t MaxStepUs()const{return max_step_us_;}
    bool Verified()const{return phase_==3 && storage_.Owned();}
    BTT_FLASHMEM("upload_open") bool Open(const BroTracker::Bulk::Descriptor& d,bool sender)override {
        fault_=BroTracker::Bulk::Fault::Unsupported;
#ifdef BTT_RAM_SESSION
        if(sender || d.object!=3 || !d.path.data || d.path.size>sizeof(path_) || d.path.size<6 ||
           (d.path.data[0]!='S' && d.path.data[0]!='C' && d.path.data[0]!='T' && d.path.data[0]!='P'))return false;
        if(!d.revision || d.total<(d.path.data[0]=='P'?24u:32u) || d.total>1048576)return false;
        fault_=BroTracker::Bulk::Fault::Conflict;
        if(!storage_.Begin(d))return false;
        std::memcpy(path_,d.path.data,d.path.size);descriptor_=d;descriptor_.path={path_,d.path.size};
#else
        if(sender || d.object!=1 || d.path.size!=9 || !d.path.data || std::memcmp(d.path.data,"candidate",9) ||
           d.base_present || d.base_length || d.base_crc)return false;
        fault_=BroTracker::Bulk::Fault::Bounds;
        if(!d.revision || d.total<32 || d.total>1048576)return false;
        fault_=BroTracker::Bulk::Fault::Conflict;
        if(!storage_.Begin())return false;
        descriptor_=d;static constexpr uint8_t selector[]="candidate";descriptor_.path={selector,9};
#endif
        offset_=checked_=0;crc_=0xffffffffu;phase_=0;return true;
    }
    BroTracker::Bulk::Fault OpenFailure()const override{return fault_;}
    BroTracker::Bulk::Descriptor Describe()const override{return descriptor_;}
    bool Accepted(const BroTracker::Bulk::Descriptor&)override{return false;}
    int Source(uint32_t,uint8_t*,unsigned)override{return -1;}
    BTT_FLASHMEM("upload_sink") int Sink(uint32_t at,const uint8_t* bytes,unsigned n)override {
        if(!storage_.Ready() || at!=offset_ || !n || n>512 || at>descriptor_.total || n>descriptor_.total-at)return -1;
        const auto start=storage_.Micros();const int count=storage_.Write(at,bytes,n);Timed(start);
        if(count>0 && unsigned(count)<=n)offset_+=unsigned(count);
        return count;
    }
    BTT_FLASHMEM("upload_verify") BroTracker::Bulk::Outcome Verify(uint32_t total,uint32_t raw)override {
        using O=BroTracker::Bulk::Outcome;
        if(!storage_.Ready() || total!=descriptor_.total || raw!=descriptor_.raw_crc || offset_!=total)return O::Failed;
        const auto start=storage_.Micros();bool ok=true;
        if(phase_==0){ok=storage_.Seal();if(ok)phase_=1;}
        else if(phase_==1) {
            const auto n=std::min<uint32_t>(512,total-checked_);
            ok=storage_.RawStep(checked_,n,crc_);if(ok)checked_+=n;
            if(ok && checked_==total){ok=(crc_^0xffffffffu)==raw;if(ok)phase_=2;}
        } else if(phase_==2) {ok=storage_.Validate(total,descriptor_.btt_crc);if(ok)phase_=3;}
        Timed(start);return !ok?O::Failed:phase_==3?O::Ok:O::Pending;
    }
    bool CommitSupported()const override{return Verified() && storage_.CanCommit();}
    BroTracker::Bulk::Outcome Commit()override{return storage_.Commit();}
    BTT_FLASHMEM("upload_cancel") BroTracker::Bulk::Outcome Cancel()override {
        storage_.Release();phase_=0;
        return storage_.Owned()?BroTracker::Bulk::Outcome::Pending:BroTracker::Bulk::Outcome::Ok;
    }
    void Stop()override{}
    void Text(BroTracker::Bulk::Bytes)override{}
    void Finished(BroTracker::Bulk::Outcome)override{storage_.Release();phase_=0;}
    void Abandoned()override{storage_.Release();phase_=0;}
};
}
