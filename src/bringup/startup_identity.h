#pragma once
#include "boot_identity.h"
namespace BroTracker {
// Shared startup policy; no extra state/cache. Begin is inherited and once-only.
// Call once per foreground turn, never from a protocol request or ISR.
class StartupIdentity : public BootIdentity {
public:
    static constexpr std::uint32_t DeadlineMs=1000;
    template<class Source> void Poll(Source& source,std::uint32_t now) {
        BootIdentity::Poll(source,now,DeadlineMs);
    }
    bool Done()const {return Status()==State::Valid || Status()==State::Unavailable;}
};
}
