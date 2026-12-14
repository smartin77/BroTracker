#include "named_save_record_storage.h"
#include "bringup/resource_path.h"
#include <cstdio>
#include <cstring>

namespace btt::named_record {
FsSlot::FsSlot(const char* path) noexcept {
    if(path && std::strlen(path)<=245 && BroTracker::ValidSamplePath(path,true) && std::strcmp(path,"/")) {
        std::strcpy(canonical_,path);configured_=true;
    }
}
void FsSlot::Path(unsigned copy,char* out)const noexcept {
    std::snprintf(out,256,"%s%s",canonical_,copy==1?".candidate":copy==2?".previous":"");
}
bool FsSlot::CloseHandle(bool ready) noexcept {return ready && backend_.Close(file_);}
SlotStatus FsSlot::Directory(SlotScratch& scratch) noexcept {
    std::strcpy(scratch.path,canonical_);auto* slash=std::strrchr(scratch.path,'/');
    if(slash==scratch.path)slash[1]=0;else *slash=0;
    bool directory=false;
    {BroTracker::SdReadScope lease;if(!lease)return SlotStatus::Busy;
        if(!file_.open(scratch.path,O_RDONLY))return SlotStatus::Io;
        directory=file_.isDirectory();
    }
    if(!backend_.Close(file_))return SlotStatus::Io;
    return directory?SlotStatus::Valid:SlotStatus::Conflict;
}
SlotStatus FsSlot::ReadFile(const char* path,SlotScratch& scratch) noexcept {
    uint32_t length=0;SlotStatus status=SlotStatus::Io;
    if(backend_.ReadOpen(file_,path,length)) {
        if(length!=kBytes)status=SlotStatus::Corrupt;
        else if(backend_.Read(file_,0,scratch.io.data(),kBytes))
            status=Decode(scratch.io.data(),kBytes,scratch.decoded)?SlotStatus::Valid:SlotStatus::Corrupt;
    }else if(file_.isOpen() && (file_.isDirectory() || file_.size()>1048576))status=SlotStatus::Corrupt;
    if(!backend_.Close(file_))return SlotStatus::Io;
    return status;
}
SlotResult FsSlot::Scan(SlotScratch& scratch) noexcept {
    SlotResult result;
    const auto directory=Directory(scratch);if(directory!=SlotStatus::Valid){result.status=directory;return result;}
    for(unsigned copy=0;copy<3;++copy) {
        Path(copy,scratch.path);bool present=false;
        const auto code=backend_.Probe(scratch.path,present);
        if(code!=prototype::Code::Ok){result.status=code==prototype::Code::Busy?SlotStatus::Busy:SlotStatus::Io;return result;}
        if(present)result.present|=uint8_t(1u<<copy);
    }
    if(!result.present){result.status=SlotStatus::Absent;return result;}
    // Canonical last so its exact bytes and decoded value remain in scratch.
    for(unsigned copy:{1u,2u,0u})if(result.present&(1u<<copy)) {
        Path(copy,scratch.path);const auto status=ReadFile(scratch.path,scratch);
        if(status==SlotStatus::Io || status==SlotStatus::Busy){result.status=status;return result;}
        if(status==SlotStatus::Valid)result.valid|=uint8_t(1u<<copy);
        else result.corrupt|=uint8_t(1u<<copy);
    }
    result.status=result.corrupt?SlotStatus::Corrupt:result.present==1?SlotStatus::Valid:SlotStatus::Conflict;
    return result;
}
SlotResult FsSlot::Read(Record& out,SlotScratch& scratch,bool ready) noexcept {
    if(!ready)return {SlotStatus::Busy};
    if(!configured_)return {SlotStatus::Rejected};
    if(!CanDestroy())return {SlotStatus::Io};
    const auto result=Scan(scratch);if(result.status==SlotStatus::Valid)out=scratch.decoded;return result;
}
SlotResult FsSlot::Update(const Record& next,SlotScratch& scratch,bool ready) noexcept {
    if(!ready)return {SlotStatus::Busy};
    if(!configured_ || !Encode(next,scratch.next.data(),kBytes))return {SlotStatus::Rejected};
    if(!CanDestroy())return {SlotStatus::Io};
    const auto prior=Scan(scratch);
    if(prior.status!=SlotStatus::Absent && prior.status!=SlotStatus::Valid)return prior;
    const bool existing=prior.status==SlotStatus::Valid;
    if(existing) {
        scratch.before=scratch.io;
        // All facts are immutable except sequence, state, outcome and record CRC.
        for(unsigned i=0;i<kBytes;++i) {
            const bool mutable_byte=(i>=8&&i<20)||i==20||i==22||i==23;
            if(!mutable_byte && scratch.before[i]!=scratch.next[i])return {SlotStatus::Conflict,1,1};
        }
        uint64_t sequence=0;for(unsigned i=0;i<8;++i)sequence|=uint64_t(scratch.next[8+i])<<(8*i);
        if(sequence<=scratch.decoded.sequence)return {SlotStatus::Conflict,1,1};
    }
    Path(1,scratch.path);
    if(!backend_.Create(file_,scratch.path)) {
        // Failed exclusive creation never gives cleanup rights.
        (void)backend_.Close(file_);return {SlotStatus::Io};
    }
    const bool wrote=backend_.Write(file_,0,scratch.next.data(),kBytes);
    const bool synced=wrote && backend_.Sync(file_);
    const bool closed=backend_.Close(file_); // Checked even on write/sync failure.
    if(!wrote || !synced || !closed)return {SlotStatus::Io};
    auto status=ReadFile(scratch.path,scratch);
    if(status!=SlotStatus::Valid)return {status};
    if(scratch.io!=scratch.next)return {SlotStatus::Conflict};
    // No competing writer is admitted; still recheck the preimage before rename.
    Path(2,scratch.path);bool present=false;
    if(backend_.Probe(scratch.path,present)!=prototype::Code::Ok)return {SlotStatus::Io};
    if(present)return {SlotStatus::Conflict};
    Path(0,scratch.path);
    if(backend_.Probe(scratch.path,present)!=prototype::Code::Ok)return {SlotStatus::Io};
    if(present!=existing)return {SlotStatus::Conflict};
    if(existing) {
        status=ReadFile(scratch.path,scratch);if(status!=SlotStatus::Valid)return {status};
        if(scratch.io!=scratch.before)return {SlotStatus::Conflict};
        Path(2,scratch.path);if(!backend_.RenameNew(canonical_,scratch.path))return {SlotStatus::Io};
    }
    Path(1,scratch.path);
    if(!backend_.RenameNew(scratch.path,canonical_))return {SlotStatus::Io};
    status=ReadFile(canonical_,scratch);if(status!=SlotStatus::Valid)return {status};
    if(scratch.io!=scratch.next)return {SlotStatus::Conflict};
    Path(1,scratch.path);
    if(backend_.Probe(scratch.path,present)!=prototype::Code::Ok)return {SlotStatus::Io};
    if(present)return {SlotStatus::Conflict};
    Path(2,scratch.path);
    if(backend_.Probe(scratch.path,present)!=prototype::Code::Ok)return {SlotStatus::Io};
    if(present!=existing)return {SlotStatus::Conflict};
    // Only this successful call's positively owned previous copy is removed.
    // No error path removes, rolls back, repairs, or retires any record.
    if(existing){
        status=ReadFile(scratch.path,scratch);if(status!=SlotStatus::Valid)return {status};
        if(scratch.io!=scratch.before)return {SlotStatus::Conflict};
        if(!backend_.Remove(scratch.path))return {SlotStatus::Io};
    }
    return {SlotStatus::Valid,1,1};
}
}
