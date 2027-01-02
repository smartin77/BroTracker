#pragma once
#include "mod_source_protocol.h"
#include "../../tools/btt/code_placement.h"

namespace BroTracker::ModImport {
constexpr uint8_t kBegin=24, kDeclare=25, kAbort=27, kStatus=28;
constexpr uint16_t kAssetObject=5;
constexpr unsigned kSelectorBytes=18, kNameBytes=63, kEntries=33, kReport=32;
constexpr unsigned kManifestBytes=kEntries*8+4;
constexpr uint32_t kMaxBtt=1048576, kMaxWav=131114, kMaxReport=1048576, kMaxTotal=6161686;
constexpr uint64_t kEntryMask=(uint64_t{1}<<kEntries)-1;
constexpr uint64_t kRequiredMask=1 | (uint64_t{1}<<kReport);
constexpr uint32_t kPublication=2;

enum class State:uint8_t { None, Declaring, Receiving, Ready, Publishing, Published,
    Aborted, Failed, OutcomeUnknown, Checking, ContentVerified };
enum class Error:uint8_t { Ok, Busy, Transport, Path, Manifest, Collision, Capacity,
    Scope, Asset, Missing, Io, Integrity, Type, Reference, TooLate, Uncertain,
    Unsupported, Timeout, Media };

struct Entry {
    uint32_t length=0, crc=0;
};

inline bool DestinationValid(std::string_view name) noexcept {
    if(name.empty() || name.size()>kNameBytes)return false;
    for(unsigned i=0;i<name.size();++i) {
        const char c=name[i];
        if((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9'))continue;
        if(!i || (c!='-' && c!='_'))return false;
    }
    for(const auto reserved:{"BTIMPORT","CON","PRN","AUX","NUL","COM1","COM2","COM3","COM4",
                            "COM5","COM6","COM7","COM8","COM9","LPT1","LPT2","LPT3","LPT4",
                            "LPT5","LPT6","LPT7","LPT8","LPT9"})
        if(ModSource::SameName(name,reserved))return false;
    return true;
}

inline bool LengthValid(unsigned entry,uint32_t length) noexcept {
    if(entry==0)return length>=32 && length<=kMaxBtt;
    if(entry==kReport)return length && length<=kMaxReport;
    return entry<kReport && length>=46 && length<=kMaxWav && !(length&1);
}

inline unsigned AssetIndex(Bulk::Bytes selector) noexcept {
    if(!selector.data || selector.size!=kSelectorBytes)return kEntries;
    const auto kind=selector.data[0], slot=selector.data[1];
    if(kind==1 && slot && slot<kReport)return slot;
    if(!slot && kind==0)return 0;
    if(!slot && kind==2)return kReport;
    return kEntries;
}

inline Bulk::Id AssetImportId(Bulk::Bytes selector) noexcept {
    Bulk::Id id{};
    if(selector.data && selector.size==kSelectorBytes)std::memcpy(id.data(),selector.data+2,id.size());
    return id;
}

BTT_FLASHMEM("import_asset_descriptor") inline bool AssetDescriptorValid(const Bulk::Descriptor& d) noexcept {
    const auto entry=AssetIndex(d.path);
    return d.object==kAssetObject && LengthValid(entry,d.total) && (entry==0 || !d.btt_crc) &&
        !d.revision && !d.base_present && !d.base_length && !d.base_crc &&
        AssetImportId(d.path)!=Bulk::Id{};
}

inline uint32_t Read32(const uint8_t* bytes) noexcept {
    return uint32_t(bytes[0]) | (uint32_t(bytes[1])<<8) | (uint32_t(bytes[2])<<16) | (uint32_t(bytes[3])<<24);
}

struct Manifest {
    Entry entries[kEntries]{};
    uint32_t btt_crc=0;

    Error Check(uint64_t& mask) const noexcept {
        uint32_t total=0;
        uint64_t present=0;
        for(unsigned i=0;i<kEntries;++i) {
            const auto& file=entries[i];
            if(!file.length) {
                if(file.crc)return Error::Manifest;
                continue;
            }
            if(!LengthValid(i,file.length) || file.length>kMaxTotal-total)return Error::Capacity;
            total+=file.length;
            present|=uint64_t{1}<<i;
        }
        if((present&kRequiredMask)!=kRequiredMask)return Error::Missing;
        mask=present;
        return Error::Ok;
    }

    bool Matches(const Bulk::Descriptor& d) const noexcept {
        if(!AssetDescriptorValid(d))return false;
        const auto i=AssetIndex(d.path);
        return entries[i].length==d.total && entries[i].crc==d.raw_crc && (i!=0 || btt_crc==d.btt_crc);
    }

    void Decode(const uint8_t* bytes) noexcept {
        for(auto& entry:entries) {
            entry={Read32(bytes),Read32(bytes+4)};
            bytes+=8;
        }
        btt_crc=Read32(bytes);
    }
};
}
