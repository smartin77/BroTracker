#include "ui/btt_bulk_transport.h"
#include <chrono>
#include <iomanip>
#include <iostream>
#include <thread>

namespace {
using namespace BroTracker;
using Clock=std::chrono::steady_clock;

uint32_t Millis(Clock::time_point start) {
    return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count());
}

template<class Condition>
bool Wait(BttBulkTransport& port,Clock::time_point start,uint32_t limit,const Condition& condition) {
    const auto began=Millis(start);
    while(port.Healthy() && Millis(start)-began<limit) {
        port.Poll(Millis(start));
        if(!port.Healthy())return false;
        if(condition())return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}
}

int main(int argc,char** argv) {
    const std::string_view mode=argc==5?argv[4]:"";
    if((argc!=4 && argc!=5) || (!mode.empty() && mode!="cancel" && mode!="stop")) {
        std::cerr<<"Usage: BroTrackerModDownload PORT SD_RELATIVE_MOD PRIVATE_LOCAL_DIRECTORY [cancel|stop]\n";
        return 2;
    }
    using Open=SerialTransport::OpenState;
    BttBulkTransport port(MakeSerialTransport(),[](void*,const BinaryUsb::Frame&){});
    const auto start=Clock::now();
    const auto root=std::filesystem::path(argv[3]);
    if(!root.is_absolute()) {
        std::cerr<<"Use an absolute private host directory\n";
        return 2;
    }
    const auto fail=[&](const char* reason) {
        std::cerr<<reason<<'\n';
        port.Close();
        return 1;
    };
    auto opened=port.RequestOpen(nullptr,argv[1]);
    while(opened==Open::Opening && Millis(start)<4000) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        opened=port.OpenProgress();
    }
    if(opened!=Open::Opened || !Wait(port,start,4000,[&]{return port.Framed();}))
        return fail("USB 2.1 handshake failed");
    if(!port.ProbeModDownload(Millis(start)) ||
       !Wait(port,start,3000,[&]{return port.ModSourceDownload().Supported(port.BinaryHost());}))
        return fail("Peer has no negotiated MOD download capability");
    std::cout<<"Binary USB 2.1 MOD download capability confirmed\n";
    if(!port.DownloadMod(argv[2],root,Millis(start)))
        return fail(port.ModSourceDownload().Error().c_str());

    bool action_sent=false;
    auto stop_result=BinaryUsb::Result::Ignored;
    const auto done=Wait(port,start,300000,[&] {
        if(!action_sent && !mode.empty() && port.BinaryLink().Transfer().Accepted()) {
            if(mode=="cancel")action_sent=port.CancelModDownload();
            else action_sent=port.BinaryLink().Stop(nullptr,[](void* context,uint64_t,uint32_t,BinaryUsb::Result result) noexcept {
                *static_cast<BinaryUsb::Result*>(context)=result;
            },&stop_result);
        }
        return !port.ModSourceDownload().Active() && !port.BinaryLink().Handle() &&
            (mode!="stop" || !action_sent || stop_result!=BinaryUsb::Result::Ignored);
    });
    if(!done)return fail("MOD transfer or STOP acknowledgement timed out");
    const auto& source=port.ModSourceDownload().Candidate();
    if(mode=="cancel") {
        if(action_sent && source.file.empty() && port.ModSourceDownload().Error()=="MOD download cancelled") {
            std::cout<<"MOD download cancelled, no verified host file\n";
            port.Close();
            return 0;
        }
        return fail("MOD cancellation was not confirmed during this download");
    }
    if(source.file.empty())return fail(port.ModSourceDownload().Error().c_str());
    if(mode=="stop" && stop_result!=BinaryUsb::Result::Completed)
        return fail("STOP was not confirmed during this download");
    std::cout<<"Verified "<<source.source<<" size="<<source.size<<" CRC32="
             <<std::hex<<std::setw(8)<<std::setfill('0')<<source.raw_crc
             <<'\n'<<source.file.u8string()<<'\n';
    port.Close();
}
