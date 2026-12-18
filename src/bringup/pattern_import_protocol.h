#pragma once
#include "btt_handoff_protocol.h"
#include "pattern_file_store.h"
namespace BroTracker {
inline bool ParsePatternRead(std::string_view line,uint32_t& id,char* path,unsigned capacity) {
    std::array<std::string_view,13> w{};
    if(BttCommitWords(line,w)!=5 || w[0]!="BTBTT1" || w[1]!="PREAD" || w[2]!="1" ||
       !BttExportNumber(w[3],id) || !id || w[4].size()>=512)return false;
    char token[512];std::memcpy(token,w[4].data(),w[4].size());token[w[4].size()]=0;
    return DecodePathToken(token,path,capacity,true) && ValidPatternTarget(path);
}
}
