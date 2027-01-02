#pragma once
#include "mod_import_protocol.h"

namespace BroTracker::ModImport {
struct Status {
    State state=State::None;
    Error error=Error::Scope;
    uint8_t flags=0, entry=255;
    uint64_t completed=0, expected=0;
    uint32_t declaration_crc=0;
};

class Reservation {
public:
    static constexpr uint32_t kIdleMs=30000;
    enum class File:uint8_t { None, Source, Asset };

    bool Active() const noexcept {
        return status_.state==State::Declaring || status_.state==State::Receiving || status_.state==State::Ready;
    }
    bool Ready() const noexcept {return status_.state==State::Ready;}
    Status Inspect(const Bulk::Id& id,const Bulk::Id& media) const noexcept {
        return id!=Bulk::Id{} && id==id_ && media==media_?status_:Status{};
    }
    std::string_view Name() const noexcept {return {name_,name_length_};}
    const Bulk::Id& Id() const noexcept {return id_;}
    const Bulk::Id& Media() const noexcept {return media_;}
    const Manifest& Declared() const noexcept {return manifest_;}
    uint64_t ExpectedMask() const noexcept {return status_.expected;}
    File CurrentFile() const noexcept {return file_;}

    BTT_FLASHMEM("import_reserve") Error Begin(const Bulk::Id& id,const Bulk::Id& media,std::string_view name,
                uint64_t connection,uint32_t now) noexcept {
        if(Active())return Error::Busy;
        if(!connection || id==Bulk::Id{} || id==id_)return Error::Scope;
        if(media==Bulk::Id{})return Error::Media;
        if(!DestinationValid(name))return Error::Path;
        id_=id;
        media_=media;
        connection_=connection;
        name_length_=uint8_t(name.size());
        std::memcpy(name_,name.data(),name.size());
        name_[name.size()]=0;
        status_={State::Declaring,Error::Ok};
        now_=now;
        source_verified_=false;
        return Error::Ok;
    }

    Error Match(const Bulk::Id& id,uint64_t connection,const Bulk::Id& media) const noexcept {
        if(!Active() || id!=id_ || connection!=connection_)return Error::Scope;
        return media==media_?Error::Ok:Error::Media;
    }

    Error CheckSource(const Bulk::Id& id,uint64_t connection,const Bulk::Id& media) const noexcept {
        const auto error=Match(id,connection,media);
        if(error!=Error::Ok)return error;
        if(file_!=File::None)return Error::Busy;
        return status_.state==State::Declaring && !source_verified_?Error::Ok:Error::Scope;
    }

    void OpenSource() noexcept {file_=File::Source;}

    void SourceFinished(bool verified,uint32_t now) noexcept {
        if(file_!=File::Source)return;
        file_=File::None;
        if(!verified) {
            Abort(Error::Ok);
            return;
        }
        source_verified_=true;
        now_=now;
    }

    // The caller schedules exclusive directory creation after admission and
    // calls Staged only after directory handles are checked and released.
    Error Declare(const Bulk::Id& id,uint64_t connection,const Bulk::Id& media,
                  Bulk::Bytes bytes,uint32_t now) noexcept {
        const auto error=Match(id,connection,media);
        if(error!=Error::Ok)return error;
        if(file_!=File::None || staging_)return Error::Busy;
        if(status_.state!=State::Declaring || !bytes.data || bytes.size!=kManifestBytes)return Error::Manifest;
        if(!source_verified_)return Error::Scope;
        manifest_.Decode(bytes.data);
        uint64_t mask=0;
        const auto check=manifest_.Check(mask);
        if(check!=Error::Ok)return check;
        status_.expected=mask;
        status_.declaration_crc=Bulk::Crc(0xffffffffu,bytes.data,bytes.size)^0xffffffffu;
        staging_=true;
        now_=now;
        return Error::Ok;
    }

    void Staged(Error error,uint8_t presence,uint32_t now) noexcept {
        if(!staging_)return;
        staging_=false;
        status_.flags=presence;
        if(error==Error::Ok) {
            status_.state=State::Receiving;
            now_=now;
        } else Fail(error);
    }

    void StagingPresence(uint8_t flags) noexcept {if(staging_)status_.flags=flags;}

    Error CheckAsset(const Bulk::Descriptor& d,uint64_t connection,const Bulk::Id& media) const noexcept {
        const auto error=Match(AssetImportId(d.path),connection,media);
        if(error!=Error::Ok)return error;
        if(file_!=File::None)return Error::Busy;
        if(status_.state!=State::Receiving || !manifest_.Matches(d))return Error::Asset;
        return (status_.completed & (uint64_t{1}<<AssetIndex(d.path)))?Error::Asset:Error::Ok;
    }

    void OpenAsset(unsigned index) noexcept {
        file_=File::Asset;
        entry_=uint8_t(index);
    }

    void AssetFinished(uint32_t now) noexcept {
        if(file_!=File::Asset)return;
        status_.completed|=uint64_t{1}<<entry_;
        file_=File::None;
        if(status_.completed==status_.expected)status_.state=State::Ready;
        now_=now;
    }

    void Abort(Error error) noexcept {End(State::Aborted,error);}
    void Fail(Error error) noexcept {End(State::Failed,error);}

    Error Fence(uint64_t connection,const Bulk::Id& media,uint32_t now) const noexcept {
        if(!Active())return Error::Ok;
        if(media!=media_)return Error::Media;
        if(connection!=connection_)return Error::Scope;
        if(file_==File::None && !staging_ && uint32_t(now-now_)>=kIdleMs)return Error::Timeout;
        return Error::Ok;
    }

private:
    void End(State state,Error error) noexcept {
        if(!Active())return;
        status_.state=state;
        status_.error=error;
        status_.entry=file_==File::Asset?entry_:255;
        file_=File::None;
        staging_=false;
    }

    Bulk::Id id_{}, media_{};
    uint64_t connection_=0;
    Status status_{};
    Manifest manifest_{};
    uint32_t now_=0;
    char name_[kNameBytes+1]{};
    uint8_t name_length_=0, entry_=255;
    File file_=File::None;
    bool source_verified_=false, staging_=false;
};
}
