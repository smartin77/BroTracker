#pragma once
#include "pattern_snapshot.h"
#include "session_lineage.h"
namespace BroTracker {
struct NewTuneRequest {unsigned rows=32;char identity[33]{};};
inline bool ParseNewTune(std::string_view line,NewTuneRequest& out) {
    const auto split=line.rfind(' ');if(split==line.npos)return false;
    uint32_t f[2]{};
    if(!SnapshotFields(line.data(),split,"BTBTT1 NEW ",f,2) || f[0]!=1 ||
       (f[1]!=16 && f[1]!=32 && f[1]!=64) || !ValidSessionLineage(line.substr(split+1)))return false;
    bool nonzero=false;for(char c:line.substr(split+1))nonzero|=c!='0';if(!nonzero)return false;
    out.rows=f[1];std::memcpy(out.identity,line.data()+split+1,32);out.identity[32]=0;return true;
}
}
