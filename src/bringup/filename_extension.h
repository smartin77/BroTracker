#pragma once
#include <string_view>
namespace BroTracker {
// ASCII-only filesystem suffix matching, independent of file-content validation.
inline bool FilenameExtension(std::string_view name,std::string_view extension) noexcept {
    if(name.size()<extension.size())return false;
    name.remove_prefix(name.size()-extension.size());
    for(unsigned i=0;i<extension.size();++i) {
        char c=name[i];if(c>='A' && c<='Z')c+= 'a'-'A';
        if(c!=extension[i])return false;
    }
    return true;
}
}
