// Real Linux/ArkOS byte transport end-to-end diagnostic over a PTY, NOT USB.
#include "tools/bulk_usb/legacy.h"
#include <chrono>
#include <thread>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace BroTracker::Bulk;
using namespace BroTracker::BulkDiagnostic;
namespace {
uint64_t Us(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
struct Time final:Clock{uint32_t Micros()override{return uint32_t(Us());}};
struct Pty final:Transport {
    int fd;bool gone=false;
    explicit Pty(int f):fd(f){}
    int Read(uint8_t* p,unsigned n)override{int r=int(read(fd,p,n));if(r<0&&(errno==EAGAIN||errno==EINTR))return 0;if(r<0&&errno==EIO){gone=true;return 0;}return r;}
    int Write(const uint8_t* p,unsigned n)override{int r=int(write(fd,p,std::min(n,37u)));if(r<0&&(errno==EAGAIN||errno==EINTR))return 0;return r;}
};
}
int main(int argc,char** argv) {
    if(argc!=3)return 2;
    int fd=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);if(fd<0||grantpt(fd)||unlockpt(fd))return 3;
    char* name=ptsname(fd);if(!name)return 4;
    int slave=open(name,O_RDWR|O_NOCTTY);if(slave<0)return 5;
    const std::string csv=std::string(argv[2])+"."+std::to_string(getpid())+"-"+std::to_string(Us());
    std::printf("PTY simulation CSV: %s\n",csv.c_str());std::fflush(stdout);
    pid_t child=fork();if(child<0)return 6;
    if(!child){close(fd);close(slave);execl(argv[1],argv[1],csv.c_str(),name,static_cast<char*>(nullptr));_exit(127);}
    close(slave);Pty wire(fd);Buffers buffers;TextStorage text;Pump pump(Role::Device,buffers,text);Generated endpoint;ByteAdapter<Pty> transport(wire,endpoint.metrics);Legacy legacy;Time clock;
    auto began=Us();auto trace=began;auto last=began;bool observed=false;int status=0;
    while(waitpid(child,&status,WNOHANG)==0) {
        if(Us()-began>180000000){kill(child,SIGTERM);waitpid(child,&status,0);close(fd);return 7;}
        auto service_start=Us();
        auto& metrics=endpoint.metrics;
        metrics.max_gap_us=std::max(metrics.max_gap_us,uint32_t(service_start-last));last=service_start;
        if(wire.gone){if(observed){pump.Reset(true,endpoint);legacy.Clear();observed=false;}wire.gone=false;}
        if(pump.LinkMode()==Mode::Legacy)legacy.Service(transport,pump,endpoint,"PTY-SIMULATED","0123456789abcdef0123456789abcdef",false,uint32_t(Us()/1000));
        else {observed=true;pump.Tick(transport,endpoint,clock,uint32_t(Us()/1000));endpoint.metrics.peak_slots=std::max(endpoint.metrics.peak_slots,uint32_t(pump.Occupied()));}
        if(endpoint.stats_pending) {
            auto& m=endpoint.metrics;
            int n=std::snprintf(legacy.reply,sizeof(legacy.reply),"BTDIAG1 STATS %u %u %u %u %u %u %u %u %u %u %u %u %u\n",m.ticks,m.max_us,m.max_gap_us,m.peak_slots,m.reads,m.writes,m.zero_reads,m.zero_writes,m.partial_writes,m.stops,m.cancels,m.verified,m.commits);
            if(pump.TextFragment({reinterpret_cast<const uint8_t*>(legacy.reply),uint16_t(n)}))endpoint.stats_pending=false;
        }
        ++metrics.ticks;metrics.max_us=std::max(metrics.max_us,uint32_t(Us()-service_start));
        if(Us()-trace>=1000000){trace=Us();std::fprintf(stderr,"peer phase=%u sent=%u accepted=%u staged=%u grant=%u slots=%u source_sink=%u stats=%u stop=%u\n",unsigned(pump.OperationPhase()),pump.Sent(),pump.Accepted(),pump.Staged(),pump.Grant(),pump.Occupied(),endpoint.offset,endpoint.stats_pending,endpoint.metrics.stops);}
        std::this_thread::sleep_for(std::chrono::microseconds(20));
    }
    close(fd);return WIFEXITED(status)?WEXITSTATUS(status):8;
}
