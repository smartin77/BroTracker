#pragma once
#include "btt_commit_protocol.h"
namespace BroTracker {
struct BttHandoff {
    uint32_t id=0,generation=0,pattern=0,length=0,raw=0,btt=0,view=0,mute=0;
};
BTT_FLASHMEM("handoff_parse") inline bool ParseBttHandoff(std::string_view line,BttHandoff& f,std::string_view verb="HANDOFF") {
    std::array<std::string_view,13>w{};uint32_t n[8]{};
    if(BttCommitWords(line,w)!=11 || w[0]!="BTBTT1" || w[1]!=verb || w[2]!="1")return false;
    for(unsigned i=0;i<8;++i)if(!BttExportNumber(w[i+3],n[i]))return false;
    if(!n[0] || !n[1] || !n[2] || n[3]<32 || n[3]>1048576 || n[7]>255 ||
       (n[6]&255)>63 || ((n[6]>>8)&255)>7 || ((n[6]>>16)&255)>1 || (n[6]>>24)>1)return false;
    f={n[0],n[1],n[2],n[3],n[4],n[5],n[6],n[7]};return true;
}
}
