#pragma once
#include "bulk/bulk.h"
#include "../../tools/btt/code_placement.h"
#include <cstring>

namespace BroTracker::Bulk {
// The backend owns one read-only handle and its storage lease. A failed
// close retains that lease. The policy admits the wire descriptor and
// identifies its trailing relative path. The endpoint owns the selector
// copy and byte cursor. The bulk pump owns payload slots, credit and CRC.
template<class Backend, class Policy>
class FileDownload final : public Endpoint {
    Backend& backend_;
    uint8_t selector_[Policy::kMaxSelectorBytes + 1]{};
    uint32_t length_=0, position_=0;
    uint16_t selector_size_=0;
    Fault fault_=Fault::Unsupported;

    BTT_FLASHMEM("file_download_release") bool Release() {
        length_=position_=0;
        if(!backend_.Owned() || backend_.Close())return true;
        fault_=Fault::Io;
        return false;
    }

public:
    explicit FileDownload(Backend& backend):backend_(backend){}
    bool OwnsStorage() const {return backend_.Owned();}
    BTT_FLASHMEM("file_download_open") bool Open(const Descriptor& d,bool sender) override {
        fault_=Fault::Unsupported;
        if(!sender || !d.path.data ||
           d.path.size>Policy::kMaxSelectorBytes || !Policy::Accepts(d))return false;
        const auto path_offset=Policy::PathStart(d.path);
        if(!path_offset || d.path.size<=path_offset)return false;
        fault_=Fault::Bounds;
        if(!Policy::AllowsPath(d.path))return false;
        fault_=Fault::Conflict;
        if(OwnsStorage() || !backend_.Ready())return false;

        selector_size_=d.path.size;
        std::memcpy(selector_,d.path.data,selector_size_);
        selector_[selector_size_]=0;
        // Use the byte before the path for the SD root slash while opening.
        // Restore the wire selector for ACCEPT.
        auto* absolute_path = selector_ + path_offset - 1;
        const auto prefix = *absolute_path;
        *absolute_path = '/';
        uint64_t bytes=0;
        fault_=backend_.Open(reinterpret_cast<const char*>(absolute_path),bytes);
        *absolute_path = prefix;
        if(fault_!=Fault{} || !bytes || bytes>Policy::kMaxFileBytes) {
            if(fault_==Fault{})fault_=Fault::Capacity;
            Release();
            return false;
        }
        length_=uint32_t(bytes);
        position_=0;
        return true;
    }
    Fault OpenFailure() const override {return fault_;}
    BTT_FLASHMEM("file_download_describe") Descriptor Describe() const override {
        Descriptor d;
        d.object=Policy::kObject;
        d.total=length_;
        d.path={selector_,selector_size_};
        return d;
    }
    bool Accepted(const Descriptor&) override {return false;}
    BTT_FLASHMEM("file_download_read") int Source(uint32_t at,uint8_t* out,unsigned n) override {
        if(!length_ || at!=position_ || !n || n>kPayload || n>length_-position_)return -1;
        if(!backend_.Read(out,n,length_,n==length_-position_)) {Release();return -1;}
        position_+=n;
        return int(n);
    }
    int Sink(uint32_t,const uint8_t*,unsigned) override {return -1;}
    Outcome Verify(uint32_t,uint32_t) override {return Outcome::Failed;}
    bool CommitSupported() const override {return false;}
    Outcome Commit() override {return Outcome::Failed;}
    Outcome Cancel() override {return Release()?Outcome::Ok:Outcome::Failed;}
    void Stop() override {}
    void Text(Bytes) override {}
    bool FinishRead() {return Release();}
    void Finished(Outcome) override {Release();}
    void Abandoned() override {Release();}
};
}
