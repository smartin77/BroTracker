#pragma once
// Approved Pattern geometry and shipped artwork, independent of production layout helpers.
#include "test_framework.h"
#include "ui/text_renderer.h"
#include "ui/bitmap_font.h"
#include <cstring>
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
// Two-digit POS/PAT, six-cell BPM reserve, no performance field. Literal approved anchors.
inline void Header(Framebuffer& fb,const std::string& title,const std::string& tempo,bool pending=false) {
    fb.Clear(background);fb.Rectangle(0,0,640,26,{64,64,64});
    DrawText(fb,7,9,"TUNE:",purple);
    DrawClippedText(fb,43,9,485-43,title,{255,255,255});
    DrawFixedText(fb,489,9,"BPM:",purple);
    DrawFixedText(fb,513,9,tempo,pending?Color{255,160,64}:Color{255,255,255});
    DrawFixedText(fb,555,9,"POS:",purple);DrawFixedText(fb,579,9,"01",{255,255,255});
    DrawFixedText(fb,597,9,"PAT:",purple);DrawFixedText(fb,621,9,"01",{255,255,255});
}
}
