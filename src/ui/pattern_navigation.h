#pragma once

enum class PatternNavigation { None, PreviousPattern, NextPattern };

constexpr PatternNavigation PatternNavigationDirection(bool forward) noexcept {
    return forward ? PatternNavigation::NextPattern : PatternNavigation::PreviousPattern;
}
