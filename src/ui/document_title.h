#pragma once
#include <string_view>

namespace BroTracker {
enum class TuneTitleState { Normal, Loading, Unavailable };

// Borrow complete accepted identity; only the renderer clips its presentation.
// Project context is optional. Neither a browser selection nor a private backing
// path is a document destination.
inline std::string_view ResolveTuneTitle(std::string_view project_name,
                                         std::string_view btt_destination,
                                         TuneTitleState state=TuneTitleState::Normal) noexcept {
    if(state==TuneTitleState::Loading)return "Loading...";
    if(!project_name.empty())return project_name;
    const auto slash=btt_destination.find_last_of("/\\");
    const auto filename=slash==std::string_view::npos?btt_destination:btt_destination.substr(slash+1);
    if(!filename.empty())return filename;
    return state==TuneTitleState::Unavailable?"Tune unavailable":"new tune";
}
}
