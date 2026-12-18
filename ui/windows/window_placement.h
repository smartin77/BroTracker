#pragma once
#include "window_placement_policy.h"
#include <filesystem>
#include <cstdio>
struct SDL_Window;
namespace BroTracker {
bool ReadWindowPlacement(const std::filesystem::path&,WindowPlacementRecord&);
bool WriteWindowPlacement(const std::filesystem::path&,const WindowPlacementRecord&);
class WindowsWindowPlacement {
    std::filesystem::path path_;
    FILE* log_;
    bool enabled_,have_normal_=false;
    WindowPlacementRecord normal_;
public:
    WindowsWindowPlacement(std::filesystem::path path,FILE* log,bool enabled)
        :path_(std::move(path)),log_(log),enabled_(enabled){}
    void BeforeShow(SDL_Window*);
    void Observe(SDL_Window*);
    void Save();
};
}
