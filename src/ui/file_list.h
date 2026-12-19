#pragma once
#include "bitmap_font.h"
#include "storage_location.h"
#include "core/constants.h"
#include "pattern_grid.h"
#include <optional>

// Presentation only: usable by any host file browser, independent of LIST/storage.
struct FileListView {
    static constexpr unsigned visible_rows=6;
    std::vector<std::string> names;
    unsigned selected=0,first=0,rows=visible_rows;
    void KeepVisible() {
        if(selected<first)first=selected;
        else if(selected>=first+rows)first=selected-rows+1;
    }
    void Move(std::int64_t steps) {
        if(names.empty())return;
        const auto current=std::int64_t(selected);
        const auto last=std::int64_t(names.size()-1);
        selected=unsigned(current+std::clamp(steps,-current,last-current));
        if(rows==visible_rows)first=(selected/visible_rows)*visible_rows;else KeepVisible();
    }
    bool Highlight(unsigned index) {
        if(index>=names.size())return false;
        selected=index;KeepVisible();return true;
    }
    struct Scroll {unsigned offset,length;};
    Scroll Indicator(unsigned height)const {
        if(names.empty())return {0,0};
        if(names.size()<=rows)return {0,height};
        const auto visible=std::min<std::size_t>(rows,names.size()-first);
        const unsigned offset=unsigned(height*first/names.size());
        const unsigned end=unsigned(height*(first+visible)/names.size());
        return {offset,std::max(1u,end-offset)};
    }
};
struct FileListArea {
    int left,top,width,row_height;
    unsigned rows;
    std::optional<unsigned> EntryAt(const FileListView& view,int x,int y) const {
        if(x<left || x>=left+width || y<top)return {};
        const auto row=unsigned((y-top)/row_height);
        const auto entry=view.first+row;
        if(row>=rows || entry>=view.names.size())return {};
        return entry;
    }
};
// Sample Browser owns the complete viewport: one directory line, list, one status line.
constexpr unsigned kSampleBrowserLineHeight=18;
constexpr unsigned SampleBrowserRows(unsigned height,unsigned header_lines=1) {
    return height>(header_lines+1)*kSampleBrowserLineHeight?(height-(header_lines+1)*kSampleBrowserLineHeight)/kSampleBrowserLineHeight:1;
}
// Terminus 14 is fixed-width with an eight-pixel cell.
constexpr unsigned SampleBrowserColumns(int width) {
    constexpr int cell_width=8;
    return std::max(1,(width-8)/cell_width);
}
struct FileBrowserBounds {
    int x=0,y=0,width=SCREEN_WIDTH,height=SCREEN_HEIGHT;
    bool Contains(int px,int py)const {return px>=x && px<x+width && py>=y && py<y+height;}
};
inline FileListArea FileBrowserListArea(const std::string& directory,FileBrowserBounds bounds={}) {
    const auto columns=SampleBrowserColumns(bounds.width);
    const auto lines=std::max<std::size_t>(1,(StorageLocationLabel(directory).size()+columns-1)/columns);
    return {bounds.x,bounds.y+int(lines*kSampleBrowserLineHeight),bounds.width-6,kSampleBrowserLineHeight,SampleBrowserRows(bounds.height,lines)};
}
inline FileListArea SampleBrowserListArea(const std::string& directory,int width=SCREEN_WIDTH,int height=SCREEN_HEIGHT) {
    return FileBrowserListArea(directory,{0,0,width,height});
}
constexpr int kLoadSaveActionLeft=9,kLoadSaveActionTop=72,kLoadSaveActionWidth=146,kLoadSaveActionHeight=26,kLoadSaveActionStep=34;
constexpr int kLoadSaveTextTop=40,kLoadSaveBrowserTop=kLoadSaveTextTop+28;
enum class LoadSaveSection { Actions, Browser, Name, Filter };
inline FileBrowserBounds LoadSaveBrowserBounds() {return {176,kLoadSaveBrowserTop,int(SCREEN_WIDTH)-184,int(SCREEN_HEIGHT)-26-kLoadSaveBrowserTop};}
inline FileBrowserBounds LoadSaveFilterBounds() {return {176,int(SCREEN_HEIGHT)-26,int(SCREEN_WIDTH)-184,int(kSampleBrowserLineHeight)};}
inline FileBrowserBounds LoadSaveCheckboxBounds() {
    const auto row=LoadSaveFilterBounds();return {row.x+2,row.y+3,12,12};
}
inline FileBrowserBounds LoadSaveFilterFocusBounds() {
    const auto box=LoadSaveCheckboxBounds();return {box.x-1,box.y-1,box.width+2,box.height+2};
}
inline FileBrowserBounds LoadSaveActionsBounds() {return {kLoadSaveActionLeft-1,kLoadSaveActionTop-1,kLoadSaveActionWidth+2,7*kLoadSaveActionStep+kLoadSaveActionHeight+2};}
inline FileBrowserBounds LoadSaveNameBounds() {return {218,kLoadSaveTextTop-6,int(SCREEN_WIDTH)-226,26};}
// Shared Name editor key metrics and its ordinary OK/Cancel pair layout.
struct TextEntryKeyMetrics {
    int width,height,gap=6;
    explicit TextEntryKeyMetrics(bool compact):width(compact?24:28),height(compact?20:24){}
    int ButtonWidth()const {return 2*(width+gap)-gap;}
};
inline FileBrowserBounds TextEntryButtonBounds(int left,int top,bool ok,bool compact=false) {
    const TextEntryKeyMetrics m(compact);
    return {left+(ok?0:m.ButtonWidth()+m.gap),top,m.ButtonWidth(),m.height};
}
inline FileBrowserBounds TuneSavePanelBounds() {
    const auto b=LoadSaveBrowserBounds();
    const int height=std::min(b.height-16,280);
    return {b.x+8,b.y+(b.height-height)/2,b.width-16,height};
}
inline FileBrowserBounds TuneSaveButtonBounds(bool ok) {
    const auto p=TuneSavePanelBounds();
    const TextEntryKeyMetrics m(false);
    return TextEntryButtonBounds(p.x+(p.width-2*m.ButtonWidth()-m.gap)/2,
        p.y+p.height-16-m.height,ok);
}
inline FileListArea PatternLoadListArea() {return FileBrowserListArea("/",LoadSaveBrowserBounds());}
inline void DrawFileBrowser(Framebuffer& fb,FileListView view,const std::string& directory,const std::string& status,FileBrowserBounds bounds={}) {
    static const auto face=HostBitmap::Bdf("assets/fonts/terminus/ter-u14n.bdf");
    constexpr Color text{225,225,225},highlight{153,153,153},ink{16,16,16},border{130,130,196};
    const auto area=FileBrowserListArea(directory,bounds);
    const auto columns=SampleBrowserColumns(bounds.width);
    const auto location=StorageLocationLabel(directory);
    const int top=area.top,bottom=bounds.y+bounds.height-kSampleBrowserLineHeight,right=bounds.x+bounds.width;
    for(unsigned i=0;i<unsigned(top-bounds.y)/kSampleBrowserLineHeight;++i)HostBitmap::Text(fb,face,bounds.x+4,bounds.y+i*kSampleBrowserLineHeight+2+face.ascent,location.substr(i*columns,columns),text);
    fb.HorizontalLine(bounds.x,right-1,top-1,border);fb.HorizontalLine(bounds.x,right-1,bottom,border);
    view.rows=area.rows;view.KeepVisible();
    const auto scroll=view.Indicator(std::max(0,bottom-top));
    if(!view.names.empty())fb.FilledRectangle(right-4,top+scroll.offset,2,scroll.length,text);
    for(unsigned row=0;row<view.rows && view.first+row<view.names.size();++row) {
        const auto item=view.first+row;const int y=top+row*kSampleBrowserLineHeight;
        const bool selected=item==view.selected;
        if(selected)fb.FilledRectangle(area.left,y,area.width,area.row_height,highlight);
        HostBitmap::Text(fb,face,bounds.x+4,y+2+face.ascent,view.names[item].substr(0,(bounds.width-12)/face.cell),selected?ink:text);
    }
    HostBitmap::Text(fb,face,bounds.x+4,bottom+2+face.ascent,status.substr(0,columns),text);
}
inline void DrawSampleBrowser(Framebuffer& fb,FileListView view,const std::string& directory,const std::string& status) {
    DrawFileBrowser(fb,std::move(view),directory,status,{0,0,int(fb.Width()),int(fb.Height())});
}
