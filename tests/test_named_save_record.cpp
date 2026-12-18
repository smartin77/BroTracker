#include "test_framework.h"
#include "named_save_record.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <new>
#include <string>
#include <limits>
namespace {bool count_allocations=false;unsigned allocations=0;}
void* operator new(std::size_t n){if(count_allocations)++allocations;if(auto* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t n){return ::operator new(n);}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete[](void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
void operator delete[](void* p,std::size_t)noexcept{std::free(p);}
namespace {
using namespace btt::named_record;
using Bytes=std::array<std::uint8_t,512>;
Record Fixture(){
    Record r;r.sequence=0x0102030405060708ull;r.state=State::PromoteArmed;r.flags=kBasePresent;
    for(unsigned i=0;i<16;++i){r.transaction[i]=i+1;r.boot[i]=0x21+i;r.media[i]=0x41+i;}
    r.request=0x11223344;r.revision=0x1020304050607080ull;r.length=0x10203;r.raw=0x89abcdef;r.btt=0x76543210;
    r.base_length=4096;r.base_raw=0x0badf00d;r.base_btt=0xdecafbad;
    std::strcpy(r.target.data(),"Tunes/test.btt");std::strcpy(r.source.data(),"/BroTracker/.btt-load/01234567-1-00000001.btt");return r;
}
// Independently generated fixed 512-byte vector, CRC32 0x7d548210 (Python zlib).
Bytes Golden(){
    constexpr char hex[]=
    "424e53520100000208070605040302011082547d030100000102030405060708"
    "090a0b0c0d0e0f102122232425262728292a2b2c2d2e2f304433221180706050"
    "4030201003020100efcdab8910325476001000000df0ad0badfbcade41424344"
    "45464748494a4b4c4d4e4f500e002d0000000000000000000000000000000000"
    "54756e65732f746573742e627474000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "000000000000000000000000000000000000000000002f42726f547261636b65"
    "722f2e6274742d6c6f61642f30313233343536372d312d30303030303030312e"
    "6274740000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000";
    static_assert(sizeof(hex)==1025,"Golden record must contain exactly 512 bytes");
    const auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};Bytes b{};
    for(unsigned i=0;i<512;++i)b[i]=std::uint8_t(digit(hex[2*i])*16+digit(hex[2*i+1]));return b;
}
void Put(Bytes& b,unsigned at,std::uint64_t value,unsigned n){for(unsigned i=0;i<n;++i)b[at+i]=std::uint8_t(value>>(8*i));}
void Seal(Bytes& b){
    std::fill_n(b.begin()+16,4,0);std::uint32_t c=0xffffffffu;
    for(auto byte:b){c^=byte;for(unsigned bit=0;bit<8;++bit)c=(c>>1)^((c&1)?0xedb88320u:0);}
    Put(b,16,c^0xffffffffu,4);
}
void Reject(const std::uint8_t* b,std::size_t n){
    auto output=Fixture();output.sequence=42;std::array<unsigned char,sizeof(Record)> before{};std::memcpy(before.data(),&output,sizeof(output));
    CHECK(!Decode(b,n,output));CHECK(std::memcmp(before.data(),&output,sizeof(output))==0);
}
void RejectField(unsigned at,std::uint64_t v,unsigned n){auto b=Golden();Put(b,at,v,n);Seal(b);Reject(b.data(),b.size());}
void RejectObject(const Record& r){Bytes b;b.fill(0xa5);const auto before=b;CHECK(!Encode(r,b.data(),b.size()));CHECK(b==before);}
void WirePath(bool source,const char* text){
    auto b=Golden();const auto at=source?374:128,capacity=source?96:246,len_at=source?110:108;
    const auto n=std::strlen(text);CHECK(n<unsigned(capacity));std::fill_n(b.begin()+at,capacity,0);std::memcpy(b.data()+at,text,n);Put(b,len_at,n,2);Seal(b);Reject(b.data(),b.size());
}
}
TEST_CASE(NamedRecord_fixed_bytes_and_roundtrip){
    const auto input=Fixture();Bytes encoded{};CHECK(Encode(input,encoded.data(),encoded.size()));CHECK(encoded==Golden());
    Record decoded;CHECK(Decode(Golden().data(),512,decoded));CHECK_EQ(decoded.sequence,input.sequence);CHECK_EQ(decoded.revision,input.revision);
    CHECK_EQ(decoded.request,input.request);CHECK(decoded.transaction==input.transaction);CHECK(decoded.boot==input.boot);CHECK(decoded.media==input.media);
    CHECK(decoded.target==input.target);CHECK(decoded.source==input.source);Bytes reencoded{};CHECK(Encode(decoded,reencoded.data(),512));CHECK(reencoded==encoded);
    std::array<std::uint8_t,513> unaligned{};CHECK(Encode(input,unaligned.data()+1,512));
    CHECK(Decode(unaligned.data()+1,512,decoded));CHECK(std::equal(encoded.begin(),encoded.end(),unaligned.begin()+1));
}
TEST_CASE(NamedRecord_all_states_base_modes_and_numeric_path_boundaries){
    for(unsigned state=1;state<=8;++state)for(bool present:{false,true}){
        auto r=Fixture();r.state=State(state);r.outcome=r.state==State::Finished?Outcome::Saved:r.state==State::Failed?Outcome::Failed:Outcome::None;
        if(!present){r.flags=0;r.base_length=r.base_raw=r.base_btt=0;}
        Bytes b{};CHECK(Encode(r,b.data(),512));Record out;CHECK(Decode(b.data(),512,out));Bytes back{};CHECK(Encode(out,back.data(),512));CHECK(back==b);
    }
    auto r=Fixture();r.sequence=r.revision=std::numeric_limits<std::uint64_t>::max();r.request=0xffffffffu;
    r.length=r.base_length=1048576;r.raw=r.btt=r.base_raw=r.base_btt=0;
    const auto target=std::string(239,'a')+"/x.BTT";
    const std::string prefix="/bROtRACKER/.BTT-LOAD/";const auto source=prefix+std::string(95-prefix.size()-4,'x')+".BTT";
    CHECK_EQ(target.size(),245u);CHECK_EQ(source.size(),95u);r.target.fill(0);r.source.fill(0);
    std::memcpy(r.target.data(),target.data(),target.size());std::memcpy(r.source.data(),source.data(),source.size());
    Bytes b{};CHECK(Encode(r,b.data(),512));Record out;CHECK(Decode(b.data(),512,out));CHECK(out.target==r.target);CHECK(out.source==r.source);
    r.length=r.base_length=32;CHECK(Encode(r,b.data(),512));CHECK(Decode(b.data(),512,out));
    r=Fixture();r.target.fill(0);std::strcpy(r.target.data(),"x.btt");CHECK(Encode(r,b.data(),512));
    // The codec does not reserve the proposal's future metadata directory.
    r.target.fill(0);std::strcpy(r.target.data(),"BroTracker/.bulk/x.btt");CHECK(Encode(r,b.data(),512));
}
TEST_CASE(NamedRecord_all_single_bit_corruption_and_all_truncations_preserve_output){
    const auto good=Golden();for(unsigned at=0;at<512;++at)for(unsigned bit=0;bit<8;++bit){auto bad=good;bad[at]^=1u<<bit;Reject(bad.data(),512);}
    for(unsigned n=0;n<512;++n)Reject(good.data(),n);Reject(good.data(),513);Reject(nullptr,512);
}
TEST_CASE(NamedRecord_unknown_schema_identity_numeric_and_outcome_fields){
    RejectField(0,0,4);RejectField(4,0,2);RejectField(4,2,2);RejectField(6,511,2);RejectField(6,513,2);
    RejectField(20,0,1);RejectField(20,9,1);RejectField(20,255,1);
    for(unsigned flag:{2u,128u,255u})RejectField(21,flag,1);
    RejectField(22,10,2);RejectField(22,65535,2);RejectField(22,1,2);
    for(unsigned at:{8u,60u})RejectField(at,0,8);RejectField(56,0,4);
    for(unsigned at:{24u,40u,92u}){auto b=Golden();std::fill_n(b.begin()+at,16,0);Seal(b);Reject(b.data(),512);}
    for(unsigned at:{68u,80u})for(unsigned n:{0u,31u,1048577u})RejectField(at,n,4);
    for(unsigned at:{80u,84u,88u}){auto b=Golden();b[21]=0;std::fill_n(b.begin()+80,12,0);b[at]=1;Seal(b);Reject(b.data(),512);}
    auto r=Fixture();r.state=State::Finished;RejectObject(r);r.outcome=Outcome::Saved;Bytes b{};CHECK(Encode(r,b.data(),512));
    r.state=State::Failed;RejectObject(r);r.state=State::RecoveryRequired;RejectObject(r);
}
TEST_CASE(NamedRecord_lengths_terminators_and_all_reserved_padding){
    for(unsigned n:{0u,246u,65535u})RejectField(108,n,2);
    for(unsigned n:{0u,96u,65535u})RejectField(110,n,2);
    RejectField(108,13,2);RejectField(108,15,2);RejectField(110,44,2);RejectField(110,46,2);
    for(unsigned at:{128u,132u,374u,390u,142u,419u}){auto b=Golden();b[at]=b[at]?0:1;Seal(b);Reject(b.data(),512);}
    for(unsigned at=0;at<512;++at){
        const bool reserved=(at>=112&&at<128)||(at>142&&at<374)||(at>419);
        if(reserved){auto b=Golden();b[at]=1;Seal(b);Reject(b.data(),512);}
    }
    auto r=Fixture();r.target.fill('x');RejectObject(r);r=Fixture();r.source.fill('x');RejectObject(r);
    r=Fixture();r.target.back()='x';RejectObject(r);r=Fixture();r.source.back()='x';RejectObject(r);
}
TEST_CASE(NamedRecord_invalid_target_and_private_source_paths){
    for(const char* path:{"/x.btt","SD1:/x.btt","../x.btt","a//x.btt","a/./x.btt","bad?.btt","x.btt.previous","x.txt","x .btt","abcdefghijklmnopqrstuvwxyz.btt","BroTracker/.BTT-LOAD/x.btt","BroTracker/.btt-prototype/x.btt"})WirePath(false,path);
    for(const char* path:{"BroTracker/.btt-load/x.btt","/Tunes/x.btt","/BroTracker/.btt-prototype/x.btt","/BroTracker/.btt-load","/BroTracker/.btt-loadx/x.btt","/BroTracker/.btt-load/sub/x.btt","/BroTracker/.btt-load/../x.btt","/BroTracker/.btt-load/x.txt","/BroTracker/.btt-load/x.btt.previous"})WirePath(true,path);
}
TEST_CASE(NamedRecord_no_heap_allocation_and_encode_failures_preserve_buffer){
    auto input=Fixture(),out=Fixture();Bytes b{};allocations=0;count_allocations=true;
    const bool encoded=Encode(input,b.data(),512),decoded=Decode(b.data(),512,out);b[0]^=1;const bool rejected=!Decode(b.data(),512,out);
    count_allocations=false;CHECK(encoded&&decoded&&rejected);CHECK_EQ(allocations,0u);
    input.sequence=0;RejectObject(input);input=Fixture();input.flags=2;RejectObject(input);
    b.fill(0x5a);const auto before=b;CHECK(!Encode(Fixture(),b.data(),511));CHECK(!Encode(Fixture(),b.data(),513));CHECK(b==before);CHECK(!Encode(Fixture(),nullptr,512));
}
