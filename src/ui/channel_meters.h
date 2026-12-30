#pragma once
#include "bringup/pattern_snapshot.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <string_view>

// Host presentation only. Audio samples and dispatched MIDI activity stay separate.
class HostChannelMeters {
public:
    void Clear() {received_=false;audio_.fill(-48.f);midi_.fill(-48.f);}
    bool Response(const char* line,std::size_t length,std::uint32_t now) {
        if(!line || length>=96)return false;
        const std::string_view packet(line,length);
        const auto separator=packet.find_last_of(' ');
        if(separator==packet.npos || separator+1==length)return false;
        std::uint32_t activity=0;
        for(auto digit:packet.substr(separator+1)) {
            if(digit<'0' || digit>'9')return false;
            activity=activity*10+unsigned(digit-'0');
            if(activity>255)return false;
        }
        std::uint32_t fields[9]{};
        if(!BroTracker::SnapshotFields(line,separator,"BTMETER1 ",fields,9) || fields[0]!=1)return false;
        for(unsigned c=0;c<8;++c)if(fields[c+1]>32768)return false;
        std::array<uint16_t,8> peaks{};
        for (unsigned c = 0; c < peaks.size(); ++c) peaks[c] = uint16_t(fields[c + 1]);
        Apply(peaks, uint8_t(activity), now);
        return true;
    }
    void Apply(const std::array<uint16_t,8>& peaks, uint8_t activity, std::uint32_t now) {
        const auto elapsed=received_?now-at_:0;
        for(unsigned c=0;c<8;++c) {
            const float db=peaks[c]?20.f*std::log10(float(peaks[c])/32768.f):-48.f;
            audio_[c]=std::max(db,received_ && elapsed<250?audio_[c]-elapsed*.06f:-48.f);
            midi_[c]=(activity&(1u<<c))?-12.f:
                received_ && elapsed<250?std::max(-48.f,midi_[c]-elapsed*.144f):-48.f;
        }
        at_=now;received_=true;
    }
    std::array<float,8> Levels(std::uint32_t now) const {
        std::array<float,8> levels{};
        if(!received_ || now-at_>=250)return levels;
        const auto elapsed=now-at_;
        for(unsigned c=0;c<8;++c)
            levels[c]=std::clamp((std::max(audio_[c]-elapsed*.06f,midi_[c]-elapsed*.144f)+48.f)/48.f,0.f,1.f);
        return levels;
    }
private:
    std::array<float,8> audio_{},midi_{};
    std::uint32_t at_=0;
    bool received_=false;
};
