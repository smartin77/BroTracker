#include "test_framework.h"
#include "ui/text_entry_render.h"
namespace {
TextEntry::Rules Rules(std::size_t maximum=24) {
    return {maximum,[](char c){return (c>='A' && c<='Z') || (c>='a' && c<='z') || c=='_' || (c>='0' && c<='9');},
        [](const std::string& value){return value.empty()?std::string("Enter a name"):std::string{};}};
}
}
TEST_CASE(TextEntryDraftInsertionDeletionCommitAndCancel) {
    TextEntry e;std::string value="original";e.Begin(value,TextEntry::Source::Keyboard,Rules());
    CHECK(!e.overlay);e.caret=0;e.Insert("new_");CHECK_EQ(value,"original");CHECK_EQ(e.draft,"new_original");CHECK_EQ(e.caret,4u);
    e.Delete();CHECK_EQ(e.draft,"new_riginal");e.Backspace();CHECK_EQ(e.draft,"newriginal");
    e.Cancel();CHECK_EQ(e.draft,"original");CHECK_EQ(value,"original");CHECK(!e.active);
    e.Begin(value,TextEntry::Source::Mouse,Rules());e.caret=0;e.Delete();e.Insert("O");CHECK(e.Commit(value));CHECK_EQ(value,"Original");
    e.Begin("",TextEntry::Source::Keyboard,Rules(3));CHECK(!e.Commit(value));CHECK(e.active);CHECK_EQ(e.error,"Enter a name");
    e.Insert("abc");e.Insert("d");CHECK_EQ(e.draft,"abc");CHECK(!e.error.empty());
    e.caret=1;e.Insert("@bad");CHECK_EQ(e.draft,"abc");CHECK_EQ(e.caret,1u);CHECK(e.Commit(value));CHECK_EQ(value,"abc");
}
TEST_CASE(TextEntryBothLayoutsCaseAndIndependentKeyFocus) {
    TextEntry e;std::string value="saved";e.Begin("draft",TextEntry::Source::Controller,Rules());CHECK(e.overlay);
    for(bool abcd:{false,true})for(bool lower:{false,true}) {
        e.abcd=abcd;e.lower=lower;const auto layout=e.Geometry(LoadSaveNameBounds());CHECK_EQ(layout.keys.size(),60u);
        std::string letters;int backspace=0;
        for(const auto& k:layout.keys)if(((k.character>='A' && k.character<='Z') || (k.character>='a' && k.character<='z')) && k.action==0)letters+=k.character;else if(k.action==1)++backspace;
        CHECK_EQ(letters.size(),26u);CHECK_EQ(backspace,1);CHECK_EQ(layout.keys[10].character,lower?'a'+(abcd?0:16):'A'+(abcd?0:16));
        const auto caret=e.caret;const auto draft=e.draft;e.Move(1,0,layout);e.Move(0,1,layout);CHECK_EQ(e.caret,caret);CHECK_EQ(e.draft,draft);
        e.Activate({"case",2},value);e.Activate({"layout",3},value);CHECK_EQ(e.caret,caret);CHECK_EQ(e.draft,draft);
        e.Activate({"@",0,'@'},value);CHECK_EQ(e.draft,draft);CHECK_EQ(value,"saved");
    }
    e.Activate({"Home",7},value);CHECK_EQ(e.caret,0u);e.Activate({"Right",6},value);CHECK_EQ(e.caret,1u);
    e.Activate({"Left",5},value);CHECK_EQ(e.caret,0u);e.Activate({"End",8},value);CHECK_EQ(e.caret,e.draft.size());
}
TEST_CASE(TextEntryPlacementMeasuredLabelsAndFramePadding) {
    TextEntry e;e.Begin("abcdefghijklmnopqrstuvwx",TextEntry::Source::Controller,Rules());
    CHECK_EQ(e.Scroll(10),15u);e.caret=0;CHECK_EQ(e.Scroll(10),0u);
    for(auto field:{LoadSaveNameBounds(),FileBrowserBounds{100,430,200,26},FileBrowserBounds{100,220,200,26}}) {
        auto layout=e.Geometry(field);CHECK(!layout.keys.empty());CHECK(layout.bounds.x>=0);CHECK(layout.bounds.y>=0);
        CHECK(layout.bounds.x+layout.bounds.width<=640);CHECK(layout.bounds.y+layout.bounds.height<=480);
        CHECK(layout.bounds.y>=field.y+field.height || layout.bounds.y+layout.bounds.height<=field.y);
        CHECK_EQ(layout.compact,field.y==220);
        const auto face=HostBitmap::Bdf(layout.compact?"assets/fonts/terminus/ter-u12n.bdf":"assets/fonts/terminus/ter-u14b.bdf");
        for(std::size_t i=0;i<layout.keys.size();++i) {
            auto b=layout.keys[i].bounds;CHECK(HostBitmap::Measure(face,layout.keys[i].label).width<=b.width);
            for(std::size_t j=i+1;j<layout.keys.size();++j){auto c=layout.keys[j].bounds;
                CHECK(b.x+b.width+4<=c.x || c.x+c.width+4<=b.x || b.y+b.height+4<=c.y || c.y+c.height+4<=b.y);}
        }
        Framebuffer fb(640,480);fb.Clear({16,16,16});DrawTextEntry(fb,e,field);const auto b=layout.keys[0].bounds;const int y=b.y+b.height/2;
        auto pixel=[&](int x){return fb.PixelData()[y*640+x];};
        std::filesystem::create_directories("_backyard/text-entry");
        CHECK(fb.SaveBMP(std::filesystem::path("_backyard/text-entry")/(layout.compact?"compact.bmp":field.y>400?"above.bmp":"keyboard-isolated.bmp")));
        CHECK_EQ(pixel(b.x).g,255);CHECK_EQ(pixel(b.x-1).r,16);CHECK_EQ(pixel(b.x-2).r,255);CHECK_EQ(pixel(b.x-2).g,160);
    }
}

