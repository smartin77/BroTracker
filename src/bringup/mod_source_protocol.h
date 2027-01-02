#pragma once
#include "bulk/bulk.h"
#include "resource_path.h"

namespace BroTracker::ModSource {
constexpr uint16_t kObject = 4;
constexpr uint32_t kMaxBytes = 8 * 1024 * 1024;
constexpr uint32_t kDownload = 1;
constexpr unsigned kMaxSelectorBytes = kSamplePathMaximum + 1;

inline bool SameName(std::string_view a, std::string_view b) noexcept {
    if(a.size()!=b.size())return false;
    const auto fold=[](char c){return c>='A' && c<='Z'?char(c+('a'-'A')):c;};
    for(size_t i=0;i<a.size();++i)if(fold(a[i])!=fold(b[i]))return false;
    return true;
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
    return d.object==kObject && !d.revision && !d.raw_crc && !d.btt_crc &&
        !d.base_present && !d.base_length && !d.base_crc &&
        (request?!d.total:d.total && d.total<=kMaxBytes) &&
        d.path.data && d.path.size>=6 && d.path.size<=kMaxSelectorBytes && d.path.data[0]==0;
}

inline std::string_view Path(Bulk::Bytes selector) noexcept {
    return {reinterpret_cast<const char*>(selector.data+1),size_t(selector.size-1)};
}
}
