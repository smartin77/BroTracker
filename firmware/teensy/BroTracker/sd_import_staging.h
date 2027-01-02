#pragma once
#include "bringup/mod_import_protocol.h"
#include "../../../tools/btt/fs_backend.h"
#include "../../../tools/btt/foundation.h"
#include <sd_access.h>
#include <cstdio>

namespace BroTracker::ModImport {
class SdStaging : private btt::Reader,private btt::ReaderControl {
public:
    using CurrentEpoch=uint64_t (*)();

    SdStaging(const bool& ready,CurrentEpoch epoch,FsFile& file):ready_(ready),epoch_(epoch),file_(file){}

    uint64_t Epoch() const {return epoch_();}
    uint32_t Now() const {return millis();}
    bool Fenced() const {return fenced_;}
    bool CreateCollision() const {return create_collision_;}
    const char* Path() const {return path_;}
    void BindMedia(const Bulk::Id& media) {media_=media;}

    BTT_FLASHMEM("import_media") Bulk::Id Media() {
        Bulk::Id id{};
        if(!ready_ || !SD.sdfs.card() || SD.sdfs.card()->errorCode())return id;
        // A held lease covers CID reads taken in the current file operation.
        const bool acquired=lease_==Lease::None && SdAccess::AcquireRead();
        if(lease_==Lease::None && !acquired)return id;
        cid_t cid{};
        if(SD.sdfs.card()->readCID(&cid))std::memcpy(id.data(),&cid,id.size());
        if(acquired)SdAccess::ReleaseRead();
        return id;
    }

    BTT_FLASHMEM("import_stage_begin") void BeginStage(std::string_view name,const Bulk::Id& id) {
        constexpr char hex[]="0123456789abcdef";
        for(unsigned i=0;i<id.size();++i) {
            id_hex_[2*i]=hex[id[i]>>4];
            id_hex_[2*i+1]=hex[id[i]&15];
        }
        std::snprintf(path_,sizeof(path_),"/BroTracker/%.*s",int(name.size()),name.data());
        stage_=Stage::Root;
        flags_=0;
    }

    BTT_FLASHMEM("import_stage_step") bool StageStep(uint8_t& flags,Error& result) {
        if(Media()!=media_)return StageResult(flags,result,Error::Media);
        if(!Acquire(Lease::Write))return StageResult(flags,result,Error::Busy);
        Error step=Error::Ok;
        switch(stage_) {
        case Stage::Root:
            step=Canonical("/BroTracker","BroTracker",false);
            if(step==Error::Ok && SD.sdfs.fatType()!=64)step=FatDirectoryAlias("/",nullptr);
            stage_=Stage::Destination;
            break;
        case Stage::Destination:
            if(file_.open(path_,O_RDONLY)) {
                flags_|=8|16;
                step=Error::Collision;
            } else if(Healthy() && !file_.getError())flags_|=8;
            else step=Error::Io;
            stage_=Stage::PrivateRoot;
            break;
        case Stage::PrivateRoot:
            if(file_.open(kPrivateRoot,O_RDONLY)) {
                step=PrivateRootIdentity();
                stage_=Stage::Child;
            } else if(Healthy() && !file_.getError())stage_=Stage::MakePrivateRoot;
            else step=Error::Io;
            break;
        case Stage::MakePrivateRoot:
            step=CreateDirectory("/BroTracker","BTIMPORT");
            stage_=Stage::PrivateRoot;
            break;
        case Stage::Child:
            BuildChildPath();
            if(file_.open(path_,O_RDONLY)) {
                flags_|=2|4;
                step=Error::Collision;
            } else if(Healthy() && !file_.getError())flags_|=2;
            else step=Error::Io;
            stage_=Stage::MakeChild;
            break;
        case Stage::MakeChild:
            // Until the mkdir and subsequent reopen settle, its presence is unknown.
            flags_&=uint8_t(~6u);
            step=CreateDirectory(kPrivateRoot,id_hex_);
            stage_=Stage::CheckChild;
            break;
        case Stage::CheckChild:
            step=Canonical(path_,id_hex_,false);
            if(step==Error::Ok)flags_|=2|4;
            stage_=Stage::Done;
            break;
        case Stage::Done: break;
        }
        if(!Close())step=Error::Uncertain;
        if(step!=Error::Ok || stage_==Stage::Done)return StageResult(flags,result,step);
        flags=flags_;
        return false;
    }

