#pragma once
#include <filesystem>
#include <memory>
#include <vector>
class Framebuffer;
// UI-thread-only CPU SVG. Load once; retain vector geometry, rasterize during Draw.
// Supports the NanoSVG subset, including paths, fills, strokes and alpha.
class SvgImage {
public:
    SvgImage();
    ~SvgImage();
    SvgImage(const SvgImage&)=delete;
    SvgImage& operator=(const SvgImage&)=delete;
    bool Load(const std::filesystem::path& path) noexcept;
    bool Loaded() const noexcept;
    // Aspect-preserving fit centered in the requested box, clipped to framebuffer.
    // Source-over blends straight RGBA; failure/missing artwork leaves pixels alone.
    bool Draw(Framebuffer& target,int x,int y,int width,int height) const noexcept;
private:
    struct Data;
    std::unique_ptr<Data> data_;
};

// Native-size PNG artwork. Decode once on load; Draw only blends cached RGBA.
class PngImage {
public:
    bool Load(const std::filesystem::path& path) noexcept;
    int Width() const noexcept { return width_; }
    int Height() const noexcept { return height_; }
    bool Draw(Framebuffer& target,int x,int y) const noexcept;
private:
    int width_=0,height_=0;
    std::vector<unsigned char> rgba_;
};
