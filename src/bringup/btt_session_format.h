#pragma once
#include "working_session.h"
#include "btt_target_protocol.h"
#include <cstring>

namespace BroTracker {
// Existing BTSC v1 envelope. Shared by the host snapshot sender and SD reader.
constexpr unsigned kBttSessionHeader=320;
struct CompleteSessionInfo {
    SessionView view{};
    uint8_t mute=0;
    char lineage[kSessionLineageSize+1]{},destination[256]{};
    uint32_t pattern=0,bytes=0,crc=0;
};
inline bool SessionDestination(const char* path) {
    if(!path[0])return true;
    if(!ValidSamplePath(path) || BttWorkReserved(path))return false;
    char lower[256];unsigned i=0;
    for(;path[i];++i)lower[i]=path[i]>='A'&&path[i]<='Z'?path[i]+32:path[i];lower[i]=0;
    for(const auto* name:{"brotracker/current.btsession","brotracker/previous.btsession","brotracker/.btt-load","brotracker/.btt-prototype"}) {
        unsigned n=0;while(name[n] && lower[n] && lower[n]==name[n])++n;
        if(!name[n] && (!lower[n] || lower[n]=='/' || lower[n]=='.'))return false;
    }
    return true;
}
inline bool DecodeCompleteSession(const uint8_t* h,CompleteSessionInfo& s) {
    if(std::memcmp(h,"BTSC",4) || h[4]!=1 || h[5] || h[6]!=64 || h[7]!=1 ||
       PatternFileU32(h+20)!=PatternFileCrc(h,kBttSessionHeader) ||
       h[29] || h[30] || h[31] || h[26]>1 || h[27]>1)return false;
    s.bytes=PatternFileU32(h+8);s.crc=PatternFileU32(h+12);s.pattern=PatternFileU32(h+16);
    if(!s.bytes || s.bytes>1048576 || !s.pattern)return false;
    s.view={h[24],h[25],h[26],h[27]};s.mute=h[28];
    std::memcpy(s.lineage,h+32,kSessionLineageSize);s.lineage[kSessionLineageSize]=0;
    if(!ValidSessionLineage(s.lineage))return false;
    const auto* end=static_cast<const uint8_t*>(std::memchr(h+64,0,256));
    if(!end)return false;
    for(auto p=end;p<h+320;++p)if(*p)return false;
    std::memcpy(s.destination,h+64,256);return SessionDestination(s.destination);
}
inline bool EncodeCompleteSession(const CompleteSessionInfo& s,uint8_t* h) {
    if(!s.bytes || s.bytes>1048576 || !s.pattern || !ValidSessionLineage(s.lineage) ||
       !SessionDestination(s.destination))return false;
    std::memset(h,0,kBttSessionHeader);std::memcpy(h,"BTSC",4);h[4]=1;h[6]=64;h[7]=1;
    PatternFilePut32(h+8,s.bytes);PatternFilePut32(h+12,s.crc);PatternFilePut32(h+16,s.pattern);
    h[24]=s.view.row;h[25]=s.view.channel;h[26]=s.view.field;h[27]=s.view.header;h[28]=s.mute;
    std::memcpy(h+32,s.lineage,kSessionLineageSize);
    std::memcpy(h+64,s.destination,std::strlen(s.destination));
    PatternFilePut32(h+20,PatternFileCrc(h,kBttSessionHeader));return true;
}
}
