#pragma once
#include "resource_path.h"
#include "btt_work_paths.h"
namespace BroTracker {
inline bool BttReservedPath(std::string_view path,std::string_view directory) noexcept {
    if(!directory.empty() && directory.front()=='/')directory.remove_prefix(1);
    if(path.size()<directory.size())return false;
    const auto lower=[](char c){return c>='A'&&c<='Z'?char(c+32):c;};
    for(unsigned i=0;i<directory.size();++i)if(lower(path[i])!=lower(directory[i]))return false;
    return path.size()==directory.size() || path[directory.size()]=='/';
}
// Existing FsSave namespace/length policy, shared with read-only inspection.
inline bool ValidBttSaveDestination(std::string_view path,std::string_view private_directory) noexcept {
    return ValidSamplePath(path) && path.size()<=245 &&
        !BttReservedPath(path,"/BroTracker/.btt-prototype") &&
        !BttReservedPath(path,"/BroTracker/.btt-load") && !BttWorkReserved(path) &&
        (BttPathEqual(private_directory,"BroTracker") || !BttReservedPath(path,private_directory));
}
}
