#pragma once
#include "btt_export_protocol.h"
#include "resource_path.h"
#include "btt_target_path.h"
#include "pattern_directory.h"
#include <cstdio>
namespace BroTracker {
enum class BttTargetStatus : uint32_t { Idle, Pending, Absent, Valid, Invalid, Directory, Busy, Io, Rejected, Unconfirmed };
struct BttTargetFacts {
    uint32_t id=0;
    BttTargetStatus status=BttTargetStatus::Idle;
    uint32_t length=0,raw_crc=0,btt_crc=0;
};
inline bool ValidBttTarget(std::string_view path,std::string_view private_directory="/BroTracker/.btt-load") noexcept {
    const auto slash=path.find_last_of('/');
    return ValidBttSaveDestination(path,private_directory) && BttFilename(path.substr(slash==path.npos?0:slash+1));
}
inline bool ParseBttTargetRequest(std::string_view line,uint32_t& id,char* path,unsigned capacity) noexcept {
    std::array<std::string_view,10> w{};
    return BttExportWords(line,w)==5 && w[0]=="BTBTT1" && w[1]=="TARGETGET" && w[2]=="1" &&
        BttExportNumber(w[3],id) && id && DecodePathToken(w[4],path,capacity,true);
}
inline unsigned BttTargetExistence(BttTargetStatus s) noexcept {
    return s==BttTargetStatus::Absent?0:s==BttTargetStatus::Valid || s==BttTargetStatus::Invalid || s==BttTargetStatus::Directory?1:2;
}
inline unsigned FormatBttTargetReply(const BttTargetFacts& f,const char* path,char* out,unsigned capacity) noexcept {
    char token[512];if(!EncodePathToken(path,token,sizeof(token)))return 0;
    const bool valid=f.status==BttTargetStatus::Valid;
    const auto n=std::snprintf(out,capacity,"BTBTT1 TARGET 1 %lu %u %u %lu %lu %lu %s\n",
        (unsigned long)f.id,unsigned(f.status),BttTargetExistence(f.status),
        (unsigned long)(valid?f.length:0),(unsigned long)(valid?f.raw_crc:0),(unsigned long)(valid?f.btt_crc:0),token);
    return n>0 && unsigned(n)<capacity?unsigned(n):0;
}
inline bool ParseBttTargetReply(std::string_view line,BttTargetFacts& f,char* path,unsigned capacity) noexcept {
    std::array<std::string_view,10> w{};uint32_t fields[6]{};
    if(BttExportWords(line,w)!=10 || w[0]!="BTBTT1" || w[1]!="TARGET" || w[2]!="1")return false;
    for(unsigned i=0;i<6;++i)if(!BttExportNumber(w[3+i],fields[i]))return false;
    const auto s=BttTargetStatus(fields[1]);
    if(!fields[0] || fields[1]<2 || fields[1]>8 || fields[2]!=BttTargetExistence(s) ||
       (s!=BttTargetStatus::Valid && (fields[3] || fields[4] || fields[5])) ||
       (s==BttTargetStatus::Valid && (fields[3]<32 || fields[3]>1048576)) ||
       !DecodePathToken(w[9],path,capacity,true))return false;
    f={fields[0],s,fields[3],fields[4],fields[5]};return true;
}
// One connection-scoped read-only request; no reconnect replay or reservation.
class BttTargetClient {
    bool supported_=false,queued_=false;
    uint32_t next_=1,started_=0;
    char path_[256]{};
    BttTargetFacts facts_;
public:
    void Capability(){supported_=true;}
    bool Supported()const{return supported_;}
    bool Active()const{return facts_.status==BttTargetStatus::Pending;}
    const BttTargetFacts& Facts()const{return facts_;}
    const char* Path()const{return path_;}
    void Disconnect(){supported_=queued_=false;if(facts_.id)facts_={facts_.id,BttTargetStatus::Unconfirmed};}
    bool Request(const char* path,uint32_t now) {
        if(!supported_ || Active() || !next_ || !path || !ValidBttTarget(path))return false;
        std::strcpy(path_,path);facts_={next_++,BttTargetStatus::Pending};started_=now;queued_=true;return true;
    }
    void Tick(uint32_t now){if(Active() && uint32_t(now-started_)>=15000){facts_.status=BttTargetStatus::Unconfirmed;queued_=false;}}
    bool ApplyInspection(BttTargetFacts facts) {
        if (!Active() || facts.status == BttTargetStatus::Pending) return false;
        facts.id = facts_.id;
        facts_ = facts;
        queued_ = false;
        return true;
    }
    unsigned Command(char* out,unsigned capacity) {
        if(!queued_)return 0;char token[512];if(!EncodePathToken(path_,token,sizeof(token)))return 0;
        const auto n=std::snprintf(out,capacity,"BTBTT1 TARGETGET 1 %lu %s\n",(unsigned long)facts_.id,token);
        if(n<=0 || unsigned(n)>=capacity)return 0;queued_=false;return unsigned(n);
    }
    bool Reply(std::string_view line) {
        if(line.substr(0,14)!="BTBTT1 TARGET ")return false;
        BttTargetFacts f;char path[256];
        if(Active() && ParseBttTargetReply(line,f,path,sizeof(path)) && f.id==facts_.id && !std::strcmp(path,path_))facts_=f;
        return true;
    }
};
}
