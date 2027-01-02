#pragma once
#include "bulk/bulk.h"
#include "resource_path.h"

namespace BroTracker::ModSource {
constexpr uint16_t kObject = 4;
constexpr uint32_t kMaxBytes = 8 * 1024 * 1024;
constexpr uint32_t kDownload = 1;
constexpr unsigned kStandalonePrefix = 1;
constexpr unsigned kScopedPrefix = 1 + Bulk::Id{}.size();
constexpr unsigned kMaxStandaloneSelectorBytes = kSamplePathMaximum + kStandalonePrefix;
constexpr unsigned kMaxSelectorBytes = kSamplePathMaximum + kScopedPrefix;

inline unsigned PathOffset(Bulk::Bytes selector) noexcept {
    if(!selector.data || !selector.size)return 0;
    if(selector.data[0]==0)return kStandalonePrefix;
    if(selector.data[0]!=1 || selector.size<=kScopedPrefix)return 0;
    for(unsigned i=1;i<kScopedPrefix;++i)if(selector.data[i])return kScopedPrefix;
    return 0;
}

inline Bulk::Id ImportId(Bulk::Bytes selector) noexcept {
    Bulk::Id id{};
    if(PathOffset(selector)==kScopedPrefix)std::memcpy(id.data(),selector.data+1,id.size());
    return id;
}

inline bool SameName(std::string_view a, std::string_view b) noexcept {
    return FatNameEqual(a,b);
}

inline std::string_view Basename(std::string_view path) noexcept {
    const auto slash=path.rfind('/');
    return slash==path.npos?path:path.substr(slash+1);
}

inline bool PathValid(std::string_view path) noexcept {
    if(!ValidSamplePath(path))return false;
    const auto name=Basename(path);
    if(name.size()<=4 || !SameName(name.substr(name.size()-4),".mod"))return false;
    while(!path.empty()) {
        const auto slash=path.find('/');
        const auto part=path.substr(0,slash);
        if(part.front()=='.' || SameName(part,"BTIMPORT"))return false;
        if(slash==path.npos)break;
        path.remove_prefix(slash+1);
    }
    return true;
}

inline bool DescriptorValid(const Bulk::Descriptor& d,bool request) noexcept {
    const auto offset=PathOffset(d.path);
    return d.object==kObject && !d.revision && !d.raw_crc && !d.btt_crc &&
        !d.base_present && !d.base_length && !d.base_crc &&
        (request?!d.total:d.total && d.total<=kMaxBytes) &&
        offset && d.path.size>=offset+5 && d.path.size<=offset+kSamplePathMaximum;
}

inline std::string_view Path(Bulk::Bytes selector) noexcept {
    const auto offset=PathOffset(selector);
    if(!offset || selector.size<=offset)return {};
    return {reinterpret_cast<const char*>(selector.data+offset),size_t(selector.size-offset)};
}
}
