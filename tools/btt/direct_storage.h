#pragma once
#include "fs_backend.h"
#include "bringup/btt_session_format.h"
#include "bulk/bulk.h"

namespace btt::production {
// Foreground bounded file reader. A pin prevents close/replacement; uncertainty
// latches instead of retrying an ambiguous handle. No owned-file deletion.
class DirectFile final:public Reader,public ReaderControl {
    prototype::FsBackend backend_{true};
    FsFile file_;
    uint32_t refs_=0,bytes_=0,base_=0;
    bool uncertain_=false;
    char path_[256]{};
    bool ReadOpen(const char* path) {
        prototype::FsBackend::Lease lease(false,true);
        return lease && !file_.isOpen() && file_.open(path,O_RDONLY);
    }
public:
    const char* Path()const{return path_;}
    bool Opened()const{return file_.isOpen();}
    bool Uncertain()const{return uncertain_;}
    uint32_t Pins()const{return refs_;}
    uint32_t size()const override{return bytes_;}
    const void* identity()const override{return this;}
    void retain()noexcept override{++refs_;}
    void release()noexcept override{--refs_;}
    uint32_t count()const noexcept override{return refs_;}
    const Reader* reader()const noexcept override{return file_.isOpen()&&!uncertain_?this:nullptr;}
    unsigned read(uint32_t at,void* p,unsigned n)const override {
        return at<=bytes_ && n<=bytes_-at && const_cast<DirectFile*>(this)->backend_.Read(
            const_cast<FsFile&>(file_),base_+at,p,n)?n:0;
    }
    bool Close() {
        if(uncertain_ || refs_)return false;
        if(!backend_.Close(file_)){uncertain_=true;return false;}return true;
    }
    BroTracker::PatternFileResult Open(const char* path,bool session,Document& doc,Workspace& work,
                                      BroTracker::CompleteSessionInfo* info=nullptr,uint32_t* stamp=nullptr,
                                      uint32_t* raw_crc=nullptr) {
        using R=BroTracker::PatternFileResult;
        if(!Close())return R::RecoveryRequired;
        bool present=false;const auto code=backend_.Probe(path,present);
        if(code!=prototype::Code::Ok)return code==prototype::Code::Busy?R::Busy:R::Io;
        if(!present)return R::Missing;
        if(!ReadOpen(path))return R::Io;
        std::strcpy(path_,path);base_=0;bytes_=uint32_t(file_.size());
        if(!backend_.Regular(file_) || bytes_>(1048576+(session?320:0)))return R::Invalid;
        BroTracker::CompleteSessionInfo decoded;
        if(session) {
            if(bytes_<4)return R::Invalid;
            if(!backend_.Read(file_,0,work.block.data(),4))return R::Io;
            if(std::memcmp(work.block.data(),"BTSC",4))return BroTracker::PatternFileU32(work.block.data())?R::Unsupported:R::Invalid;
            if(bytes_<320)return R::Invalid;
            if(!backend_.Read(file_,0,work.block.data(),320))return R::Io;
            if(!BroTracker::DecodeCompleteSession(work.block.data(),decoded) || bytes_!=320+decoded.bytes)return R::Invalid;
            if(stamp)*stamp=BroTracker::Bulk::Crc(0xffffffffu,work.block.data(),320)^0xffffffffu;
            base_=320;bytes_=decoded.bytes;
        }
        const auto result=Validate(ReaderOwner::Pin(*this),doc,work,{},raw_crc);
        if(result==Result::Unsupported)return session?R::RecoveryRequired:R::Unsupported;
        if(result!=Result::Ok)return result==Result::Io || result==Result::Backing?R::Io:R::Invalid;
        if(session && (doc.saved_bytes!=decoded.bytes || doc.whole_crc!=decoded.crc || !Find(doc,"PATT",decoded.pattern)))return R::Invalid;
        if(info)*info=decoded;
        return R::Ok;
    }
    BroTracker::PatternFileResult CheckTarget(const char* path) {
        using R=BroTracker::PatternFileResult;
        if(!Close())return R::RecoveryRequired;
        bool present=false;if(backend_.Probe(path,present)!=prototype::Code::Ok)return R::Io;
        if(!present)return R::Missing;
        if(!ReadOpen(path))return R::Io;
        const bool regular=backend_.Regular(file_);return Close() && regular?R::Ok:R::Io;
    }
    bool Create(const char* path,bool session,const uint8_t* header) {
        if(!Close())return false;
        // The caller has already checked path ownership and closed all readers.
        {prototype::FsBackend::Lease lease(true,true);
         if(!lease || !file_.open(path,O_RDWR|O_CREAT) || file_.isDirectory() || !file_.truncate(0))return false;}
        std::strcpy(path_,path);base_=session?320:0;bytes_=0;
        if(session) {uint8_t invalid[320]{};if(!backend_.Write(file_,0,invalid,320))return false;}
        return true;
    }
    bool Write(uint32_t at,const uint8_t* p,unsigned n) {
        if(uncertain_ || refs_ || at!=bytes_ || !n || n>512 || at>1048576 || n>1048576-at)return false;
        prototype::FsBackend::Lease lease(true,true);
        if(!lease || !file_.isOpen() || !file_.seekSet(base_+at) || file_.write(p,n)!=n || file_.getError())return false;
        bytes_+=n;return true;
    }
    bool Seal() {
        const bool synced=backend_.Sync(file_);const bool closed=Close();return synced&&closed;
    }
    bool Header(const uint8_t* header) {
        // Body is already validated through a read-only reopen. No payload copy.
        if(!Close())return false;
        {prototype::FsBackend::Lease lease(true,true);
         if(!lease || !file_.open(path_,O_RDWR))return false;}
        const bool wrote=backend_.Write(file_,0,header,320);return Seal()&&wrote;
    }
    // Validate a not-yet-committed session body with its intentionally invalid header.
    bool ReopenBody(const char* path,uint32_t bytes,bool session) {
        if(!Close() || !ReadOpen(path))return false;
        base_=session?320:0;bytes_=bytes;std::strcpy(path_,path);
        return backend_.Regular(file_) && file_.size()==base_+bytes_;
    }
};

// One direct transfer owns all complete-session/Tune writes. The old session
// remains at previous after rotation. Named Tune overwrite keeps one .previous
// sibling. Failure never removes a partial target.
class DirectStorage {
    prototype::FsBackend backend_{true};
    DirectFile file_;
    char target_[256]{};
    uint8_t header_[320]{};
    uint32_t length_=0,crc_=0,raw_=0;
    uint8_t pattern_bytes_[BroTracker::kPatternFileCapacity]{};
    bool pattern_=false,rotated_=false;
    bool contextual_=false,session_=false,owned_=false,sealed_=false,verified_=false,failed_=false;
    BTT_FLASHMEM("direct_named_baseline") bool PrepareNamed(const BroTracker::Bulk::Descriptor& d,
                                                          Document& scratch,Workspace& work,
                                                          const char* retained) {
        using R=BroTracker::PatternFileResult;
        uint32_t raw=0;
        const auto result=file_.Open(target_,false,scratch,work,nullptr,nullptr,&raw);
        const bool match=d.base_present?result==R::Ok && scratch.saved_bytes==d.base_length && raw==d.base_crc:
            result==R::Missing;
        scratch.backing.reset();scratch.accepted=false;
        if(!file_.Close() || !match)return false;
        if(!d.base_present)return true;

        char backup[256];
        if(!NamedBackupPath(target_,backup) || (retained && BroTracker::BttPathEqual(retained,backup)))
            return false;
        const auto backup_result=file_.Open(backup,false,scratch,work);
        scratch.backing.reset();scratch.accepted=false;
        if(!file_.Close())return false;
        if(backup_result==R::Ok) {
            if(!backend_.Remove(backup))return false;
        }else if(backup_result!=R::Missing)return false;
        rotated_=backend_.RenameNew(target_,backup);
        return rotated_;
    }
public:
    static bool NamedBackupPath(const char* path,char (&backup)[256]) noexcept {
        const auto length=std::strlen(path);
        constexpr char suffix[]=".previous";
        if(length+sizeof(suffix)>sizeof(backup))return false;
        std::memmove(backup,path,length);
        std::memcpy(backup+length,suffix,sizeof(suffix));
        return true;
    }
    DirectFile& File(){return file_;}
    bool Rotated()const{return rotated_;}
    bool Owned()const{return owned_;}
    bool Failed()const{return failed_ || file_.Uncertain();}
    bool Session()const{return session_;}
    bool Verified()const{return verified_;}
    const char* Target()const{return target_;}
    // d.path: 'S', context u32, existing BTSC header; or 'T', context u32,
    // NUL-terminated named path. No new on-disk format or pathname authority.
    bool Begin(const BroTracker::Bulk::Descriptor& d,Document& scratch,Workspace& work,
               const char* retained=nullptr) {
        using namespace BroTracker;
        if(owned_ || Failed() || !d.path.data || d.path.size<6 || !d.revision || d.total<24 || d.total>1048576)return false;
        rotated_=false;contextual_=d.path.data[0]=='C';session_=contextual_ || d.path.data[0]=='S';pattern_=d.path.data[0]=='P';
        if((!pattern_ && d.total<32) || (pattern_ && d.total>sizeof(pattern_bytes_)))return false;
        if(session_) {
            CompleteSessionInfo info;
            if(d.path.size!=(contextual_?329u:325u) || !DecodeCompleteSession(d.path.data+5,info) || info.bytes!=d.total || info.crc!=d.btt_crc ||
               d.base_present || d.base_length || d.base_crc)return false;
            std::memcpy(header_,d.path.data+5,320);std::strcpy(target_,kSessionPath);
            // Validate current before retiring anything; never rotate an invalid
            // current over the sole good previous. Missing current + previous is
            // a recovery selection, not permission for automatic replacement.
            auto result=file_.Open(kSessionPath,true,scratch,work);scratch.backing.reset();scratch.accepted=false;
            if(!file_.Close())return false;
            if(result==PatternFileResult::Ok && scratch.major!=kNativeVersion)return false;
            bool prev=false;if(backend_.Probe("/BroTracker/previous.btsession",prev)!=prototype::Code::Ok)return false;
            if(result==PatternFileResult::Missing && !prev) { /* First explicit checkpoint. */ }
            else if((result==PatternFileResult::Missing || result==PatternFileResult::Invalid) && prev) {
                // Recover a failed current in place. Never rotate its invalid
                // bytes over the sole validated previous source.
                result=file_.Open("/BroTracker/previous.btsession",true,scratch,work);scratch.backing.reset();scratch.accepted=false;
                if(!file_.Close() || result!=PatternFileResult::Ok || scratch.major!=kNativeVersion)return false;
            }
            else if(result!=PatternFileResult::Ok)return false;
            else {
                if(prev) {
                    result=file_.Open("/BroTracker/previous.btsession",true,scratch,work);scratch.backing.reset();scratch.accepted=false;
                    if(!file_.Close() || result!=PatternFileResult::Ok || scratch.major!=kNativeVersion)return false;
                    if(!backend_.Remove("/BroTracker/previous.btsession")){failed_=true;return false;}
                }
                if(!backend_.RenameNew(kSessionPath,"/BroTracker/previous.btsession")){failed_=true;return false;}
                rotated_=true;
            }
        }else {
            if((d.path.data[0]!='T' && !pattern_) || d.path.size>261 || d.path.data[d.path.size-1] ||
               std::memchr(d.path.data+5,0,d.path.size-6))return false;
            std::strcpy(target_,reinterpret_cast<const char*>(d.path.data+5));
            if(pattern_?!ValidPatternTarget(target_):!ValidBttTarget(target_))return false;
            if(pattern_) {
                if(d.base_present || d.base_length || d.base_crc)return false;
                const auto result=file_.CheckTarget(target_);
                if(result!=PatternFileResult::Ok && result!=PatternFileResult::Missing)return false;
            }else if(!PrepareNamed(d,scratch,work,retained))return false;
        }
        length_=d.total;crc_=d.btt_crc;raw_=d.raw_crc;sealed_=verified_=false;owned_=true;
        if(!file_.Create(target_,session_,header_)){failed_=true;return false;}
        return true;
    }
    int Write(uint32_t at,const uint8_t* p,unsigned n) {
        if(!owned_ || failed_ || sealed_ || at>length_ || n>length_-at || !file_.Write(at,p,n)){failed_=true;return -1;}return int(n);
    }
    bool Seal() {
        if(!owned_ || failed_ || file_.size()!=length_ || !file_.Seal() || !file_.ReopenBody(target_,length_,session_)){failed_=true;return false;}
        sealed_=true;return true;
    }
    bool RawStep(uint32_t at,unsigned n,uint32_t& crc,Workspace& work) {
        if(!sealed_ || failed_ || file_.read(at,work.block.data(),n)!=n){failed_=true;return false;}
        if(pattern_) {
            if(at>sizeof(pattern_bytes_) || n>sizeof(pattern_bytes_)-at){failed_=true;return false;}
            std::memcpy(pattern_bytes_+at,work.block.data(),n);
        }
        crc=BroTracker::Bulk::Crc(crc,work.block.data(),n);return true;
    }
    bool ValidateBody(Document& doc,Workspace& work) {
        if(pattern_) {
            const bool valid=sealed_ && !failed_ && pattern_bytes_[8]==kNativeRows && BroTracker::ValidatePatternFile(
                BroTracker::PatternFileKind::Development,pattern_bytes_,length_)==BroTracker::PatternFileResult::Ok;
            if(!file_.Close() || !valid){failed_=true;return false;}
            verified_=true;return true;
        }
        if(!sealed_ || failed_ || Validate(ReaderOwner::Pin(file_),doc,work)!=Result::Ok || doc.major!=kNativeVersion || doc.saved_bytes!=length_ || doc.whole_crc!=crc_) {
            failed_=true;doc.backing.reset();doc.accepted=false;return false;
        }
        if(session_) {
            BroTracker::CompleteSessionInfo info;
            if(!BroTracker::DecodeCompleteSession(header_,info) || !Find(doc,"PATT",info.pattern)){failed_=true;return false;}
        }
        doc.backing.reset();doc.accepted=false;
        if(contextual_)return file_.Close() && (verified_=true);
        return Finalize(doc,work);
    }
    bool Finalize(Document& doc,Workspace& work) {
        // Finalize session only after both transport CRC and native validation.
        if(session_ && !file_.Header(header_)){failed_=true;return false;}
        const auto result=file_.Open(target_,session_,doc,work);
        const bool ok=result==BroTracker::PatternFileResult::Ok && doc.saved_bytes==length_ && doc.whole_crc==crc_;
        doc.backing.reset();doc.accepted=false;
        if(!file_.Close() || !ok){failed_=true;return false;}
        verified_=true;return true;
    }
    bool Release() {
        if(!file_.Close()){failed_=true;return false;}
        if(owned_ && !verified_)failed_=true; // Explicit failure, no cleanup/replay.
        owned_=false;
        if(!session_ && !file_.Uncertain())failed_=false;
        return true;
    }
};
}
