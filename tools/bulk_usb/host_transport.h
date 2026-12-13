#pragma once
#include "ui/serial_transport.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
namespace BroTracker::BulkDiagnostic {
// Host-only read batching. One outstanding async OS request; no frame copy.
struct HostDriver {
    SerialTransport& port;
    uint8_t rx[512]{};
    unsigned at=0,size=0,pending=0;
    const uint8_t* frozen=nullptr;
    explicit HostDriver(SerialTransport& p):port(p){}
    int Read(uint8_t* p,unsigned n) {
        // The peer can acknowledge bytes before the OS worker reports their
        // write completion. Let the pump account for that frozen write before
        // dispatching its reply (notably WINDOW's accepted offset).
        if(pending)return 0;
        if(at==size){int r=port.Read(reinterpret_cast<char*>(rx),sizeof(rx));if(r<=0)return r;if(unsigned(r)>sizeof(rx))return -1;at=0;size=unsigned(r);}
        unsigned count=std::min(n,size-at);std::memcpy(p,rx+at,count);at+=count;return int(count);
    }
    int Write(const uint8_t* p,unsigned n) {
        if(pending) {
            if(p!=frozen)return -1;
            // Tick's remaining wire budget can shrink while the worker owns a
            // larger request. Poll its completion only when that count fits.
            if(n<pending)return 0;
        } else {if(!n)return 0;pending=n;frozen=p;}
        int r=port.Write(reinterpret_cast<const char*>(p),pending);
        if(r<0||unsigned(r)>pending){pending=0;frozen=nullptr;return -1;}
        if(r>0){pending=0;frozen=nullptr;}
        return r;
    }
};
}
