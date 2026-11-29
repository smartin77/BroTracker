// CLI only. All discovery/negotiation/pump work runs on a dedicated worker.
#include "diagnostic.h"
#include "host_transport.h"
#include <chrono>
#include <thread>
#include <random>
#include <stdexcept>
#include <string>
#include <iostream>
#include <fstream>
using namespace BroTracker::Bulk;
using namespace BroTracker::BulkDiagnostic;
namespace {
using Steady=std::chrono::steady_clock;
uint64_t Us(){return std::chrono::duration_cast<std::chrono::microseconds>(Steady::now().time_since_epoch()).count();}
uint32_t Ms(){return uint32_t(Us()/1000);}
void Need(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
Id Fresh(){std::random_device r;Id id;for(auto& b:id)b=uint8_t(r());return id;}
struct Time final:Clock {uint32_t Micros()override{return uint32_t(Us());}};
struct HostEndpoint final:Generated {
    uint32_t stats=0,remote_stops=0,remote_cancels=0,remote_slots=0,remote_tick_us=0;
    std::string latest;
    void Text(Bytes b)override {
        latest.assign(reinterpret_cast<const char*>(b.data),b.size);
        unsigned ticks,us,gap,slots,reads,writes,zr,zw,pw,stops,cancels,verified,commits;
        if(std::sscanf(latest.c_str(),"BTDIAG1 STATS %u %u %u %u %u %u %u %u %u %u %u %u %u",&ticks,&us,&gap,&slots,&reads,&writes,&zr,&zw,&pw,&stops,&cancels,&verified,&commits)==13){
            ++stats;remote_stops=stops;remote_cancels=cancels;remote_slots=slots;remote_tick_us=us;
            std::cout<<latest<<'\n';
        }
    }
};
struct Session {
    std::unique_ptr<SerialTransport> port=MakeSerialTransport();
    Buffers buffers;TextStorage text;Pump pump{Role::Host,buffers,text};
    HostEndpoint endpoint;Time time;HostDriver driver{*port};
    ByteAdapter<HostDriver> io{driver,endpoint.metrics};
    Id boot{};std::string boot_text;uint64_t trace_at=0;
    ~Session(){port->Close();}
    void Tick(){auto t=Us();pump.Tick(io,endpoint,time,Ms());auto& m=endpoint.metrics;++m.ticks;m.max_us=std::max(m.max_us,uint32_t(Us()-t));m.peak_slots=std::max(m.peak_slots,uint32_t(pump.Occupied()));Need(pump.LinkMode()!=Mode::Lost,"CDC link lost; no automatic retry");
        if(pump.Active()&&Us()-trace_at>=1000000){trace_at=Us();std::cerr<<"host phase="<<unsigned(pump.OperationPhase())<<" sent="<<pump.Sent()<<" accepted="<<pump.Accepted()<<" grant="<<pump.PeerGrant()<<" slots="<<pump.Occupied()<<" pending="<<pump.PendingBytes()<<" source_sink="<<endpoint.offset<<'\n';}}
    template<class F> void Until(F f,unsigned timeout=5000){auto t=Us();while(!f()){Need(Us()-t<uint64_t(timeout)*1000,"diagnostic timeout; no mutation replay");Tick();std::this_thread::sleep_for(std::chrono::microseconds(50));}}
    void Send(const std::string& s){Until([&]{return pump.TextFragment({reinterpret_cast<const uint8_t*>(s.data()),uint16_t(s.size())});});}
    void Stats(){auto old=endpoint.stats;Send("BTDIAG1 STATS\n");Until([&]{return endpoint.stats>old;});}
    void Connect(const char* tty) {
        auto began=Us();while(!port->Open(stderr,tty)){Need(Us()-began<5000000,"identified CDC unavailable");std::this_thread::sleep_for(std::chrono::milliseconds(10));}
        auto Write=[&](const std::string& s){unsigned at=0;auto t=Us();while(at<s.size()){int n=port->Write(s.data()+at,unsigned(s.size()-at));Need(n>=0,"legacy write fatal");at+=unsigned(n);Need(Us()-t<2000000,"legacy write timeout");if(!n)std::this_thread::sleep_for(std::chrono::milliseconds(1));}};
        std::string pending;
        auto Line=[&](){auto t=Us();for(;;){auto lf=pending.find('\n');if(lf!=std::string::npos){auto line=pending.substr(0,lf);pending.erase(0,lf+1);if(!line.empty()&&line.back()=='\r')line.pop_back();std::cout<<line<<'\n';return line;}char b[256];int n=port->Read(b,sizeof(b));Need(n>=0,"legacy read fatal");if(n>0){pending.append(b,unsigned(n));Need(pending.size()<4096,"oversized legacy response");}Need(Us()-t<2000000,"legacy response timeout");std::this_thread::sleep_for(std::chrono::milliseconds(1));}};
        Write("BTTEST1 HELLO\n");bool diagnostic=false,idle=false,cap=false;
        while(!cap){auto line=Line();if(line.rfind("BTDIAG1 ID 1 ",0)==0){char board[32],hex[33],profile[16];if(std::sscanf(line.c_str(),"BTDIAG1 ID 1 %31s %32s GENERATED-NO-SD %15s",board,hex,profile)==3&&ParseId(hex,boot)){boot_text=hex;diagnostic=true;}}if(line=="BTTEST1 STATE IDLE")idle=true;if(line=="BTBULK1 CAP 1 512 4")cap=true;}
        Need(diagnostic&&idle,"not isolated diagnostic/stopped/valid boot; refusing ENTER");
        auto nonce=Fresh();char hex[33];Hex(nonce,hex);Need(pump.BeginEntry(nonce,Ms()),"entry state");
        Write(std::string("BTBULK1 ENTER 1 ")+hex+"\n");
        auto ready=Line();Need(ready==std::string("BTBULK1 READY 1 ")+hex+" "+boot_text+" 512 4"&&pending.empty(),"READY mismatch; refusing binary");
        port->BinaryMode(true);Need(pump.Ready(nonce,boot,Ms(),true),"READY gate");
        Until([&]{return pump.LinkMode()==Mode::Framed;},1500);
        std::cout<<"LINK_OK boot="<<boot_text<<" generated-only no SD/durability\n";
    }
    void Open(unsigned n,bool upload){Need(pump.Open(Fresh(),upload?Direction::Upload:Direction::Download,Request(endpoint,n,upload),endpoint,Ms()),"diagnostic OPEN rejected locally");}
};
int Run(int argc,char** argv){
    std::cout.setf(std::ios::unitbuf);
    Need(argc>=2,"usage: BroTrackerBulkUsbDiagnostic <new CSV path> [identified tty/test PTY]");
    Need(!std::ifstream(argv[1]).good(),"refuse overwrite of evidence CSV");
    std::ofstream csv(argv[1]);Need(bool(csv),"cannot create CSV");
    csv<<"direction,bytes,exact_crc,elapsed_us,useful_bytes_s,stop_observation_us,host_max_tick_us,host_peak_slots,device_max_service_us,device_peak_slots,zero_writes,partial_writes\n";
    const char* tty=argc>2?argv[2]:nullptr;
    Session s;s.Connect(tty);
    for(bool upload:{true,false})for(auto n:Sizes){
        auto begin=Us();s.Open(n,upload);bool stop=false,stop_query=false;uint64_t stop_at=0,stop_seen=0;
        auto old_stops=s.endpoint.remote_stops;
        s.Until([&]{
            auto progress=upload?s.pump.Sent():s.pump.Accepted();
            if(!stop&&progress>=n/2&&s.pump.Stop()){stop=true;stop_at=Us();}
            if(stop&&!stop_seen&&s.endpoint.remote_stops>old_stops)stop_seen=Us();
            if(stop&&!stop_query&&s.pump.PendingBytes()==0){static constexpr uint8_t stats[]="BTDIAG1 STATS\n";stop_query=s.pump.TextFragment({stats,uint16_t(sizeof(stats)-1)});}
            if(upload&&s.pump.OperationPhase()==Phase::Verified)Need(s.pump.Commit(),"simulated COMMIT queue failed");
            return s.endpoint.done;
        },120000);
        auto elapsed=Us()-begin;Need(s.endpoint.success&&s.endpoint.good&&s.endpoint.offset==n&&(s.endpoint.crc^0xffffffffu)==Crcs[Index(n)],"generated integrity failed");
        s.Stats();if(!stop_seen)stop_seen=Us();Need(stop&&s.endpoint.remote_stops==old_stops+1,"dedicated STOP not observed");
        csv<<(upload?"upload":"download")<<','<<n<<','<<Crcs[Index(n)]<<','<<elapsed<<','<<(double(n)*1000000/double(elapsed))<<','<<stop_seen-stop_at<<','<<s.endpoint.metrics.max_us<<','<<s.endpoint.metrics.peak_slots<<','<<s.endpoint.remote_tick_us<<','<<s.endpoint.remote_slots<<','<<s.endpoint.metrics.zero_writes<<','<<s.endpoint.metrics.partial_writes<<'\n';csv.flush();
        // Allow final frame drain before the next explicit OPEN.
        for(unsigned i=0;i<8;++i)s.Tick();
    }
    // Stalled receiver/full-window and zero-credit priority cancellation, both ways.
    for(bool upload:{true,false}) {
        s.Send(upload?"BTDIAG1 STALL\n":"BTDIAG1 RUN\n");s.Stats();s.endpoint.stalled=!upload;
        s.Open(1048576,upload);auto begin=Us();
        s.Until([&]{return upload?s.pump.Sent()>=2048:s.pump.Occupied()==4;});
        auto old=s.endpoint.remote_stops;Need(s.pump.Stop(),"stalled STOP queue");
        auto stop=Us();s.Stats();Need(s.endpoint.remote_stops==old+1,"stalled STOP lost");
        std::cout<<"stalled STOP observation_us="<<Us()-stop<<" full_window_wait_us="<<Us()-begin<<'\n';
        Need(s.pump.Cancel(),"CANCEL queue");auto cancel=Us();s.Until([&]{return !s.pump.Active();});s.Stats();
        std::cout<<"CANCEL observation_us="<<Us()-cancel<<'\n';
        s.endpoint.stalled=false;s.Send("BTDIAG1 RUN\n");s.Stats();
    }
    s.port->Close();s.pump.Disconnect(s.endpoint);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    // Delay is not proof of reset. Only a fresh matching READY/LINK exchange is.
    Session reconnected;reconnected.Connect(tty);reconnected.Stats();
    std::cout<<"reconnect fresh-link success; no operation replay; serial closes\n";
    std::cout<<"host ABI Buffers="<<sizeof(Buffers)<<" Pump="<<sizeof(Pump)<<" TEXT="<<sizeof(TextStorage)<<" Generated="<<sizeof(Generated)<<" Metrics="<<sizeof(Metrics)<<" Driver="<<sizeof(HostDriver)<<" ByteAdapter="<<sizeof(ByteAdapter<HostDriver>)<<"\n";
    return 0;
}
}
int main(int argc,char** argv){int result=1;std::thread worker([&]{try{result=Run(argc,argv);}catch(const std::exception& e){std::cerr<<e.what()<<'\n';}});worker.join();return result;}
