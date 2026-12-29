#pragma once
#include "btt_target_protocol.h"
#include "bulk/bulk.h"
namespace BroTracker {
enum class BttCommitState:uint32_t {Idle,Binding,Bound,Pending,Saved,Rejected,Failed,Recovery,Unconfirmed};
struct BttCommitFacts {
    uint32_t id=0;Bulk::Id operation{};
    uint32_t length=0,raw=0,btt=0;
    bool present=false;uint32_t base_length=0,base_raw=0,base_btt=0;
    BttCommitState state=BttCommitState::Idle;
    uint32_t outcome=0,artifacts=0;
};
inline bool SameDirectDescriptor(const Bulk::Descriptor& expected,const Bulk::Descriptor& received) noexcept {
    return expected.object==3 && received.object==3 && received.revision==expected.revision &&
        received.total==expected.total && received.raw_crc==expected.raw_crc && received.btt_crc==expected.btt_crc &&
        received.base_present==expected.base_present && received.base_length==expected.base_length &&
        received.base_crc==expected.base_crc && received.path.size==expected.path.size &&
        received.path.size && received.path.data && expected.path.data &&
        !std::memcmp(received.path.data,expected.path.data,received.path.size);
}
BTT_FLASHMEM("named_id") inline bool BttCommitId(std::string_view s,Bulk::Id& id) {
    if(s.size()!=32)return false;bool nonzero=false;
    for(unsigned i=0;i<16;++i){unsigned v=0;for(unsigned j=0;j<2;++j){const char c=s[2*i+j];if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;v=v*16+(c<='9'?c-'0':c-'a'+10);}id[i]=uint8_t(v);nonzero|=v!=0;}return nonzero;
}
BTT_FLASHMEM("named_hex") inline void BttCommitHex(const Bulk::Id& id,char (&out)[33]) {
    constexpr char h[]="0123456789abcdef";for(unsigned i=0;i<16;++i){out[2*i]=h[id[i]>>4];out[2*i+1]=h[id[i]&15];}out[32]=0;
}
BTT_FLASHMEM("named_words") inline unsigned BttCommitWords(std::string_view line,std::array<std::string_view,13>& w) {
    unsigned n=0;while(!line.empty()){if(n==w.size())return 0;auto split=line.find(' ');w[n++]=line.substr(0,split);if(w[n-1].empty())return 0;if(split==line.npos)return n;line.remove_prefix(split+1);if(line.empty())return 0;}return 0;
}
BTT_FLASHMEM("named_bind_parse") inline bool ParseBttBind(std::string_view line,BttCommitFacts& f,char* path,unsigned capacity) {
    std::array<std::string_view,13>w{};uint32_t n[8]{};
    if(BttCommitWords(line,w)!=13 || w[0]!="BTBTT1" || w[1]!="BIND" || w[2]!="1" ||
       !BttExportNumber(w[3],n[0]) || !n[0] || !BttCommitId(w[4],f.operation))return false;
    for(unsigned i=1;i<8;++i)if(!BttExportNumber(w[4+i],n[i]))return false;
    if(n[1]<32 || n[1]>1048576 || n[4]>1 || (n[4]?(n[5]<32 || n[5]>1048576):(n[5]||n[6]||n[7])) ||
       !DecodePathToken(w[12],path,capacity,true))return false;
    f.id=n[0];f.length=n[1];f.raw=n[2];f.btt=n[3];f.present=n[4];f.base_length=n[5];f.base_raw=n[6];f.base_btt=n[7];return true;
}
BTT_FLASHMEM("named_bind_format") inline unsigned FormatBttBind(const BttCommitFacts& f,const char* path,char* out,unsigned capacity) {
    char op[33],token[512];BttCommitHex(f.operation,op);if(!EncodePathToken(path,token,sizeof(token)))return 0;
    const auto n=std::snprintf(out,capacity,"BTBTT1 BIND 1 %lu %s %lu %lu %lu %u %lu %lu %lu %s\n",(unsigned long)f.id,op,
        (unsigned long)f.length,(unsigned long)f.raw,(unsigned long)f.btt,unsigned(f.present),
        (unsigned long)f.base_length,(unsigned long)f.base_raw,(unsigned long)f.base_btt,token);
    return n>0&&unsigned(n)<capacity?unsigned(n):0;
}
BTT_FLASHMEM("named_result_format") inline unsigned FormatBttCommit(const char* verb,const BttCommitFacts& f,const char* path,char* out,unsigned capacity) {
    char op[33],token[512];BttCommitHex(f.operation,op);if(!EncodePathToken(path,token,sizeof(token)))return 0;
    const auto n=std::snprintf(out,capacity,"BTBTT1 %s 1 %lu %s %lu %lu %lu %u %lu %lu %s\n",verb,(unsigned long)f.id,op,
        (unsigned long)f.length,(unsigned long)f.raw,(unsigned long)f.btt,unsigned(f.state),(unsigned long)f.outcome,(unsigned long)f.artifacts,token);
    return n>0&&unsigned(n)<capacity?unsigned(n):0;
}
BTT_FLASHMEM("named_result_parse") inline bool ParseBttCommit(std::string_view line,BttCommitFacts& f,char* path,unsigned capacity,bool& bound) {
    std::array<std::string_view,13>w{};uint32_t n[7]{};
    if(BttCommitWords(line,w)!=12 || w[0]!="BTBTT1" || (w[1]!="BOUND" && w[1]!="COMMITTED") || w[2]!="1" ||
       !BttExportNumber(w[3],n[0]) || !n[0] || !BttCommitId(w[4],f.operation))return false;
    for(unsigned i=1;i<7;++i)if(!BttExportNumber(w[4+i],n[i]))return false;
    if(n[1]<32 || n[1]>1048576 || n[4]<2 || n[4]>7 || n[5]>10 || n[6]>31 || !DecodePathToken(w[11],path,capacity,true))return false;
    f.id=n[0];f.length=n[1];f.raw=n[2];f.btt=n[3];f.state=BttCommitState(n[4]);f.outcome=n[5];f.artifacts=n[6];bound=w[1]=="BOUND";return true;
}
}
