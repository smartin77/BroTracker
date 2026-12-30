#pragma once
#include <SDL.h>
#include "ui/btt_bulk_transport.h"
#include "bringup/binary_storage.h"
#include "bringup/binary_transport.h"
#include "bringup/device_facts.h"
#include <fstream>
#include <memory>
#include <optional>
// Explicit read-only export mode using the production binary link and CDC owner.
namespace BttExportMode {
struct RecordingTransport final:SerialTransport {
    std::unique_ptr<SerialTransport> inner=MakeSerialTransport();
    std::ofstream rx,events;FILE* log;
    RecordingTransport(const std::filesystem::path& root,FILE* output):rx(root/"serial.raw",std::ios::binary),events(root/"serial-events.log"),log(output){}
    bool Open(FILE*,const char* device)override{return rx && events && inner->Open(log,device);}
    OpenState RequestOpen(FILE*,const char* device) override {
        return rx && events ? inner->RequestOpen(log,device) : OpenState::Failed;
    }
    OpenState OpenProgress() override {return inner->OpenProgress();}
    void BinaryMode(bool enabled) override {inner->BinaryMode(enabled);}
    void Close()override{inner->Close();}
    bool Healthy()override{return inner->Healthy() && bool(rx) && bool(events);}
    const char* Error()const override{return inner->Error();}
    void Record(const char* direction,const char* p,unsigned n){events<<SDL_GetTicks()<<' '<<direction<<' ';
        constexpr char hex[]="0123456789abcdef";for(unsigned i=0;i<n;++i){const auto b=uint8_t(p[i]);events<<hex[b>>4]<<hex[b&15];}events<<'\n';events.flush();}
    int Read(char* p,unsigned n)override{const int count=inner->Read(p,n);if(count>0){rx.write(p,count);rx.flush();Record("RX",p,count);}return count;}
    int Write(const char* p,unsigned n)override{const int count=inner->Write(p,n);if(count>0)Record("TX",p,count);return count;}
};
class Export {
    using RequestId=BroTracker::BinaryUsb::RequestId;
    using Frame=BroTracker::BinaryUsb::Frame;
    enum class Phase { Device, Transport, Context, Download, Complete, Failed };
    Phase phase_=Phase::Device;
    RequestId request_=0;
    const char* board_;
    const char* boot_;
    std::string boot_id_;
    unsigned exit_code_=0;
    BttBulkTransport port_;
public:
    std::unique_ptr<const btt::Document> candidate;
    Export(const std::filesystem::path& root,FILE* log,const char* board,const char* boot)
        : board_(board),boot_(boot),port_(std::make_unique<RecordingTransport>(root,log),
            [](void* owner,const Frame& frame){static_cast<Export*>(owner)->Receive(frame);},this) {}
    ~Export(){port_.Close();}
    SerialTransport::OpenState Open(FILE* log){return port_.RequestOpen(log,nullptr);}
    SerialTransport::OpenState OpenProgress(){return port_.OpenProgress();}
    bool Done() const {return phase_==Phase::Complete || phase_==Phase::Failed;}
    unsigned Error() const {return exit_code_;}
    const char* Status()const{return *port_.DownloadError()?port_.DownloadError():port_.Error();}
    void Tick(uint32_t now) {
        using namespace BroTracker;
        using namespace BinaryTransport;
        port_.Poll(now);
        if(!port_.Healthy()) {Fail(6);return;}
        if(!port_.Framed() || !port_.BinaryTxIdle() || request_)return;
        if(phase_==Phase::Download) {
            if(port_.DownloadResult()==BttBulkTransport::Result::Ready) {
                candidate=port_.TakeVerifiedCandidate();
                if(candidate)phase_=Phase::Complete;
                else Fail(6);
            } else if(port_.DownloadResult()!=BttBulkTransport::Result::Pending)Fail(6);
            return;
        }
        auto& host=port_.BinaryHost();
        const auto id=host.IssuePattern();
        if(!id)return;
        auto& packet=port_.BinaryPacket();
        const bool written=phase_==Phase::Context ?
            BinaryStorage::WriteQuery(host,packet,id,{BinaryStorage::Operation::TuneContext}) :
            WriteCommand(host,packet,id,{phase_==Phase::Device?Operation::Device:Operation::Query});
        if(written)request_=id;
        else {host.FinishPattern(id);Fail(6);}
    }
private:
    void Fail(unsigned code){exit_code_=code;phase_=Phase::Failed;}
    void Receive(const Frame& frame) {
        using namespace BroTracker;
        using namespace BinaryTransport;
        if(!request_ || frame.request!=request_)return;
        auto& host=port_.BinaryHost();
        if(phase_==Phase::Device) {
            DeviceStatus state;
            if(!ReadDeviceStatus(host,frame,request_,Operation::Device,state))return;
            char boot[33];
            BttCommitHex(host.Boot(),boot);
            if(std::strcmp(state.board.data(),board_) || std::strcmp(boot,boot_)) {Fail(5);return;}
            boot_id_=boot;
            phase_=Phase::Transport;
        } else if(phase_==Phase::Transport) {
            Reply state;
            if(!ReadReply(host,frame,request_,Operation::Query,state))return;
            if(state.admission!=PatternRequestStatus::Accepted || state.application!=PatternPlayerStatus::Success ||
               state.position.transport!=PatternTransportState::Stopped || state.position.fault!=PatternFault::None) {
                Fail(6);return;
            }
            phase_=Phase::Context;
        } else if(phase_==Phase::Context) {
            BinaryStorage::CurrentTune state;
            if(!BinaryStorage::ReadTuneContext(host,frame,request_,state))return;
            host.FinishStorage(request_);
            if(state.status!=BinaryStorage::Status::Ok ||
               !port_.Download(boot_id_.c_str(),state.generation,SDL_GetTicks())) {Fail(6);return;}
            phase_=Phase::Download;
        }
        request_=0;
    }
};
inline std::optional<int> Run(int argc,char** argv) {
    if(argc<2 || std::strcmp(argv[1],"--export-btt"))return {};
    if(argc!=5 || !BroTracker::ValidDeviceBoard(argv[3]) || !BroTracker::ValidDeviceBoot(argv[4]))return 2;
    const auto root=std::filesystem::absolute(std::filesystem::u8path(argv[2]));
    if(!std::filesystem::create_directory(root))return 3;
    FILE* log=nullptr;
#ifdef _WIN32
    log=_wfopen((root/"client.log").c_str(),L"w");
#else
    log=std::fopen((root/"client.log").c_str(),"w");
#endif
    if(!log)return 4;
    std::unique_ptr<FILE,decltype(&std::fclose)> log_owner(log,std::fclose);std::setvbuf(log,nullptr,_IONBF,0);
    Export client(root,log,argv[3],argv[4]);
    const auto start=SDL_GetTicks();
    auto opened=client.Open(log);
    while(SDL_GetTicks()-start<180000 && opened!=SerialTransport::OpenState::Failed && !client.Done()) {
        if(opened==SerialTransport::OpenState::Opening)opened=client.OpenProgress();
        else client.Tick(SDL_GetTicks());
        SDL_Delay(2);
    }
    if(client.candidate) {
        std::fprintf(log,"RESULT verified binary Tune\n");
#ifdef _WIN32
        FILE* output=_wfopen((root/"exported.btt").c_str(),L"wbx");
#else
        FILE* output=std::fopen((root/"exported.btt").c_str(),"wbx");
#endif
        if(!output)return 7;
        uint8_t block[512];bool ok=true;const auto& candidate=*client.candidate->backing;
        for(uint32_t at=0;ok && at<candidate.size();at+=sizeof(block)) {
            const unsigned n=std::min<uint32_t>(sizeof(block),candidate.size()-at);
            ok=candidate.read(at,block,n)==n && std::fwrite(block,1,n,output)==n;
        }
        const bool flushed=std::fflush(output)==0,closed=std::fclose(output)==0;
        return ok&&flushed&&closed?0:8;
    }
    std::fprintf(log,"%s %s\n",client.Done()?"FAILED":"TIMEOUT",client.Status());
    return client.Error()?client.Error():9;
}
}
