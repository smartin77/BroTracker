#pragma once
#include <string_view>

namespace BroTracker {
// Borrow complete accepted identity; only the renderer clips its presentation.
// Project context is optional. Neither a browser selection nor a private backing
// path is a document destination.
inline std::string_view ResolveTuneTitle(std::string_view project_name,
                                         std::string_view btt_destination) noexcept {
    if(!project_name.empty())return project_name;
    const auto slash=btt_destination.find_last_of("/\\");
    const auto filename=slash==std::string_view::npos?btt_destination:btt_destination.substr(slash+1);
    return filename.empty()?std::string_view("new tune"):filename;
}
}
