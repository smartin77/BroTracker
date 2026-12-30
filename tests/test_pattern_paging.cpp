#include "test_framework.h"
#include "pattern_render_reference.h"
#include "ui/pattern_screen.h"
#include "core/note_formatter.h"
#include "ui/editor_repeat.h"
#include "ui/navigation_repeat.h"
#include "ui/pattern_navigation.h"
#include <cstring>
#include <cstdlib>
#include <fstream>
#include "../tools/btt/standalone_pattern.h"
#include "ui/btt_working_tune.h"

namespace {
std::optional<LivePlaybackView> PageView(unsigned rows=64) {
    LivePlaybackView view;
    view.telemetry_available=true; view.position.rows=rows; view.position.channels=2;
    view.position.version=2;
    BroTracker::DevicePatternSnapshot snapshot;
    snapshot.transfer_id=1; snapshot.tempo_hundredths=12500;
    snapshot.pattern.active_rows=rows; snapshot.pattern.active_channels=2;
    snapshot.pattern.cells[0][0]={60,0};
    snapshot.pattern.cells[31][0]={62,1};
    if(rows==64) {
        snapshot.pattern.cells[32][0]={69,2};
        snapshot.pattern.cells[33][0]={NOTE_OFF,255};
        snapshot.pattern.note_off_timing[33][0]=BroTracker::NoteOffTiming::EndOfPosition;
        snapshot.pattern.cells[34][0]={NOTE_OFF,255};
        snapshot.pattern.cells[63][0]={71,3};
    }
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
TEST_CASE(PatternPagesRenderDistinctAbsoluteCellsNumbersAndOffTiming) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    auto view=PageView();LocalPatternEditor editor;editor.Sync(view);
    editor.RestoreCursor({4,1,EditField::Instrument});
    Framebuffer fb(640,480),first(640,480);Tune tune;Pattern unused;
    RenderMainScreen(first,tune,unused,view,&editor);
    Glyph(first,0,0,false,"C-3",{255,255,255});
    Glyph(first,31,0,false,"D-3",{208,208,208});
    for(auto label:{std::pair<unsigned,const char*>{0,"01"},{31,"32"}}) {
        Framebuffer expected=first;
        expected.FilledRectangle(1,64+13*label.first,27,9,{16,16,16});
        DrawFixedText(expected,8,64+13*label.first,label.second,
            label.first?Color{78,78,118}:Color{130,130,196});
        CHECK(PatternRenderReference::SameRect(first,expected,1,64+13*label.first,27,9));
    }

    CHECK(editor.Apply(EditorAction::NextPage));CHECK_EQ(editor.PageStart(),32u);
    CHECK_EQ(editor.Cursor().row,36u);CHECK_EQ(editor.Cursor().channel,1u);
    CHECK(editor.Cursor().field==EditField::Instrument);
    RenderMainScreen(fb,tune,unused,view,&editor);
    Glyph(fb,0,0,false,"A-3",{255,255,255});Glyph(fb,0,0,true,"03",{174,174,232});
    Glyph(fb,1,0,true,"_",{130,130,196});Glyph(fb,2,0,true,"\xC2\xAF",{130,130,196});
    Glyph(fb,31,0,false,"B-3",{208,208,208});Glyph(fb,31,0,true,"04",{130,130,196});
    // Independent row-label oracle, including both page boundaries and final row.
    for(auto mode:{BroTracker::RowNumbering::D1,BroTracker::RowNumbering::D0,
                  BroTracker::RowNumbering::H1,BroTracker::RowNumbering::H0}) {
        HostPanelInformation host;host.row_numbering=mode;
        RenderMainScreen(fb,tune,unused,view,&editor,host);
        const bool hex=mode==BroTracker::RowNumbering::H1||mode==BroTracker::RowNumbering::H0;
        const bool one=mode==BroTracker::RowNumbering::D1||mode==BroTracker::RowNumbering::H1;
        for(unsigned row:{0u,31u}) {
            char number[8];std::snprintf(number,sizeof(number),hex?"%02X":"%02u",32+row+unsigned(one));
            Framebuffer expected=fb;
            expected.FilledRectangle(1,64+13*row,27,9,{16,16,16});
            DrawFixedText(expected,(29-12)/2,64+13*row,number,row?Color{78,78,118}:Color{130,130,196});
            CHECK(PatternRenderReference::SameRect(fb,expected,1,64+13*row,27,9));
        }
    }
    CHECK(editor.Apply(EditorAction::PreviousPage));
    RenderMainScreen(fb,tune,unused,view,&editor);
    CHECK(PatternRenderReference::SameRect(fb,first,0,29,454,451));
}
TEST_CASE(PatternPageBoundaryNavigationTargetsAbsoluteCellsAndRetainsCapturedEdits) {
    auto view=PageView();LocalPatternEditor editor;editor.Sync(view);
    editor.RestoreCursor({31,0,EditField::Note});
    CHECK_EQ(editor.PageStart(),0u);CHECK(editor.Apply(EditorAction::Down));
    CHECK_EQ(editor.Cursor().row,32u);CHECK_EQ(editor.PageStart(),32u);
    const auto original=editor.Draft()->cells[0][0];
    CHECK(editor.Apply(EditorAction::SetValue,70));
    CHECK_EQ(editor.Draft()->cells[32][0].note,70);
    CHECK_EQ(editor.Draft()->cells[0][0].note,original.note);
    CHECK(editor.Apply(EditorAction::Up));CHECK_EQ(editor.PageStart(),0u);
    BroTracker::SparsePreviewCell captured;
    CHECK(editor.TakeCapturedCell(32*BroTracker::kRealtimePatternChannelCapacity,captured));
    CHECK_EQ(captured.row,32);CHECK_EQ(captured.channel,0);CHECK_EQ(captured.note,70);
    CHECK(!editor.TakeCapturedCell(0,captured));
    editor.RestoreCursor({63,0,EditField::Instrument});
    CHECK(!editor.Apply(EditorAction::Down));CHECK(!editor.Apply(EditorAction::NextPage));
    CHECK_EQ(editor.Cursor().row,63u);CHECK(editor.Apply(EditorAction::PreviousPage));
    CHECK_EQ(editor.Cursor().row,31u);CHECK(!editor.Apply(EditorAction::PreviousPage));
}
TEST_CASE(PatternPlaybackPagesFollowOnlyFreshAuthorityAndContinueReturnsToPausedPage) {
    auto view=PageView();LocalPatternEditor editor;editor.Sync(view);
    editor.RestoreCursor({15,1,EditField::Instrument});
    Position(view,31);editor.Sync(view);CHECK_EQ(editor.PageStart(),0u);
    Position(view,32);editor.Sync(view);CHECK_EQ(editor.PageStart(),32u);
    CHECK_EQ(editor.Cursor().row,47u);CHECK_EQ(editor.Cursor().channel,1u);
    CHECK(editor.Cursor().field==EditField::Instrument);
    CHECK(!editor.Apply(EditorAction::PreviousPage));
    CHECK(ResolvePatternDisplay(view,false,32).playback_highlight);
    CHECK(!ResolvePatternDisplay(view,false,0).playback_highlight);
    Position(view,0,1);editor.Sync(view);CHECK_EQ(editor.PageStart(),0u);
    CHECK_EQ(editor.Cursor().row,15u);
    Position(view,32,1);view->fresh=false;editor.Sync(view);CHECK_EQ(editor.PageStart(),0u);
    view->fresh=true;view->position.tick=0;editor.Sync(view);CHECK_EQ(editor.PageStart(),0u); // Invalid telemetry.
    Position(view,48,3,true);editor.Sync(view);
    CHECK(!ResolvePatternDisplay(view).playback_highlight);
    const auto paused=view->position;
    CHECK(editor.Apply(EditorAction::NextPage));CHECK(editor.Apply(EditorAction::PreviousPage));
    CHECK(editor.Apply(EditorAction::SetValue,72));
    CHECK_EQ(view->position.tick,paused.tick);CHECK_EQ(view->position.loop,3u);CHECK_EQ(view->position.row,48u);
    // Continue acknowledgement reports the same paused row/loop; UI sends no command.
    Position(view,48,3);editor.Sync(view);CHECK_EQ(editor.PageStart(),32u);
    CHECK_EQ(editor.Cursor().row,47u);CHECK_EQ(view->position.row,48u);
    CHECK_EQ(view->position.loop,3u);
    auto mismatch=view;mismatch->device_pattern->pattern.active_rows=32;
    CHECK(!ResolvePatternDisplay(mismatch).device_pattern);
    CHECK(!ResolvePatternDisplay(mismatch).playback_highlight);
}
TEST_CASE(PatternPageChangeCancelsValueRepeatWithoutRetargetingCapturedCell) {
    auto view=PageView();LocalPatternEditor editor;editor.Sync(view);
    EditorRepeat repeat;CHECK(repeat.Begin(EditorAction::Increment,0,editor));
    CHECK(editor.SelectPage(true));CHECK(!repeat.Tick(400,true,editor));
    CHECK_EQ(editor.Draft()->cells[32][0].note,69);
    BroTracker::SparsePreviewCell captured;CHECK(editor.TakeCapturedCell(0,captured));
    CHECK_EQ(captured.row,0);CHECK_EQ(captured.note,61);
    CHECK(repeat.Begin(EditorAction::Increment,500,editor));CHECK_EQ(editor.Draft()->cells[32][0].note,70);
}
TEST_CASE(PatternSinglePageAndPageLocalBeatsPreserveExistingHeaderRoute) {
    for(unsigned rows:{16u,32u}) {
        auto view=PageView(rows);LocalPatternEditor editor;editor.Sync(view);
        CHECK(!editor.SelectPage(true));CHECK(!editor.SelectPage(false));
        editor.RestoreCursor({rows-1,1,EditField::Instrument});CHECK(!editor.Apply(EditorAction::Down));
        CHECK_EQ(editor.PageStart(),0u);editor.RestoreCursor({});
        CHECK(editor.Apply(EditorAction::Up));CHECK(editor.Cursor().header);
        CHECK(editor.Apply(EditorAction::Down));CHECK(!editor.Cursor().header);CHECK_EQ(editor.Cursor().row,0u);
    }
    auto view=PageView();LocalPatternEditor editor;editor.Sync(view);
    editor.RestoreCursor({32,0,EditField::Note});
    CHECK(!editor.Apply(EditorAction::PreviousBeat));CHECK(editor.Apply(EditorAction::NextBeat));
    CHECK_EQ(editor.Cursor().row,36u);CHECK(editor.Apply(EditorAction::PreviousBeat));
    CHECK_EQ(editor.Cursor().row,32u);editor.RestoreCursor({63,0,EditField::Note});
    CHECK(!editor.Apply(EditorAction::NextBeat));CHECK(editor.Apply(EditorAction::PreviousBeat));
    CHECK_EQ(editor.Cursor().row,60u);CHECK_EQ(editor.PageStart(),32u);
}

TEST_CASE(PatternPagingExistingBttOptionalOfflineAcceptance) {
    // CI uses the mandatory synthetic regressions above; local acceptance may
    // additionally inspect an existing BTT without conversion or any device IO.
    const auto* path=std::getenv("BROTRACKER_PAGING_BTT");
    if(!path) return;
    struct File final : btt::Reader {
        std::vector<uint8_t> bytes;
        uint32_t size() const override {return uint32_t(bytes.size());}
        const void* identity() const override {return this;}
        unsigned read(uint32_t at,void* out,unsigned n) const override {
            if(at>bytes.size()||n>bytes.size()-at)return 0;
            std::memcpy(out,bytes.data()+at,n);return n;
        }
    };
    auto file=std::make_shared<File>();std::ifstream input(path,std::ios::binary);
    CHECK(bool(input));if(!input)return;
    file->bytes.assign(std::istreambuf_iterator<char>(input),{});
    BroTracker::BttWorkingTune model;CHECK(model.AdoptCandidate(file)==btt::Result::Ok);
    if(!model.Ready())return;
    btt::Document document;btt::Workspace workspace;
    CHECK(btt::Validate(file,document,workspace)==btt::Result::Ok);
    const auto slots=model.InstrumentIds();unsigned pages=0,distinct=0;
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    for(auto id:model.PatternIds()) {
        btt::Pattern native;BroTracker::RealtimePattern projected;
        CHECK(btt::StandalonePattern(document,id,slots.data(),unsigned(slots.size()),native,workspace,projected)==BroTracker::PatternFileResult::Ok);
        CHECK_EQ(native.rows,64u);
        auto view=PageView();view->device_pattern->pattern=projected;
        view->device_pattern->tempo_hundredths=model.Bpm();
        view->position.rows=projected.active_rows;view->position.channels=projected.active_channels;
        LocalPatternEditor editor;editor.Sync(view);CHECK(editor.Ready());
        CHECK(editor.SelectHeader(projected.active_channels-1));
        Framebuffer fb(640,480);Tune tune;Pattern unused;
        BroTracker::BttTuneSettings settings;CHECK(model.Settings(settings)==btt::Result::Ok);
        HostPanelInformation host;host.project_name=settings.name;host.btt_pattern_id=id;
        for(unsigned page=0;page<2;++page) {
            if(page)CHECK(editor.SelectPage(true));
            RenderMainScreen(fb,tune,unused,view,&editor,host);++pages;
            for(unsigned row=0;row<32;++row)for(unsigned ch=0;ch<projected.active_channels;++ch) {
                const auto cell=native.At((page*32+row)*native.channels+ch);
                CHECK_EQ(editor.Draft()->cells[page*32+row][ch].note,cell.note);
                const auto text=FormatNote(cell.note,AccidentalMode::Sharp);
                const bool empty=cell.note==NOTE_EMPTY,beat=row%4==0;
                Glyph(fb,row,ch,false,text,empty?(beat?Color{152,152,152}:Color{104,104,104}):
                    (beat?Color{255,255,255}:Color{208,208,208}));
                if(page && native.At(row*native.channels+ch).note!=cell.note)++distinct;
            }
            if(id==model.PatternIds().front()) {
                if(const auto* out=std::getenv("BROTRACKER_PAGING_OUTPUT"))
                    CHECK(fb.SaveBMP(std::filesystem::path(out)/(page?"joes04-page2.bmp":"joes04-page1.bmp")));
            }
        }
    }
    CHECK(pages>0);CHECK(distinct>0);
    std::printf("Existing BTT offline paging: %zu patterns, %u pages, %u distinct second-page note cells; no device IO\n",model.PatternIds().size(),pages,distinct);
}

TEST_CASE(PlayingArrowsAndHeadersStayOnTheDisplayedPage) {
    for (unsigned rows : {32u, 64u}) {
        for (unsigned first = 0; first < rows; first += 32) {
            auto view = PageView(rows);
            Position(view, first);
            LocalPatternEditor editor;
            editor.Sync(view);
            editor.RestoreCursor({first, 1, EditField::Instrument});
            CHECK(editor.Apply(EditorAction::Up));
            CHECK_EQ(editor.Cursor().row, first + 31);
            CHECK(editor.Apply(EditorAction::Down));
            CHECK_EQ(editor.Cursor().row, first);
            CHECK_EQ(editor.Cursor().channel, 1u);
            CHECK(editor.Cursor().field == EditField::Instrument);
            CHECK(editor.Apply(EditorAction::NextBeat));
            CHECK_EQ(editor.Cursor().row, first + 4);
            CHECK(editor.Apply(EditorAction::PreviousBeat));
            CHECK(editor.Apply(EditorAction::PreviousBeat));
            CHECK(editor.Cursor().header);
            CHECK(editor.Apply(EditorAction::Left));
            CHECK_EQ(editor.Cursor().channel, 0u);
            CHECK(editor.Apply(EditorAction::Down));
            CHECK_EQ(editor.Cursor().row, first);
            CHECK(editor.Apply(EditorAction::PreviousBeat));
            CHECK(editor.Apply(EditorAction::NextBeat));
            CHECK_EQ(editor.Cursor().row, first);
            CHECK(editor.Apply(EditorAction::Up));
            CHECK(editor.Apply(EditorAction::SetValue, 7));
            BroTracker::SparsePreviewCell cell;
            CHECK(editor.TakeCapturedCell((first+31)*BroTracker::kRealtimePatternChannelCapacity, cell));
            CHECK_EQ(cell.row, first+31);
            CHECK_EQ(editor.PageStart(), first);
        }
    }
}

TEST_CASE(PlayingPageTransitionsPreserveHeaderAndHeldNavigation) {
    auto view = PageView();
    Position(view, 31);
    LocalPatternEditor editor;
    editor.Sync(view);
    CHECK(editor.Apply(EditorAction::PreviousBeat));
    Position(view, 32);
    editor.Sync(view);
    CHECK(editor.Cursor().header);
    CHECK_EQ(editor.PageStart(), 32u);
    CHECK(editor.Apply(EditorAction::NextBeat));
    CHECK_EQ(editor.Cursor().row, 32u);
    NavigationRepeat repeat;
    repeat.Begin(EditorAction::Up, 0, editor);
    CHECK_EQ(editor.Cursor().row, 63u);
    Position(view, 0, 1);
    editor.Sync(view);
    CHECK_EQ(editor.Cursor().row, 31u);
    repeat.Tick(NavigationRepeatTiming::first_ms, editor);
    CHECK_EQ(editor.Cursor().row, 30u);
    CHECK_EQ(editor.PageStart(), 0u);
    // An Instrument visit can finish after playback has left its source page.
    CHECK(editor.AssignInstrumentAt({63, 0, EditField::Instrument}, 7));
    CHECK_EQ(editor.Draft()->cells[63][0].instrument, 7);
    CHECK_EQ(editor.Draft()->cells[31][0].instrument, 1);
    CHECK_EQ(editor.Cursor().row, 31u);
    CHECK_EQ(editor.PageStart(), 0u);
}

TEST_CASE(PlayingWrapDoesNotChangePausedStoppedOrSixteenRowNavigation) {
    for (bool paused : {false, true}) {
        auto view = PageView();
        if (paused) Position(view, 32, 0, true);
        LocalPatternEditor editor;
        editor.Sync(view);
        editor.RestoreCursor({31, 0, EditField::Note});
        CHECK(editor.Apply(EditorAction::Down));
        CHECK_EQ(editor.PageStart(), 32u);
        CHECK(!editor.Apply(EditorAction::PreviousBeat));
        CHECK(editor.Apply(EditorAction::Up));
        CHECK_EQ(editor.Cursor().row, 31u);
    }
    auto view = PageView(16);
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

TEST_CASE(PatternHeaderReservesItsPageSuffixAndBrowsedCellsHaveNoPlaybackRibbon) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    auto live=PageView(32);
    Position(live,2);
    live->device_playing=true;
    LocalPatternEditor editor;editor.Sync(live);
    Framebuffer first(640,480),browsed(640,480);
    Tune tune;Pattern unused;
    HostPanelInformation host;host.btt_pattern_id=1;
    RenderMainScreen(first,tune,unused,live,&editor,host);
    auto target=PageView(64);
    host.btt_pattern_id=2;
    host.browsed_pattern=&*target->device_pattern;
    host.browsed_page=32;
    RenderMainScreen(browsed,tune,unused,live,&editor,host);
    // Both sides of the PAT field stay anchored when the legacy suffix appears.
    CHECK(PatternRenderReference::SameRect(first,browsed,559,8,80,15));
    CHECK(PatternRenderReference::SameRect(first,browsed,0,8,503,15));
    Glyph(browsed,0,0,false,"A-3",{255,255,255});
    CHECK(!PatternRenderReference::SameRect(first,browsed,519,8,28,15));
}

TEST_CASE(PatternHeaderInvertsVerifiedPlayingItemWithInsetAtOriginalCoordinates) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    auto live=PageView(64);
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
    constexpr int item_x=503, item_width=52, mode_x=603;
    constexpr Color inverse{76,195,201};
    expected.FilledRectangle(item_x,3,item_width,20,inverse);
    DrawFixedText(expected,item_x+6,9,"PAT:02a",{0,0,0});
    CHECK(PatternRenderReference::SameRect(active,expected,item_x,3,item_width,20));
    CHECK(PatternRenderReference::SameRect(active,normal,0,0,item_x,26));
    CHECK(PatternRenderReference::SameRect(active,normal,item_x+item_width,0,640-item_x-item_width,26));
    live->device_playing=false;
    RenderMainScreen(inactive,tune,pattern,live,&editor,host);
    CHECK(PatternRenderReference::SameRect(normal,inactive,0,0,mode_x,26));
    for(int row : {1,2,23,24}) CHECK(PatternRenderReference::SameRect(active,inactive,0,row,640,1));
    for(int row : {3,22})
        CHECK(PatternRenderReference::Is(active.PixelData()[row*640+mode_x],inverse));
    for(int x : {497,498,499,500,501,502,555,556,557,558,559,560,597,598,599,600,601,602})
        CHECK(PatternRenderReference::Is(active.PixelData()[13*640+x],PatternRenderReference::background));
}

