/*
 * BroTracker
 *
 * Description: SDL2 framebuffer presentation backend.
 *
 * Copyright (C) smARTin and BroTracker contributors
 * License: GPL-3.0
 */

#pragma once

#include <cstdint>

#include <ui/display_backend.h>

struct SDL_Renderer;
struct SDL_Texture;
struct SDL_Window;

class SdlDisplayBackend final : public DisplayBackend
{
public:
    explicit SdlDisplayBackend(const char* title = "BroTracker", bool fullscreen = true)
        : title_(title), fullscreen_(fullscreen) {}
    ~SdlDisplayBackend() override;

    SdlDisplayBackend(const SdlDisplayBackend&) = delete;
    SdlDisplayBackend& operator=(const SdlDisplayBackend&) = delete;

    bool Initialize(
        std::uint32_t width,
        std::uint32_t height) override;

    bool Present(
        const Framebuffer& framebuffer) override;

    bool MouseEventToFramebuffer(int x,int y,int& fx,int& fy) const;
#ifdef _WIN32
    // Windows host-local preferences may place the hidden window before its first show.
    void BeforeShow(void (*hook)(SDL_Window*,void*),void* context) { before_show_=hook;placement_context_=context; }
    SDL_Window* Window() const { return window_; }
#endif

private:
    void Shutdown();

    const char* title_;
    bool fullscreen_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    bool video_initialized_ = false;
#ifdef _WIN32
    void (*before_show_)(SDL_Window*,void*) = nullptr;
    void* placement_context_ = nullptr;
#endif
};
