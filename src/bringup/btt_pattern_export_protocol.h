#pragma once
#include "btt_commit_protocol.h"
#include "pattern_target.h"
namespace BroTracker {
BTT_FLASHMEM("pexport_parse") inline bool ParseBttPatternExport(std::string_view line,BttCommitFacts& f,uint32_t& pattern,char* path,unsigned capacity) {
    std::array<std::string_view,13>w{};uint32_t n[5]{};
    if(BttCommitWords(line,w)!=10 || w[0]!="BTBTT1" || w[1]!="PEXPORT" || w[2]!="1" ||
       !BttExportNumber(w[3],n[0]) || !n[0] || !BttCommitId(w[4],f.operation))return false;
    for(unsigned i=1;i<5;++i)if(!BttExportNumber(w[4+i],n[i]))return false;
    if(n[1]<32 || n[1]>1048576 || !n[4] || !DecodePathToken(w[9],path,capacity,true) || !ValidPatternTarget(path))return false;
    f.id=n[0];f.length=n[1];f.raw=n[2];f.btt=n[3];pattern=n[4];return true;
}
BTT_FLASHMEM("pexport_reply") inline unsigned FormatBttPatternExport(const BttCommitFacts& f,const char* path,char* reply,unsigned capacity) {
    char op[33],token[512];BttCommitHex(f.operation,op);if(!EncodePathToken(path,token,sizeof(token)))return 0;
    const auto n=std::snprintf(reply,capacity,"BTBTT1 PEXPORTED 1 %lu %s %lu %lu %lu %lu %s\n",(unsigned long)f.id,op,
        (unsigned long)f.length,(unsigned long)f.raw,(unsigned long)f.btt,(unsigned long)f.outcome,token);
    return n>0 && unsigned(n)<capacity?unsigned(n):0;
}
}
