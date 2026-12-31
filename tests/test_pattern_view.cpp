#include "test_framework.h"
#include "pattern_render_reference.h"
#include "ui/pattern_screen.h"
#include "core/note_formatter.h"
#include "ui/editor_repeat.h"
#include "ui/navigation_repeat.h"
#include <cstring>

namespace {
std::optional<LivePlaybackView> PatternView(unsigned rows=32) {
    LivePlaybackView view;
    view.telemetry_available=true; view.position.rows=rows; view.position.channels=2;
    view.position.version=2;
    BroTracker::DevicePatternSnapshot snapshot;
    snapshot.transfer_id=1; snapshot.tempo_hundredths=12500;
    snapshot.pattern.active_rows=rows; snapshot.pattern.active_channels=2;
    snapshot.pattern.cells[0][0]={60,0};
    snapshot.pattern.cells[31][0]={62,1};
    snapshot.pattern.cells[1][0]={NOTE_OFF,255};
    snapshot.pattern.note_off_timing[1][0]=BroTracker::NoteOffTiming::EndOfPosition;
    snapshot.pattern.cells[2][0]={NOTE_OFF,255};
    view.device_pattern=snapshot;return view;
}
void Position(std::optional<LivePlaybackView>& view,unsigned row,unsigned loop=0,bool paused=false) {
    auto& p=view->position;view->fresh=true;
    p.running=!paused;p.paused=paused;p.valid=true;p.row=row;p.loop=loop;
    p.tick=(loop*p.rows+row)*96+17;
}
void Glyph(const Framebuffer& actual,unsigned row,unsigned channel,bool instrument,
    const std::string& text,Color ink) {
    Framebuffer expected(18,9);expected.Clear({16,16,16});
    DrawFixedText(expected,0,0,text,ink);
    bool painted=false;
    for(int y=0;y<9;++y)for(int x=0;x<(instrument?12:18);++x) {
        const auto& a=actual.PixelData()[(64+13*row+y)*640+38+53*channel+(instrument?24:0)+x];
        const auto& b=expected.PixelData()[y*18+x];
        CHECK(PatternRenderReference::Is(a,b));painted|=b.r!=16||b.g!=16||b.b!=16;
    }
    CHECK(painted);
}
}
TEST_CASE(NativePatternRendersAllRowsWithConfiguredNumberingAndBeatInk) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    auto live=PatternView();
    LocalPatternEditor editor;editor.Sync(live);
    Framebuffer fb(640,480);
    Tune tune;Pattern unused;
    for(auto mode:{BroTracker::RowNumbering::D1,BroTracker::RowNumbering::D0,
                   BroTracker::RowNumbering::H1,BroTracker::RowNumbering::H0}) {
        HostPanelInformation host;host.row_numbering=mode;
        RenderMainScreen(fb,tune,unused,live,&editor,host);
        const bool hex=mode==BroTracker::RowNumbering::H1||mode==BroTracker::RowNumbering::H0;
        const bool one=mode==BroTracker::RowNumbering::D1||mode==BroTracker::RowNumbering::H1;
        for(unsigned row=0;row<32;++row) {
            char number[8];std::snprintf(number,sizeof(number),hex?"%02X":"%02u",row+unsigned(one));
            Framebuffer expected=fb;
            expected.FilledRectangle(1,64+13*row,27,9,{16,16,16});
            DrawFixedText(expected,8,64+13*row,number,row%4?Color{78,78,118}:Color{130,130,196});
            CHECK(PatternRenderReference::SameRect(fb,expected,1,64+13*row,27,9));
        }
    }
    Glyph(fb,0,0,false,"C-3",{255,255,255});
    Glyph(fb,31,0,false,"D-3",{208,208,208});
    Glyph(fb,1,0,true,"_",{130,130,196});
    Glyph(fb,2,0,true,"\xC2\xAF",{130,130,196});
}

TEST_CASE(NativePatternPlaybackRibbonDoesNotMoveTheEditCursor) {
    auto live=PatternView();
    LocalPatternEditor editor;editor.Sync(live);
    editor.RestoreCursor({15,1,EditField::Instrument});
    for(unsigned row : {31u,0u,23u}) {
        Position(live,row);
        editor.Sync(live);
        const auto display=ResolvePatternDisplay(live);
        CHECK(display.playback_highlight);
        CHECK_EQ(display.row,row);
        CHECK_EQ(editor.Cursor().row,15u);
        CHECK_EQ(editor.Cursor().channel,1u);
        CHECK_EQ(editor.Cursor().field,EditField::Instrument);
    }
    Position(live,23,1,true);editor.Sync(live);
    CHECK(!ResolvePatternDisplay(live).playback_highlight);
    Position(live,23,1);editor.Sync(live);
    CHECK_EQ(ResolvePatternDisplay(live).row,23u);
    live->fresh=false;
    CHECK(!ResolvePatternDisplay(live).playback_highlight);
    auto legacy=PatternView(64);
    LocalPatternEditor unsupported;unsupported.Sync(legacy);
    CHECK(!unsupported.Ready());
}

