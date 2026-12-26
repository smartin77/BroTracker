#pragma once
#include "pattern_snapshot.h"
#include "resource_path.h"
#include <string_view>

namespace BroTracker {
inline constexpr std::uint32_t kWavAuditionTimeoutMs=12000;

inline bool ParseWavAuditionPlay(std::string_view line,std::uint32_t& id,
                                char (&path)[kSamplePathMaximum+1]) noexcept {
    const auto split=line.rfind(' ');
    std::uint32_t fields[2]{};
    if(split==line.npos || !SnapshotFields(line.data(),split,"BTWAV1 PLAY ",fields,2) ||
       (fields[0]!=1 && fields[0]!=2) || !fields[1] ||
       !DecodePathToken(line.substr(split+1),path,sizeof(path),fields[0]==2))return false;
    id=fields[1];
    return true;
}

inline bool ParseWavAuditionCancel(std::string_view line,std::uint32_t& id) noexcept {
    std::uint32_t fields[2]{};
    if(!SnapshotFields(line.data(),line.size(),"BTWAV1 CANCEL ",fields,2) ||
       fields[0]!=1 || !fields[1])return false;
    id=fields[1];
    return true;
}
}
