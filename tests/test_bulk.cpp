#include "test_framework.h"
#include "bulk/bulk.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <stdexcept>
#include <vector>

static size_t allocations=0;
void* operator new(size_t n) {if(auto* p=std::malloc(n?n:1)){++allocations;return p;}throw std::bad_alloc();}
void* operator new[](size_t n){return ::operator new(n);}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete[](void* p)noexcept{std::free(p);}
void operator delete(void* p,size_t)noexcept{std::free(p);}
void operator delete[](void* p,size_t)noexcept{std::free(p);}

namespace {
using namespace BroTracker::Bulk;
void Require(bool b){CHECK(b);if(!b)throw std::runtime_error("Bulk test precondition");}
Id Token(uint8_t b){Id id;id.fill(b);return id;}
void Put(std::vector<uint8_t>& p,unsigned at,uint32_t v,unsigned n=4){for(unsigned i=0;i<n;++i)p.at(at+i)=uint8_t(v>>(i*8));}
uint32_t FullCrc(const std::vector<uint8_t>& b){return Crc(0xffffffffu,b.data(),unsigned(b.size()))^0xffffffffu;}
struct Frame {Header h;std::vector<uint8_t> body;};
std::vector<Frame> Frames(const uint8_t* bytes,unsigned n) {
    Decoder decoder;std::array<uint8_t,576> raw{};std::vector<Frame> result;
    for(unsigned i=0;i<n;++i) {
        const auto event=decoder.Feed(bytes[i],raw.data());
        Require(event!=Decoder::Event::Invalid);
        if(event==Decoder::Event::Frame){const auto h=ReadHeader(raw.data());result.push_back({h,{raw.begin()+48,raw.begin()+48+h.length}});}
    }
    return result;
}
std::vector<uint8_t> Wire(Header h,Bytes body={}) {
    std::array<uint8_t,576> encoded{};const auto n=Encode(h,Payload::Span(body),encoded.data(),encoded.size());
    Require(n>0);return {encoded.begin(),encoded.begin()+n};
}
// Independent fixture encoder for deliberately malformed decoded records.
std::vector<uint8_t> Cobs(const std::vector<uint8_t>& raw) {
    std::vector<uint8_t> result(1);unsigned index=0;uint8_t code=1;
    for(auto b:raw) {
        if(!b){result[index]=code;index=unsigned(result.size());result.push_back(0);code=1;}
        else {result.push_back(b);if(++code==255){result[index]=code;index=unsigned(result.size());result.push_back(0);code=1;}}
    }
    result[index]=code;result.push_back(0);return result;
}
std::vector<uint8_t> Malformed(const std::vector<uint8_t>& wire,unsigned offset,uint8_t value,bool recrc=true) {
    Decoder d;std::array<uint8_t,576> raw{};Header h;
    for(auto b:wire)if(d.Feed(b,raw.data())==Decoder::Event::Frame)h=ReadHeader(raw.data());
    std::vector<uint8_t> bytes(raw.begin(),raw.begin()+52+h.length);bytes.at(offset)=value;
    if(recrc)Put(bytes,unsigned(bytes.size()-4),Crc(0xffffffffu,bytes.data(),unsigned(bytes.size()-4))^0xffffffffu);
    return Cobs(bytes);
}
struct Pipe {
    std::array<uint8_t,65536> data{},log{};
    unsigned head=0,size=0,logged=0;
    void Push(const uint8_t* p,unsigned n) {
        Require(n<=data.size()-size && n<=log.size()-logged);
        for(unsigned i=0;i<n;++i)data[(head+size+i)%data.size()]=p[i];
        std::copy_n(p,n,log.data()+logged);size+=n;logged+=n;
    }
    unsigned Pop(uint8_t* p,unsigned n) {
        n=std::min(n,size);for(unsigned i=0;i<n;++i)p[i]=data[(head+i)%data.size()];
        head=(head+n)%data.size();size-=n;return n;
    }
    void Inject(const std::vector<uint8_t>& b){Push(b.data(),unsigned(b.size()));}
    void Clear(){head=size=0;}
};
struct Port:Transport {
    Pipe& incoming;Pipe& outgoing;
    unsigned read_max=65536,write_max=65536,zero_every=0,calls=0;
    bool read_stall=false,write_stall=false,dead=false;
    Port(Pipe& i,Pipe& o):incoming(i),outgoing(o){}
    int Read(uint8_t* p,unsigned n)override {
        if(dead)return -1;if(read_stall)return 0;return int(incoming.Pop(p,std::min(n,read_max)));
    }
    int Write(const uint8_t* p,unsigned n)override {
        if(dead)return -1;if(write_stall || !write_max || (zero_every && ++calls%zero_every==0))return 0;
        n=std::min(n,write_max);outgoing.Push(p,n);return int(n);
    }
};
struct Time:Clock {uint32_t us=0,step=0;uint32_t Micros()override{const auto result=us;us+=step;return result;}};
struct Fake:Endpoint {
    std::vector<uint8_t> source,sink;
    std::array<uint8_t,245> path{};
    Descriptor info{};
    unsigned source_max=512,sink_max=512,opens=0,accepts=0,written=0,reads=0,writes=0;
    unsigned stops=0,cancels=0,texts=0,starts=0,finishes=0,abandoned=0,commits=0,verifies=0;
    uint32_t source_crc=0;
    bool sink_stall=false,source_stall=false,verify_stall=false,commit_stall=false,cancel_stall=false;
    bool fail_open=false,fail_verify=false,fail_commit=false,fail_sink=false,fail_source=false;
    std::array<uint8_t,640> last_text{};unsigned last_size=0;
    Fake(){source.reserve(16384);sink.reserve(16384);}
    void Data(unsigned n) {
        source.resize(n);for(unsigned i=0;i<n;++i)source[i]=uint8_t(i*73+(i%17));source_crc=FullCrc(source);
    }
    void Save(const Descriptor& d) {
        info=d;if(d.path.size)std::copy_n(d.path.data,d.path.size,path.begin());info.path.data=path.data();
    }
    bool Open(const Descriptor& d,bool sender)override {
        ++opens;if(fail_open)return false;Save(d);written=0;
        if(sender){info.total=uint32_t(source.size());info.raw_crc=source_crc;}
        else sink.assign(d.total,0);
        return true;
    }
    Descriptor Describe()const override{return info;}
    bool Accepted(const Descriptor& d)override{++accepts;Save(d);if(sink.size()!=d.total)sink.assign(d.total,0);return true;}
    int Source(uint32_t at,uint8_t* p,unsigned n)override {
        ++reads;if(fail_source)return -1;if(source_stall)return 0;
        n=std::min<unsigned>({n,source_max,unsigned(source.size())-at});std::copy_n(source.data()+at,n,p);return int(n);
    }
    int Sink(uint32_t at,const uint8_t* p,unsigned n)override {
        ++writes;if(fail_sink)return -1;if(sink_stall)return 0;
        Require(at==written && n<=sink.size()-at);n=std::min(n,sink_max);
        std::copy_n(p,n,sink.data()+at);written+=n;return int(n);
    }
    Outcome Verify(uint32_t total,uint32_t crc)override {
        ++verifies;if(verify_stall)return Outcome::Pending;
        return !fail_verify && total==written && FullCrc(sink)==crc?Outcome::Ok:Outcome::Failed;
    }
    Outcome Commit()override{++commits;return commit_stall?Outcome::Pending:fail_commit?Outcome::Failed:Outcome::Ok;}
    Outcome Cancel()override{++cancels;return cancel_stall?Outcome::Pending:Outcome::Ok;}
    void Stop()override{++stops;}
    void Text(Bytes b)override {
        ++texts;last_size=b.size;std::copy_n(b.data,b.size,last_text.begin());
        if(b.size==13 && !std::memcmp(b.data,"BTTEST1 START",13))++starts;
    }
    void Finished(Outcome)override{++finishes;}
    void Abandoned()override{++abandoned;}
    unsigned Steps()const{return opens+accepts+reads+writes+verifies+commits+cancels;}
};
Descriptor Description(const Fake& source,bool download=false,unsigned object=1) {
    static constexpr uint8_t path[]="Tunes/bulk.btt";Descriptor d;d.object=uint16_t(object);d.revision=77;
    d.path=object==1?Bytes{path,sizeof(path)-1}:Bytes{};
    if(!download){d.total=uint32_t(source.source.size());d.raw_crc=source.source_crc;}return d;
}
struct Pair {
    Buffers hb,db;TextStorage ht,dt;Pump host{Role::Host,hb,ht},device{Role::Device,db,dt};
    Pipe hd,dh;Port hp{dh,hd},dp{hd,dh};Fake hs,ds;Time time;uint32_t now=1;
    void Step(unsigned n=1) {for(unsigned i=0;i<n;++i){
        const auto host_before=hs.Steps();host.Tick(hp,hs,time,now);CHECK(hs.Steps()-host_before<=1);
        const auto device_before=ds.Steps();device.Tick(dp,ds,time,now);CHECK(ds.Steps()-device_before<=1);++now;
    }}
    template<class P> void Until(P predicate,unsigned limit=30000) {
        for(unsigned i=0;i<limit && !predicate();++i)Step();
        if(!predicate())std::cerr<<"wait failed: mode "<<unsigned(host.LinkMode())<<'/'<<unsigned(device.LinkMode())
            <<" phase "<<unsigned(host.OperationPhase())<<'/'<<unsigned(device.OperationPhase())
            <<" sent "<<host.Sent()<<'/'<<device.Sent()<<" accepted "<<host.Accepted()<<'/'<<device.Accepted()
            <<" staged "<<host.Staged()<<'/'<<device.Staged()<<" grant "<<host.PeerGrant()<<'/'<<device.PeerGrant()<<'\n';
        if(!predicate())for(const auto& f:Frames(dh.log.data(),dh.logged)) {
            std::cerr<<"reply kind="<<unsigned(f.h.kind)<<" value="<<f.h.value<<" len="<<f.body.size()<<" data=";
            for(auto b:f.body)std::cerr<<unsigned(b)<<',';std::cerr<<'\n';
        }
        Require(predicate());
    }
    void Link(uint8_t nonce=1) {
        Require(host.BeginEntry(Token(nonce),now));Require(device.Enter(Token(nonce),Token(9),now,true,true));
        Require(host.Ready(Token(nonce),Token(9),now,true));
        Until([&]{return host.LinkMode()==Mode::Framed && device.LinkMode()==Mode::Framed;});
    }
    void Start(Direction d,unsigned size=4097,unsigned object=1) {
        hs.Data(size);ds.Data(size);const auto desc=Description(hs,d==Direction::Download,object);
        const bool host_stalled=hs.source_stall,device_stalled=ds.source_stall;
        hs.source_stall=ds.source_stall=true;
        Require(host.Open(Token(2),d,desc,hs,now));
        Until([&]{return device.Active() && host.OperationPhase()!=Phase::Opening;});
        hs.source_stall=host_stalled;ds.source_stall=device_stalled;
    }
    Header H(Kind kind,uint32_t offset=0,uint16_t flags=1,Id id=Token(2)) {
        Header h;h.kind=kind;h.link=Token(1);h.operation=id;h.flags=flags;h.offset=offset;return h;
    }
    void DeviceOnly(unsigned n=1) {for(unsigned i=0;i<n;++i){
        const auto before=ds.Steps();device.Tick(dp,ds,time,now);CHECK(ds.Steps()-before<=1);++now;
    }}
    void DrainDevice(){for(unsigned i=0;i<100 && (hd.size || device.PendingBytes());++i)DeviceOnly();}
};

TEST_CASE(codec_empty_max_payload_split_points_and_crc_vector) {
    const uint8_t known[]="123456789";CHECK_EQ(Crc(0xffffffffu,known,9)^0xffffffffu,0xcbf43926u);
    for(unsigned n:{0u,1u,253u,254u,255u,511u,512u}) {
        std::vector<uint8_t> body(n);for(unsigned i=0;i<n;++i)body[i]=uint8_t(i%31==0?'\n':i%7==0?0:i);
        Header h;h.kind=Kind::Text;h.link=Token(7);const auto bytes=Wire(h,{body.data(),uint16_t(n)});
        CHECK(bytes.size()<=568);
        for(unsigned split=0;split<=bytes.size();++split) {
            Decoder decoder;std::array<uint8_t,576> raw{};unsigned frames=0;
            const auto feed=[&](unsigned a,unsigned b) {
                for(unsigned i=a;i<b;++i)if(decoder.Feed(bytes[i],raw.data())==Decoder::Event::Frame)++frames;
            };
            feed(0,split);CHECK_EQ(frames,split==bytes.size()?1u:0u);feed(split,unsigned(bytes.size()));
            CHECK_EQ(frames,1u);CHECK_EQ(ReadHeader(raw.data()).length,n);
            CHECK(std::equal(body.begin(),body.end(),raw.begin()+48));
        }
    }
    for(uint8_t value:{uint8_t(0),uint8_t(0xab)}) {
        std::vector<uint8_t> body(512,value);Header h;h.link=Token(1);
        const auto wire=Wire(h,{body.data(),512});const auto frames=Frames(wire.data(),unsigned(wire.size()));
        Require(frames.size()==1);CHECK_EQ(frames[0].body,body);
    }
}
TEST_CASE(codec_rejects_headers_crc_truncation_and_unbounded_encoded_runs) {
    Header h;h.link=Token(1);const uint8_t b[]={0,'\n',99};const auto valid=Wire(h,{b,3});
    for(const auto& wire:{Malformed(valid,0,2),Malformed(valid,1,99),Malformed(valid,2,2),
         Malformed(valid,44,255),Malformed(valid,46,1),Malformed(valid,48,4,false)}) {
        Decoder decoder;std::array<uint8_t,576> raw{};unsigned invalid=0,frames=0;
        for(auto c:wire){const auto r=decoder.Feed(c,raw.data());invalid+=r==Decoder::Event::Invalid;frames+=r==Decoder::Event::Frame;}
        CHECK_EQ(invalid,1u);CHECK_EQ(frames,0u);
    }
    for(unsigned cut=1;cut+1<valid.size();++cut) {
        Decoder decoder;std::array<uint8_t,576> raw{};unsigned frames=0;
        for(unsigned i=0;i<cut;++i)decoder.Feed(valid[i],raw.data());
        CHECK_EQ(decoder.Feed(0,raw.data()),Decoder::Event::Invalid);
        for(auto c:valid)frames+=decoder.Feed(c,raw.data())==Decoder::Event::Frame;
        CHECK_EQ(frames,1u);
    }
    Decoder decoder;std::array<uint8_t,576> raw{};
    for(unsigned i=0;i<100000;++i)decoder.Feed(255,raw.data());
    CHECK_EQ(decoder.Feed(0,raw.data()),Decoder::Event::Invalid);
    CHECK_EQ(decoder.Feed(0,raw.data()),Decoder::Event::Empty);
}
TEST_CASE(both_directions_partial_io_simulated_verify_and_explicit_commit) {
    for(auto direction:{Direction::Upload,Direction::Download})for(unsigned size:{1u,511u,512u,2048u,4097u})for(unsigned object:{1u,2u}) {
        std::cout<<"case direction="<<unsigned(direction)<<" bytes="<<size<<" object="<<object<<std::endl;
        auto p=std::make_unique<Pair>();p->hp.write_max=37;p->dp.write_max=29;
        p->hp.zero_every=3;p->dp.zero_every=4;p->hs.source_max=91;p->ds.source_max=73;p->hs.sink_max=83;p->ds.sink_max=97;
        p->Link();p->Start(direction,size,object);
        if(direction==Direction::Upload) {
            p->Until([&]{return p->host.OperationPhase()==Phase::Verified;});
            CHECK_EQ(p->ds.sink,p->hs.source);CHECK_EQ(p->ds.commits,0u);
            Require(p->host.Commit());p->Until([&]{return !p->host.Active() && !p->device.Active();});
            CHECK_EQ(p->ds.commits,1u);
        } else {
            p->Until([&]{return !p->host.Active() && !p->device.Active();});
            CHECK_EQ(p->hs.sink,p->ds.source);CHECK_EQ(p->hs.commits+p->ds.commits,0u);
        }
        CHECK_EQ(p->host.LinkMode(),Mode::Framed);CHECK_EQ(p->device.LinkMode(),Mode::Framed);
    }
}
TEST_CASE(four_frame_window_stalls_no_per_frame_ack_and_stale_credit) {
    auto p=std::make_unique<Pair>();p->Link();p->ds.sink_stall=true;p->Start(Direction::Upload,4096);
    p->hp.read_stall=true; // Sender gets no per-frame ACK after initial ACCEPT.
    for(unsigned i=0;i<30;++i)p->Step();
    CHECK_EQ(p->host.Sent(),2048u);CHECK_EQ(p->device.Accepted(),2048u);
    CHECK_EQ(p->device.Occupied(),4u);CHECK_EQ(p->device.Staged(),0u);CHECK_EQ(p->device.Grant(),2048u);
    const auto frames=Frames(p->hd.log.data(),p->hd.logged);
    CHECK_EQ(std::count_if(frames.begin(),frames.end(),[](const auto& f){return f.h.kind==Kind::Data;}),4);
    p->hp.read_stall=false;p->ds.sink_stall=false;p->Step(4);
    const auto grant=p->host.PeerGrant(),progress=p->host.ProgressAt();
    p->hs.source_stall=true;p->hp.write_stall=true;
    p->dh.Clear();uint8_t stage[4]{};auto window=p->H(Kind::Window);window.value=2048;
    p->dh.Inject(Wire(window,{stage,4}));p->host.Tick(p->hp,p->hs,p->time,p->now);
    CHECK(p->host.PeerGrant()>=grant);CHECK_EQ(p->host.ProgressAt(),progress);
    p->hs.source_stall=false;p->hp.write_stall=false;
    p->Until([&]{return p->host.OperationPhase()==Phase::Verified;});CHECK_EQ(p->ds.sink,p->hs.source);
}
TEST_CASE(priority_with_partial_text_full_slots_zero_credit_and_four_turn_bound) {
    { // Positive control: the command observer really would detect START.
        auto p=std::make_unique<Pair>();p->Link();
        const uint8_t start[]="BTTEST1 START\n",stop[]="BTTEST1 STOP\n";
        const auto text=p->H(Kind::Text,0,0,{});
        p->hd.Inject(Wire(text,{start,sizeof(start)-1}));p->DeviceOnly();CHECK_EQ(p->ds.starts,1u);
        p->hd.Inject(Wire(text,{stop,sizeof(stop)-1}));p->DeviceOnly();CHECK_EQ(p->ds.stops,0u);CHECK_EQ(p->ds.texts,1u);
    }
    for(bool cancel:{false,true})for(bool late_suffix:{false,true}) {
        auto p=std::make_unique<Pair>();p->Link();p->ds.sink_stall=true;p->ds.cancel_stall=true;
        p->Start(Direction::Upload,4096);p->hp.write_stall=true;p->hd.Clear();
        auto text=p->H(Kind::Text,0,0,{});const uint8_t prefix[]="BTTEST1 STA";
        p->hd.Inject(Wire(text,{prefix,sizeof(prefix)-1}));p->DeviceOnly();
        std::array<uint8_t,512> data{};
        for(unsigned i=0;i<4;++i)p->hd.Inject(Wire(p->H(Kind::Data,i*512),{data.data(),512}));
        const auto priority=Wire(cancel?p->H(Kind::Cancel):p->H(Kind::Stop,0,0,{}));
        // Fragment at every byte of the priority frame while withholding RT\n.
        p->hd.Push(priority.data(),unsigned(priority.size()-1));p->DeviceOnly(2);
        CHECK_EQ(p->ds.stops+p->ds.cancels,0u);
        p->hd.Push(priority.data()+priority.size()-1,1);
        unsigned turns=0;while(p->ds.stops+p->ds.cancels==0 && turns<4){p->DeviceOnly();++turns;}
        CHECK(turns<=4);CHECK(p->ds.stops+p->ds.cancels>0);CHECK_EQ(p->ds.starts,0u);CHECK_EQ(p->device.Occupied(),4u);
        const uint8_t suffix[]="RT\n",lf[]="\n",fresh[]="BTTEST1 STATUS\n";
        p->hd.Inject(Wire(text,late_suffix?Bytes{suffix,3}:Bytes{lf,1}));p->hd.Inject(Wire(text,{fresh,sizeof(fresh)-1}));
        p->DeviceOnly(3);CHECK_EQ(p->ds.starts,0u);CHECK_EQ(p->ds.texts,1u);
        CHECK_EQ(p->ds.last_size,14u);CHECK(!std::memcmp(p->ds.last_text.data(),"BTTEST1 STATUS",14));
    }
    // Full 4-frame prefix plus STOP already queued: <=4 turns, RX+TX total 1024
    // wire bytes/turn, fake clock constant, no SD progress, unlimited nonblocking read.
    auto p=std::make_unique<Pair>();p->Link();p->ds.sink_stall=true;p->Start(Direction::Upload,4096);
    p->hp.write_stall=true;p->hd.Clear();std::array<uint8_t,512> data{};
    for(unsigned i=0;i<4;++i)p->hd.Inject(Wire(p->H(Kind::Data,i*512),{data.data(),512}));
    p->hd.Inject(Wire(p->H(Kind::Stop,0,0,{})));unsigned turns=0;
    while(!p->ds.stops && turns<4){p->DeviceOnly();++turns;}
    CHECK(p->ds.stops==1 && turns<=4);
    std::cout<<"STOP fake bound: "<<turns<<" turns, 1024 total wire bytes/turn, constant clock\n";
    for(bool cancel:{false,true})for(unsigned split=0;;++split) {
        auto q=std::make_unique<Pair>();q->Link();q->ds.sink_stall=true;q->ds.cancel_stall=true;
        q->Start(Direction::Upload,4096);q->hp.write_stall=true;q->hd.Clear();
        const auto priority=Wire(cancel?q->H(Kind::Cancel):q->H(Kind::Stop,0,0,{}));
        if(split>priority.size())break;
        const uint8_t prefix[]="BTTEST1 STA";const auto text=q->H(Kind::Text,0,0,{});
        q->hd.Inject(Wire(text,{prefix,sizeof(prefix)-1}));
        for(unsigned i=0;i<4;++i)q->hd.Inject(Wire(q->H(Kind::Data,i*512),{data.data(),512}));
        q->DeviceOnly(3);CHECK_EQ(q->device.Occupied(),4u);
        q->hd.Push(priority.data(),split);q->DeviceOnly();
        if(split<priority.size())CHECK_EQ(q->ds.stops+q->ds.cancels,0u);
        q->hd.Push(priority.data()+split,unsigned(priority.size()-split));q->DeviceOnly();
        CHECK(q->ds.stops+q->ds.cancels>0);CHECK_EQ(q->ds.starts,0u);
    }
}
TEST_CASE(competing_and_repeated_open_busy_preserves_active_resources_and_deadline) {
    for(auto active:{Direction::Upload,Direction::Download})for(auto competing:{Direction::Upload,Direction::Download})for(bool same_id:{false,true}) {
        auto p=std::make_unique<Pair>();p->Link();p->ds.sink_stall=true;p->ds.source_stall=true;p->Start(active,4096);
        p->hp.write_stall=true;p->hd.Clear();p->DrainDevice();
        const auto id=p->device.Operation();const auto phase=p->device.OperationPhase();
        const auto progress=p->device.ProgressAt(),accepted=p->device.Accepted(),staged=p->device.Staged(),grant=p->device.Grant();
        const auto slots=p->db.slots;const auto opens=p->ds.opens;
        auto request=p->H(Kind::Open,0,uint16_t(competing),Token(same_id?2:5));
        const auto desc=Description(p->hs,competing==Direction::Download);std::array<uint8_t,576> wire{};
        const auto n=Encode(request,DescribePayload(desc),wire.data(),wire.size());Require(n>0);
        p->hd.Push(wire.data(),n);p->DeviceOnly(2);
        CHECK_EQ(p->device.Operation(),id);CHECK_EQ(p->device.OperationPhase(),phase);CHECK_EQ(p->ds.opens,opens);
        CHECK_EQ(p->device.ProgressAt(),progress);CHECK_EQ(p->device.Accepted(),accepted);CHECK_EQ(p->device.Staged(),staged);
        CHECK_EQ(p->device.Grant(),grant);CHECK_EQ(p->db.slots,slots);
        const auto replies=Frames(p->dh.log.data(),p->dh.logged);
        CHECK(std::any_of(replies.begin(),replies.end(),[&](const auto& f){return f.h.kind==Kind::Status && f.h.value==9 && f.h.operation==request.operation && f.h.flags==request.flags;}));
    }
}
TEST_CASE(corrupt_id_nonce_offset_phase_and_length_never_deliver_payload) {
    for(unsigned failure=0;failure<11;++failure) {
        auto p=std::make_unique<Pair>();p->Link();p->Start(Direction::Upload,4096);p->hp.write_stall=true;p->hd.Clear();
        const auto accepted=p->device.Accepted(),written=p->ds.written;std::array<uint8_t,512> data{};
        auto h=p->H(Kind::Data);
        if(failure==0)h.link=Token(8);if(failure==1)h.operation=Token(8);if(failure==2)h.offset=512;
        if(failure==3)h.flags=0;if(failure==4)h.value=1;if(failure==5)h.kind=Kind::End;
        auto wire=Wire(h,{data.data(),uint16_t(failure==6?511:512)});
        if(failure==7)wire=Malformed(wire,48,42,false);if(failure==8)wire=Malformed(wire,46,1);
        if(failure==9){wire.resize(80);wire.push_back(0);}
        if(failure==10){wire.assign(1100,255);wire.push_back(0);}
        p->hd.Inject(wire);p->DeviceOnly(3);CHECK_EQ(p->device.Accepted(),accepted);CHECK_EQ(p->ds.written,written);
        p->hd.Inject(Wire(p->H(Kind::Stop,0,0,{})));p->DeviceOnly();CHECK_EQ(p->ds.stops,1u);
    }
}
TEST_CASE(open_bounds_early_phases_and_untrusted_credit_are_checked_before_callbacks) {
    for(unsigned bad=0;bad<6;++bad) {
        auto p=std::make_unique<Pair>();p->Link();p->hs.Data(1024);auto d=Description(p->hs);
        if(bad==0)d.total=0;if(bad==1)d.total=1048577;if(bad==2)d.base_present=2;
        if(bad==3)d.object=3;if(bad==4)d.object=2; // BTT path forbidden on session.
        auto h=p->H(Kind::Open);std::array<uint8_t,576> encoded{};
        const auto n=Encode(h,DescribePayload(d),encoded.data(),576);Require(n>0);
        std::vector<uint8_t> wire(encoded.begin(),encoded.begin()+n);
        if(bad==5)wire=Malformed(wire,48+38,1); // Descriptor reserved field, CRC repaired.
        p->hd.Inject(wire);p->DeviceOnly(2);CHECK_EQ(p->ds.opens,0u);CHECK(!p->device.Active());
    }
    auto p=std::make_unique<Pair>();p->Link();p->ds.sink_stall=true;p->Start(Direction::Upload,4096);
    p->hp.write_stall=true;p->hd.Clear();p->hd.Inject(Wire(p->H(Kind::Commit)));p->DeviceOnly();
    CHECK_EQ(p->ds.commits,0u);CHECK_EQ(p->device.OperationPhase(),Phase::Receiving);
    // Cannot grant more than window or acknowledge bytes not transmitted.
    p->dh.Clear();uint8_t stage[4]{};auto window=p->H(Kind::Window);window.value=4096;
    p->dh.Inject(Wire(window,{stage,4}));p->host.Tick(p->hp,p->hs,p->time,p->now);
    CHECK_EQ(p->host.PeerGrant(),2048u);CHECK_EQ(p->host.OperationPhase(),Phase::Retained);
    auto q=std::make_unique<Pair>();q->Link();q->hs.Data(1024);auto desc=Description(q->hs);
    Require(q->host.Open(Token(2),Direction::Upload,desc,q->hs,q->now));++desc.revision;
    std::array<uint8_t,576> accept{};auto h=q->H(Kind::Accept);h.value=1024;
    const auto n=Encode(h,DescribePayload(desc),accept.data(),576);q->dh.Push(accept.data(),n);
    q->host.Tick(q->hp,q->hs,q->time,q->now);CHECK_EQ(q->hs.accepts,0u);CHECK_EQ(q->host.OperationPhase(),Phase::Retained);
}
TEST_CASE(control_reply_backpressure_retains_competing_open_without_rebinding) {
    auto p=std::make_unique<Pair>();p->Link();p->ds.sink_stall=true;p->Start(Direction::Upload,4096);
    p->hp.write_stall=true;p->dp.write_stall=true;p->hd.Clear();p->hs.Data(4096);
    const auto desc=Description(p->hs);const auto progress=p->device.ProgressAt();
    for(uint8_t id:{4,5,6,7}) {
        std::array<uint8_t,576> encoded{};const auto h=p->H(Kind::Open,0,1,Token(id));
        const auto n=Encode(h,DescribePayload(desc),encoded.data(),576);p->hd.Push(encoded.data(),n);
    }
    p->DeviceOnly(5);CHECK_EQ(p->device.Operation(),Token(2));CHECK_EQ(p->device.ProgressAt(),progress);CHECK_EQ(p->ds.opens,1u);
    p->dp.write_stall=false;p->DrainDevice();p->DeviceOnly(10);
    const auto frames=Frames(p->dh.log.data(),p->dh.logged);
    for(uint8_t id:{4,5,6,7})CHECK(std::any_of(frames.begin(),frames.end(),[&](const auto& f){return f.h.kind==Kind::Status && f.h.value==9 && f.h.operation==Token(id);}));
    CHECK_EQ(p->device.Operation(),Token(2));CHECK_EQ(p->ds.opens,1u);
}
TEST_CASE(simulated_failure_cancel_and_keepalive_never_commit_or_extend_progress_deadline) {
    for(bool fail_commit:{false,true}) {
        auto p=std::make_unique<Pair>();p->Link();p->ds.fail_verify=!fail_commit;p->ds.fail_commit=fail_commit;p->Start(Direction::Upload,2048);
        if(fail_commit) {p->Until([&]{return p->host.OperationPhase()==Phase::Verified;});Require(p->host.Commit());}
        p->Until([&]{return p->device.OperationPhase()==Phase::Retained;});
        CHECK_EQ(p->ds.finishes,0u);p->hd.Inject(Wire(p->H(Kind::Stop,0,0,{})));p->DeviceOnly();CHECK_EQ(p->ds.stops,1u);
        if(!fail_commit)CHECK_EQ(p->ds.commits,0u);
    }
    auto p=std::make_unique<Pair>();p->now=UINT32_MAX-100;p->Link();p->ds.verify_stall=true;p->Start(Direction::Upload,512);
    p->Until([&]{return p->device.OperationPhase()==Phase::Verifying;});
    const auto progress=p->device.ProgressAt();p->hp.write_stall=true;p->hd.Clear();
    for(unsigned i=0;i<60;++i) {
        p->now=progress+1000*(i+1);auto keepalive=p->H(Kind::Keepalive);keepalive.value=2;
        p->hd.Inject(Wire(keepalive));p->DeviceOnly();
    }
    CHECK_EQ(p->device.ProgressAt(),progress);CHECK_EQ(p->device.OperationPhase(),Phase::Retained);
    // Cancellation is explicit, can stall, and never simulates a commit.
    auto q=std::make_unique<Pair>();q->Link();q->ds.sink_stall=true;q->Start(Direction::Upload,4096);
    q->Until([&]{return q->device.Occupied()==4;});Require(q->host.Cancel());
    q->Until([&]{return !q->host.Active() && !q->device.Active();});CHECK_EQ(q->ds.commits,0u);CHECK(q->ds.cancels>0);
    CHECK(!q->host.Commit());
}
TEST_CASE(partial_frozen_frame_and_priority_at_boundary) {
    auto p=std::make_unique<Pair>();p->Link();p->hp.write_max=1;p->ds.sink_stall=true;p->Start(Direction::Upload,4096);
    p->Until([&]{return p->host.PendingBytes()>200;});const auto pending=p->host.PendingBytes();
    std::array<uint8_t,576> frozen=p->hb.tx;Require(p->host.Stop());
    p->hp.write_stall=true;p->Step(4);CHECK_EQ(p->host.PendingBytes(),pending);CHECK_EQ(p->hb.tx,frozen);
    p->hp.write_stall=false;p->Until([&]{return p->ds.stops==1;});
    const auto frames=Frames(p->hd.log.data(),p->hd.logged);
    const auto stop=std::find_if(frames.begin(),frames.end(),[](const auto& f){return f.h.kind==Kind::Stop;});
    Require(stop!=frames.end());CHECK(stop!=frames.begin());CHECK_EQ((stop-1)->h.kind,Kind::Data);
    // A competing OPEN cannot overwrite an already encoded download suffix.
    auto q=std::make_unique<Pair>();q->Link();q->Start(Direction::Download,4096);q->hp.write_stall=true;q->dp.write_max=1;
    q->DeviceOnly();Require(q->device.PendingBytes()>200);q->dp.write_stall=true;
    const auto tx=q->db.tx;const auto slots=q->db.slots;const auto progress=q->device.ProgressAt();
    std::array<uint8_t,576> request{};auto h=q->H(Kind::Open,0,1,Token(5));const auto desc=Description(q->hs);
    const auto n=Encode(h,DescribePayload(desc),request.data(),576);q->hd.Push(request.data(),n);q->DeviceOnly();
    CHECK_EQ(q->db.tx,tx);CHECK_EQ(q->db.slots,slots);CHECK_EQ(q->device.ProgressAt(),progress);CHECK_EQ(q->ds.opens,1u);
}
TEST_CASE(explicit_entry_facts_and_adapter_io_failures) {
    auto p=std::make_unique<Pair>();
    CHECK(!p->device.Enter(Token(1),Token(9),p->now,false,true));
    CHECK(!p->device.Enter(Token(1),{},p->now,true,true));
    CHECK_EQ(p->device.LinkMode(),Mode::Legacy);
    Require(p->host.BeginEntry(Token(1),p->now));
    CHECK(!p->host.Ready(Token(3),Token(9),p->now,true));
    CHECK(!p->host.Ready(Token(1),{},p->now,true));
    CHECK(!p->host.Ready(Token(1),Token(9),p->now,false));
    CHECK_EQ(p->host.LinkMode(),Mode::AwaitReady);
    for(bool source:{false,true}) {
        auto q=std::make_unique<Pair>();q->Link();q->Start(Direction::Upload,2048);
        q->hs.fail_source=source;q->ds.fail_sink=!source;
        q->Until([&]{return q->host.OperationPhase()==Phase::Retained || q->device.OperationPhase()==Phase::Retained;});
        CHECK_EQ(q->ds.commits,0u);CHECK_EQ(q->ds.finishes,0u);
        q->hd.Inject(Wire(q->H(Kind::Stop,0,0,{})));q->DeviceOnly();CHECK_EQ(q->ds.stops,1u);
    }
}
TEST_CASE(explicit_modes_disconnect_delimiter_recovery_and_timeout_rollover) {
    auto p=std::make_unique<Pair>();p->Link();p->Start(Direction::Upload,4096);
    p->hp.dead=true;p->host.Tick(p->hp,p->hs,p->time,p->now);CHECK_EQ(p->host.LinkMode(),Mode::Lost);CHECK_EQ(p->hs.abandoned,1u);
    CHECK_EQ(p->host.Operation(),Id{});CHECK_EQ(p->host.Grant(),0u);CHECK_EQ(p->host.PeerGrant(),0u);
    CHECK(!p->host.Reset(false,p->hs));CHECK_EQ(p->host.LinkMode(),Mode::Lost);
    Require(p->host.Reset(true,p->hs));Require(p->device.Reset(true,p->ds));
    CHECK(!p->host.BeginEntry(Token(1),p->now));p->hp.dead=false;p->hd.Clear();p->dh.Clear();p->Link(3);
    CHECK(!p->host.Active());CHECK_EQ(p->ds.opens,1u);
    // Apparent legacy text never changes framed mode; explicit delimiter recovers.
    const uint8_t text[]="BTTEST1 HELLO\n";p->hd.Push(text,sizeof(text)-1);const uint8_t zero=0;p->hd.Push(&zero,1);
    auto stop=p->H(Kind::Stop,0,0,{});stop.link=Token(3);p->hd.Inject(Wire(stop));p->DeviceOnly(2);
    CHECK_EQ(p->device.LinkMode(),Mode::Framed);CHECK_EQ(p->ds.stops,1u);
    auto q=std::make_unique<Pair>();q->now=UINT32_MAX-1000;q->Link();q->ds.sink_stall=true;q->Start(Direction::Upload,4096);
    q->hp.write_stall=true;q->hd.Clear();q->now+=15001;q->DeviceOnly();CHECK_EQ(q->device.OperationPhase(),Phase::Retained);
    q->hd.Inject(Wire(q->H(Kind::Stop,0,0,{})));q->DeviceOnly();CHECK_EQ(q->ds.stops,1u);
    auto entry=std::make_unique<Pair>();entry->now=UINT32_MAX-10;Require(entry->host.BeginEntry(Token(7),entry->now));
    entry->now+=2000;entry->host.Tick(entry->hp,entry->hs,entry->time,entry->now);CHECK_EQ(entry->host.LinkMode(),Mode::Lost);
}
TEST_CASE(no_heap_during_pump_budget_and_storage_inventory) {
    auto p=std::make_unique<Pair>();p->Link();p->Start(Direction::Upload,4097);
    const auto before=allocations;
    for(unsigned i=0;i<100;++i)p->Step();CHECK_EQ(allocations,before);
    CHECK_EQ(p->host.OperationPhase(),Phase::Verified);
    p->hd.Clear();std::vector<uint8_t> noise(2048,255);p->hd.Inject(noise);
    const auto bytes=p->hd.size;p->time.step=1;p->device.Tick(p->dp,p->ds,p->time,p->now,{1024,100});
    CHECK(bytes-p->hd.size<100); // Fake clock check before each byte/callback.
    p->hd.Clear();p->hd.Inject(noise);p->time.step=0;const auto pending=p->hd.size;
    p->device.Tick(p->dp,p->ds,p->time,p->now,{100000,100000});
    CHECK_EQ(pending-p->hd.size,1024u); // Oversized caller overrides cannot remove the hard quantum.
    std::cout<<"Host ABI inventory: Buffers="<<sizeof(Buffers)<<" align="<<alignof(Buffers)
        <<" Pump="<<sizeof(Pump)<<" (controls=256, other="<<sizeof(Pump)-256<<")"
        <<" Decoder="<<sizeof(Decoder)<<" borrowed TextStorage="<<sizeof(TextStorage)
        <<" Header="<<sizeof(Header)<<" Descriptor="<<sizeof(Descriptor)<<" Payload="<<sizeof(Payload)<<'\n';
    std::cout<<"External host-only fixtures: Pipe="<<sizeof(Pipe)<<" Port="<<sizeof(Port)
        <<" Endpoint="<<sizeof(Fake)<<" Clock="<<sizeof(Time)<<" Pair="<<sizeof(Pair)
        <<"; abstract base sizes="<<sizeof(Transport)<<'/'<<sizeof(Endpoint)<<'/'<<sizeof(Clock)<<'\n';
    CHECK_EQ(sizeof(Buffers),3200u);CHECK(sizeof(Pump)<=448);CHECK_EQ(sizeof(TextStorage),640u);
}
TEST_CASE(final_data_end_boundary_yields_before_verification_adapter_step) {
    auto p=std::make_unique<Pair>();p->Link();p->ds.sink_stall=true;p->Start(Direction::Upload,512);
    p->Until([&]{return p->device.Accepted()==512 && p->host.OperationPhase()==Phase::AwaitVerified;});
    p->DeviceOnly(2); // END is accepted while the final slot remains occupied.
    CHECK_EQ(p->device.Occupied(),1u);CHECK_EQ(p->ds.verifies,0u);
    p->ds.sink_stall=false;const auto before=p->ds.Steps();
    p->DeviceOnly();CHECK_EQ(p->ds.Steps()-before,1u);CHECK_EQ(p->ds.written,512u);CHECK_EQ(p->ds.verifies,0u);
    p->DeviceOnly();CHECK_EQ(p->ds.verifies,1u);
}
TEST_CASE(cancelled_requires_transmitted_outstanding_cancel_and_precommit_phase) {
    for(auto direction:{Direction::Upload,Direction::Download}) {
        auto p=std::make_unique<Pair>();p->Link();p->ds.sink_stall=true;p->hs.sink_stall=true;p->Start(direction,4096);
        auto cancelled=p->H(Kind::Cancelled,0,uint16_t(direction));
        const auto phase=p->host.OperationPhase();const auto id=p->host.Operation();
        p->hp.write_stall=true;p->dh.Inject(Wire(cancelled));p->host.Tick(p->hp,p->hs,p->time,p->now);
        CHECK_EQ(p->host.OperationPhase(),phase);CHECK_EQ(p->host.Operation(),id);CHECK_EQ(p->hs.finishes,0u);
        Require(p->host.Cancel()); // Queued but not transmitted: not a matching reply yet.
        p->dh.Inject(Wire(cancelled));p->host.Tick(p->hp,p->hs,p->time,p->now);
        CHECK(p->host.Active());CHECK_EQ(p->hs.finishes,0u);
        p->hp.write_stall=false;p->ds.cancel_stall=true;p->hs.cancel_stall=true;
        p->Until([&]{return p->ds.cancels>0;});
        auto stale=cancelled;stale.operation=Token(7);p->dh.Inject(Wire(stale));
        p->host.Tick(p->hp,p->hs,p->time,p->now);CHECK(p->host.Active());CHECK_EQ(p->hs.finishes,0u);
        p->dh.Inject(Wire(cancelled));p->host.Tick(p->hp,p->hs,p->time,p->now);
        CHECK(!p->host.Active());CHECK_EQ(p->hs.finishes,1u);
        p->dh.Inject(Wire(cancelled));p->host.Tick(p->hp,p->hs,p->time,p->now);CHECK_EQ(p->hs.finishes,1u);
    }
    auto p=std::make_unique<Pair>();p->Link();p->Start(Direction::Upload,512);
    p->Until([&]{return p->host.OperationPhase()==Phase::Verified;});
    p->ds.commit_stall=true;Require(p->host.Commit());p->Until([&]{return p->ds.commits>0;});
    const auto cancelled=Wire(p->H(Kind::Cancelled));
    p->dh.Inject(cancelled);p->hd.Inject(cancelled);p->Step();
    CHECK_EQ(p->host.OperationPhase(),Phase::AwaitResult);CHECK_EQ(p->device.OperationPhase(),Phase::Committing);
    CHECK_EQ(p->hs.finishes+p->ds.finishes,0u);
    p->now+=15001;p->Step(); // A timeout must not erase the post-commit cancellation barrier.
    CHECK_EQ(p->host.OperationPhase(),Phase::Retained);CHECK(!p->host.Cancel());
    p->dh.Inject(cancelled);p->Step();CHECK(p->host.Active());CHECK_EQ(p->hs.finishes,0u);
    auto q=std::make_unique<Pair>();q->Link();q->Start(Direction::Upload,512);
    q->Until([&]{return q->host.OperationPhase()==Phase::Verified;});
    q->ds.cancel_stall=true;Require(q->host.Cancel());CHECK(!q->host.Commit());
    q->Until([&]{return q->ds.cancels>0;});
    q->hd.Inject(Wire(q->H(Kind::Commit)));q->DeviceOnly();
    CHECK_EQ(q->device.OperationPhase(),Phase::Verified);CHECK_EQ(q->ds.commits,0u);
}
TEST_CASE(committed_result_requires_clean_artifacts_or_only_checked_result_record) {
    for(unsigned artifacts:{0u,16u,1u,2u,4u,8u,32u,17u,18u,20u,24u,48u,63u,64u}) {
        auto p=std::make_unique<Pair>();p->Link();p->Start(Direction::Upload,512);
        p->Until([&]{return p->host.OperationPhase()==Phase::Verified;});
        p->ds.commit_stall=true;Require(p->host.Commit());p->Until([&]{return p->ds.commits>0;});
        std::vector<uint8_t> body(32);Put(body,0,512);Put(body,4,512);Put(body,8,512);
        Put(body,12,p->hs.source_crc);Put(body,16,artifacts);Put(body,20,1,2);Put(body,24,77);
        auto result=p->H(Kind::Result);result.value=5;
        p->dh.Clear();p->dh.Inject(Wire(result,{body.data(),uint16_t(body.size())}));
        p->host.Tick(p->hp,p->hs,p->time,p->now);
        if(artifacts==0 || artifacts==16){CHECK(!p->host.Active());CHECK_EQ(p->hs.finishes,1u);}
        else {
            CHECK_EQ(p->host.OperationPhase(),Phase::Retained);CHECK_EQ(p->host.Operation(),Token(2));
            CHECK_EQ(p->hs.finishes,0u);CHECK(!p->host.Cancel());
            p->dh.Inject(Wire(p->H(Kind::Cancelled)));p->host.Tick(p->hp,p->hs,p->time,p->now);
            Put(body,16,0);p->dh.Inject(Wire(result,{body.data(),uint16_t(body.size())}));
            p->host.Tick(p->hp,p->hs,p->time,p->now);
            CHECK_EQ(p->host.OperationPhase(),Phase::Retained);CHECK_EQ(p->hs.finishes,0u);
        }
    }
}
}
int main(){return test::RunAll();}
