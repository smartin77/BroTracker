#include "test_framework.h"
#include "tools/bulk_usb/startup_identity.h"
#include "tools/bulk_usb/legacy.h"
#include "tools/bulk_usb/host_transport.h"
#include "ui/windows/serial_write_limits.h"
#include "ui/windows/serial_receive_policy.h"
#include <deque>
#include <vector>
#include <iostream>
using namespace BroTracker::Bulk;
using namespace BroTracker::BulkDiagnostic;
namespace {
struct Fake {int read=0,write=0;int Read(uint8_t*,unsigned){return read;}int Write(const uint8_t*,unsigned){return write;}};
// Compile the exact core extension against a controllable current-head DMA view.
unsigned usb_configuration=1,tx_available=0,tx_head=0;
constexpr unsigned TX_SIZE=2048;
struct Transfer{unsigned status=0;}tx_transfer[4];
unsigned calls=0,last=0;
unsigned usb_transfer_status(Transfer* t){return t->status;}
int usb_serial_write(const void*,uint32_t n){++calls;last=n;return int(n);}
#include "firmware/teensy/bulk_usb_diagnostic/serial_tx.inc"
}
TEST_CASE(DiagnosticCoreAdmissionNeverCallsWaitingOrErrorHead) {
    uint8_t b[568]{};calls=0;tx_available=0;tx_head=0;usb_configuration=1;
    tx_transfer[0].status=0x80;CHECK_EQ(brotracker_diag_serial_try_write(b,568),0);CHECK_EQ(calls,0u);
    // Other free slots cannot admit a busy current head.
    tx_transfer[1].status=tx_transfer[2].status=tx_transfer[3].status=0;
    CHECK_EQ(brotracker_diag_serial_try_write(b,568),0);CHECK_EQ(calls,0u);
    tx_transfer[0].status=0x68;CHECK_EQ(brotracker_diag_serial_try_write(b,568),-1);CHECK_EQ(calls,0u);
    tx_transfer[0].status=0;CHECK_EQ(brotracker_diag_serial_try_write(b,568),512);CHECK_EQ(last,512u);
    tx_available=17;CHECK_EQ(brotracker_diag_serial_try_write(b,568),17);CHECK_EQ(last,17u);
    usb_configuration=0;CHECK_EQ(brotracker_diag_serial_try_write(b,568),-1);
    usb_configuration=1;CHECK_EQ(brotracker_diag_serial_try_write(b,0),0);
}
TEST_CASE(DiagnosticByteAdapterPreservesPartialZeroAndFatalResults) {
    Fake f;Metrics m;ByteAdapter<Fake> io(f,m);uint8_t p[8]{};
    CHECK_EQ(io.Read(p,8),0);f.read=-1;CHECK_EQ(io.Read(p,8),-1);f.read=3;CHECK_EQ(io.Read(p,8),3);
    CHECK_EQ(io.Write(p,8),0);f.write=3;CHECK_EQ(io.Write(p,8),3);f.write=-1;CHECK_EQ(io.Write(p,8),-1);
    CHECK_EQ(m.zero_reads,1u);CHECK_EQ(m.zero_writes,1u);CHECK_EQ(m.partial_writes,1u);
}
TEST_CASE(DiagnosticGeneratorChecksAllSizesAndPreservesNoFullFileBank) {
    for(auto n:Sizes) {
        Generated source,sink;auto d=Request(source,n,true);CHECK(source.Open(d,true));CHECK(sink.Open(source.Describe(),false));
        uint8_t block[512];for(unsigned at=0;at<n;at+=sizeof(block)) {CHECK_EQ(source.Source(at,block,sizeof(block)),512);CHECK_EQ(sink.Sink(at,block,sizeof(block)),512);}
        CHECK(source.Verify(n,Crcs[Index(n)])==Outcome::Ok);CHECK(sink.Verify(n,Crcs[Index(n)])==Outcome::Ok);
        CHECK(sink.Verify(n,Crcs[Index(n)]^1)==Outcome::Failed);
        CHECK_EQ(source.offset,n);CHECK_EQ(sink.offset,n);
    }
    Generated g;CHECK(g.Open(Request(g,4096,true),true));uint8_t b[512]{};
    g.stalled=true;CHECK_EQ(g.Source(0,b,512),0);g.stalled=false;
    CHECK_EQ(g.Source(1,b,512),-1);CHECK_EQ(g.Sink(0,b,512),-1);CHECK(!g.good);
    std::cout<<"Host ABI diagnostic Generated="<<sizeof(Generated)<<" Metrics="<<sizeof(Metrics)<<" ByteAdapter="<<sizeof(ByteAdapter<Fake>)<<" Buffers="<<sizeof(Buffers)<<" Pump="<<sizeof(Pump)<<" TEXT="<<sizeof(TextStorage)<<'\n';
}
TEST_CASE(WindowsBinaryBatchingIsOptInAndBoundedLegacyUnchanged) {
    CHECK_EQ(kWindowsSerialWriteCapacity,96u);

    CHECK_EQ(WindowsSerialBinaryPrefix(568,false),96u);
    CHECK_EQ(WindowsSerialBinaryPrefix(568,true),568u);
    CHECK_EQ(WindowsSerialBinaryPrefix(2048,true),1024u);
    CHECK_EQ(WindowsSerialBinaryPrefix(0,true),0u);
    CHECK_EQ(WindowsSerialWritePrefix(97),96u);
}

