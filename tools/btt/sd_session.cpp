#include "sd_session.h"
#include <cstring>
namespace btt::production {
using namespace BroTracker;
namespace {
struct Scope {
    bool write,held;
    explicit Scope(bool w):write(w),held(w?SdAccess::AcquireWrite():SdAccess::AcquireRead()){}
    ~Scope(){if(held){if(write)SdAccess::ReleaseWrite();else SdAccess::ReleaseRead();}}
    explicit operator bool()const{return held;}
};
// Promotion itself is the existing BTM transaction, under one write lease.
struct Paths {
    bool Exists(const char* p){return SD.sdfs.exists(p);}
    bool Rename(const char* a,const char* b){return !Exists(b)&&SD.sdfs.rename(a,b);}
    bool Remove(const char* p){return SD.sdfs.remove(p);}
};
BTT_FLASHMEM("session_destination") bool Destination(const char* path) {
    if(!path[0])return true; // An unsaved New Tune still owns a durable current session.
    if(!ValidSamplePath(path))return false;
    // FAT case aliases of session/recovery and disposable backing are not Save targets.
    char lower[256];unsigned i=0;for(;path[i];++i)lower[i]=path[i]>='A'&&path[i]<='Z'?path[i]+32:path[i];lower[i]=0;
    if(BttWorkReserved(path))return false;
    const char* reserved[]={"brotracker/current.btsession","brotracker/.btt-load","brotracker/.btt-prototype"};
    for(const auto* name:reserved) {
        unsigned n=0;while(name[n] && lower[n] && lower[n]==(name[n]>='A'&&name[n]<='Z'?name[n]+32:name[n]))++n;
        if(!name[n] && (!lower[n] || lower[n]=='/' || lower[n]=='.'))return false;
    }
    return true;
}
BTT_FLASHMEM("session_header") bool Decode(const uint8_t* h,BttSessionInfo& info) {
    if(h[4]!=1||h[5]||h[6]!=64||h[7]!=1||PatternFileU32(h+20)!=PatternFileCrc(h,SdBttSession::kHeader))return false;
    if(h[29]||h[30]||h[31]||h[26]>1||h[27]>1)return false;
    info.bytes=PatternFileU32(h+8);info.crc=PatternFileU32(h+12);info.pattern=PatternFileU32(h+16);
    if(!info.bytes || info.bytes>prototype::FsBackings::kMaxBytes || !info.pattern)return false;
    info.view={h[24],h[25],h[26],h[27]};info.mute=h[28];
    std::memcpy(info.lineage,h+32,kSessionLineageSize);info.lineage[kSessionLineageSize]=0;
    if(!ValidSessionLineage(info.lineage))return false;
    const auto* end=static_cast<const uint8_t*>(std::memchr(h+64,0,256));if(!end)return false;
    for(const auto* p=end;p<h+320;++p)if(*p)return false;
    std::memcpy(info.destination,h+64,256);return Destination(info.destination);
}
}
unsigned SdBttSession::read(uint32_t at,void* p,unsigned n) const {
    Scope lease(false);auto& file=const_cast<FsFile&>(file_);
    return lease && readable_ && n<=512 && at<=bytes_ && n<=bytes_-at &&
        file.seekSet(kHeader+at) && file.read(p,n)==int(n) && !file.getError()?n:0;
}
bool SdBttSession::Close() noexcept {
    readable_=false;
    if(refs_ || uncertain_)return false;
    if(!file_.isOpen())return true;
    Scope lease(true);
    if(!lease || !file_.close()){uncertain_=true;return false;}
    return true;
}
PatternFileResult SdBttSession::Open(const char* path,BttSessionInfo& info,Document& document,Workspace& work) noexcept {
    if(uncertain_ || file_.isOpen() || refs_)return PatternFileResult::RecoveryRequired;
    recognized_=false;
    {
        Scope lease(false);if(!lease)return PatternFileResult::Busy;
        if(!SD.sdfs.exists(path))return SD.sdfs.card()->errorCode()?PatternFileResult::Io:PatternFileResult::Missing;
        if(!file_.open(path,O_RDONLY))return PatternFileResult::Io;
        if(file_.isDirectory() || file_.size()<4)return PatternFileResult::Invalid;
        if(file_.read(work.block.data(),4)!=4 || file_.getError())return PatternFileResult::Io;
        recognized_=!std::memcmp(work.block.data(),"BTSC",4);
        if(!recognized_)return PatternFileResult::Unsupported;
        if(file_.size()<kHeader)return PatternFileResult::Invalid;
        if(!file_.seekSet(0) || file_.read(work.block.data(),kHeader)!=kHeader || file_.getError())return PatternFileResult::Io;
        if(!Decode(work.block.data(),info) || file_.size()!=kHeader+info.bytes)return PatternFileResult::Invalid;
    }
    bytes_=info.bytes;readable_=true;
    const auto result=Validate(ReaderOwner::Pin(*this),document,work);
    if(result!=Result::Ok)return result==Result::Io || result==Result::Backing?PatternFileResult::Io:result==Result::Capacity?PatternFileResult::ResourceCapacity:
        result==Result::Unsupported?PatternFileResult::Unsupported:PatternFileResult::Invalid;
    return document.whole_crc==info.crc && document.saved_bytes==info.bytes?PatternFileResult::Ok:PatternFileResult::Invalid;
}
prototype::Code SdBttSession::RecoveryStep() noexcept {
    using prototype::Code;
    if(uncertain_ || refs_ || recovery_==255)return Code::Io;
    if(!recovery_)return Code::Ok;
    if(recovery_==6) {
        Scope lease(true);
        if(!lease || SD.sdfs.exists(kSessionPath) || SD.sdfs.card()->errorCode() ||
           !SD.sdfs.rename(kSessionPreviousPath,kSessionPath))return Code::Io;
        recovery_=1;return Code::Busy;
    }
    const char* path=recovery_==5?kSessionPath:recovery_==1?kSessionCandidatePath:kSessionPreviousPath;
    Scope lease(true);if(!lease)return Code::Io;
    if(!SD.sdfs.exists(path)) {
        if(SD.sdfs.card()->errorCode())return Code::Io;
    }else {
        if(!file_.isOpen() && !file_.open(path,O_RDONLY))return Code::Io;
        const bool regular=!file_.isDirectory();
        if(!file_.close()){uncertain_=true;return Code::Io;}
        if(!regular || !SD.sdfs.remove(path))return Code::Io;
    }
    recovery_=recovery_==5?6:recovery_==1?2:0;
    return recovery_?Code::Busy:Code::Ok;
}
PatternFileResult SdBttSession::Checkpoint(const Document& source,const BttSessionInfo& info,Document& comparison,Workspace& work) noexcept {
    if(uncertain_ || file_.isOpen() || refs_)return PatternFileResult::RecoveryRequired;
    if(RecoveryPending())return RecoveryBlocked()?PatternFileResult::RecoveryRequired:PatternFileResult::Busy;
    if(!source.accepted || !source.backing || source.saved_bytes>prototype::FsBackings::kMaxBytes ||
        source.saved_bytes!=source.backing->size() || !info.pattern || !ValidSessionLineage(info.lineage) ||
        !Destination(info.destination) || &source==&comparison)return PatternFileResult::Invalid;
    {
        Scope lease(true);if(!lease)return PatternFileResult::Busy;
        if(SD.sdfs.exists(kSessionCandidatePath)||SD.sdfs.exists(kSessionPreviousPath))return PatternFileResult::RecoveryRequired;
        if(!SD.sdfs.exists("/BroTracker") && !SD.sdfs.mkdir("/BroTracker"))return PatternFileResult::Io;
        if(SD.sdfs.exists(kSessionPath)) {
            if(!file_.open(kSessionPath,O_RDONLY))return PatternFileResult::Io;
            const bool regular=!file_.isDirectory();
            if(!file_.close()){uncertain_=true;return PatternFileResult::RecoveryRequired;}
            if(!regular)return PatternFileResult::Io;
        }
        if(!file_.open(kSessionCandidatePath,O_WRONLY|O_CREAT|O_EXCL))return PatternFileResult::Io;
    }
    auto& h=work.block;h.fill(0);std::memcpy(h.data(),"BTSC",4);h[4]=1;h[6]=64;h[7]=1;
    PatternFilePut32(h.data()+8,source.saved_bytes);PatternFilePut32(h.data()+12,source.whole_crc);PatternFilePut32(h.data()+16,info.pattern);
    h[24]=info.view.row;h[25]=info.view.channel;h[26]=info.view.field;h[27]=info.view.header;h[28]=info.mute;
    std::memcpy(h.data()+32,info.lineage,kSessionLineageSize);std::memcpy(h.data()+64,info.destination,std::strlen(info.destination));
    PatternFilePut32(h.data()+20,PatternFileCrc(h.data(),kHeader));
    bool written=false;
    {Scope lease(true);written=lease && file_.write(h.data(),kHeader)==kHeader && !file_.getError();}
    for(uint32_t at=0;written && at<source.saved_bytes;) {
        const auto n=std::min<uint32_t>(512,source.saved_bytes-at);
        written=source.backing->read(at,h.data(),n)==n;
        if(written){Scope lease(true);written=lease && file_.write(h.data(),n)==n && !file_.getError();}
        at+=n;
    }
    bool synced=false;
    {Scope lease(true);synced=lease && file_.sync();}
    const bool closed=Close(); // Always close, including short write or sync error.
    // Retain candidate on any uncertain write; existing siblings block later saves.
    if(!written || !synced || !closed)return PatternFileResult::RecoveryRequired;
    BttSessionInfo reopened;
    auto result=Open(kSessionCandidatePath,reopened,comparison,work);
    if(result==PatternFileResult::Ok && (reopened.pattern!=info.pattern || reopened.view.row!=info.view.row ||
        reopened.view.channel!=info.view.channel || reopened.view.field!=info.view.field || reopened.view.header!=info.view.header ||
        reopened.mute!=info.mute || std::strcmp(reopened.lineage,info.lineage) || std::strcmp(reopened.destination,info.destination)))result=PatternFileResult::Invalid;
    if(result==PatternFileResult::Ok) {
        uint8_t block[512];
        for(uint32_t at=0;at<source.saved_bytes;) {
            const auto n=std::min<uint32_t>(512,source.saved_bytes-at);
            if(source.backing->read(at,block,n)!=n || comparison.backing->read(at,h.data(),n)!=n || std::memcmp(block,h.data(),n)) {result=PatternFileResult::Invalid;break;}
            at+=n;
        }
    }
    comparison.backing.reset();comparison.accepted=false;
    if(!Close() || result!=PatternFileResult::Ok)return PatternFileResult::RecoveryRequired;
    Scope lease(true);if(!lease)return PatternFileResult::RecoveryRequired;
    Paths paths;return PromoteWorkingSession(paths);
}
}
