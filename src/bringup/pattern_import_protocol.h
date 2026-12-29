#pragma once
#include "btt_handoff_protocol.h"
#include "pattern_file_store.h"
namespace BroTracker {
// Object-3 named destination selector, used over either bulk framing.
inline unsigned EncodeDirectFileTarget(bool pattern,std::string_view path,uint32_t generation,
                                      uint8_t* out,unsigned capacity) noexcept {
    const unsigned size=6+path.size();
    if(!out || capacity<size || (pattern?!ValidPatternTarget(path):!ValidBttTarget(path)))return 0;
    out[0]=pattern?'P':'T';
    PatternFilePut32(out+1,generation);
    std::memcpy(out+5,path.data(),path.size());
    out[size-1]=0;
    return size;
}

inline bool ParsePatternRead(std::string_view line,uint32_t& id,char* path,unsigned capacity) {
    std::array<std::string_view,13> w{};
    if(BttCommitWords(line,w)!=5 || w[0]!="BTBTT1" || w[1]!="PREAD" || w[2]!="1" ||
       !BttExportNumber(w[3],id) || !id || w[4].size()>=512)return false;
    char token[512];std::memcpy(token,w[4].data(),w[4].size());token[w[4].size()]=0;
    return DecodePathToken(token,path,capacity,true) && ValidPatternTarget(path);
}
}
