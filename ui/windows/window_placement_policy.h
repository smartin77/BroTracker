#pragma once
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace BroTracker {
struct WindowWorkArea { std::string identity; int x=0,y=0,width=0,height=0; };
struct WindowPlacementRecord { std::string identity; std::int64_t dx=0,dy=0; };
inline bool ValidWindowPlacement(const WindowPlacementRecord& r) {
    return !r.identity.empty() && r.identity.size()<=512 &&
        r.identity.find_first_of("\r\n\0",0,3)==std::string::npos &&
        r.dx>=-1000000 && r.dx<=1000000 && r.dy>=-1000000 && r.dy<=1000000;
}
inline std::string EncodeWindowPlacement(const WindowPlacementRecord& r) {
    if(!ValidWindowPlacement(r))return {};
    std::ostringstream s;s<<"BTXWINDOW1 "<<std::quoted(r.identity)<<' '<<r.dx<<' '<<r.dy<<'\n';
    const auto text=s.str();return text.size()<=1024?text:std::string{};
}
inline bool DecodeWindowPlacement(const std::string& text,WindowPlacementRecord& out) {
    if(text.size()>1024)return false;
    std::istringstream s(text);std::string magic,extra;WindowPlacementRecord r;
    if(!(s>>magic>>std::quoted(r.identity)>>r.dx>>r.dy) || magic!="BTXWINDOW1" || s>>extra || !ValidWindowPlacement(r))return false;
    out=std::move(r);return true;
}
inline bool WindowPlacementFits(const WindowPlacementRecord& r,const WindowWorkArea& display,
                                int width,int height) {
    return width>0 && height>0 && display.width>=width && display.height>=height &&
        r.dx>=0 && r.dy>=0 && r.dx<=std::int64_t(display.width)-width &&
        r.dy<=std::int64_t(display.height)-height;
}
// Persist offsets from the usable monitor origin; desktop coordinates may be negative.
// Only normal geometry may replace the cached normal position (including at close).
inline bool RememberWindowPlacement(WindowPlacementRecord& out,bool normal,
                                    const WindowWorkArea& display,int x,int y,int width,int height) {
    if(!normal)return false;
    WindowPlacementRecord r{display.identity,std::int64_t(x)-display.x,std::int64_t(y)-display.y};
    if(!ValidWindowPlacement(r) || !WindowPlacementFits(r,display,width,height))return false;
    out=std::move(r);return true;
}
inline bool ResolveWindowPlacement(const WindowPlacementRecord& r,
        const std::vector<WindowWorkArea>& displays,int width,int height,int& x,int& y) {
    if(!ValidWindowPlacement(r) || width<=0 || height<=0)return false;
    const WindowWorkArea* match=nullptr;
    for(const auto& d:displays)if(d.identity==r.identity){if(match)return false;match=&d;}
    if(!match || !WindowPlacementFits(r,*match,width,height))return false;
    const auto px=std::int64_t(match->x)+r.dx,py=std::int64_t(match->y)+r.dy;
    if(px<INT32_MIN || px>INT32_MAX || py<INT32_MIN || py>INT32_MAX)return false;
    x=int(px);y=int(py);return true;
}
}