    void CancelStage() {stage_=Stage::Done;}

    BTT_FLASHMEM("import_asset_path") void AssetPath(std::string_view name,unsigned entry) {
        BuildChildPath();
        constexpr auto offset=sizeof(kPrivateRoot)+32;
        auto* p=path_+offset;
        const auto capacity=sizeof(path_)-offset;
        if(!entry)std::snprintf(p,capacity,"/%.*s.btt",int(name.size()),name.data());
        else if(entry==kReport)std::memcpy(p,"/IMPORT.md",sizeof("/IMPORT.md"));
        else std::snprintf(p,capacity,"/sample%u.wav",entry);
    }

    BTT_FLASHMEM("import_create") bool Create(const char* path) {
        create_collision_=false;
        if(!CheckMedia())return false;
        writer_=true;
        if(backend_.Create(file_,path))return file_.isFile() && Healthy();
        if(!file_.isOpen() && Healthy()) {
            bool present=false;
            create_collision_=backend_.Probe(path,present)==btt::prototype::Code::Ok && present;
        }
        return false;
    }
    BTT_FLASHMEM("import_write") bool Write(uint32_t at,const void* bytes,unsigned n) {
        return writer_ && CheckMedia() && file_.curPosition()==at && backend_.WriteChunk(file_,at,bytes,n) &&
            Healthy();
    }
    BTT_FLASHMEM("import_sync") bool Sync() {
        return writer_ && CheckMedia() && backend_.Sync(file_) && !file_.getError() && Healthy();
    }
    BTT_FLASHMEM("import_reopen") bool Reopen(const char* path,uint32_t& length) {
        return CheckMedia() && backend_.ReadOpen(file_,path,length) && file_.isFile() && Healthy();
    }
    BTT_FLASHMEM("import_read") bool Read(uint32_t at,void* bytes,unsigned n) {
        return !writer_ && Healthy() && backend_.Read(file_,at,bytes,n) && Healthy();
    }
    BTT_FLASHMEM("import_close") bool Close() {
        if(fenced_ || pins_)return false;
        if(lease_==Lease::Write) {
            if(file_.isOpen() && !file_.close()) {fenced_=true;return false;}
            ReleaseLease();
        } else if(file_.isOpen()) {
            if((writer_ && !CheckMedia()) || !backend_.Close(file_)) {
                Fence();
                return false;
            }
        }
        writer_=false;
        return true;
    }

    btt::ReaderOwner Pin() {return btt::ReaderOwner::Pin(*this);}

private:
    enum class Lease:uint8_t { None, Write };
    enum class Stage:uint8_t { Root, Destination, PrivateRoot, MakePrivateRoot, Child, MakeChild, CheckChild, Done };
    static constexpr char kPrivateRoot[]="/BroTracker/BTIMPORT";

