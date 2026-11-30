#pragma once
#include <Arduino.h>
#include <Entropy.h>
#include <usb_names.h>
#include "../../../src/bringup/startup_identity.h"
#include "../../../src/bringup/device_facts.h"

namespace BroTracker {
class DeviceIdentity {
public:
    // Called once after blocking boot/SD preparation; begins entropy, never waits.
    void Initialize() {
        if(boot_.Status()!=BootIdentity::State::NotStarted)return;
        const auto& serial=usb_string_serial_number;
        if(serial.bDescriptorType==3 && serial.bLength>=4 && serial.bLength<=22 && !(serial.bLength&1)) {
            bool valid=true;const unsigned count=(serial.bLength-2)/2;
            for(unsigned i=0;i<count;++i) {
                const auto c=serial.wString[i];if(c<'0' || c>'9')valid=false;
                board_[i]=static_cast<char>(c);
            }
            if(!valid)board_[0]=0;
        }
        EntropySource source;
        boot_.Begin(source,millis());
    }
    // Called last in foreground servicing, after realtime/refill and other work.
    // True only on the pending -> valid transition (for optional RAM lineage).
    bool Service() {
        const bool pending=Pending();EntropySource source;
        boot_.Poll(source,millis());
        return pending && boot_.Status()==BootIdentity::State::Valid;
    }
    bool Pending()const {return boot_.Status()==BootIdentity::State::Pending;}
    DeviceFacts Facts()const {
        DeviceFacts facts;std::strcpy(facts.board,board_);std::strcpy(facts.boot,boot_.Text());
        return facts;
    }
private:
    struct EntropySource {
        void Begin() {Entropy.Initialize();} // Resets TRNG and discards stale hardware data.
        BootIdentity::Read ReadWords(std::uint32_t (&words)[4]) {
            // Read only a healthy complete hardware block. Do not use the
            // Entropy library cache/available error path or waiting random().
            const auto status=TRNG_MCTL;
            if(status & TRNG_MCTL_ERR)return BootIdentity::Read::Failed;
            if(!(status & TRNG_MCTL_ENT_VAL))return BootIdentity::Read::Waiting;
            for(unsigned i=0;i<4;++i)words[i]=*(&TRNG_ENT0+i);
            (void)TRNG_ENT15; // Acknowledge/discard the rest of this hardware block.
            return (TRNG_MCTL & TRNG_MCTL_ERR)?BootIdentity::Read::Failed:BootIdentity::Read::Ready;
        }
    };
    char board_[11]{};
    StartupIdentity boot_;
};
}
