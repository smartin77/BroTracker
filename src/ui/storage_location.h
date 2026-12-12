#pragma once
#include <string>
// Stable UI identities. Only SD1 currently has a mounted backend. Numbering is
// independent of filesystem paths and can extend when other backends exist.
enum class StorageDevice : unsigned { TeensySdio=1, AudioShieldSpi=2 };
inline std::string StorageLocationLabel(const std::string& path,StorageDevice device=StorageDevice::TeensySdio) {
    auto location=path;
    if(!location.empty() && location.back()!='/')location+='/';
    return "SD"+std::to_string(static_cast<unsigned>(device))+": "+location;
}