    bool Healthy() const {return !fenced_ && ready_ && SD.sdfs.card() && !SD.sdfs.card()->errorCode();}
    bool Acquire(Lease lease) {
        if(lease_!=Lease::None || fenced_ || file_.isOpen())return false;
        if(!SdAccess::AcquireWrite())return false;
        lease_=lease;
        return true;
    }
    void ReleaseLease() {
        if(lease_==Lease::Write)SdAccess::ReleaseWrite();
        lease_=Lease::None;
    }
    bool CheckMedia() {
        if(!fenced_ && Media()==media_)return true;
        if(writer_ && file_.isOpen())Fence();
        return false;
    }
    void Fence() {
        if(lease_==Lease::None && SdAccess::AcquireWrite())lease_=Lease::Write;
        fenced_=true;
    }
    void BuildChildPath() {
        std::memcpy(path_,kPrivateRoot,sizeof(kPrivateRoot)-1);
        path_[sizeof(kPrivateRoot)-1]='/';
        std::memcpy(path_+sizeof(kPrivateRoot),id_hex_,sizeof(id_hex_));
    }
    bool StageResult(uint8_t& flags,Error& result,Error step) {
        flags=flags_;
        result=step;
        stage_=Stage::Done;
        return true;
    }
    BTT_FLASHMEM("import_canonical_name") Error CheckName(FsFile& file,const char* expected,bool folded) {
        char actual[65]{};
        const auto n=file.getName(actual,sizeof(actual));
        if(!n || file.getError() || !Healthy())return Error::Io;
        return file.isDirectory() && (folded?ModSource::SameName({actual,n},expected):
            std::string_view(actual,n)==expected)?Error::Ok:Error::Path;
    }
    Error Canonical(const char* path,const char* expected,bool folded) {
        return file_.open(path,O_RDONLY)?CheckName(file_,expected,folded):Error::Io;
    }
    BTT_FLASHMEM("import_private_identity") Error PrivateRootIdentity() {
        const auto name=CheckName(file_,"BTIMPORT",false);
        if(name!=Error::Ok || SD.sdfs.fatType()==64)return name;
        return FatDirectoryAlias("/BroTracker","BTIMPORT   ");
    }
    BTT_FLASHMEM("import_fat_alias") Error FatDirectoryAlias(const char* directory,const char* expected) {
        FsFile parent;
        if(!parent.open(directory,O_RDONLY))return Error::Io;
        uint8_t short_entry[32];
        const bool checked=parent.seekSet(uint64_t(file_.dirIndex())*32) &&
            parent.read(short_entry,sizeof(short_entry))==sizeof(short_entry) &&
            !parent.getError() && Healthy();
        const bool closed=parent.close();
        if(!closed) {fenced_=true;return Error::Uncertain;}
        if(!checked)return Error::Io;
        if(expected)return std::memcmp(short_entry,expected,11)?Error::Path:Error::Ok;
        // The normal tilde alias of this long name fails ordinary path admission.
        return std::memchr(short_entry,'~',8)?Error::Ok:Error::Path;
    }
    Error CreateDirectory(const char* directory,const char* name) {
        FsFile parent;
        if(!parent.open(directory,O_RDONLY))return Error::Io;
        const bool created=parent.isDirectory() && file_.mkdir(&parent,name,false);
        const bool closed=parent.close();
        // SdFat can discard the mkdir handle on failure after allocating an
        // entry. Preserve the directory and fence uncertain storage ownership.
        if(!created || !closed || !Healthy()) {fenced_=true;return Error::Uncertain;}
        return Error::Ok;
    }
    uint32_t size() const override {return uint32_t(file_.size());}
    const void* identity() const override {return &file_;}
    unsigned read(uint32_t at,void* p,unsigned n) const override {
        return const_cast<SdStaging*>(this)->Read(at,p,n)?n:0;
    }
    void retain() noexcept override {++pins_;}
    void release() noexcept override {--pins_;}
    const btt::Reader* reader() const noexcept override {return !writer_ && file_.isOpen()?this:nullptr;}
    uint32_t count() const noexcept override {return pins_;}

    const bool& ready_;
    CurrentEpoch epoch_;
    btt::prototype::FsBackend backend_{true};
    FsFile& file_;
    Bulk::Id media_{};
    char path_[sizeof(kPrivateRoot)+32+1+kNameBytes+sizeof(".btt")]{};
    char id_hex_[33]{};
    uint8_t pins_=0, flags_=0;
    Lease lease_=Lease::None;
    Stage stage_=Stage::Done;
    bool fenced_=false, writer_=false, create_collision_=false;
};
}
