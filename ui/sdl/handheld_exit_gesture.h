#pragma once
#include <SDL.h>
#include <cstdint>

// One detector runs before modal/editor routing. No timer or repeated event can exit.
class HandheldExitGesture {
public:
    struct Result { bool consumed=false, exit=false; };
    void Reset() noexcept {
        first_=false;
        // Focus loss retains the physical release barrier for an incomplete hold.
        used_=activated_=select_ || start_;
    }
    void SelectDevice() noexcept { *this=HandheldExitGesture{}; }
    Result Button(unsigned button,bool down,std::uint32_t now,bool focused=true) noexcept {
        bool* held=button==SDL_CONTROLLER_BUTTON_BACK?&select_:
            button==SDL_CONTROLLER_BUTTON_START?&start_:
            button==SDL_CONTROLLER_BUTTON_LEFTSHOULDER?&l1_:nullptr;
        if(!held) return {used_,false};
        const bool duplicate=*held==down;
        *held=down;
        const bool consumed=used_;
        if(!focused) {Reset();return {true,false};}
        bool exit=false;
        if(!duplicate && down && !activated_ && select_ && start_) {
            used_=activated_=true;
            exit=first_ && std::uint32_t(now-first_at_)<=400;
            first_=!exit;
            first_at_=now;
        }
        // Retired L1+Start is swallowed in either press/release order.
        if(l1_ && start_) used_=true;
        const bool swallow=consumed || used_;
        if(!select_ && !start_) used_=activated_=false;
        return {swallow,exit};
    }
private:
    bool select_=false,start_=false,l1_=false,used_=false,activated_=false,first_=false;
    std::uint32_t first_at_=0;
};
