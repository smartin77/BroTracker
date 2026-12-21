#pragma once
#include "resource_path.h"
#include <initializer_list>
namespace BroTracker {
inline constexpr const char* kBttCurrentWork="/BroTracker/current.bttwork";
inline constexpr const char* kBttPreviousWork="/BroTracker/previous.bttwork";
inline bool BttPathEqual(std::string_view a,std::string_view b) noexcept {
    if(!a.empty() && a.front()=='/')a.remove_prefix(1);
    if(!b.empty() && b.front()=='/')b.remove_prefix(1);
    if(a.size()!=b.size())return false;
    for(unsigned i=0;i<a.size();++i) {
        const auto lower=[](char c){return c>='A'&&c<='Z'?char(c+32):c;};
        if(lower(a[i])!=lower(b[i]))return false;
    }return true;
}
inline bool BttWorkLoadPath(std::string_view path) noexcept {
    return BttPathEqual(path,kBttCurrentWork) || BttPathEqual(path,kBttPreviousWork);
}
inline bool BttWorkReserved(std::string_view path) noexcept {
    const auto end=path.find('/',path.empty()?0:path.front()=='/'?1:0);
    if(end==path.npos || !BttPathEqual(path.substr(0,end),"BroTracker"))return false;
    auto name=path.substr(end+1);
    for(auto base:{"current.bttwork","previous.bttwork","candidate0.bttwork","candidate1.bttwork","candidate2.bttwork","current.btsession","previous.btsession"})
        if(name.size()>=std::strlen(base) && BttPathEqual(name.substr(0,std::strlen(base)),base) &&
           (name.size()==std::strlen(base) || name[std::strlen(base)]=='.' || name[std::strlen(base)]=='/'))return true;
    return false;
}
}