TEST_CASE(TextEntryCaretScrollAndAllFourFrameGapsRemainVisible) {
    TextEntry e;e.Begin(std::string(80,'a'),TextEntry::Source::Controller,Rules(100));
    const FileBrowserBounds field{100,34,90,26};Framebuffer fb(640,480);fb.Clear({16,16,16});
    DrawTextEntry(fb,e,field);const auto layout=e.Geometry(field);const auto b=layout.keys[0].bounds;
    auto pixel=[&](int x,int y){return fb.PixelData()[y*640+x];};
    const int cx=b.x+b.width/2,cy=b.y+b.height/2;
    CHECK_EQ(pixel(b.x-2,cy).g,160);CHECK_EQ(pixel(b.x-1,cy).r,16);
    CHECK_EQ(pixel(b.x+b.width+1,cy).g,160);CHECK_EQ(pixel(b.x+b.width,cy).r,16);
    CHECK_EQ(pixel(cx,b.y-2).g,160);CHECK_EQ(pixel(cx,b.y-1).r,16);
    CHECK_EQ(pixel(cx,b.y+b.height+1).g,160);CHECK_EQ(pixel(cx,b.y+b.height).r,16);
    const auto offset=e.Scroll(9);CHECK_EQ(offset,72u);
    CHECK_EQ(pixel(field.x+6+8*8,field.y+4).g,160);
    e.caret=0;fb.Clear({16,16,16});DrawTextEntry(fb,e,field);CHECK_EQ(pixel(field.x+6,field.y+4).g,160);
}

TEST_CASE(TextEntrySquareSelectorPreservesRoundedKeysAndOnePixelGap) {
    TextEntry e;e.Begin("draft",TextEntry::Source::Controller,Rules());
    const FileBrowserBounds field=LoadSaveNameBounds();
    for(auto placement:{field,FileBrowserBounds{100,220,200,26}}) {
        const auto layout=e.Geometry(placement);
        for(std::size_t selected:{std::size_t(0),std::size_t(50),std::size_t(57)}) {
            e.selected=selected;Framebuffer fb(640,480);fb.Clear({16,16,16});DrawTextEntry(fb,e,placement);
            const auto b=layout.keys[selected].bounds;
            auto color=[&](int x,int y,int r,int g,int blue){const auto c=fb.PixelData()[y*640+x];CHECK_EQ(c.r,r);CHECK_EQ(c.g,g);CHECK_EQ(c.b,blue);};
            // Every selector edge, including all four corners, is square and orange.
            for(int x=b.x-2;x<=b.x+b.width+1;++x){color(x,b.y-2,255,160,64);color(x,b.y+b.height+1,255,160,64);}
            for(int y=b.y-2;y<=b.y+b.height+1;++y){color(b.x-2,y,255,160,64);color(b.x+b.width+1,y,255,160,64);}
            for(int x=b.x-1;x<=b.x+b.width;++x){color(x,b.y-1,16,16,16);color(x,b.y+b.height,16,16,16);}
            for(int y=b.y-1;y<=b.y+b.height;++y){color(b.x-1,y,16,16,16);color(b.x+b.width,y,16,16,16);}
            // Ordinary key corners remain rounded, independently of selection.
            color(b.x,b.y,16,16,16);color(b.x+b.width/2,b.y,0,255,255);
        }
    }
}
TEST_CASE(TextEntryOkCancelUseTealButtonsAndNeverOrangeFrames) {
    TextEntry e;
    for(auto source:{TextEntry::Source::Keyboard,TextEntry::Source::Controller}) {
        e.Begin("draft",source,Rules());
        for(auto placement:{LoadSaveNameBounds(),FileBrowserBounds{100,220,200,26}}) {
            const auto layout=e.Geometry(placement);
            const auto ok=layout.keys.size()-2,cancel=layout.keys.size()-1;
            for(auto selected:{ok,cancel}) {
                e.selected=selected;Framebuffer fb(640,480);fb.Clear({16,16,16});DrawTextEntry(fb,e,placement);
                for(auto index:{ok,cancel}) {
                    const auto b=layout.keys[index].bounds;
                    auto color=[&](int x,int y,int r,int g,int blue){const auto c=fb.PixelData()[y*640+x];CHECK_EQ(c.r,r);CHECK_EQ(c.g,g);CHECK_EQ(c.b,blue);};
                    for(int y=b.y-2;y<b.y+b.height+2;++y)for(int x=b.x-2;x<b.x+b.width+2;++x) {
                        const auto c=fb.PixelData()[y*640+x];CHECK(!(c.r==255 && c.g==160 && c.b==64));
                    }
                    color(b.x,b.y,0,255,255); // Action-button corners are square.
                    color(b.x+1,b.y+1,0,index==selected?106:40,index==selected?106:40);
                    unsigned text_pixels=0;
                    for(int y=b.y+2;y<b.y+b.height-2;++y)for(int x=b.x+2;x<b.x+b.width-2;++x) {
                        const auto c=fb.PixelData()[y*640+x];
                        if(c.r==255 && c.g==255 && c.b==255)++text_pixels;
                    }
                    CHECK(text_pixels>0);
                }
                std::filesystem::create_directories("_backyard/text-entry-visual");
                CHECK(fb.SaveBMP(std::filesystem::path("_backyard/text-entry-visual")/
                    (std::string(source==TextEntry::Source::Controller?"overlay":"ordinary")+
                     (layout.compact?"-compact":"")+(selected==ok?"-ok.bmp":"-cancel.bmp"))));
            }
        }
    }
}
