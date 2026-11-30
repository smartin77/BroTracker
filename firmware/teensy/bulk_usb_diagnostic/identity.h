#pragma once
#include <Arduino.h>
#include <Entropy.h>
#include <usb_names.h>
#include "tools/bulk_usb/startup_identity.h"
#include "bringup/device_facts.h"
namespace BroTracker::BulkDiagnostic {
class Identity {
    char board_[11]{};
    StartupIdentity boot_;
    struct Source {
        void Begin(){Entropy.Initialize();} // Reset/discard stale hardware data once.
        BootIdentity::Read ReadWords(uint32_t (&out)[4]) {
            const auto m=TRNG_MCTL;
            if(m&TRNG_MCTL_ERR)return BootIdentity::Read::Failed;
            if(!(m&TRNG_MCTL_ENT_VAL))return BootIdentity::Read::Waiting;
            for(unsigned i=0;i<4;++i)out[i]=*(&TRNG_ENT0+i);
            (void)TRNG_ENT15; // Acknowledge the hardware block; no cached library words.
            return (TRNG_MCTL&TRNG_MCTL_ERR)?BootIdentity::Read::Failed:BootIdentity::Read::Ready;
        }
    };
public:
    void Initialize(){
        const auto& serial=usb_string_serial_number;
        if(serial.bDescriptorType==3&&serial.bLength>=4&&serial.bLength<=22&&!(serial.bLength&1)){
            bool valid=true;unsigned count=(serial.bLength-2)/2;
            for(unsigned i=0;i<count;++i){auto c=serial.wString[i];if(c<'0'||c>'9')valid=false;board_[i]=char(c);}
            if(!valid)board_[0]=0;
        }
        Source source;boot_.Begin(source,millis());
    }
    bool Service(){Source source;boot_.Poll(source,millis());return boot_.Done();}
    DeviceFacts Facts()const{DeviceFacts facts;std::strcpy(facts.board,board_);std::strcpy(facts.boot,boot_.Text());return facts;}
};
}
