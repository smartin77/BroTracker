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
                   bool pending=false,bool playing=false,bool auxiliary=false) {
    fb.Clear(background);fb.Rectangle(0,0,640,26,{64,64,64});
    const auto text=[&](int x,const std::string& value,Color color) {
        if(auxiliary) {
            const auto& face=HostBitmap::SmallTerminus();
            HostBitmap::Text(fb,face,x,8+face.ascent,value,color);
        }else DrawFixedText(fb,x,9,value,color);
    };
    if(auxiliary){text(7,"TUNE:",purple);text(43,title,{255,255,255});}
    else {DrawText(fb,7,9,"TUNE:",purple);DrawClippedText(fb,43,9,439-43,title,{255,255,255});}
    text(443,"BPM:",purple);
    text(467,tempo,pending?Color{255,160,64}:Color{255,255,255});
    text(515,"PAT:",purple);
    text(539,"01",{255,255,255});
    text(561,"POS:",purple);
    text(585,"01",{255,255,255});
    const Color ink=playing?Color{0,0,0}:turquoise;
    if(playing)fb.FilledRectangle(603,3,36,20,turquoise);
    for(int y=10;y<=16;++y)fb.HorizontalLine(609,612-std::abs(y-13),y,ink);
    text(617,"PAT",ink);
}
}
