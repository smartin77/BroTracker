#pragma once
#include "bringup/boot_identity.h"
namespace BroTracker::BulkDiagnostic {
// Diagnostic only: service entropy startup once per foreground turn. No spin,
// sleep, fallback nonce or change to production's 50 ms boot-identity policy.
class StartupIdentity {
    BootIdentity boot_;
    uint32_t began_=0;
    bool done_=false;
public:
    static constexpr uint32_t DeadlineMs=1000;
    template<class Source> void Begin(Source& source,uint32_t now){began_=now;done_=false;source.Begin();}
    template<class Source> void Poll(Source& source,uint32_t now) {
        if(done_)return;
        if(uint32_t(now-began_)>=DeadlineMs){done_=true;return;}
        uint32_t words[4];auto status=source.ReadWords(words);
        if(status==BootIdentity::Read::Waiting)return;
        done_=true;if(status!=BootIdentity::Read::Ready)return;
        struct Ready {
            uint32_t (&words)[4];
            void Begin(){}
            BootIdentity::Read ReadWords(uint32_t (&out)[4]){for(unsigned i=0;i<4;++i)out[i]=words[i];return BootIdentity::Read::Ready;}
        } ready{words};
        boot_.Begin(ready,now);boot_.Poll(ready,now); // Existing nonzero/format checks.
    }
    bool Done()const{return done_;}
    const char* Text()const{return boot_.Text();}
};
}
