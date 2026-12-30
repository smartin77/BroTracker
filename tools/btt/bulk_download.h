#pragma once
#include "export.h"
#include "bulk/bulk.h"
#include <cstring>
namespace btt {
// Actual production endpoint. Provider acquires the existing coordinator lease;
// it must outlive endpoint, owner and every service turn. No file path authority.
class CurrentBttDownload final:public BroTracker::Bulk::Endpoint {
public:
    struct Provider {
        virtual ~Provider()=default;
        virtual bool Acquire()=0; // Confirm stopped/settled before snapshotting.
        virtual Export& Lease()=0;
        virtual uint32_t Micros()=0;
        virtual void DownloadFinished(bool) {}
    };
private:
    Provider& provider_;
    BroTracker::Bulk::Fault fault_=BroTracker::Bulk::Fault::Unsupported;
    uint32_t reads_=0,max_read_us_=0,max_acquire_us_=0;
public:
    explicit CurrentBttDownload(Provider& p):provider_(p){}
    static constexpr char kSelector[]="current"; // Logical selection, NEVER a filesystem path.
    bool Active()const{return provider_.Lease().BinaryActive();}
    uint32_t ReadSteps()const{return reads_;}
    uint32_t MaxReadUs()const{return max_read_us_;}
    uint32_t MaxAcquireUs()const{return max_acquire_us_;}
    BTT_FLASHMEM("bulk_download_open") bool Open(const BroTracker::Bulk::Descriptor& d,bool sender)override {
        using namespace BroTracker::Bulk;
        fault_=Fault::Unsupported;
        if(!sender || d.object!=1)return false;
        if(d.path.size!=sizeof(kSelector)-1 || !d.path.data || std::memcmp(d.path.data,kSelector,sizeof(kSelector)-1) ||
            d.total || d.raw_crc || d.btt_crc || d.revision || d.base_present || d.base_length || d.base_crc)return false;
        fault_=Fault::Conflict;
        if(provider_.Lease().Active())return false;
        const auto start=provider_.Micros();const bool ok=provider_.Acquire();
        const auto elapsed=uint32_t(provider_.Micros()-start);if(elapsed>max_acquire_us_)max_acquire_us_=elapsed;
        return ok;
    }
    BroTracker::Bulk::Fault OpenFailure()const override{return fault_;}
    BroTracker::Bulk::Descriptor Describe()const override {
        BroTracker::Bulk::Descriptor d;const auto& lease=provider_.Lease();
        d.path={reinterpret_cast<const uint8_t*>(kSelector),sizeof(kSelector)-1};
        d.revision=lease.Generation();d.total=lease.Length();d.btt_crc=lease.EmbeddedCrc();return d;
    }
    BTT_FLASHMEM("bulk_download_read") int Source(uint32_t at,uint8_t* out,unsigned n)override {
        if(!Active() || !n || n>512)return -1;
        const auto start=provider_.Micros();const int read=provider_.Lease().ReadBinary(at,out,n);
        ++reads_;const auto elapsed=uint32_t(provider_.Micros()-start);if(elapsed>max_read_us_)max_read_us_=elapsed;
        return read;
    }
    bool Accepted(const BroTracker::Bulk::Descriptor&)override{return false;}
    int Sink(uint32_t,const uint8_t*,unsigned)override{return -1;}
    BroTracker::Bulk::Outcome Verify(uint32_t,uint32_t)override{return BroTracker::Bulk::Outcome::Failed;}
    BroTracker::Bulk::Outcome Commit()override{return BroTracker::Bulk::Outcome::Failed;}
    BroTracker::Bulk::Outcome Cancel()override{provider_.DownloadFinished(false);provider_.Lease().ReleaseBinary();return BroTracker::Bulk::Outcome::Ok;}
    void Stop()override{} // Production owner submits the actual transport request.
    void Text(BroTracker::Bulk::Bytes)override{}
    void Finished(BroTracker::Bulk::Outcome result)override{
        provider_.DownloadFinished(result==BroTracker::Bulk::Outcome::Ok);
        provider_.Lease().ReleaseBinary();
    }
    void Abandoned()override{provider_.DownloadFinished(false);provider_.Lease().ReleaseBinary();}
};
}
