#pragma once
#include "text_entry.h"
#include "bitmap_font.h"
#include <cmath>
inline void TextEntryOutline(Framebuffer& fb,FileBrowserBounds b,Color color,int radius) {
    for(int y=0;y<b.height;++y)for(int x=0;x<b.width;++x) {
        auto inside=[&](int px,int py,int inset){
            if(px<inset || py<inset || px>=b.width-inset || py>=b.height-inset)return false;
            const int r=std::max(0,radius-inset);
            const int cx=std::clamp(px,inset+r,b.width-inset-r-1),cy=std::clamp(py,inset+r,b.height-inset-r-1);
            return (px-cx)*(px-cx)+(py-cy)*(py-cy)<=r*r;
        };
        if(inside(x,y,0) && !inside(x,y,1))fb.SetPixel(b.x+x,b.y+y,color);
    }
}
inline const HostBitmap::Face& TextEntryButtonFace(bool compact=false) {
    static const auto bold=HostBitmap::Bdf("assets/fonts/terminus/ter-u14b.bdf");
    static const auto small=HostBitmap::Bdf("assets/fonts/terminus/ter-u12n.bdf");
    return compact?small:bold;
}
inline void DrawTextEntryButton(Framebuffer& fb,FileBrowserBounds b,const std::string& label,
    bool selected,bool compact=false,bool enabled=true) {
    const auto& face=TextEntryButtonFace(compact);
    // Owner-selected fixed muted teal fills shared with the Name editor.
    constexpr Color button_default{0,40,40},button_focused{0,106,106};
    fb.FilledRectangle(b.x+1,b.y+1,b.width-2,b.height-2,selected?button_focused:button_default);
    fb.Rectangle(b.x,b.y,b.width,b.height,Color{0,255,255});
    HostBitmap::Text(fb,face,b.x+(b.width-HostBitmap::Measure(face,label).width)/2,
        b.y+(b.height-face.line)/2+face.ascent,label,enabled?Color{255,255,255}:Color{96,96,96});
}
inline void DrawTextEntry(Framebuffer& fb,const TextEntry& edit,FileBrowserBounds field) {
    if(!edit.active)return;
    const Color cyan{0,255,255},orange{255,160,64},white{255,255,255},dim{96,96,96},bg{16,16,16};
    const auto layout=edit.Geometry(field,fb.Width(),fb.Height());
    static const auto bold=HostBitmap::Bdf("assets/fonts/terminus/ter-u14b.bdf");
    static const auto small=HostBitmap::Bdf("assets/fonts/terminus/ter-u12n.bdf");
    const auto& face=layout.compact?small:bold;
    const int cell=layout.compact?6:8;
    fb.FilledRectangle(layout.bounds.x,layout.bounds.y,layout.bounds.width,layout.bounds.height,bg);
    for(std::size_t i=0;i<layout.keys.size();++i) {
        const auto& key=layout.keys[i];auto b=key.bounds;
        const bool enabled=key.action!=0?key.action!=4 || edit.Accepts(' '):edit.Accepts(key.character);
        const bool button=key.action==10 || key.action==11;
        const bool selected=i==edit.selected;
        if(button) {
            DrawTextEntryButton(fb,b,key.label,selected,layout.compact,enabled);
            continue;
        } else {
            TextEntryOutline(fb,b,cyan,std::min(b.width,b.height)*15/100);
            if(selected)fb.Rectangle(b.x-2,b.y-2,b.width+4,b.height+4,orange);
        }
        const auto label=key.action==2?(edit.lower?"abc/ABC":"ABC/abc"):key.label;
        HostBitmap::Text(fb,face,b.x+(b.width-HostBitmap::Measure(face,label).width)/2,b.y+(b.height-face.line)/2+face.ascent,label,enabled?white:dim);
    }
    HostBitmap::Text(fb,small,layout.bounds.x+4,layout.bounds.y+layout.bounds.height-4,edit.error.empty()?"Tab: OK/Cancel | Enter: selected | Esc/B: Cancel":edit.error,white);
    fb.FilledRectangle(field.x+2,field.y+2,field.width-4,field.height-4,bg);
    const std::size_t columns=std::max(1,(field.width-12)/cell),offset=edit.Scroll(columns);
    HostBitmap::Text(fb,face,field.x+6,field.y+(field.height-face.line)/2+face.ascent,edit.draft.substr(offset,columns),white);
    const int x=field.x+6+int(edit.caret-offset)*cell;
    fb.VerticalLine(x,field.y+4,field.y+field.height-5,orange);
}