TEST_CASE(DiagnosticNegotiationDrainsReadyBeforeFramingAndRequiresBoot) {
    struct Wire final:Transport {
        std::string input,output;bool blocked=false;unsigned prefix=7;
        int Read(uint8_t* p,unsigned)override{if(input.empty())return 0;*p=uint8_t(input.front());input.erase(0,1);return 1;}
        int Write(const uint8_t* p,unsigned n)override{if(blocked)return 0;unsigned k=std::min(prefix,n);output.append(reinterpret_cast<const char*>(p),k);return int(k);}
    } wire;
    Buffers buffers;TextStorage text;Pump pump(Role::Device,buffers,text);Generated endpoint;Legacy legacy;
    const char* boot="0123456789abcdef0123456789abcdef";
    wire.input="BTTEST1 HELLO\n";
    for(unsigned i=0;i<100;++i)legacy.Service(wire,pump,endpoint,"test",boot,true,0);
    CHECK(wire.output.find("BTBULK1 CAP 1 512 4\n")!=std::string::npos);
    wire.output.clear();wire.input="BTBULK1 ENTER 1 11111111111111111111111111111111\n";wire.blocked=true;
    for(unsigned i=0;i<8;++i)legacy.Service(wire,pump,endpoint,"test",boot,true,1);
    CHECK(pump.LinkMode()==Mode::Legacy);CHECK(wire.output.empty());
    wire.blocked=false;
    while(legacy.size) {legacy.Service(wire,pump,endpoint,"test",boot,true,2);if(legacy.size)CHECK(pump.LinkMode()==Mode::Legacy);}
    CHECK(pump.LinkMode()==Mode::AwaitAck);
    CHECK(wire.output=="BTBULK1 READY 1 11111111111111111111111111111111 0123456789abcdef0123456789abcdef 512 4\n");
    pump.Reset(true,endpoint);legacy.Clear();wire.output.clear();wire.input="BTTEST1 HELLO\n";
    for(unsigned i=0;i<100;++i)legacy.Service(wire,pump,endpoint,"test","",false,3);
    CHECK(wire.output.find("unavailable")!=std::string::npos);CHECK(wire.output.find(" CAP ")==std::string::npos);
    // Oversized/invalid line discards through LF, never executes its tail.
    wire.output.clear();wire.input=std::string(230,'X')+"BTTEST1 HELLO\n";
    for(unsigned i=0;i<100;++i)legacy.Service(wire,pump,endpoint,"test",boot,true,4);
    CHECK(wire.output.empty());
}