TEST_CASE(PatternActivationCursorRetainsRelativeRowAcrossDifferentLengths) {
    LocalPatternEditor editor;
    auto first=PageView(64);Position(first,47);
    editor.Sync(first);
    editor.RestoreCursor({47,1,EditField::Instrument});
    const auto cursor=editor.Cursor();
    auto second=PageView(32);
    second->device_playing=true; // Confirmed activation, first position may still be in flight.
    editor.ResetContext();
    editor.Sync(second);
    editor.RestorePageCursor(cursor,0);
    CHECK(editor.Playing());
    CHECK_EQ(editor.Cursor().row,15u);
    CHECK_EQ(editor.Cursor().channel,1u);
    CHECK_EQ(editor.Cursor().field,EditField::Instrument);
    editor.ResetContext();
    auto next=PageView(64);
    next->device_playing=true;
    editor.Sync(next);
    editor.RestorePageCursor(cursor,32);
    CHECK_EQ(editor.PageStart(),32u);
    CHECK_EQ(editor.Cursor().row,47u);
}

TEST_CASE(PatPageSequenceUsesTunePatternOrderWithoutWrapping) {
    const std::vector<std::uint32_t> order{303,101,400};
    const auto rows=[](std::uint32_t id) {return id==101?64u:32u;};
    const auto first=AdjacentPatternPage(order,{303,0},true,rows);
    CHECK(first && first->pattern==101 && first->first_row==0);
    const auto second=AdjacentPatternPage(order,{101,0},true,rows);
    CHECK(second && second->pattern==101 && second->first_row==32);
    const auto last=AdjacentPatternPage(order,{101,32},true,rows);
    CHECK(last && last->pattern==400 && last->first_row==0);
    const auto back=AdjacentPatternPage(order,{400,0},false,rows);
    CHECK(back && back->pattern==101 && back->first_row==32);
    const auto previous=AdjacentPatternPage(order,{101,32},false,rows);
    CHECK(previous && previous->pattern==101 && previous->first_row==0);
    const auto front=AdjacentPatternPage(order,{101,0},false,rows);
    CHECK(front && front->pattern==303 && front->first_row==0);
    CHECK(!AdjacentPatternPage(order,{303,0},false,rows));
    CHECK(!AdjacentPatternPage(order,{400,0},true,rows));
}

TEST_CASE(ActivePatternPageBrowsingKeepsEditingSeparateFromPlaybackRibbon) {
    auto live=PageView();
    Position(live,4);
    LocalPatternEditor editor;
    editor.Sync(live);
    editor.RestoreCursor({15,1,EditField::Instrument});
    CHECK(editor.BrowsePlayingPage(32));
    editor.Sync(live);
    CHECK_EQ(editor.PageStart(),32u);
    CHECK_EQ(editor.Cursor().row,47u);
    CHECK_EQ(editor.Cursor().channel,1u);
    CHECK_EQ(editor.Cursor().field,EditField::Instrument);
    CHECK(!ResolvePatternDisplay(live,false,editor.PageStart()).playback_highlight);
    editor.FollowPlaybackPage();
    editor.Sync(live);
    CHECK_EQ(editor.PageStart(),0u);
    CHECK_EQ(editor.Cursor().row,15u);
    CHECK(ResolvePatternDisplay(live,false,editor.PageStart()).playback_highlight);
}
