#pragma once
#include <cstdint>

namespace BroTracker {
class Utf8Text {
public:
    bool Feed(const uint8_t* bytes,unsigned n) noexcept {
        for(unsigned i=0;i<n;++i) {
            const unsigned b=bytes[i];
            if(remaining_) {
                if(b<minimum_ || b>maximum_)return false;
                --remaining_;
                minimum_=0x80;
                maximum_=0xbf;
            } else if(!b)return false;
            else if(b<0x80)continue;
            else if(b>=0xc2 && b<=0xdf)remaining_=1;
            else if(b>=0xe0 && b<=0xef) {
                remaining_=2;
                if(b==0xe0)minimum_=0xa0;
                if(b==0xed)maximum_=0x9f;
            } else if(b>=0xf0 && b<=0xf4) {
                remaining_=3;
                if(b==0xf0)minimum_=0x90;
                if(b==0xf4)maximum_=0x8f;
            } else return false;
        }
        return true;
    }

    bool Complete() const noexcept {return !remaining_;}

private:
    uint8_t remaining_=0, minimum_=0x80, maximum_=0xbf;
};
}