TEST_CASE(NativePatternPlayingWrapAndBeatNavigationKeepHeaderAndCellIdentity) {
    auto live=PatternView();Position(live,0);
    LocalPatternEditor editor;editor.Sync(live);
    editor.RestoreCursor({0,1,EditField::Instrument});
    CHECK(editor.Apply(EditorAction::Up));CHECK_EQ(editor.Cursor().row,31u);
    CHECK(editor.Apply(EditorAction::Down));CHECK_EQ(editor.Cursor().row,0u);
    CHECK(editor.Apply(EditorAction::NextBeat));CHECK_EQ(editor.Cursor().row,4u);
    CHECK(editor.Apply(EditorAction::PreviousBeat));CHECK_EQ(editor.Cursor().row,0u);
    CHECK(editor.Apply(EditorAction::PreviousBeat));CHECK(editor.Cursor().header);
    CHECK(editor.Apply(EditorAction::Down));CHECK_EQ(editor.Cursor().row,0u);
    CHECK_EQ(editor.Cursor().channel,1u);
    CHECK_EQ(editor.Cursor().field,EditField::Instrument);
}

TEST_CASE(NativePatternActivationPreservesCursorAndCancelsHeldEdits) {
    auto live=PatternView();
    LocalPatternEditor editor;editor.Sync(live);
    editor.RestoreCursor({31,0,EditField::Note});
    EditorRepeat repeat;
    CHECK(repeat.Begin(EditorAction::Increment,0,editor));
    editor.ResetContext(true);
    editor.Sync(live);
    CHECK_EQ(editor.Cursor().row,31u);
    CHECK(!repeat.Tick(400,true,editor));
    CHECK_EQ(editor.Draft()->cells[31][0].note,62u);
}

TEST_CASE(PlayingWrapDoesNotChangePausedStoppedOrSixteenRowNavigation) {
    for (bool paused : {false, true}) {
        auto view = PatternView();
        if (paused) Position(view, 31, 0, true);
        LocalPatternEditor editor;
        editor.Sync(view);
        editor.RestoreCursor({31, 0, EditField::Note});
        CHECK(!editor.Apply(EditorAction::Down));
        CHECK_EQ(editor.Cursor().row, 31u);
        CHECK(editor.Apply(EditorAction::PreviousBeat));
        CHECK_EQ(editor.Cursor().row, 28u);
    }
    auto view = PatternView(16);
    Position(view, 0);
    LocalPatternEditor editor;
    editor.Sync(view);
    CHECK(editor.Apply(EditorAction::Up));
    CHECK(editor.Cursor().header);
    CHECK(editor.Apply(EditorAction::Down));
    editor.RestoreCursor({15, 0, EditField::Note});
    CHECK(!editor.Apply(EditorAction::Down));
    CHECK_EQ(editor.Cursor().row, 15u);
}

TEST_CASE(PatternHeaderInvertsVerifiedPlayingItemAtCompactPATCoordinates) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    auto live=PatternView();
    LocalPatternEditor editor;editor.Sync(live);
    Tune tune; Pattern pattern;
    HostPanelInformation host;
    host.btt_pattern_id=2;
    host.btt_displayed_pattern=303;
    Framebuffer normal(640,480), active(640,480), inactive(640,480), expected(640,480);
    live->device_playing=true;
    RenderMainScreen(normal,tune,pattern,live,&editor,host); // Playing identity unknown.
    live->playing_tune_pattern=2; // An ordinal match grants no inversion.
    RenderMainScreen(inactive,tune,pattern,live,&editor,host);
    CHECK(PatternRenderReference::SameRect(normal,inactive,0,0,640,26));
    live->playing_tune_pattern=303;
    RenderMainScreen(active,tune,pattern,live,&editor,host);
    constexpr int item_x=509, item_width=46, mode_x=603;
    constexpr Color inverse{76,195,201};
    expected.FilledRectangle(item_x,3,item_width,20,inverse);
    DrawFixedText(expected,item_x+6,9,"PAT:02",{0,0,0});
    CHECK(PatternRenderReference::SameRect(active,expected,item_x,3,item_width,20));
    CHECK(PatternRenderReference::SameRect(active,normal,0,0,item_x,26));
    CHECK(PatternRenderReference::SameRect(active,normal,item_x+item_width,0,640-item_x-item_width,26));
    live->device_playing=false;
    RenderMainScreen(inactive,tune,pattern,live,&editor,host);
    CHECK(PatternRenderReference::SameRect(normal,inactive,0,0,mode_x,26));
    for(int row : {1,2,23,24}) CHECK(PatternRenderReference::SameRect(active,inactive,0,row,640,1));
    for(int row : {3,22})
        CHECK(PatternRenderReference::Is(active.PixelData()[row*640+mode_x],inverse));
    for(int x : {503,504,505,506,507,508,555,556,557,558,559,560,597,598,599,600,601,602})
        CHECK(PatternRenderReference::Is(active.PixelData()[13*640+x],PatternRenderReference::background));
}