TEST_CASE(HostAdapterRetainsAsyncRequestAcrossShrinkingPumpBudget) {
    struct Serial final:SerialTransport {
        int result=0;unsigned calls=0,size=0;const char* pointer=nullptr;
        bool Open(FILE*,const char*)override{return true;}
        void Close()override{}bool Healthy()override{return true;}
        unsigned reads=0;
        int Read(char* p,unsigned)override{++reads;*p='W';return 1;}
        int Write(const char* p,unsigned n)override{++calls;pointer=p;size=n;return result;}
        const char* Error()const override{return "fake";}
    } port;
    HostDriver io(port);uint8_t bytes[568]{};
    CHECK_EQ(io.Write(bytes,568),0);CHECK_EQ(port.calls,1u);
    uint8_t reply=0;
    CHECK_EQ(io.Read(&reply,1),0);CHECK_EQ(port.reads,0u);
    port.result=568;
    CHECK_EQ(io.Write(bytes,57),0);CHECK_EQ(port.calls,1u);
    CHECK_EQ(io.Write(bytes,568),568);CHECK_EQ(port.size,568u);CHECK_EQ(port.calls,2u);
    CHECK_EQ(io.Read(&reply,1),1);CHECK_EQ(reply,uint8_t('W'));CHECK_EQ(port.reads,1u);
    port.result=17;CHECK_EQ(io.Write(bytes,568),17);CHECK_EQ(io.pending,0u);
    port.result=0;CHECK_EQ(io.Write(bytes+17,551),0);
    CHECK_EQ(io.Write(bytes+18,550),-1); // Frozen async suffix cannot be replaced.
}

TEST_CASE(DiagnosticDownloadOpenRemainsUnknownLengthUntilMatchingAccept) {
    Generated host,device;
    auto request=Request(host,4096,false);
    CHECK(host.Open(request,false));CHECK_EQ(host.Describe().total,0u);CHECK_EQ(host.Describe().raw_crc,0u);
    CHECK(device.Open(host.Describe(),true));CHECK_EQ(device.Describe().total,4096u);
    auto wrong=device.Describe();wrong.total=65536;wrong.raw_crc=Crcs[1];
    CHECK(!host.Accepted(wrong));CHECK_EQ(host.Describe().total,0u);
    CHECK(host.Accepted(device.Describe()));CHECK_EQ(host.Describe().total,4096u);CHECK_EQ(host.Describe().raw_crc,Crcs[0]);
}

TEST_CASE(DiagnosticEntropyStartupYieldsPastFiftyMsAndFailsClosed) {
    struct Source {
        unsigned begins=0,reads=0;BroTracker::BootIdentity::Read result=BroTracker::BootIdentity::Read::Waiting;uint32_t value=1;
        void Begin(){++begins;}
        BroTracker::BootIdentity::Read ReadWords(uint32_t (&out)[4]){++reads;for(auto& x:out)x=value;return result;}
    } source;
    StartupIdentity boot;boot.Begin(source,UINT32_MAX-100);
    boot.Poll(source,0);CHECK(!boot.Done());CHECK(!*boot.Text());CHECK_EQ(source.reads,1u);
    source.result=BroTracker::BootIdentity::Read::Ready;boot.Poll(source,100);
    CHECK(boot.Done());CHECK(std::strlen(boot.Text())==32);boot.Poll(source,200);CHECK_EQ(source.reads,2u);CHECK_EQ(source.begins,1u);
    for(auto result:{BroTracker::BootIdentity::Read::Waiting,BroTracker::BootIdentity::Read::Failed,BroTracker::BootIdentity::Read::Ready}) {
        Source bad;bad.result=result;bad.value=0;StartupIdentity rejected;rejected.Begin(bad,0);rejected.Poll(bad,999);rejected.Poll(bad,1000);
        CHECK(rejected.Done());CHECK(!*rejected.Text());
    }
}

