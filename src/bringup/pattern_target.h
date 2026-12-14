#pragma once
#include "btt_target_path.h"
#include "development_pattern_selection.h"
#include "btt_export_protocol.h"
#include <cstdio>
namespace BroTracker {
BTT_FLASHMEM("pattern_target") inline bool ValidPatternTarget(std::string_view path) noexcept {
    const auto slash=path.find_last_of('/');const auto name=path.substr(slash==path.npos?0:slash+1);
    const auto suffix=DevelopmentExtensionSize(name);
    return suffix && name.size()>suffix && path.size()<=244 && ValidBttSaveDestination(path,{});
}
// Explicit path commands are version 2; v1 remains a development filename.
struct PatternPathRequest {uint32_t id=0;bool save=false;char path[245]{};};
BTT_FLASHMEM("pattern_path_request") inline bool ParsePatternPathRequest(std::string_view line,PatternPathRequest& out) noexcept {
    std::array<std::string_view,10> w{};PatternPathRequest next;
    if(BttExportWords(line,w)!=5 || w[0]!="BTSTORE1" || (w[1]!="LOAD" && w[1]!="PATTERNSAVE") ||
       w[2]!="2" || !BttExportNumber(w[3],next.id) || !next.id ||
       !DecodePathToken(w[4],next.path,sizeof(next.path),true) || !ValidPatternTarget(next.path))return false;
    next.save=w[1]=="PATTERNSAVE";out=next;return true;
}
BTT_FLASHMEM("pattern_path_label") inline void PatternPathLabel(bool save,uint32_t id,char* out,unsigned capacity) noexcept {
    std::snprintf(out,capacity,"path-%s-%lu",save?"save":"load",(unsigned long)id);
}
}
