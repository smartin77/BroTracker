#pragma once
#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

// Platform-independent meanings of the approved PAT/PgUp and page chords.
enum class PatternNavigation {
    None, PreviousPattern, NextPattern, PreviousPage, NextPage
};

constexpr PatternNavigation PatternNavigationDirection(bool forward,bool page) noexcept {
    if(page) return forward?PatternNavigation::NextPage:PatternNavigation::PreviousPage;
    return forward?PatternNavigation::NextPattern:PatternNavigation::PreviousPattern;
}

struct PatternPage {
    std::uint32_t pattern=0;
    unsigned first_row=0;
};

template<class Rows>
std::optional<PatternPage> AdjacentPatternPage(const std::vector<std::uint32_t>& order,
                                               PatternPage current,bool forward,Rows rows) {
    auto at=std::find(order.begin(),order.end(),current.pattern);
    if(at==order.end()) return std::nullopt;
    const auto length=rows(*at);
    if(length==64 && current.first_row==(forward?0u:32u))
        return PatternPage{*at,forward?32u:0u};
    while(forward?at+1!=order.end():at!=order.begin()) {
        at+=forward?1:-1;
        const auto candidate=rows(*at);
        if(candidate==32 || candidate==64)
            return PatternPage{*at,!forward && candidate==64?32u:0u};
    }
    return std::nullopt;
}