TEST_CASE(WindowsReceiveWorkerDrainsFramedSnapshotWithoutPeriodicBacklogLoss) {
    // Real producer and frame encoder, no omitted/injected CELL lines. Model the
    // observed bounded driver backlog and the worker's four 512-byte reads.
    // The consumer remains ready; an unconditional 5-ms worker sleep
    // nevertheless overruns a 16-KiB pending-input queue during the USB burst.
    BroTracker::RealtimePattern pattern;pattern.active_rows=32;pattern.active_channels=8;
    for(auto& row:pattern.cells)for(auto& cell:row){cell.note=60;cell.instrument=2;}
    BroTracker::PatternSnapshotSender sender(pattern,15500);CHECK(sender.Begin(5,1,2));
    std::vector<uint8_t> source;Id link;link.fill(0x11);
    while(sender.HasData()){
        std::size_t n;const char* p=sender.Data(n);Header h;h.kind=Kind::Text;h.link=link;uint8_t frame[576];
        const auto size=Encode(h,Payload::Span({reinterpret_cast<const uint8_t*>(p),uint16_t(n)}),frame,sizeof(frame));
        CHECK(size>0);source.insert(source.end(),frame,frame+size);sender.Consume(n);
    }
    CHECK(source.size()>20480);
    std::deque<uint8_t> driver,worker;std::vector<uint8_t> received;unsigned sent=0,lost=0,wake=0;
    for(unsigned tick=0;tick<200 && (sent<source.size() || !driver.empty() || !worker.empty());++tick){
        for(unsigned n=0;n<2048 && sent<source.size();++n,++sent){if(driver.size()<16384)driver.push_back(source[sent]);else ++lost;}
        if(tick>=wake){
            // Every bounded pass returns to the worker's stop/TX check. A
            // nonempty driver causes another pass, not an unconditional sleep.
            for(unsigned pass=0;pass<32;++pass){
                bool any=false,full=false;
                for(unsigned batch=0;batch<4;++batch){
                    if(4096-worker.size()<512){full=true;break;}
                    const unsigned n=std::min<unsigned>(512,driver.size());if(!n)break;any=true;
                    for(unsigned i=0;i<n;++i){worker.push_back(driver.front());driver.pop_front();}
                    while(!worker.empty()){received.push_back(worker.front());worker.pop_front();}
                }
                if(WindowsSerialReceiveWait(any,full)){wake=tick+5;break;}
            }
        }
        while(!worker.empty()){received.push_back(worker.front());worker.pop_front();}
    }
    CHECK_EQ(lost,0u);CHECK_EQ(received,source);
    Decoder decoder;uint8_t raw[576];unsigned invalid=0,cells=0;BroTracker::PatternSnapshotAssembler assembler;CHECK(assembler.Request(5,1,2));
    for(auto byte:received){const auto event=decoder.Feed(byte,raw);if(event==Decoder::Event::Invalid)++invalid;
        if(event==Decoder::Event::Frame){const auto h=ReadHeader(raw);std::string line(reinterpret_cast<char*>(raw+48),h.length);if(!line.empty()&&line.back()=='\n')line.pop_back();
            if(line.rfind("BTPATTERN1 CELL ",0)==0)++cells;assembler.Accept(line.data(),line.size(),1);}}
    CHECK_EQ(invalid,0u);CHECK_EQ(cells,256u);CHECK(assembler.Snapshot()!=nullptr);
    std::cout<<"Windows snapshot pressure: source="<<source.size()<<" received="<<received.size()<<" lost="<<lost<<" invalid_frames="<<invalid<<" cells="<<cells<<" validated="<<(assembler.Snapshot()!=nullptr)<<'\n';
}

TEST_CASE(WindowsReceiveWorkerWaitsWhenIdleOrQueueBlocked) {
    CHECK(WindowsSerialReceiveWait(false,false));
    CHECK(WindowsSerialReceiveWait(false,true));
    CHECK(WindowsSerialReceiveWait(true,true));
    CHECK(!WindowsSerialReceiveWait(true,false));
}
