#pragma once
// Approved Pattern geometry and shipped artwork, independent of production layout helpers.
#include "test_framework.h"
#include "ui/text_renderer.h"
#include "ui/bitmap_font.h"
#include <cstring>
#include <cstdlib>
namespace PatternRenderReference {
inline constexpr Color background{16,16,16},purple{130,130,196},turquoise{76,195,201};
inline bool SameRect(const Framebuffer& a,const Framebuffer& b,int x,int y,int width,int height) {
    for(int row=y;row<y+height;++row)
        if(std::memcmp(a.PixelData()+row*a.Width()+x,b.PixelData()+row*b.Width()+x,width*sizeof(Color)))return false;
    return true;
}
inline bool Is(Color a,Color b) {return a.r==b.r&&a.g==b.g&&a.b==b.b;}
inline const HostBitmap::Face& ChannelFace() {
    static const auto face=HostBitmap::Bdf("assets/fonts/terminus/ter-u14b.bdf");
    return face;
}
inline void ChannelNumber(Framebuffer& fb,unsigned channel) {
    const auto& face=ChannelFace();
    CHECK_EQ(face.cell,8);CHECK_EQ(face.line,14);CHECK(face.Find('1'+channel));
    HostBitmap::Text(fb,face,30+53*channel+(53-face.cell)/2,
        29+(26-face.line)/2+face.ascent,std::to_string(channel+1),purple);
}
inline void Counter(Framebuffer& fb,const std::string& text) {
    static const auto face=HostBitmap::Bdf("assets/fonts/terminus/ter-u12n.bdf");
    CHECK_EQ(face.cell,6);CHECK_EQ(face.line,12);
    HostBitmap::Text(fb,face,(29-HostBitmap::Measure(face,text).width)/2,
        29+(26-face.line)/2+face.ascent,text,turquoise);
}
// Literal 640px anchors for the shared header and PAT indicator.
inline void Header(Framebuffer& fb,const std::string& title,const std::string& tempo,
                   bool pending=false,bool playing=false) {
    fb.Clear(background);fb.Rectangle(0,0,640,26,{64,64,64});
    DrawText(fb,7,9,"TUNE:",purple);
    DrawClippedText(fb,43,9,449-43,title,{255,255,255});
    DrawFixedText(fb,453,9,"BPM:",purple);
    DrawFixedText(fb,477,9,tempo,pending?Color{255,160,64}:Color{255,255,255});
    DrawFixedText(fb,519,9,"PAT:",purple);
    DrawFixedText(fb,543,9,"01",{255,255,255});
    DrawFixedText(fb,561,9,"POS:",purple);
    DrawFixedText(fb,585,9,"01",{255,255,255});
    const Color ink=playing?Color{0,0,0}:turquoise;
    if(playing)fb.FilledRectangle(603,1,36,24,turquoise);
    for(int y=10;y<=16;++y)fb.HorizontalLine(609,612-std::abs(y-13),y,ink);
    DrawFixedText(fb,617,9,"PAT",ink);
}
}
