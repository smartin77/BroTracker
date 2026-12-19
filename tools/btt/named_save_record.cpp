#include "named_save_record.h"
#include "bringup/btt_target_protocol.h"
#include <cstring>

namespace btt::named_record {
namespace {
constexpr std::uint8_t magic[]={'B','N','S','R'};
void Put(std::uint8_t* p,std::uint64_t value,unsigned n) noexcept {
    for(unsigned i=0;i<n;++i)p[i]=std::uint8_t(value>>(8*i));
}
std::uint64_t Get(const std::uint8_t* p,unsigned n) noexcept {
    std::uint64_t value=0;for(unsigned i=0;i<n;++i)value|=std::uint64_t(p[i])<<(8*i);return value;
}
bool Zero(const std::uint8_t* p,unsigned n) noexcept {
    for(unsigned i=0;i<n;++i)if(p[i])return false;
    return true;
}
template<std::size_t N> bool Path(const std::array<char,N>& path,std::string_view& out) noexcept {
    unsigned n=0;while(n<N && path[n])++n;
    if(!n || n==N)return false;
    for(unsigned i=n;i<N;++i)if(path[i])return false;
    out={path.data(),n};return true;
}
bool Source(std::string_view path) noexcept {
    constexpr std::string_view directory="BroTracker/.btt-load";
    if(!BroTracker::ValidSamplePath(path,true))return false;
    if(BroTracker::BttWorkLoadPath(path) || BroTracker::BttPathEqual(path,"/BroTracker/candidate0.bttwork") ||
       BroTracker::BttPathEqual(path,"/BroTracker/candidate1.bttwork") || BroTracker::BttPathEqual(path,"/BroTracker/candidate2.bttwork"))return true;
    path.remove_prefix(1);
    if(!BroTracker::BttReservedPath(path,directory) || path.size()<=directory.size()+1)return false;
    path.remove_prefix(directory.size()+1);
    // Allocator stems can exceed the user filename's 24-character stem limit.
    return path.find('/')==path.npos && path.size()>4 && BroTracker::FilenameExtension(path.substr(path.size()-4),".btt");
}
bool Valid(const Record& r) noexcept {
    const auto state=unsigned(r.state),outcome=unsigned(r.outcome);
    if(!r.sequence || !r.request || !r.revision || state<1 || state>8 ||
       (r.flags&~kBasePresent) || outcome>9 || r.length<32 || r.length>1048576 ||
       Zero(r.transaction.data(),16) || Zero(r.boot.data(),16) || Zero(r.media.data(),16))return false;
    if(r.flags&kBasePresent){if(r.base_length<32 || r.base_length>1048576)return false;}
    else if(r.base_length || r.base_raw || r.base_btt)return false;
    // Structural terminal meanings only; transitions/ownership remain outside
    // the codec. RecoveryRequired permits None for an unknown outcome.
    if((state<=4 || r.state==State::Cancelled) && r.outcome!=Outcome::None)return false;
    if(r.state==State::Finished && r.outcome!=Outcome::Saved)return false;
    if(r.state==State::Failed && outcome<2)return false;
    if(r.state==State::RecoveryRequired && r.outcome==Outcome::Saved)return false;
    std::string_view target,source;
    return Path(r.target,target) && BroTracker::ValidBttTarget(target) && Path(r.source,source) && Source(source);
}
std::uint32_t Crc(const std::uint8_t* p) noexcept {
    const std::uint8_t zero[4]{};
    auto crc=BroTracker::BttExportCrc(0xffffffffu,p,offset::Crc);
    crc=BroTracker::BttExportCrc(crc,zero,sizeof(zero));
    return BroTracker::BttExportCrc(crc,p+offset::Crc+4,kBytes-offset::Crc-4)^0xffffffffu;
}
}
bool Encode(const Record& r,std::uint8_t* p,std::size_t size) noexcept {
    if(!p || size!=kBytes || !Valid(r))return false;
    std::memset(p,0,kBytes);std::memcpy(p,magic,4);
    Put(p+offset::Version,1,2);Put(p+offset::Size,kBytes,2);Put(p+offset::Sequence,r.sequence,8);
    p[offset::State]=std::uint8_t(r.state);p[offset::Flags]=r.flags;Put(p+offset::Outcome,std::uint16_t(r.outcome),2);
    std::memcpy(p+offset::Transaction,r.transaction.data(),16);std::memcpy(p+offset::Boot,r.boot.data(),16);
    Put(p+offset::Request,r.request,4);Put(p+offset::Revision,r.revision,8);
    Put(p+offset::Length,r.length,4);Put(p+offset::Raw,r.raw,4);Put(p+offset::Btt,r.btt,4);
    Put(p+offset::BaseLength,r.base_length,4);Put(p+offset::BaseRaw,r.base_raw,4);Put(p+offset::BaseBtt,r.base_btt,4);
    std::memcpy(p+offset::Media,r.media.data(),16);
    const auto target=std::strlen(r.target.data()),source=std::strlen(r.source.data());
    Put(p+offset::TargetLength,target,2);Put(p+offset::SourceLength,source,2);
    std::memcpy(p+offset::Target,r.target.data(),target);std::memcpy(p+offset::Source,r.source.data(),source);
    Put(p+offset::Crc,Crc(p),4);return true;
}
bool Decode(const std::uint8_t* p,std::size_t size,Record& out) noexcept {
    if(!p || size!=kBytes || std::memcmp(p,magic,4) || Get(p+offset::Version,2)!=1 ||
       Get(p+offset::Size,2)!=kBytes || Get(p+offset::Crc,4)!=Crc(p) ||
       !Zero(p+offset::HeaderReserved,offset::Target-offset::HeaderReserved) ||
       !Zero(p+offset::TailReserved,kBytes-offset::TailReserved))return false;
    const auto target=Get(p+offset::TargetLength,2),source=Get(p+offset::SourceLength,2);
    if(!target || target>=kTargetBytes || !source || source>=kSourceBytes || p[offset::Target+target] || p[offset::Source+source])return false;
    Record r;
    r.sequence=Get(p+offset::Sequence,8);r.state=State(p[offset::State]);r.flags=p[offset::Flags];r.outcome=Outcome(Get(p+offset::Outcome,2));
    std::memcpy(r.transaction.data(),p+offset::Transaction,16);std::memcpy(r.boot.data(),p+offset::Boot,16);
    r.request=std::uint32_t(Get(p+offset::Request,4));r.revision=Get(p+offset::Revision,8);
    r.length=std::uint32_t(Get(p+offset::Length,4));r.raw=std::uint32_t(Get(p+offset::Raw,4));r.btt=std::uint32_t(Get(p+offset::Btt,4));
    r.base_length=std::uint32_t(Get(p+offset::BaseLength,4));r.base_raw=std::uint32_t(Get(p+offset::BaseRaw,4));r.base_btt=std::uint32_t(Get(p+offset::BaseBtt,4));
    std::memcpy(r.media.data(),p+offset::Media,16);std::memcpy(r.target.data(),p+offset::Target,kTargetBytes);std::memcpy(r.source.data(),p+offset::Source,kSourceBytes);
    // Declared lengths must match the unique terminators; Valid also checks all
    // field padding, path syntax and namespace/filename constraints.
    if(std::memchr(r.target.data(),0,target) || std::memchr(r.source.data(),0,source) || !Valid(r))return false;
    out=r;return true;
}
}
