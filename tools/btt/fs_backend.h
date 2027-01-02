#pragma once
// Private immutable-backing SD adapter for developer loading and diagnostics.
#include "backing.h"
#include <sd_access.h>

namespace btt::named_record {class FsSlot;}
namespace btt::production {class DirectFile;class DirectStorage;}
namespace BroTracker::ModImport {class SdStaging;}
namespace btt::prototype {
class FsBackend {
    template<class> friend class Backings;
    friend class FsSave;
    friend class btt::production::DirectFile;
    friend class btt::production::DirectStorage;
    friend class btt::named_record::FsSlot;
    friend class BroTracker::ModImport::SdStaging;
    bool ready_;
    class Lease {
        bool write_,held_;
    public:
        explicit Lease(bool write,bool ready) noexcept:write_(write),held_(ready && (write?BroTracker::SdAccess::AcquireWrite():BroTracker::SdAccess::AcquireRead())){}
        ~Lease() {if(held_) {if(write_)BroTracker::SdAccess::ReleaseWrite();else BroTracker::SdAccess::ReleaseRead();}}
        explicit operator bool() const noexcept {return held_;}
    };
    using Handle=FsFile;
    bool Open(const Handle& h) const noexcept {return h.isOpen();}
    // SdFat FAT/exFAT seekSet cannot create holes. Extend only by actual bounded
    // writes from logical EOF; preallocation alone does not grow valid length.
    BTT_FLASHMEM("fs_grow") bool Grow(Handle& h,uint32_t length) noexcept {
        const auto current=h.size();
        if(current>=length)return true;
        if(!h.seekSet(current))return false;
        const uint8_t zeros[128]{};
        uint32_t remaining=length-static_cast<uint32_t>(current);
        while(remaining) {
            const auto n=std::min<uint32_t>(remaining,sizeof(zeros));
            if(h.write(zeros,n)!=n || h.getError())return false;
            remaining-=n;
        }
        return h.size()==length;
    }
    bool Create(Handle& h,const char* path) noexcept {
        Lease lease(true,ready_);
        return lease && !h.isOpen() && h.open(path,O_RDWR|O_CREAT|O_EXCL);
    }
    bool ReadOpen(Handle& h,const char* path,uint32_t& length) noexcept {
        Lease lease(false,ready_);
        if(!lease || h.isOpen() || !h.open(path,O_RDONLY))return false;
        const auto bytes=h.size();
        if(h.isDirectory() || bytes>1048576)return false; // Registry performs checked cleanup.
        length=static_cast<uint32_t>(bytes);return true;
    }
    bool Read(Handle& h,uint32_t at,void* p,unsigned n) noexcept {
        Lease lease(false,ready_);
        return lease && h.isOpen() && n<=512 && at<=h.size() && n<=h.size()-at &&
            h.seekSet(at) && h.read(p,n)==static_cast<int>(n) && !h.getError();
    }
    bool Write(Handle& h,uint32_t at,const void* p,unsigned n) noexcept {
        Lease lease(true,ready_);
        return lease && h.isOpen() && n<=512 && at<=1048576 && n<=1048576-at &&
            Grow(h,at) && h.seekSet(at) && h.write(p,n)==n && !h.getError();
    }
    bool WriteChunk(Handle& h,uint32_t at,const void* p,unsigned n) noexcept {
        Lease lease(true,ready_);
        return lease && h.isOpen() && n && n<=512 &&
            (h.curPosition()==at || h.seekSet(at)) && h.write(p,n)==n && !h.getError();
    }
    BTT_FLASHMEM("fs_resize") bool Resize(Handle& h,uint32_t n) noexcept {
        Lease lease(true,ready_);
        if(!lease || !h.isOpen() || n>1048576)return false;
        if(n<=h.size())return h.truncate(n);
        return Grow(h,n);
    }
    bool Sync(Handle& h) noexcept {Lease lease(true,ready_);return lease && h.isOpen() && h.sync();}
    bool Close(Handle& h) noexcept {
        if(!h.isOpen())return true;
        Lease lease(true,ready_);return lease && h.close();
    }
    bool Remove(const char* path) noexcept {Lease lease(true,ready_);return lease && SD.sdfs.remove(path);}
    bool Exists(const char* path) noexcept {Lease lease(false,ready_);return lease && SD.sdfs.exists(path);}
    Code Probe(const char* path,bool& present) noexcept {
        Lease lease(false,ready_);if(!lease)return Code::Busy;
        if(!SD.sdfs.card() || SD.sdfs.card()->errorCode())return Code::Io;
        present=SD.sdfs.exists(path);return SD.sdfs.card()->errorCode()?Code::Io:Code::Ok;
    }
    bool RenameNew(const char* from,const char* to) noexcept {
        Lease lease(true,ready_);
        if(!lease || !SD.sdfs.card() || SD.sdfs.card()->errorCode())return false;
        const bool present=SD.sdfs.exists(to);
        return !present && !SD.sdfs.card()->errorCode() && SD.sdfs.rename(from,to);
    }
    bool Regular(Handle& h) const noexcept {return h.isOpen() && !h.isDirectory();}
    // Do not use openNext: it can scan arbitrarily many deleted/LFN records.
    // Inspect exactly one raw FAT/exFAT directory record, then indexed open only
    // for a file primary/SFN record. The bounded name is obtained from SdFat.
    BTT_FLASHMEM("fs_private_next") Code Next(Handle& dir,Handle& entry,char* path,unsigned capacity,char* name,unsigned name_capacity) noexcept {
        Lease lease(false,ready_);if(!lease || !dir.isOpen() || !dir.isDirectory() || entry.isOpen())return Code::Io;
        const auto at=dir.curPosition();uint8_t record[32];
        const auto n=dir.read(record,sizeof(record));
        if(n==0 && !dir.getError())return Code::Stale;
        if(n!=sizeof(record) || dir.getError())return Code::Io;
        if(!record[0])return Code::Stale;
        const bool exfat=SD.sdfs.fatType()==64;
        if(exfat?record[0]!=0x85:record[0]==0xe5 || record[0]=='.' || (record[11]&0x18))return Code::Busy;
        if(!entry.open(&dir,at/32,O_RDONLY))return Code::Io;
        if(!dir.seekSet(at+32))return Code::Io;
        constexpr unsigned prefix=sizeof(BTT_BACKING_DIRECTORY);
        std::memcpy(path,BTT_BACKING_DIRECTORY,prefix-1);path[prefix-1]='/';path[prefix]=0;
        const auto length=entry.getName(name,name_capacity);
        if(!length)return Code::Io;
        // Full legal FAT/exFAT names fit the borrowed existing work block. Long
        // unrelated names are preserved without treating truncation as an IO fault.
        if(capacity>prefix && length<capacity-prefix)std::memcpy(path+prefix,name,length+1);
        return Code::Ok;
    }
public:
    explicit FsBackend(bool ready=false) noexcept:ready_(ready){}
};
using FsBackings=Backings<FsBackend>;
}
