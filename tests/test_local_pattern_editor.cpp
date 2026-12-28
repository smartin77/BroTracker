#include "test_framework.h"
#include "pattern_render_reference.h"
#include "ui/local_pattern_editor.h"
#include "ui/editor_repeat.h"
#include "ui/editor_step_input.h"
#include "ui/pattern_screen.h"
#include "ui/bringup_controls.h"
#include "ui/sample_waveform.h"
#include "ui/text_renderer.h"
#include "ui/bitmap_font.h"
#include "ui/instrument_formatter.h"
#include "bringup/instrument_commit.h"
#include "core/playback/variable_rate_pattern_player.h"
#include "ui/handheld_control_hints.h"
#include <cstring>
#include <fstream>
namespace {std::optional<LivePlaybackView> ConnectedDraft();}

TEST_CASE(TuneHeaderResolvesProjectThenAcceptedFilenameThenNewTune) {
    using BroTracker::ResolveTuneTitle;
    CHECK_EQ(ResolveTuneTitle("Live project","Tunes/ordinary.btt"),"Live project");
    CHECK_EQ(ResolveTuneTitle({},"Tunes/ordinary.btt"),"ordinary.btt");
    CHECK_EQ(ResolveTuneTitle({},"C:\\Tunes\\Restored.BTT"),"Restored.BTT");
    CHECK_EQ(ResolveTuneTitle({},"restored.btt"),"restored.btt");
    CHECK_EQ(ResolveTuneTitle({},{}),"new tune");
    using BroTracker::TuneTitleState;
    CHECK_EQ(ResolveTuneTitle({},{},TuneTitleState::Loading),"Loading...");
    CHECK_EQ(ResolveTuneTitle({},{},TuneTitleState::Unavailable),"Tune unavailable");
    CHECK_EQ(ResolveTuneTitle({},"Tunes/ordinary.btt",TuneTitleState::Unavailable),"ordinary.btt");
}

TEST_CASE(TuneHeaderUsesDocumentIdentityInDeviceAndBrowserModesWithoutChangingLayout) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Tune tune;tune.title="DUMMY JSON TITLE";Pattern pattern;
    auto live=ConnectedDraft();
    HostPanelInformation host;host.btt_destination="Tunes/ordinary.btt";
    Framebuffer first(640,480),browser(640,480),disconnected(640,480);
    RenderMainScreen(first,tune,pattern,live,nullptr,host);
    host.load_save_screen=true;RenderMainScreen(browser,tune,pattern,live,nullptr,host);
    host.load_save_screen=false;RenderMainScreen(disconnected,tune,pattern,std::nullopt,nullptr,host);
    Framebuffer browser_title(640,480);browser_title.Clear({16,16,16});
    const auto& face=HostBitmap::SmallTerminus();
    HostBitmap::Text(browser_title,face,43,8+face.ascent,"ordinary.btt",{255,255,255});
    CHECK(PatternRenderReference::SameRect(browser,browser_title,43,8,195,13));
    for(unsigned y=9;y<17;++y)for(unsigned x=43;x<238;++x){
        const auto i=y*640+x;
        CHECK(!std::memcmp(&first.PixelData()[i],&disconnected.PixelData()[i],sizeof(Color)));
    }
    host.project_name="Active project";Framebuffer project(640,480),same(640,480);
    RenderMainScreen(project,tune,pattern,live,nullptr,host);
    host.btt_destination="Other/file.btt";RenderMainScreen(same,tune,pattern,live,nullptr,host);
    for(unsigned y=0;y<26;++y)for(unsigned x=0;x<454;++x){const auto i=y*640+x;
        CHECK(!std::memcmp(&project.PixelData()[i],&same.PixelData()[i],sizeof(Color)));}
}

TEST_CASE(TuneHeaderClipsLongIdentityOnlyAtRenderingAndKeepsBpmPatPosPixels) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Tune tune;Pattern pattern;HostPanelInformation host;
    const std::string full="A very long project name "+std::string(500,'W');host.project_name=full;
    Framebuffer normal(640,480),long_name(640,480);auto live=ConnectedDraft();
    RenderMainScreen(long_name,tune,pattern,live,nullptr,host);
    host.project_name={};RenderMainScreen(normal,tune,pattern,live,nullptr,host);
    for(unsigned y=0;y<26;++y)for(unsigned x=449;x<640;++x){const auto i=y*640+x;
        CHECK(!std::memcmp(&normal.PixelData()[i],&long_name.PixelData()[i],sizeof(Color)));}
    CHECK(!PatternRenderReference::SameRect(normal,long_name,43,9,449-43,8));
    CHECK_EQ(BroTracker::ResolveTuneTitle(full,"Tunes/a.btt"),full);
    const std::string destination="Tunes/"+std::string(500,'W')+".btt";
    host.btt_destination=destination;RenderMainScreen(long_name,tune,pattern,live,nullptr,host);
    for(unsigned y=0;y<26;++y)for(unsigned x=449;x<640;++x){const auto i=y*640+x;
        CHECK(!std::memcmp(&normal.PixelData()[i],&long_name.PixelData()[i],sizeof(Color)));}
    CHECK_EQ(BroTracker::ResolveTuneTitle({},destination),destination.substr(6));
    Framebuffer expected=normal;DrawText(expected,43,9,"new tune",Color{255,255,255});
    // Exact fallback glyph coverage, rather than either former device placeholder.
    unsigned glyph_pixels=0;
    for(unsigned y=10;y<17;++y)for(unsigned x=43;x<85;++x)
        if(expected.PixelData()[y*640+x].r==255){++glyph_pixels;CHECK_EQ(normal.PixelData()[y*640+x].r,255);}
    CHECK(glyph_pixels>0);
    Framebuffer header(640,480);PatternRenderReference::Header(header,"new tune","127.53");
    CHECK(PatternRenderReference::SameRect(normal,header,0,0,640,26));
    // Wide fields consume their real text widths; title never overlaps the group.
    host.btt_pattern_id=1234;live->tempo_hundredths=100005;host.btt_destination={};
    host.project_name=full;RenderMainScreen(long_name,tune,pattern,live,nullptr,host);
    host.project_name={};RenderMainScreen(normal,tune,pattern,live,nullptr,host);
    CHECK(PatternRenderReference::SameRect(normal,long_name,431,0,640-431,26));
    CHECK(!PatternRenderReference::SameRect(normal,long_name,43,9,431-43,8));
}

namespace {
std::optional<LivePlaybackView> ConnectedDraft() {
    LivePlaybackView live;
    live.telemetry_available = true;
    live.position.rows = 16; live.position.channels = 2;
    BroTracker::DevicePatternSnapshot snapshot;
    snapshot.transfer_id = 1; snapshot.tempo_hundredths = 12753;
    snapshot.pattern.active_channels = 2;
    snapshot.pattern.cells[0][0].note = 60;
    snapshot.pattern.cells[0][0].instrument = 1;
    live.device_pattern = snapshot;
    return live;
}
}
TEST_CASE(SharedPATHeaderShowsAuthoritativePlayingInversion) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Tune tune;
    Pattern pattern;
    HostPanelInformation host;
    host.btt_destination = "Tunes/Joes04.btt";
    auto live = ConnectedDraft();
    live->tempo_hundredths = 14000;
    Framebuffer actual(640, 480), expected(640, 480);
    for (bool browser : {false, true}) {
        host.load_save_screen = browser;
        for (int state = 0; state < 3; ++state) {
            live->position.paused = state == 1;
            live->device_playing = state == 2;
            RenderMainScreen(actual, tune, pattern, live, nullptr, host);
            PatternRenderReference::Header(expected, "Joes04.btt", "140.00", false, state == 2,browser);
            CHECK(PatternRenderReference::SameRect(actual, expected, 0, 0, 640, 26));
        }
    }
}

TEST_CASE(BpmPendingIndicationChangesOnlyNumberColorAndClearsWithExistingState) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Framebuffer fb(640, 480); Tune tune; Pattern preview;
    auto live = ConnectedDraft();
    live->tempo_hundredths = 12505; // Intermediate hundredths remain visible, without changing tempo state.
    RenderMainScreen(fb, tune, preview, live);
    const Framebuffer white = fb;
    Framebuffer expected = white;
    // The reserved six-cell BPM value starts at 461.
    DrawFixedText(expected, 461, 9, "125.05", Color{255, 160, 64});
    CHECK(std::memcmp(white.PixelData(), expected.PixelData(), 640 * 26 * sizeof(Color)) != 0);

    for (int indication = 0; indication < 2; ++indication) {
        live->tempo_pending = true;
        RenderMainScreen(fb, tune, preview, live);
        // Includes label, spacing and trailing area: no asterisk, no recentering,
        // and no other header text changes color.
        CHECK(std::memcmp(fb.PixelData(), expected.PixelData(), 640 * 26 * sizeof(Color)) == 0);
        RenderMainScreen(fb, tune, preview, live);
        CHECK(std::memcmp(fb.PixelData(), expected.PixelData(), 640 * 26 * sizeof(Color)) == 0);
        live->tempo_pending = false; // Existing indication expiry; no new UI timer.
        RenderMainScreen(fb, tune, preview, live);
        CHECK(std::memcmp(fb.PixelData(), white.PixelData(), 640 * 26 * sizeof(Color)) == 0);
    }
    live = ConnectedDraft(); // Synchronization/reconnect without pending indication.
    live->tempo_hundredths = 12505;
    RenderMainScreen(fb, tune, preview, live);
    CHECK(std::memcmp(fb.PixelData(), white.PixelData(), 640 * 26 * sizeof(Color)) == 0);
}
TEST_CASE(LocalEditorNavigationAndRawFields) {
    LocalPatternEditor editor;
    CHECK(!editor.Apply(EditorAction::Increment));
    auto live = ConnectedDraft(); editor.Sync(live);
    CHECK(editor.Ready()); CHECK(!editor.Dirty());
    CHECK(editor.Apply(EditorAction::Up)); CHECK(editor.Cursor().header); CHECK(!editor.Apply(EditorAction::Left));
    CHECK(editor.Apply(EditorAction::Down)); CHECK(!editor.Cursor().header);
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(editor.Dirty());
    CHECK(editor.Apply(EditorAction::Decrement)); CHECK(!editor.Dirty());
    CHECK(!editor.Apply(EditorAction::SetValue, 128));
    CHECK_EQ(editor.Draft()->cells[0][0].note, 60);
    CHECK(editor.Apply(EditorAction::NoteOff));
    CHECK_EQ(editor.Draft()->cells[0][0].note, NOTE_OFF);
    CHECK(editor.Apply(EditorAction::Clear));
    CHECK_EQ(editor.Draft()->cells[0][0].note, NOTE_EMPTY);
    CHECK(editor.Apply(EditorAction::Right));
    CHECK(!editor.Apply(EditorAction::NoteOff));
    CHECK(!editor.Apply(EditorAction::SetValue, 255));
    CHECK(!editor.Apply(EditorAction::SetValue, 254));
    CHECK(editor.Apply(EditorAction::SetValue, 98));
    CHECK_EQ(editor.Draft()->cells[0][0].instrument, 98);
    CHECK(editor.Apply(EditorAction::Clear));
    CHECK_EQ(editor.Draft()->cells[0][0].instrument, 255);
    CHECK(editor.Apply(EditorAction::SetValue, 7)); // instrument-only cell
    CHECK_EQ(editor.Draft()->cells[0][0].note, NOTE_EMPTY);
    CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
    CHECK_EQ(editor.Cursor().field, EditField::Instrument);
    CHECK(editor.Apply(EditorAction::Right)); CHECK_EQ(editor.Cursor().channel, 1);
    CHECK_EQ(editor.Cursor().field, EditField::Note);
    CHECK(editor.Apply(EditorAction::NextChannel));
    CHECK_EQ(editor.Cursor().channel, 0); CHECK_EQ(editor.Cursor().field, EditField::Note);
    CHECK(editor.Apply(EditorAction::PreviousChannel));
    for (unsigned i = 0; i < 15; ++i) CHECK(editor.Apply(EditorAction::Down));
    CHECK(!editor.Apply(EditorAction::Down));
    CHECK(!editor.Apply(static_cast<EditorAction>(999)));
    CHECK_EQ(editor.Cursor().row, 15); CHECK_EQ(editor.Cursor().channel, 1);
}
TEST_CASE(LocalEditorConnectionTelemetryAndDisplayIndependence) {
    LocalPatternEditor editor;
    auto live = ConnectedDraft();
    auto incomplete = live; incomplete->device_pattern.reset();
    editor.Sync(incomplete); CHECK(!editor.Ready());
    auto mismatch = live; mismatch->position.channels = 3;
    editor.Sync(mismatch); CHECK(!editor.Ready());
    auto invalid = live; invalid->device_pattern->pattern.cells[0][0].note = 128;
    editor.Sync(invalid); CHECK(!editor.Ready());
    editor.Sync(live);
    CHECK(editor.Apply(EditorAction::SetValue, 72));
    CHECK(editor.Apply(EditorAction::Down));
    live->fresh = true; live->position.running = true; live->position.valid = true;
    live->position.tick = 96 * 8; live->position.row = 8;
    editor.Sync(live);
    CHECK_EQ(editor.Cursor().row, 1); CHECK_EQ(editor.Draft()->cells[0][0].note, 72);
    CHECK_EQ(live->device_pattern->pattern.cells[0][0].note, 60);
    const auto display = ResolvePatternDisplay(live);
    CHECK(display.playback_highlight); CHECK_EQ(display.row, 8);
    CHECK(display.row != editor.Cursor().row);
    live->device_pattern->pattern.cells[0][0].note = 90;
    editor.Sync(live); CHECK_EQ(editor.Draft()->cells[0][0].note, 72);
    editor.Sync(std::nullopt); CHECK(!editor.Ready()); CHECK(!editor.Dirty());
    CHECK(editor.Draft() == nullptr); CHECK(!editor.Apply(EditorAction::Restore));
    editor.Sync(incomplete); CHECK(!editor.Ready());
    editor.Sync(live); CHECK_EQ(editor.Draft()->cells[0][0].note, 90);
    CHECK_EQ(editor.Cursor().row, 1); CHECK(!editor.Dirty());
}
TEST_CASE(LocalEditorFramebufferUsesDraftAndSeparateFieldCursor) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    auto live = ConnectedDraft();
    live->fresh = true; live->position.running = true; live->position.valid = true;
    live->position.tick = 96 * 8; live->position.row = 8;
    LocalPatternEditor editor; editor.Sync(live);
    Framebuffer fb(640, 480); Tune tune; Pattern preview;
    RenderMainScreen(fb, tune, preview, live, &editor);
    CHECK_EQ(fb.PixelData()[62 * 640 + 36].r, 255); // Orange note-field border.
    CHECK_EQ(fb.PixelData()[(62 + 8 * 13) * 640 + 3].g, 30); // Neutral grey playback row.
    const std::vector<Color> before(fb.PixelData(), fb.PixelData() + 640 * 480);
    CHECK(editor.Apply(EditorAction::SetValue, 72));
    RenderMainScreen(fb, tune, preview, live, &editor);
    bool changed = false;
    for (unsigned y = 64; y < 73; ++y)
        for (unsigned x = 38; x < 56; ++x)
            changed |= std::memcmp(&before[y * 640 + x], &fb.PixelData()[y * 640 + x], sizeof(Color)) != 0;
    CHECK(changed); // Draft glyph, not only dirty status, changed.
    CHECK_EQ(live->device_pattern->pattern.cells[0][0].note, 60);
    CHECK(editor.Apply(EditorAction::Right));
    RenderMainScreen(fb, tune, preview, live, &editor);
    CHECK_EQ(fb.PixelData()[62 * 640 + 60].r, 255); // Instrument-field border.
    live->position.tick = 96 * 9; live->position.row = 9;
    editor.Sync(live);
    RenderMainScreen(fb, tune, preview, live, &editor);
    CHECK_EQ(fb.PixelData()[62 * 640 + 60].r, 255); // Cursor stays at row zero.
    CHECK_EQ(fb.PixelData()[(62 + 9 * 13) * 640 + 3].g, 30);
    CHECK_EQ(editor.Draft()->cells[0][0].note, 72);
}
TEST_CASE(LocalEditorNoteInitializationOctaveAndLimits) {
    LocalPatternEditor editor; editor.Sync(ConnectedDraft());
    CHECK(!editor.Apply(EditorAction::SetValue, 23));
    CHECK(editor.Apply(EditorAction::Clear));
    CHECK(editor.Apply(EditorAction::Increment));
    CHECK_EQ(editor.Draft()->cells[0][0].note, 60);
    CHECK(editor.Apply(EditorAction::Decrement)); CHECK_EQ(editor.Draft()->cells[0][0].note, 59);
    CHECK(editor.Apply(EditorAction::NoteOff));
    CHECK(editor.Apply(EditorAction::Decrement));
    CHECK_EQ(editor.Draft()->cells[0][0].note, 127);
    CHECK(editor.Apply(EditorAction::SetValue,24));
    for (unsigned i = 0; i < 12; ++i) CHECK(editor.Apply(EditorAction::Increment));
    CHECK_EQ(editor.Draft()->cells[0][0].note, 36);
    CHECK(editor.Apply(EditorAction::SetValue, 127));
    CHECK(editor.Apply(EditorAction::Increment)); CHECK_EQ(editor.Draft()->cells[0][0].note, NOTE_OFF);
    CHECK(editor.Apply(EditorAction::Increment)); CHECK_EQ(editor.Draft()->cells[0][0].note, 24);
    CHECK(editor.Apply(EditorAction::Right)); CHECK(editor.Apply(EditorAction::Right));
    CHECK_EQ(editor.Cursor().channel, 1); CHECK_EQ(editor.Cursor().field, EditField::Note);
    CHECK(editor.Apply(EditorAction::Left)); CHECK_EQ(editor.Cursor().channel, 0);
    CHECK(editor.Apply(EditorAction::Left)); CHECK(!editor.Apply(EditorAction::Left));
    CHECK_EQ(editor.Cursor().channel, 0);
    CHECK(editor.Apply(EditorAction::PreviousChannel)); CHECK_EQ(editor.Cursor().channel, 1);
    CHECK(editor.Apply(EditorAction::NextChannel)); CHECK_EQ(editor.Cursor().channel, 0);
    CHECK(editor.Apply(EditorAction::Right)); CHECK(editor.Apply(EditorAction::Clear));
    CHECK(editor.Apply(EditorAction::Decrement)); CHECK_EQ(editor.Draft()->cells[0][0].instrument, 0);
    CHECK(editor.Apply(EditorAction::Decrement)); CHECK_EQ(editor.Draft()->cells[0][0].instrument,255);
    CHECK(!editor.Apply(EditorAction::SetValue,254));
}
TEST_CASE(LocalEditorHorizontalEdgesAndTabAlwaysSelectsNote) {
    LocalPatternEditor editor; editor.Sync(ConnectedDraft());
    CHECK(editor.Apply(EditorAction::Down));
    CHECK(!editor.Apply(EditorAction::Left));
    CHECK(editor.Apply(EditorAction::Right)); CHECK_EQ(editor.Cursor().field, EditField::Instrument);
    CHECK(editor.Apply(EditorAction::Right)); CHECK_EQ(editor.Cursor().channel, 1);
    CHECK_EQ(editor.Cursor().field, EditField::Note);
    CHECK(editor.Apply(EditorAction::Right)); CHECK(!editor.Apply(EditorAction::Right));
    CHECK(editor.Apply(EditorAction::NextChannel)); CHECK_EQ(editor.Cursor().channel, 0);
    CHECK_EQ(editor.Cursor().field, EditField::Note);
    CHECK(editor.Apply(EditorAction::Right)); CHECK(editor.Apply(EditorAction::PreviousChannel));
    CHECK_EQ(editor.Cursor().channel, 1); CHECK_EQ(editor.Cursor().field, EditField::Note);
    CHECK(editor.Apply(EditorAction::Left)); CHECK_EQ(editor.Cursor().channel, 0);
    CHECK_EQ(editor.Cursor().field, EditField::Instrument); CHECK_EQ(editor.Cursor().row, 1);
}
TEST_CASE(LocalEditorOffTimingIsSeparateTransactionalMetadata) {
    auto live = ConnectedDraft();
    live->device_pattern->pattern.cells[0][0] = {NOTE_OFF, 7};
    LocalPatternEditor editor; editor.Sync(live);
    CHECK(!editor.Dirty()); CHECK(!editor.OffTiming(16, 0)); CHECK(!editor.OffTiming(0, 2));
    CHECK(editor.Apply(EditorAction::Right));
    CHECK(editor.Apply(EditorAction::Decrement));
    CHECK_EQ(editor.OffTiming(0, 0), LocalNoteOffTiming::EndOfPosition);
    CHECK(editor.Apply(EditorAction::Decrement)); CHECK(!editor.Dirty());
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(editor.Dirty());
    CHECK_EQ(editor.OffTiming(0, 0), LocalNoteOffTiming::EndOfPosition);
    CHECK_EQ(editor.Draft()->cells[0][0].instrument, 7);
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(!editor.Dirty());
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(!editor.Apply(EditorAction::SetValue, 12));
    CHECK(!editor.Apply(EditorAction::NoteOff));
    CHECK_EQ(editor.OffTiming(0, 0), LocalNoteOffTiming::EndOfPosition);
    CHECK(editor.Apply(EditorAction::Decrement)); CHECK(!editor.Dirty());
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(editor.Apply(EditorAction::Clear)); CHECK(!editor.Dirty());
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
    CHECK_EQ(editor.OffTiming(0, 0), LocalNoteOffTiming::Arrival);
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(editor.Apply(EditorAction::Left));
    CHECK(editor.Apply(EditorAction::Increment)); // OFF note -> C-0, not timing -> instrument.
    CHECK_EQ(editor.Draft()->cells[0][0].note, 24); CHECK_EQ(editor.Draft()->cells[0][0].instrument, 7);
    CHECK_EQ(editor.OffTiming(0, 0), LocalNoteOffTiming::Arrival);
    CHECK(editor.Apply(EditorAction::Clear)); CHECK(editor.Apply(EditorAction::Right));
    CHECK(editor.Apply(EditorAction::Increment)); // Instrument-only update.
    CHECK_EQ(editor.Draft()->cells[0][0].note, NOTE_EMPTY); CHECK_EQ(editor.Draft()->cells[0][0].instrument, 0);
    CHECK(editor.Apply(EditorAction::Left)); CHECK(editor.Apply(EditorAction::NoteOff));
    CHECK_EQ(editor.OffTiming(0, 0), LocalNoteOffTiming::Arrival);
    CHECK_EQ(editor.Draft()->cells[0][0].instrument, 0);
    CHECK_EQ(live->device_pattern->pattern.cells[0][0].instrument, 7);
    CHECK(editor.Apply(EditorAction::Right)); CHECK(editor.Apply(EditorAction::Increment));
    editor.Sync(std::nullopt); CHECK(!editor.OffTiming(0, 0));
    editor.Sync(live); CHECK(!editor.Dirty()); CHECK_EQ(editor.OffTiming(0, 0), LocalNoteOffTiming::Arrival);
}
TEST_CASE(LocalEditorRendersBothOffTimingGlyphs) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    auto live = ConnectedDraft(); live->device_pattern->pattern.cells[0][0] = {NOTE_OFF, 7};
    LocalPatternEditor editor; editor.Sync(live); CHECK(editor.Apply(EditorAction::Right));
    Framebuffer fb(640, 480); Tune tune; Pattern preview;
    RenderMainScreen(fb, tune, preview, live, &editor);
    const std::vector<Color> arrival(fb.PixelData(), fb.PixelData() + 640 * 480);
    CHECK(editor.Apply(EditorAction::Increment)); RenderMainScreen(fb, tune, preview, live, &editor);
    bool changed = false;
    for (unsigned y = 64; y < 73; ++y) for (unsigned x = 62; x < 68; ++x)
        changed |= std::memcmp(&arrival[y * 640 + x], &fb.PixelData()[y * 640 + x], sizeof(Color)) != 0;
    CHECK(changed); CHECK_EQ(editor.Draft()->cells[0][0].instrument, 7);
    CHECK(editor.Apply(EditorAction::Decrement)); RenderMainScreen(fb, tune, preview, live, &editor);
    CHECK(std::memcmp(arrival.data(), fb.PixelData(), arrival.size() * sizeof(Color)) == 0);
}
TEST_CASE(EditorRepeatTimingAccelerationStallsAndCancellation) {
    LocalPatternEditor editor; editor.Sync(ConnectedDraft());
    EditorRepeat repeat;
    CHECK(repeat.Begin(EditorAction::Increment, 0, editor));
    CHECK_EQ(editor.Draft()->cells[0][0].note, 61);
    CHECK(!repeat.Tick(399, true, editor)); CHECK(repeat.Tick(400, true, editor));
    CHECK(!repeat.Tick(499, true, editor)); CHECK(repeat.Tick(500, true, editor));
    CHECK(repeat.Tick(900, true, editor)); // Only one action despite missed intervals.
    CHECK(!repeat.Tick(999, true, editor)); CHECK(repeat.Tick(1000, true, editor));
    CHECK(!repeat.Tick(1049, true, editor)); CHECK(repeat.Tick(1050, true, editor));
    CHECK(repeat.Tick(1950, true, editor)); CHECK(!repeat.Tick(1999, true, editor));
    CHECK(repeat.Tick(2000, true, editor)); CHECK(!repeat.Tick(2024, true, editor));
    CHECK(repeat.Tick(2025, true, editor));
    const auto previous = editor.Draft()->cells[0][0].note;
    CHECK(repeat.Tick(5000, true, editor));
    CHECK_EQ(editor.Draft()->cells[0][0].note, previous + 1);
    CHECK(!repeat.Tick(5000, true, editor)); CHECK(!repeat.Tick(5001, true, editor));
    CHECK(repeat.Begin(EditorAction::Decrement, 5010, editor));
    repeat.Release(EditorAction::Increment); // Old key release cannot cancel opposite key.
    CHECK(!repeat.Tick(5409, true, editor)); CHECK(repeat.Tick(5410, true, editor));
    repeat.Release(EditorAction::Decrement); CHECK(!repeat.Tick(6000, true, editor));
    CHECK(repeat.Begin(EditorAction::Increment, 6100, editor));
    CHECK(!repeat.Tick(6500, false, editor)); CHECK(!repeat.Tick(7000, true, editor));
    CHECK(repeat.Begin(EditorAction::Increment, UINT32_MAX - 100, editor));
    CHECK(!repeat.Tick(298, true, editor)); CHECK(repeat.Tick(299, true, editor));
    editor.Sync(std::nullopt); CHECK(!repeat.Tick(700, true, editor));
    editor.Sync(ConnectedDraft()); CHECK(!repeat.Tick(900, true, editor));
    CHECK_EQ(editor.Draft()->cells[0][0].note, 60);
}
TEST_CASE(EditorRepeatRenewsPauseAtBothPitchedEndpoints) {
    for(const auto action : {EditorAction::Increment,EditorAction::Decrement}) {
        LocalPatternEditor editor; editor.Sync(ConnectedDraft()); EditorRepeat repeat;
        const unsigned endpoint=action==EditorAction::Increment?127:24;
        const unsigned before=action==EditorAction::Increment?126:25;
        const unsigned wrapped=action==EditorAction::Increment?24:127;
        CHECK(editor.Apply(EditorAction::SetValue,before)); CHECK(repeat.Begin(action,0,editor));
        CHECK_EQ(editor.Draft()->cells[0][0].note,endpoint);
        CHECK(!repeat.Tick(399,true,editor)); CHECK(repeat.Tick(400,true,editor));
        CHECK_EQ(editor.Draft()->cells[0][0].note,NOTE_OFF);
        CHECK(!repeat.Tick(799,true,editor)); CHECK(repeat.Tick(800,true,editor));
        CHECK_EQ(editor.Draft()->cells[0][0].note,wrapped);
        CHECK(repeat.Tick(900,true,editor));
        CHECK(editor.Apply(EditorAction::SetValue,before));
        CHECK(repeat.Tick(2100,true,editor)); CHECK_EQ(editor.Draft()->cells[0][0].note,endpoint);
        CHECK(!repeat.Tick(2499,true,editor)); CHECK(repeat.Tick(2500,true,editor));
        CHECK_EQ(editor.Draft()->cells[0][0].note,NOTE_OFF);
        CHECK(!repeat.Tick(2899,true,editor)); CHECK(repeat.Tick(2900,true,editor));
        CHECK_EQ(editor.Draft()->cells[0][0].note,wrapped);
        repeat.Release(action); CHECK(editor.Apply(EditorAction::SetValue,endpoint));
        CHECK(repeat.Begin(action,3000,editor)); CHECK_EQ(editor.Draft()->cells[0][0].note,NOTE_OFF);
        CHECK(!repeat.Tick(3399,true,editor)); CHECK(repeat.Tick(3400,true,editor));
        CHECK_EQ(editor.Draft()->cells[0][0].note,wrapped);
    }
}

TEST_CASE(PatternInformationStaysInsidePaddedRightPanel) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Framebuffer fb(640, 480); Tune tune; Pattern preview;
    auto live = ConnectedDraft(); LocalPatternEditor editor; editor.Sync(live);
    // Status-only changes must never paint the pattern, headers or navigation.
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        auto before = live; auto after = live;
        const LocalPatternEditor* draft = nullptr;
        if (scenario == 0) {
            before->fresh = after->fresh = true;
            before->position.running = true; after->position.paused = true;
        } else if (scenario == 1) {
            before->fresh = true; after->fresh = false;
        } else if (scenario == 2) {
            before->device_pattern.reset(); after->device_pattern.reset();
            before->pattern_loading = true; after->pattern_loading = false;
        } else if (scenario == 3) {
            draft = &editor; // Read-only versus local-draft / NOT SENT label.
        } else {
            before->fresh = after->fresh = true;
            before->position.valid = after->position.valid = true;
            after->position.loop = UINT64_MAX; // Longest loop label must wrap safely.
        }
        RenderMainScreen(fb, tune, preview, before);
        const std::vector<Color> original(fb.PixelData(), fb.PixelData() + 640 * 480);
        RenderMainScreen(fb, tune, preview, after, draft);
        unsigned changed = 0;
        for (unsigned y = 0; y < 480; ++y) for (unsigned x = 0; x < 640; ++x) {
            if (std::memcmp(&original[y * 640 + x], &fb.PixelData()[y * 640 + x], sizeof(Color)) == 0) continue;
            // Draft also adds the field cursor, intentionally preserved.
            if (scenario == 3 && x < 454 && y >= 62 && y < 75) continue;
            CHECK(x >= 466 && x < 631); CHECK(y >= 38 && y < 442); ++changed;
        }
        CHECK(changed > 0);
        // Former information-label rows contain only padded empty cells; row numbers
        // remain outside this cell-area check.
        for (unsigned y = 290; y < 340; ++y) for (unsigned x = 30; x < 453; ++x) {
            const auto& pixel = fb.PixelData()[y * 640 + x];
            CHECK(!(pixel.r == 255 && pixel.g == 255 && pixel.b == 255));
            CHECK(!(pixel.r == 130 && pixel.g == 130 && pixel.b == 196));
        }
    }
}
TEST_CASE(WrappedPanelTextClipsAndSplitsLongWords) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Framebuffer fb(40, 40); fb.Clear(Color{0, 0, 0});
    CHECK_EQ(DrawWrappedFixedText(fb, 8, 8, 13, 15,
        "LONGWORD MORE WORDS", Color{255, 255, 255}), 15);
    unsigned painted = 0;
    for (unsigned y = 0; y < 40; ++y) for (unsigned x = 0; x < 40; ++x) {
        if (fb.PixelData()[y * 40 + x].r == 0) continue;
        CHECK(x >= 8 && x < 21); CHECK(y >= 8 && y < 23); ++painted;
    }
    CHECK(painted > 0);
}

TEST_CASE(HostConnectionControlsAndPendingMessagesStayInPanel) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Framebuffer fb(640, 480); Tune tune; Pattern preview;
    for (const auto& live : {std::optional<LivePlaybackView>{}, ConnectedDraft()}) {
        RenderMainScreen(fb, tune, preview, live);
        const std::vector<Color> baseline(fb.PixelData(), fb.PixelData() + 640 * 480);
        for (const auto* status : {"Waiting for Teensy", "Connected - IDLE", "Connected - PLAYING",
            "Connected - PAUSED", "ERROR: transport rejected"}) {
            for (const auto* hints : {"Space: START/PAUSE/CONTINUE | Enter: STOP | Ctrl+X: EXIT",
                "STOP pending; please wait", "STOP pending, then EXIT",
                kArkOSEditorHints, kArkOSLegacyEditorHints}) {
                RenderMainScreen(fb, tune, preview, live, nullptr, HostPanelInformation{status, hints});
                unsigned changed = 0;
                for (unsigned y = 0; y < 480; ++y) for (unsigned x = 0; x < 640; ++x) {
                    if (std::memcmp(&baseline[y * 640 + x], &fb.PixelData()[y * 640 + x], sizeof(Color)) == 0) continue;
                    CHECK(x >= 466 && x < 631); CHECK(y >= 38 && y < 442); ++changed;
                }
                CHECK(changed > 0);
                // Both supplied strings are drawn, including wrapped hints.
                unsigned hint_pixels = 0;
                for (unsigned y = 58; y < 94; ++y) for (unsigned x = 466; x < 631; ++x)
                    hint_pixels += fb.PixelData()[y * 640 + x].r == 255;
                CHECK(hint_pixels > 0);
            }
        }
    }
}
TEST_CASE(DecimalOneBasedRowHeaderDoesNotDependOnDeviceData) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Framebuffer fb(640, 480); Tune tune; Pattern preview;
    RenderPreviewScreen(fb, tune, preview);
    const std::vector<Color> baseline(fb.PixelData(), fb.PixelData() + 640 * 480);
    auto live = ConnectedDraft();
    for (unsigned available = 0; available < 2; ++available) {
        if (!available) live->device_pattern.reset(); else live = ConnectedDraft();
        RenderMainScreen(fb, tune, preview, live);
        for (unsigned y = 38; y < 46; ++y) for (unsigned x = 2; x < 28; ++x)
            CHECK(std::memcmp(&baseline[y * 640 + x], &fb.PixelData()[y * 640 + x], sizeof(Color)) == 0);
    }
}

TEST_CASE(LiveGreyRowAndFontArrowFollowReportedPositionOnly) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    auto live = ConnectedDraft();
    live->fresh = true; live->position.running = true; live->position.valid = true;
    live->position.tick = 12 * 96; live->position.row = 12;
    LocalPatternEditor editor; editor.Sync(live);
    Framebuffer fb(640, 480), expected(640, 480); Tune tune; Pattern preview;
    // Compare the marker bitmap with the same actual font glyph used in preview.
    expected.Clear(Color{30, 30, 30});
    DrawFixedText(expected, 23, 220, "\xC2\xA6", Color{192, 192, 192});
    for (unsigned mode = 0; mode < 6; ++mode) {
        auto view = live;
        if (mode == 1) { view->position.running = false; view->position.paused = true; view->position.version = 2; }
        if (mode == 2) view->fresh = false;
        if (mode == 3) view->position.valid = false;
        if (mode == 4) view->position.running = false;
        if (mode == 5) view->telemetry_available = false;
        RenderMainScreen(fb, tune, preview, view, &editor);
        const bool visible = mode == 0;
        const auto& background = fb.PixelData()[218 * 640 + 32];
        CHECK_EQ(background.r, visible ? 30 : 16);
        CHECK_EQ(background.g, background.r); CHECK_EQ(background.b, background.r);
        unsigned markers = 0;
        for (unsigned y = 220; y < 229; ++y) for (unsigned x = 23; x < 28; ++x) {
            const auto& pixel = fb.PixelData()[y * 640 + x];
            if (pixel.r == 192 && pixel.g == 192 && pixel.b == 192) ++markers;
            if (visible) CHECK(std::memcmp(&pixel, &expected.PixelData()[y * 640 + x], sizeof(Color)) == 0);
        }
        CHECK_EQ(markers > 0, visible);
        // Edit cursor remains at row zero, never replacing the playback marker.
        if (mode != 5) CHECK_EQ(fb.PixelData()[62 * 640 + 36].r, 255);
    }
}

TEST_CASE(EditorUsesActualCoreTimingBaselineAndRestore) {
    auto live=ConnectedDraft(); live->device_pattern->pattern.cells[0][0]={NOTE_OFF,7};
    live->device_pattern->pattern.note_off_timing[0][0]=BroTracker::NoteOffTiming::EndOfPosition;
    LocalPatternEditor editor; editor.Sync(live); CHECK(!editor.Dirty());
    CHECK_EQ(editor.OffTiming(0,0),BroTracker::NoteOffTiming::EndOfPosition);
    CHECK_EQ(editor.Draft()->note_off_timing[0][0],BroTracker::NoteOffTiming::EndOfPosition);
    CHECK(editor.Apply(EditorAction::Right)); CHECK(editor.Apply(EditorAction::Increment)); CHECK(editor.Dirty());
    CHECK_EQ(editor.OffTiming(0,0),BroTracker::NoteOffTiming::Arrival);
    CHECK(editor.Apply(EditorAction::Decrement)); CHECK(!editor.Dirty());
    CHECK(editor.Apply(EditorAction::Clear)); CHECK(editor.Dirty());
    CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
    CHECK_EQ(editor.OffTiming(0,0),BroTracker::NoteOffTiming::EndOfPosition);
    CHECK_EQ(editor.Draft()->cells[0][0].instrument,7);
    editor.Sync(std::nullopt); live->device_pattern->pattern.note_off_timing[0][0]=static_cast<BroTracker::NoteOffTiming>(2);
    editor.Sync(live); CHECK(!editor.Ready());
}

TEST_CASE(NoteDeleteAtomicallyClearsInstrumentAndOffTiming) {
    for (const auto note : {Note(60), Note(NOTE_OFF), Note(NOTE_EMPTY)}) {
        auto live=ConnectedDraft(); live->device_pattern->pattern.cells[0][0]={note,0};
        live->device_pattern->pattern.note_off_timing[0][0]=BroTracker::NoteOffTiming::EndOfPosition;
        LocalPatternEditor editor; editor.Sync(live);
        CHECK(editor.Apply(EditorAction::Clear));
        CHECK_EQ(editor.Draft()->cells[0][0].note,NOTE_EMPTY);
        CHECK_EQ(editor.Draft()->cells[0][0].instrument,BroTracker::kNoInstrumentUpdate);
        CHECK_EQ(editor.Draft()->note_off_timing[0][0],BroTracker::NoteOffTiming::Arrival);
        CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
        CHECK(editor.Apply(EditorAction::SetValue,60)); CHECK(editor.Apply(EditorAction::Right));
        CHECK(editor.Apply(EditorAction::Clear)); CHECK_EQ(editor.Draft()->cells[0][0].note,60);
        CHECK_EQ(editor.Draft()->cells[0][0].instrument,255);
    }
}

TEST_CASE(OneBasedInstrumentDisplayAndRawEditorBounds) {
    CHECK_EQ(FormatInstrument(0),"01"); CHECK_EQ(FormatInstrument(1),"02");
    CHECK_EQ(FormatInstrument(255),"--"); CHECK_EQ(FormatInstrument(98),"99");
    CHECK_EQ(FormatInstrument(99),"100"); CHECK_EQ(FormatInstrument(254),"255");
    for(const auto action : {EditorAction::Increment,EditorAction::Decrement}) {
        auto live=ConnectedDraft(); live->device_pattern->pattern.cells[0][0].instrument=255;
        LocalPatternEditor editor; editor.Sync(live); CHECK(editor.Apply(EditorAction::Right));
        CHECK(editor.Apply(action)); CHECK_EQ(editor.Draft()->cells[0][0].instrument,0);
        CHECK_EQ(FormatInstrument(editor.Draft()->cells[0][0].instrument),"01");
        CHECK(editor.Apply(EditorAction::Decrement)); CHECK_EQ(editor.Draft()->cells[0][0].instrument,255);
        CHECK(editor.Apply(EditorAction::Increment)); CHECK_EQ(editor.Draft()->cells[0][0].instrument,0);
        CHECK(editor.Apply(EditorAction::Increment)); CHECK_EQ(editor.Draft()->cells[0][0].instrument,1);
        CHECK_EQ(FormatInstrument(editor.Draft()->cells[0][0].instrument),"02");
        CHECK(!editor.Apply(EditorAction::SetValue,254));
        CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
        CHECK_EQ(FormatInstrument(editor.Draft()->cells[0][0].instrument),"--");
    }
}

TEST_CASE(PatternDerivedEntrySkipsSpecialCellsAndStaysInChannel) {
    for(const auto direction : {EditorAction::Increment,EditorAction::Decrement}) {
        auto live=ConnectedDraft(); live->device_pattern->version=2;
        auto& pattern=live->device_pattern->pattern;
        pattern.cells[0][0]={60,1}; pattern.cells[1][0]={72,255};
        pattern.cells[2][0]={NOTE_OFF,7}; pattern.cells[3][0]={NOTE_EMPTY,9};
        pattern.cells[0][1]={84,255}; pattern.cells[15][1]={90,255};
        LocalPatternEditor editor; editor.Sync(live);
        for(unsigned i=0;i<4;++i) CHECK(editor.Apply(EditorAction::Down));
        CHECK(editor.Apply(direction)); CHECK_EQ(editor.Draft()->cells[4][0].note,72);
        CHECK_EQ(editor.Draft()->cells[4][0].instrument,255);
        CHECK(editor.Apply(direction)); CHECK_EQ(editor.Draft()->cells[4][0].note,direction==EditorAction::Increment ? 73 : 71);
        CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
        CHECK(editor.Apply(direction)); CHECK_EQ(editor.Draft()->cells[4][0].note,72);
        auto accepted=*editor.Baseline(); accepted.pattern=*editor.Draft(); CHECK(editor.Rebase(accepted));
        CHECK(editor.Apply(EditorAction::Down)); CHECK(editor.Apply(direction));
        CHECK_EQ(editor.Draft()->cells[5][0].note,72);
        CHECK(editor.Apply(EditorAction::NextChannel)); CHECK(editor.Apply(direction));
        CHECK_EQ(editor.Draft()->cells[5][1].note,84);
        CHECK(editor.Apply(EditorAction::Restore));
        for(unsigned i=0;i<5;++i) CHECK(editor.Apply(EditorAction::Up));
        CHECK(editor.Apply(EditorAction::Clear)); CHECK(editor.Apply(direction));
        CHECK_EQ(editor.Draft()->cells[0][1].note,60); // No other channel or end-of-pattern wrap.
    }
}
TEST_CASE(PatternDerivedEntryReflectsDraftDeletionAndExistingPitchChanges) {
    for(const auto direction : {EditorAction::Increment,EditorAction::Decrement}) {
        LocalPatternEditor editor; editor.Sync(ConnectedDraft());
        CHECK(editor.Apply(direction)); const auto pitch=direction==EditorAction::Increment ? 61 : 59;
        CHECK(editor.Apply(EditorAction::Down)); CHECK(editor.Apply(direction));
        CHECK_EQ(editor.Draft()->cells[1][0].note,pitch);
        CHECK(editor.Apply(EditorAction::Clear)); CHECK(editor.Apply(EditorAction::Up));
        CHECK(editor.Apply(EditorAction::Clear)); CHECK(editor.Apply(EditorAction::Down));
        CHECK(editor.Apply(direction)); CHECK_EQ(editor.Draft()->cells[1][0].note,60);
        CHECK(editor.Apply(EditorAction::NoteOff)); CHECK(editor.Apply(direction));
        CHECK_EQ(editor.Draft()->cells[1][0].note,direction==EditorAction::Increment?24:127); // OFF exits in the logical direction.
    }
}
TEST_CASE(PatternDerivedHeldEntryThenDirectionalRepeat) {
    for(const auto direction : {EditorAction::Increment,EditorAction::Decrement}) {
        auto live=ConnectedDraft(); live->device_pattern->pattern.cells[0][0].note=72;
        LocalPatternEditor editor; editor.Sync(live); CHECK(editor.Apply(EditorAction::Down));
        EditorRepeat repeat; CHECK(repeat.Begin(direction,0,editor));
        CHECK_EQ(editor.Draft()->cells[1][0].note,72);
        CHECK(!repeat.Tick(399,true,editor)); CHECK(repeat.Tick(400,true,editor));
        CHECK_EQ(editor.Draft()->cells[1][0].note,direction==EditorAction::Increment ? 73 : 71);
        CHECK(!repeat.Tick(499,true,editor)); CHECK(repeat.Tick(500,true,editor));
        CHECK_EQ(editor.Draft()->cells[1][0].note,direction==EditorAction::Increment ? 74 : 70);
    }
}

TEST_CASE(EditorHistoryAtomicDeleteRestoreAndBaseline) {
    LocalPatternEditor editor; auto live=ConnectedDraft(); editor.Sync(live);
    CHECK(!editor.CanUndo());
    CHECK(editor.Apply(EditorAction::NoteOff));
    CHECK(editor.Apply(EditorAction::Right));
    CHECK(editor.Apply(EditorAction::Increment));
    CHECK(editor.Apply(EditorAction::Left));
    const auto cursor=editor.Cursor();
    CHECK(editor.Apply(EditorAction::Clear));
    CHECK_EQ(editor.Draft()->cells[0][0].note,NOTE_EMPTY);
    CHECK_EQ(editor.Draft()->cells[0][0].instrument,255);
    CHECK(editor.Undo());
    CHECK_EQ(editor.Draft()->cells[0][0].note,NOTE_OFF);
    CHECK_EQ(editor.Draft()->cells[0][0].instrument,1);
    CHECK(editor.OffTiming(0,0)==BroTracker::NoteOffTiming::EndOfPosition);
    CHECK_EQ(editor.Cursor().row,cursor.row); CHECK(editor.Cursor().field==cursor.field);
    CHECK(editor.Redo()); CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
    CHECK(editor.Undo()); CHECK(editor.Dirty());
    CHECK_EQ(editor.Draft()->cells[0][0].note,NOTE_EMPTY);
    CHECK(editor.Redo()); CHECK(!editor.Dirty());
    CHECK(editor.Apply(EditorAction::Increment));
    auto published=*editor.Baseline(); published.version=2; published.pattern=*editor.Draft();
    CHECK(editor.Rebase(published)); CHECK(!editor.Dirty());
    CHECK(editor.Undo()); CHECK(editor.Dirty()); CHECK_EQ(editor.Draft()->cells[0][0].note,60);
    CHECK(editor.Redo()); CHECK(!editor.Dirty());
    // Earlier Restore retains its captured target despite the changed baseline.
    CHECK(editor.Undo()); CHECK(editor.Undo()); CHECK_EQ(editor.Draft()->cells[0][0].note,NOTE_EMPTY);
    CHECK(editor.Redo()); CHECK_EQ(editor.Draft()->cells[0][0].note,60);
}
TEST_CASE(EditorHistoryWholePatternRestoreAndBranching) {
    LocalPatternEditor editor; editor.Sync(ConnectedDraft());
    CHECK(editor.Apply(EditorAction::Increment));
    CHECK(editor.Apply(EditorAction::Down)); CHECK(editor.Apply(EditorAction::Increment));
    CHECK(editor.Apply(EditorAction::NextChannel)); CHECK(editor.Apply(EditorAction::Right));
    CHECK(editor.Apply(EditorAction::Increment));
    const auto changed=*editor.Draft();
    CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
    CHECK(editor.Undo()); CHECK(BroTracker::SamePattern(changed,*editor.Draft()));
    CHECK(editor.Redo()); CHECK(!editor.Dirty()); CHECK(editor.Undo());
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(!editor.CanRedo());
    editor.SetLocked(true); CHECK(!editor.CanUndo()); CHECK(!editor.Undo()); CHECK(!editor.Redo());
    CHECK(!editor.Apply(EditorAction::Restore)); CHECK(editor.Apply(EditorAction::Up));
    editor.SetLocked(false); CHECK(editor.CanUndo());
    editor.ResetContext(); CHECK(!editor.Ready()); CHECK(!editor.CanUndo());
    editor.Sync(ConnectedDraft()); CHECK(!editor.CanUndo());
}
TEST_CASE(EditorHistoryCapacityNoOpsAndRecovery) {
    LocalPatternEditor editor; auto live=ConnectedDraft(); editor.Sync(live);
    CHECK(editor.Apply(EditorAction::SetValue,60)); CHECK(!editor.CanUndo());
    CHECK(editor.Apply(EditorAction::Down)); CHECK(!editor.CanUndo());
    for(unsigned i=0;i<70;++i) CHECK(editor.Apply(EditorAction::Increment));
    unsigned undone=0; while(editor.Undo()) ++undone;
    CHECK_EQ(undone,64u); CHECK_EQ(editor.Draft()->cells[1][0].note,65);
    for(unsigned i=0;i<64;++i) { CHECK(editor.Redo()); }
    CHECK(!editor.CanRedo());
    const auto unchanged=*editor.Draft(); CHECK(editor.RecoverDraft(unchanged)); CHECK(editor.CanUndo());
    // Preview readback never changes baseline or dirty comparison.
    CHECK(editor.Dirty()); CHECK_EQ(editor.Baseline()->pattern.cells[1][0].note,NOTE_EMPTY);
    auto different=unchanged; different.cells[1][0].note=60;
    CHECK(editor.RecoverDraft(different)); CHECK(!editor.CanUndo());
    CHECK(editor.Apply(EditorAction::Increment)); CHECK(editor.CanUndo());
    editor.Sync(std::nullopt); CHECK(!editor.Ready()); CHECK(!editor.CanUndo()); CHECK(!editor.Undo());
    // Even an identical snapshot cannot prove context continuity in this protocol.
    editor.Sync(live); CHECK(!editor.CanUndo()); CHECK(!editor.CanRedo());
}

TEST_CASE(EditorHistoryFullCapacityTransaction) {
    auto live=ConnectedDraft(); live->position.channels=8;
    live->device_pattern->pattern.active_channels=8;
    LocalPatternEditor editor; editor.Sync(live);
    const auto baseline=*editor.Draft();
    for(unsigned r=0;r<16;++r) {
        for(unsigned c=0;c<8;++c) {
            CHECK(editor.Apply(EditorAction::SetValue,70));
            CHECK(editor.Apply(EditorAction::NextChannel));
        }
        if(r<15) CHECK(editor.Apply(EditorAction::Down));
    }
    const auto modified=*editor.Draft();
    CHECK(editor.Apply(EditorAction::Restore)); CHECK(!editor.Dirty());
    CHECK(editor.Undo()); CHECK(BroTracker::SamePattern(*editor.Draft(),modified));
    CHECK(editor.Redo()); CHECK(BroTracker::SamePattern(*editor.Draft(),baseline));
    CHECK_EQ(sizeof(PatternEditHistory::Change),8u);
}

TEST_CASE(PatternAndLoadSaveOmitGainReadouts) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Framebuffer fb(640,480); Tune tune; Pattern preview; auto live=ConnectedDraft();
    LocalPatternEditor editor; editor.Sync(live);
    HostPanelInformation panel{"Connected - PLAYING","STOP pending, then EXIT","Preview synchronized"};
    RenderMainScreen(fb,tune,preview,live,&editor,panel);
    const std::vector<Color> before(fb.PixelData(),fb.PixelData()+640*480);
    live->gains_supported=true; BroTracker::HostGainState applied; applied.applied_id=UINT32_MAX;
    applied.gains.channels[2]=0; live->channel_gains=applied;
    BroTracker::Pcm16ChannelGains desired; desired.channels[2]=12345; live->desired_gains=desired;
    for(auto status:{"Channel gains pending","Channel gains submitted; awaiting application","Channel gains rejected"}) {
        live->gain_status=status; RenderMainScreen(fb,tune,preview,live,&editor,panel);
        CHECK(!std::memcmp(before.data(),fb.PixelData(),before.size()*sizeof(Color)));
        CHECK(!editor.Dirty());
        panel.load_save_screen=true;RenderMainScreen(fb,tune,preview,live,&editor,panel);
        const Framebuffer diagnostics=fb;
        live->gain_status="Other gain diagnostics";RenderMainScreen(fb,tune,preview,live,&editor,panel);
        CHECK(PatternRenderReference::SameRect(diagnostics,fb,466,38,165,404));
        CHECK(PatternRenderReference::SameRect(diagnostics,fb,0,0,454,480));
        panel.load_save_screen=false;
    }
    live->channel_gains.reset(); live->desired_gains.reset(); live->gain_status="Channel gains awaiting state";
    RenderMainScreen(fb,tune,preview,live,&editor,panel); CHECK(!editor.CanUndo());
}

TEST_CASE(EmptyNoteC3FallbackPreservesInstrumentAndHistory) {
    for (const auto direction : {EditorAction::Increment, EditorAction::Decrement}) {
        auto live = ConnectedDraft();
        auto& pattern = live->device_pattern->pattern;
        pattern.cells[0][0] = {NOTE_OFF, 7};
        pattern.cells[1][0] = {NOTE_EMPTY, 9};
        pattern.cells[3][0] = {NOTE_EMPTY, 5};
        pattern.cells[0][1] = {84, 1}; // Other channels cannot provide a pitch.
        LocalPatternEditor editor; editor.Sync(live);
        for (unsigned row = 0; row < 3; ++row) CHECK(editor.Apply(EditorAction::Down));
        const auto cursor = editor.Cursor();
        CHECK(editor.Apply(direction));
        CHECK_EQ(editor.Draft()->cells[3][0].note, 60);
        CHECK_EQ(editor.Draft()->cells[3][0].instrument, 5);
        CHECK(editor.Undo());
        CHECK_EQ(editor.Draft()->cells[3][0].note, NOTE_EMPTY);
        CHECK_EQ(editor.Draft()->cells[3][0].instrument, 5);
        CHECK(!editor.Dirty());
        CHECK(editor.Redo());
        CHECK_EQ(editor.Draft()->cells[3][0].note, 60);
        CHECK_EQ(editor.Cursor().row, cursor.row);
        CHECK_EQ(editor.Cursor().channel, cursor.channel);
        CHECK(editor.Cursor().field == cursor.field);
        CHECK(editor.Apply(direction));
        CHECK_EQ(editor.Draft()->cells[3][0].note,
                 direction == EditorAction::Increment ? 61 : 59);
        CHECK_EQ(editor.Draft()->cells[3][0].instrument, 5);
        CHECK(editor.Apply(EditorAction::Restore));
        EditorRepeat repeat;
        CHECK(repeat.Begin(direction, 0, editor));
        CHECK_EQ(editor.Draft()->cells[3][0].note, 60);
        CHECK(!repeat.Tick(399, true, editor));
        CHECK(repeat.Tick(400, true, editor));
        CHECK_EQ(editor.Draft()->cells[3][0].note,
                 direction == EditorAction::Increment ? 61 : 59);
    }
}

TEST_CASE(EditorOffCyclesPreserveInstrumentAndUndoTiming) {
    LocalPatternEditor e; e.Sync(ConnectedDraft());
    CHECK(e.Apply(EditorAction::Right)); CHECK(e.Apply(EditorAction::SetValue,17)); CHECK(e.Apply(EditorAction::Left));
    CHECK(e.Apply(EditorAction::SetValue,24));
    for(unsigned note=25;note<=127;++note) {CHECK(e.Apply(EditorAction::Increment)); CHECK_EQ(e.Draft()->cells[0][0].note,note);}
    CHECK(e.Apply(EditorAction::Increment)); CHECK_EQ(e.Draft()->cells[0][0].note,NOTE_OFF);
    CHECK_EQ(e.Draft()->cells[0][0].instrument,17); CHECK(e.OffTiming(0,0)==LocalNoteOffTiming::Arrival);
    CHECK(e.Apply(EditorAction::Right)); CHECK(e.Apply(EditorAction::Increment)); CHECK(e.Apply(EditorAction::Left));
    CHECK(e.OffTiming(0,0)==LocalNoteOffTiming::EndOfPosition);
    CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].note,127);
    CHECK(e.OffTiming(0,0)==LocalNoteOffTiming::Arrival); CHECK(e.Undo());
    CHECK_EQ(e.Draft()->cells[0][0].note,NOTE_OFF); CHECK(e.OffTiming(0,0)==LocalNoteOffTiming::EndOfPosition);
    CHECK(e.Redo()); CHECK_EQ(e.Draft()->cells[0][0].note,127);
    for(unsigned note=126;note>=24;--note) {CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].note,note);}
    CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].note,NOTE_OFF);
    CHECK(e.Apply(EditorAction::Increment)); CHECK_EQ(e.Draft()->cells[0][0].note,24);
    CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].note,NOTE_OFF);
    CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].note,127);
    CHECK_EQ(e.Draft()->cells[0][0].instrument,17);
}
TEST_CASE(SharedValueStepDirectionAppliesOnceAndRepeatsThroughOff) {
    for(auto direction : {BroTracker::ValueStepDirection::Normal,BroTracker::ValueStepDirection::Reversed}) {
        for(auto request : {EditorAction::Increment,EditorAction::Decrement}) {
            LocalPatternEditor e; e.Sync(ConnectedDraft()); EditorStepInput input(direction);
            const auto logical=ResolveEditorStep(request,EditField::Note,direction);
            const auto endpoint=logical==EditorAction::Increment?127:24;
            const auto next=logical==EditorAction::Increment?24:127;
            CHECK(e.Apply(EditorAction::SetValue,endpoint)); CHECK(input.Begin(request,0,e));
            CHECK_EQ(e.Draft()->cells[0][0].note,NOTE_OFF);
            CHECK(!input.Tick(399,true,e)); CHECK(input.Tick(400,true,e)); CHECK_EQ(e.Draft()->cells[0][0].note,next);
            input.Release(request); CHECK(!input.Tick(1000,true,e));
            CHECK(e.Apply(EditorAction::Clear)); CHECK(input.Begin(request,1100,e));
            CHECK_EQ(e.Draft()->cells[0][0].note,60); input.Cancel();
            CHECK(e.Apply(EditorAction::SetValue,74)); CHECK(e.Apply(EditorAction::Down)); CHECK(e.Apply(EditorAction::Clear));
            CHECK(input.Begin(request,1200,e)); CHECK_EQ(e.Draft()->cells[1][0].note,74);
            CHECK_EQ(e.Draft()->cells[1][0].instrument,255); input.Cancel();
            CHECK(e.Apply(EditorAction::Right)); CHECK(input.Begin(EditorAction::Increment,1300,e));
            CHECK_EQ(e.Draft()->cells[1][0].instrument,0); input.Cancel();
            CHECK(input.Begin(EditorAction::Increment,1400,e)); CHECK_EQ(e.Draft()->cells[1][0].instrument,direction==BroTracker::ValueStepDirection::Normal ? 1 : 255); input.Cancel();
            CHECK(e.Apply(EditorAction::Left)); CHECK(e.Apply(EditorAction::NoteOff)); CHECK(e.Apply(EditorAction::Right));
            CHECK(input.Begin(request,1500,e)); CHECK(e.OffTiming(1,0)==LocalNoteOffTiming::EndOfPosition);
            input.Cancel(); CHECK_EQ(e.Draft()->cells[1][0].instrument,direction==BroTracker::ValueStepDirection::Normal ? 1 : 255);
        }
    }
}

TEST_CASE(NumericInstrumentCycleEntryNavigationHistoryAndHighDeviceIds) {
    for(const auto action:{EditorAction::Increment,EditorAction::Decrement}) {
        LocalPatternEditor e; e.Sync(ConnectedDraft()); CHECK(e.Apply(EditorAction::Right));
        CHECK(e.Apply(EditorAction::Clear)); CHECK(e.Apply(action)); CHECK_EQ(e.Draft()->cells[0][0].instrument,0);
        CHECK_EQ(e.Draft()->cells[0][0].note,60);
        CHECK(e.Apply(EditorAction::SetValue,action==EditorAction::Increment ? 98 : 0));
        CHECK(e.Apply(action)); CHECK_EQ(e.Draft()->cells[0][0].instrument,255);
        CHECK(e.Apply(action)); CHECK_EQ(e.Draft()->cells[0][0].instrument,action==EditorAction::Increment ? 0 : 98);
        CHECK(e.Undo()); CHECK_EQ(e.Draft()->cells[0][0].instrument,255); CHECK(e.Redo());
        CHECK(e.Apply(EditorAction::SetValue,0)); CHECK(e.Apply(EditorAction::Decrement));
        CHECK(e.Apply(EditorAction::Left)); CHECK(e.Apply(EditorAction::Right));
        CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].instrument,0);
        CHECK(e.Apply(EditorAction::Clear)); CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].instrument,0);
        CHECK_EQ(e.Draft()->cells[0][0].note,60);
    }
    auto live=ConnectedDraft(); live->device_pattern->pattern.cells[0][0].instrument=254;
    LocalPatternEditor high; high.Sync(live); CHECK(high.Apply(EditorAction::Right));
    CHECK(!high.Apply(EditorAction::Increment)); CHECK(!high.Apply(EditorAction::Decrement));
    CHECK(!high.Apply(EditorAction::SetValue,99)); CHECK(!high.Dirty());
    CHECK_EQ(high.Draft()->cells[0][0].instrument,254); CHECK_EQ(FormatInstrument(254),"255");
    CHECK(high.Apply(EditorAction::Clear)); CHECK(high.Undo()); CHECK_EQ(high.Draft()->cells[0][0].instrument,254);
    CHECK(high.Apply(EditorAction::Restore)); CHECK_EQ(high.Draft()->cells[0][0].instrument,254);
}
TEST_CASE(NumericInstrumentDirectionHoldsBoundaryPauseAndOffTiming) {
    for(const auto direction:{BroTracker::ValueStepDirection::Normal,BroTracker::ValueStepDirection::Reversed})
    for(const auto request:{EditorAction::Increment,EditorAction::Decrement}) {
        LocalPatternEditor e; e.Sync(ConnectedDraft()); CHECK(e.Apply(EditorAction::Right));
        const auto logical=ResolveEditorStep(request,EditField::Instrument,direction);
        const bool increase=logical==EditorAction::Increment;
        CHECK(e.Apply(EditorAction::SetValue,increase ? 97 : 1));
        EditorStepInput input(direction); CHECK(input.Begin(request,0,e));
        CHECK_EQ(e.Draft()->cells[0][0].instrument,increase ? 98 : 0);
        CHECK(!input.Tick(399,true,e)); CHECK(input.Tick(400,true,e)); CHECK_EQ(e.Draft()->cells[0][0].instrument,255);
        CHECK(!input.Tick(799,true,e)); CHECK(input.Tick(800,true,e)); CHECK_EQ(e.Draft()->cells[0][0].instrument,increase ? 0 : 98);
        CHECK(!input.Tick(899,true,e)); CHECK(input.Tick(900,true,e)); CHECK_EQ(e.Draft()->cells[0][0].instrument,increase ? 1 : 97);
        input.Cancel(); CHECK(e.Apply(EditorAction::Left)); CHECK(e.Apply(EditorAction::NoteOff)); CHECK(e.Apply(EditorAction::Right));
        const auto instrument=e.Draft()->cells[0][0].instrument;
        CHECK(input.Begin(request,1000,e)); CHECK(e.OffTiming(0,0)==LocalNoteOffTiming::EndOfPosition);
        CHECK(input.Tick(1400,true,e)); CHECK(e.OffTiming(0,0)==LocalNoteOffTiming::Arrival);
        CHECK_EQ(e.Draft()->cells[0][0].instrument,instrument);
    }
}

TEST_CASE(InstrumentCycleMatchingReadbackPreservesInteractionButReplacementResets) {
    LocalPatternEditor e; e.Sync(ConnectedDraft()); CHECK(e.Apply(EditorAction::Right));
    CHECK(e.Apply(EditorAction::SetValue,0)); CHECK(e.Apply(EditorAction::Decrement));
    const auto empty=*e.Draft(); CHECK(e.RecoverDraft(empty));
    CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].instrument,98);
    CHECK(e.RecoverDraft(empty)); CHECK(e.Apply(EditorAction::Decrement));
    CHECK_EQ(e.Draft()->cells[0][0].instrument,0);
    CHECK(e.Apply(EditorAction::Decrement)); CHECK(e.Apply(EditorAction::Increment));
    CHECK_EQ(e.Draft()->cells[0][0].instrument,0); // Opposite direction leaves cycled empty correctly.
    CHECK(e.Apply(EditorAction::Decrement)); CHECK(!e.Apply(EditorAction::SetValue,99));
    CHECK(e.Apply(EditorAction::Decrement)); CHECK_EQ(e.Draft()->cells[0][0].instrument,98);
    e.Sync(std::nullopt); e.Sync(ConnectedDraft()); CHECK_EQ(e.Cursor().field,EditField::Instrument);
    CHECK(e.Apply(EditorAction::Clear)); CHECK(e.Apply(EditorAction::Decrement));
    CHECK_EQ(e.Draft()->cells[0][0].instrument,0);
}

TEST_CASE(BeatNavigationUsesHighlightedRowsVisibleBoundsAndPreservesEditorData) {
    CHECK(PatternGrid::IsBeatRow(0)); CHECK(PatternGrid::IsBeatRow(4));
    CHECK(!PatternGrid::IsBeatRow(3));
    for (unsigned length : {1u, 2u, 4u, 5u, 6u, 8u, 9u, 16u, 31u, 32u, 33u, 64u}) {
        auto live = ConnectedDraft();
        live->position.rows = length; live->device_pattern->pattern.active_rows = length;
        for (unsigned origin = 0; origin < length; ++origin) {
            LocalPatternEditor editor; editor.Sync(live); CHECK(editor.Ready());
            for (unsigned i = 0; i < origin; ++i) CHECK(editor.Apply(EditorAction::Down));
            CHECK(editor.Apply(EditorAction::NextChannel)); CHECK(editor.Apply(EditorAction::Right));
            const auto before = *editor.Draft(); const auto cursor = editor.Cursor();
            for (const bool forward : {false, true}) {
                // Independent row-by-row oracle, using the renderer's highlight predicate.
                auto expected = origin;
                if (forward) {
                    for (unsigned r = origin + 1; r < length && r < ((origin/32)+1)*32; ++r)
                        if (PatternGrid::IsBeatRow(r)) { expected = r; break; }
                } else {
                    for (unsigned r = origin; r > (origin/32)*32; --r)
                        if (PatternGrid::IsBeatRow(r-1)) { expected = r-1; break; }
                }
                editor.SetLocked(true); // Publication locks data, not navigation.
                CHECK_EQ(editor.Apply(forward ? EditorAction::NextBeat : EditorAction::PreviousBeat), expected != origin || (!forward && !origin));
                CHECK_EQ(editor.Cursor().row, expected);
                CHECK_EQ(editor.Cursor().channel, cursor.channel); CHECK(editor.Cursor().field == cursor.field);
                CHECK(BroTracker::SamePattern(before, *editor.Draft()));
                CHECK(!editor.Dirty()); CHECK(!editor.CanUndo()); CHECK(!editor.CanRedo());
                BroTracker::SparsePreviewCell captured;
                for (unsigned i = 0; i < BroTracker::kSparsePreviewCellCapacity; ++i)
                    CHECK(!editor.TakeCapturedCell(i, captured));
                if(editor.Cursor().header) CHECK(editor.Apply(EditorAction::Down));
                while (editor.Cursor().row < origin) CHECK(editor.Apply(EditorAction::Down));
                while (editor.Cursor().row > origin) CHECK(editor.Apply(EditorAction::Up));
            }
        }
    }
}

TEST_CASE(EditorRestoresValidCursorAndClampsChangedPatternDimensions) {
    LocalPatternEditor editor;editor.Sync(ConnectedDraft());
    EditCursor cursor{12,1,EditField::Instrument,false};editor.RestoreCursor(cursor);
    CHECK_EQ(editor.Cursor().row,12u);CHECK_EQ(editor.Cursor().channel,1u);CHECK_EQ(editor.Cursor().field,EditField::Instrument);
    auto live=ConnectedDraft();live->device_pattern->pattern.active_rows=4;live->device_pattern->pattern.active_channels=1;
    live->position.rows=4;live->position.channels=1;editor.ResetContext();editor.Sync(live);editor.RestoreCursor(cursor);
    CHECK_EQ(editor.Cursor().row,3u);CHECK_EQ(editor.Cursor().channel,0u);CHECK_EQ(editor.Cursor().field,EditField::Instrument);
    cursor.header=true;editor.RestoreCursor(cursor);CHECK(editor.Cursor().header);CHECK_EQ(editor.Cursor().row,0u);
}

TEST_CASE(SessionRestorationRetainsKnownCursorAndDefaultsOnlyForFreshEditor) {
    for(bool header:{false,true}) {
        LocalPatternEditor editor;editor.Sync(ConnectedDraft());editor.RestoreCursor({12,1,EditField::Instrument,header});
        const auto cursor=editor.Cursor();editor.Sync(std::nullopt);editor.Sync(std::nullopt);
        auto restored=ConnectedDraft();restored->device_pattern->pattern.active_rows=4;restored->device_pattern->pattern.active_channels=1;
        restored->position.rows=4;restored->position.channels=1;editor.Sync(restored);
        CHECK(editor.Ready());CHECK_EQ(editor.Cursor().row,header?0u:3u);CHECK_EQ(editor.Cursor().channel,0u);
        CHECK_EQ(editor.Cursor().field,cursor.field);CHECK_EQ(editor.Cursor().header,header);
        editor.ResetContext(true);editor.Sync(restored);CHECK_EQ(editor.Cursor().row,header?0u:3u);CHECK_EQ(editor.Cursor().field,EditField::Instrument);
        LocalPatternEditor fresh;fresh.Sync(restored);CHECK_EQ(fresh.Cursor().row,0u);CHECK_EQ(fresh.Cursor().channel,0u);
        CHECK_EQ(fresh.Cursor().field,EditField::Note);CHECK(!fresh.Cursor().header);
    }
}

#include "ui/instrument_navigation.h"
TEST_CASE(InstrumentEntryUsesExplicitCellOrDefaultWithoutAssignment) {
    auto view=ConnectedDraft();
    for(auto field:{EditField::Note,EditField::Instrument}) {
        for(unsigned id:{0u,1u,98u,99u,254u,255u})for(auto note:{NOTE_EMPTY,Note(60),NOTE_OFF}) {
            view->device_pattern->pattern.cells[0][0]={note,static_cast<std::uint8_t>(id)};
            LocalPatternEditor e;e.Sync(view);e.RestoreCursor({0,0,field,false});
            const auto original=*e.Draft();const auto entry=CaptureInstrumentEntry(e);
            const bool expected=!(note==NOTE_OFF && field==EditField::Instrument) && (id<99 || id==255);
            CHECK_EQ(bool(entry),expected);
            if(expected)CHECK_EQ(entry.number,id==255?1u:id+1);
            else CHECK(!entry.reason.empty());
            CHECK(BroTracker::SamePattern(original,*e.Draft()));
            e.SelectHeader(0);CHECK(!CaptureInstrumentEntry(e));
        }
    }
    LocalPatternEditor e;CHECK(!CaptureInstrumentEntry(e));
}

#include "bringup/instrument_identity.h"
#include "bringup/pattern_fixture.h"
TEST_CASE(InstrumentIdentityUsesActualBindingTypesAndStrictBoundedWireFacts) {
    BroTracker::VariableRateSampleBindings bindings;bindings.count=3;
    bindings.bindings[0].instrument=77;bindings.bindings[0].type=BroTracker::InstrumentType::Synth;
    bindings.bindings[1].instrument=0;bindings.bindings[1].type=BroTracker::InstrumentType::MIDI;
    bindings.bindings[2].instrument=2;bindings.bindings[2].type=BroTracker::InstrumentType::Sample;
    CHECK_EQ(BroTracker::InstrumentBindingIdentity(bindings,77),3u);
    CHECK_EQ(BroTracker::InstrumentBindingIdentity(bindings,0),2u);
    CHECK_EQ(BroTracker::InstrumentBindingIdentity(bindings,2),1u);
    CHECK_EQ(BroTracker::InstrumentBindingIdentity(bindings,98),0u);
    unsigned id=0,type=0;
    for(const char* line:{"BTINS1 STATE 1 99 1","BTINS1 STATE 1 -1 2","BTINS1 STATE 1 0 4","BTINS1 STATE 1 0 1 extra","BTINS1 STATE 2 0 1"})
        CHECK(!BroTracker::ParseInstrumentIdentity(line,std::strlen(line),id,type));
    const char* line="BTINS1 STATE 1 98 0";CHECK(BroTracker::ParseInstrumentIdentity(line,std::strlen(line),id,type));CHECK_EQ(id,98u);CHECK_EQ(type,0u);
}

TEST_CASE(InstrumentAndSessionContextRetainValidRowsBeyondViewportWithoutResize) {
    auto view=ConnectedDraft();view->device_pattern->pattern.active_rows=64;view->position.rows=64;
    LocalPatternEditor editor;editor.Sync(view);editor.RestoreCursor({55,1,EditField::Instrument,false});
    CHECK_EQ(editor.Cursor().row,55u);CHECK_EQ(editor.Draft()->active_rows,64u);
    const auto source=CaptureInstrumentEntry(editor);CHECK(source);CHECK_EQ(source.source.row,55u);
    editor.RestoreCursor({0,0,EditField::Note,false});editor.RestoreCursor(source.source);
    CHECK_EQ(editor.Cursor().row,55u);CHECK_EQ(editor.Cursor().channel,1u);
    editor.RestoreCursor({255,255,static_cast<EditField>(99),false});
    CHECK_EQ(editor.Cursor().row,63u);CHECK_EQ(editor.Cursor().channel,1u);CHECK(editor.Cursor().field==EditField::Note);
    CHECK_EQ(editor.Draft()->active_rows,64u);
}

TEST_CASE(InstrumentSelectorInheritanceIsNearestSameChannelAndDoesNotInventOriginal) {
    auto view=ConnectedDraft();auto& p=view->device_pattern->pattern;p.active_rows=16;
    p.cells[1][1]={NOTE_EMPTY,4};p.cells[3][1]={60,255};p.cells[4][1]={NOTE_EMPTY,7};
    p.cells[4][0]={60,22};p.cells[6][1]={60,15};
    for(auto field:{EditField::Note,EditField::Instrument})for(auto note:{NOTE_EMPTY,Note(62)}) {
        p.cells[5][1]={note,255};LocalPatternEditor editor;editor.Sync(view);editor.RestoreCursor({5,1,field,false});
        auto entry=CaptureInstrumentEntry(editor);CHECK(entry);CHECK_EQ(entry.number,8u);CHECK_EQ(entry.original,255u);
        CHECK_EQ(editor.Draft()->cells[5][1].instrument,255u);
        p.cells[4][1].instrument=99;editor.ResetContext();editor.Sync(view);editor.RestoreCursor({5,1,field,false});
        entry=CaptureInstrumentEntry(editor);CHECK(!entry);CHECK(entry.reason.find("100")!=std::string::npos);
        p.cells[4][1].instrument=7;
    }
    p.cells[0][1]={60,255};LocalPatternEditor editor;editor.Sync(view);editor.RestoreCursor({0,1,EditField::Note,false});
    auto entry=CaptureInstrumentEntry(editor);CHECK(entry);CHECK_EQ(entry.number,1u);CHECK_EQ(entry.original,255u);
    p.cells[5][1]={62,1};editor.ResetContext();editor.Sync(view);editor.RestoreCursor({5,1,EditField::Note,false});
    entry=CaptureInstrumentEntry(editor);CHECK(entry);CHECK_EQ(entry.number,2u);CHECK_EQ(entry.original,1u);
}
TEST_CASE(InstrumentSelectorAssignmentPreservesNoteTimingFieldAndUsesHistory) {
    for(auto field:{EditField::Note,EditField::Instrument})for(auto note:{NOTE_EMPTY,Note(62),NOTE_OFF}) {
        auto view=ConnectedDraft();auto& p=view->device_pattern->pattern;p.cells[5][1]={note,255};
        p.note_off_timing[5][1]=BroTracker::NoteOffTiming::EndOfPosition;
        LocalPatternEditor editor;editor.Sync(view);const auto before=*editor.Draft();
        const EditCursor target{5,1,field,false};
        if(note==NOTE_OFF && field==EditField::Instrument) {CHECK(!editor.AssignInstrumentAt(target,7));CHECK(BroTracker::SamePattern(before,*editor.Draft()));continue;}
        CHECK(editor.AssignInstrumentAt(target,7));CHECK_EQ(editor.Cursor().row,5u);CHECK_EQ(editor.Cursor().channel,1u);CHECK(editor.Cursor().field==field);
        CHECK_EQ(editor.Draft()->cells[5][1].note,note);CHECK_EQ(editor.Draft()->cells[5][1].instrument,7u);
        CHECK(editor.Draft()->note_off_timing[5][1]==BroTracker::NoteOffTiming::EndOfPosition);
        BroTracker::SparsePreviewCell cell;CHECK(editor.TakeCapturedCell(5*8+1,cell));
        CHECK(editor.CanUndo());CHECK(editor.Undo());CHECK(BroTracker::SamePattern(before,*editor.Draft()));CHECK(editor.Redo());
        CHECK(editor.AssignInstrumentAt(target,7));CHECK(editor.Undo());CHECK(BroTracker::SamePattern(before,*editor.Draft()));CHECK(!editor.CanUndo());
        editor.SetLocked(true);CHECK(!editor.AssignInstrumentAt(target,2));CHECK(BroTracker::SamePattern(before,*editor.Draft()));
        editor.SetLocked(false);CHECK(!editor.AssignInstrumentAt({255,1,field,false},2));CHECK(!editor.AssignInstrumentAt({0,0,field,true},2));CHECK(!editor.AssignInstrumentAt(target,99));
    }
    auto view=ConnectedDraft();LocalPatternEditor editor;editor.Sync(view);
    CHECK(editor.AssignInstrumentAt({0,0,EditField::Note,false},1));CHECK(!editor.CanUndo());
    BroTracker::SparsePreviewCell cell;CHECK(!editor.TakeCapturedCell(0,cell));
}
TEST_CASE(InstrumentModificationMarkerUsesActualRendererAndFrozenResolvedSlot) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));std::filesystem::create_directories("diagnostics/instrument-collection");
    Framebuffer fb(640,480);Tune tune;Pattern pattern;auto view=ConnectedDraft();LocalPatternEditor editor;editor.Sync(view);
    HostPanelInformation panel;panel.instrument_number=4;panel.instrument_original_number=3;
    // Instrument rendering and the captured original marker are independent of
    // the running Pattern highlight; opening the panel need not stop transport.
    view->position.running=true;view->position.valid=true;view->fresh=true;
    CHECK(ResolvePatternDisplay(view).playback_highlight);
    RenderMainScreen(fb,tune,pattern,view,&editor,panel);
    const auto expect_marker=[&](const char* suffix) {
        const auto& face=HostBitmap::SmallTerminus();
        Framebuffer expected(640,480);
        expected.Clear(Color{0,0,0});
        const Color ink{76,195,201};
        constexpr int marker_x=8+10*6+6+6+2*6+6+1+6;
        HostBitmap::Text(expected,face,marker_x,9+face.ascent,suffix,ink);
        for(unsigned y=9;y<23;++y)for(unsigned x=marker_x;x<190;++x) {
            const auto mask=[&](const Framebuffer& bitmap) {
                const auto c=bitmap.PixelData()[y*640+x];
                return c.r==ink.r && c.g==ink.g && c.b==ink.b;
            };
            CHECK_EQ(mask(fb),mask(expected));
        }
    };
    expect_marker("* [03]");
    panel.instrument_number=3;panel.instrument_modified=true;
    RenderMainScreen(fb,tune,pattern,view,&editor,panel);expect_marker("*");
    panel.instrument_modified=false;
    RenderMainScreen(fb,tune,pattern,view,&editor,panel);expect_marker("");
}

TEST_CASE(InstrumentViewportSwapsFrameHeightsAndIgnoresSidebarText) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    Framebuffer first(640,480),second(640,480);Tune tune;Pattern pattern;
    const auto view=ConnectedDraft();
    HostPanelInformation panel;panel.instrument_number=3;panel.instrument_identity="Sample";
    panel.instrument_resource="Samples/"+std::string(237,'a')+".wav";
    panel.instrument_candidate="Samples/"+std::string(234,'b')+".wav";
    panel.instrument_status="Preparing/applying instrument in Teensy RAM";
    panel.instrument_transport="PLAYING";
    panel.transport_hints="Enter: Browse | Ctrl+Down: Keep | Esc: Roll back";
    RenderMainScreen(first,tune,pattern,view,nullptr,panel);
    const auto blank=first.PixelData()[456*640+9];
    const auto frame=first.PixelData()[263*640];
    CHECK(frame.r!=blank.r || frame.g!=blank.g || frame.b!=blank.b);
    for(unsigned y:{0u,135u,139u,259u,263u,454u}) {
        const auto edge=first.PixelData()[y*640+639];
        CHECK(edge.r==frame.r && edge.g==frame.g && edge.b==frame.b);
    }
    for(unsigned y:{136u,137u,138u,260u,261u,262u})CHECK(std::memcmp(first.PixelData()+y*640,first.PixelData()+456*640,640*sizeof(Color))==0);
    CHECK(std::memcmp(first.PixelData()+455*640,first.PixelData()+456*640,640*sizeof(Color))==0);
    panel.publication_status="Sidebar only";panel.diagnostic_status="Sidebar diagnostic";
    RenderMainScreen(second,tune,pattern,view,nullptr,panel);
    CHECK_EQ(std::memcmp(first.PixelData(),second.PixelData(),640*480*sizeof(Color)),0);
    panel.instrument_status="Preparation failed; previous binding retained";
    RenderMainScreen(second,tune,pattern,view,nullptr,panel);
    CHECK(std::memcmp(first.PixelData(),second.PixelData(),640*480*sizeof(Color))!=0);
}

TEST_CASE(InstrumentTuningDrawsFocusedFrameAndExteriorArrowsAtTheEndpoints) {
    Framebuffer fb(640,480);Tune tune;Pattern pattern;
    HostPanelInformation panel;
    panel.instrument_number=1;panel.instrument_identity="Sample";
    panel.instrument_focus=BringUpControls::FineTuneField;
    panel.instrument_tuning_editable=true;
    const auto& face=HostBitmap::SmallTerminus();
    const int x=24+std::max(HostBitmap::Measure(face,"Root Note").width,HostBitmap::Measure(face,"Fine Tune").width);
    const int w=HostBitmap::Measure(face,"00").width;
    constexpr int y=90;
    const auto pixel=[&](int px,int py,Color expected){
        const auto actual=fb.PixelData()[py*640+px];
        return actual.r==expected.r && actual.g==expected.g && actual.b==expected.b;
    };
    for(unsigned cents:{0u,9u,99u}) {
        panel.instrument_tuning={60,cents};
        RenderMainScreen(fb,tune,pattern,ConnectedDraft(),nullptr,panel);
        CHECK(pixel(x-4,y+6,{255,160,64}));
        CHECK(pixel(x+w+3,y+6,{255,160,64}));
        CHECK(pixel(x-8,y+6,{143,143,159}));
        CHECK(pixel(x+w+7,y+6,{143,143,159}));
        CHECK(!pixel(x-5,y+6,{143,143,159}));
        CHECK(!pixel(x+w+4,y+6,{143,143,159}));
    }
    panel.instrument_tuning={};
    RenderMainScreen(fb,tune,pattern,ConnectedDraft(),nullptr,panel);
    CHECK(pixel(x-4,y+6,{255,160,64}));
    CHECK(pixel(x-8,y+6,{143,143,159}));
    CHECK(pixel(x+w+7,y+6,{143,143,159}));
    panel.instrument_tuning_editable=false;
    RenderMainScreen(fb,tune,pattern,ConnectedDraft(),nullptr,panel);
    CHECK(!pixel(x-8,y+6,{143,143,159}));
}

TEST_CASE(InstrumentWaveformRendersAcknowledgedSourceAndReusesItAcrossVisits) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));
    const std::filesystem::path screenshots="diagnostics/sample-waveform";
    std::filesystem::create_directories(screenshots);
    Framebuffer fb(640,480);
    Tune tune;
    Pattern pattern;
    auto view=ConnectedDraft();
    view->position.running=true;
    view->position.valid=true;
    view->fresh=true;
    view->tempo_hundredths=12753;
    HostPanelInformation panel;
    panel.instrument_number=4;
    panel.instrument_identity="Sample";
    panel.instrument_availability="Prepared";
    panel.instrument_resource="Samples/test3.wav";
    panel.instrument_name="test3.wav";
    panel.instrument_transport="PLAYING";
    panel.instrument_focus=0;
    panel.transport_hints="Up/Down: Field | Left/Right: Type | Ctrl+Down: Keep | Esc: Roll back | Space: Play/Pause/Continue";
    using namespace BroTracker;
    SampleWaveformTransfer transfer;
    transfer.Response(kWaveformRangeCapability);
    char command[kPathProtocolCapacity];
    const auto next=[&]{return transfer.Command(command,sizeof(command),0);};
    transfer.Select(panel.instrument_number,panel.instrument_resource,true);
    transfer.Tick(0,false);
    CHECK(next()>0);
    transfer.Response("BTWAVE1 META 1 1 25 68284 44100 1 16");
    panel.sample_waveform=&transfer.View();
    using State=BroTracker::SampleWaveformCache::State;
    const auto check_progress=[&](const std::string& expected) {
        Framebuffer reference(640,480);
        const auto small=HostBitmap::Bdf("assets/fonts/terminus/ter-u12n.bdf");
        constexpr Color orange{255,160,64};
        if(!expected.empty())
            HostBitmap::Text(reference,small,623-HostBitmap::Measure(small,expected).width,
                392-small.descent,expected,orange);
        const auto is_orange=[&](Color p){return p.r==orange.r && p.g==orange.g && p.b==orange.b;};
        unsigned mismatch=0;
        for(int y=362;y<399;++y)for(int x=400;x<631;++x)
            mismatch+=is_orange(reference.PixelData()[y*640+x])!=is_orange(fb.PixelData()[y*640+x]);
        CHECK_EQ(mismatch,0u);
    };
    CHECK_EQ(transfer.View().Percent(),0u);
    RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
    CHECK(fb.SaveBMP(screenshots/"08-sample-loading-zero.bmp"));
    check_progress("Loading waveform: 0%");
    std::ifstream wav("tests/fixtures/sample_waveform.wav",std::ios::binary);
    CHECK(bool(wav.seekg(44)));
    const auto chunk=[&] {
        if(!next())return false;
        std::uint32_t id=0,slot=0,offset=0;
        unsigned limit=kWaveformIdleBytes;
        char path[kSamplePathMaximum+1];
        const std::string_view request(command);
        if(ParseWaveformGet(request.substr(0,request.size()-1),id,slot,path)) {
            transfer.Response("BTWAVE1 META 1 "+std::to_string(id)+" 25 68284 44100 1 16");
            return true;
        }
        if(std::sscanf(command,"BTWAVE1 RANGE 1 %u %u %u",&id,&offset,&limit)!=3 &&
           std::sscanf(command,"BTWAVE1 RESUME 1 %u %u",&id,&offset)!=2 &&
           std::sscanf(command,"BTWAVE1 NEXT 1 %u %u",&id,&offset)!=2)return false;
        std::uint8_t pcm[kWaveformIdleBytes];
        const auto bytes=std::min<std::uint32_t>(limit,68284*2-offset);
        wav.seekg(44+offset);
        wav.read(reinterpret_cast<char*>(pcm),bytes);
        CHECK_EQ(wav.gcount(),bytes);
        if(wav.gcount()!=bytes)return false;
        char line[kWaveformLineCapacity];
        const auto size=FormatWaveformData(line,id,offset,pcm,bytes);
        if(!size)return false;
        transfer.Response({line,size-1});
        return true;
    };
    for(unsigned i=0;i<400 && !transfer.View().OverviewReady();++i)if(!chunk())break;
    CHECK(transfer.View().OverviewReady());
    CHECK_EQ(transfer.View().Status(),State::Loading);
    CHECK(transfer.View().Percent()<25u);
    RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
    CHECK(fb.SaveBMP(screenshots/"01-sample-loading.bmp"));
    check_progress("Loading waveform: "+std::to_string(transfer.View().Percent())+"%");
    const auto loading=fb;

    transfer.Tick(6000,true);
    transfer.Tick(12000,true);
    panel.waveform_deferred=transfer.Deferred();
    CHECK(panel.waveform_deferred);
    RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
    CHECK(fb.SaveBMP(screenshots/"06-sample-deferred.bmp"));
    check_progress("Playback priority: "+std::to_string(transfer.View().Percent())+"%");
    const auto windows_hints=panel.transport_hints;
    panel.transport_hints="D-pad U/D: Field | Left/Right: Type | Select+Down: Keep | B: Roll back | Start: Play/Pause/Continue";
    RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
    CHECK(fb.SaveBMP(screenshots/"07-sample-deferred-handheld.bmp"));
    panel.transport_hints=windows_hints;
    transfer.Tick(19000,false);
    panel.waveform_deferred=transfer.Deferred();
    CHECK(!panel.waveform_deferred);
    panel.instrument_transport="PAUSED";
    for(unsigned i=0;i<400 && transfer.View().Status()!=State::Ready;++i)if(!chunk())break;
    panel.sample_waveform=&transfer.View();
    CHECK_EQ(transfer.View().Status(),State::Ready);
    CHECK_EQ(transfer.View().Metadata().frames,68284u);
    CHECK_EQ(transfer.View().Metadata().rate,44100u);
    CHECK_EQ(transfer.View().Metadata().channels,1u);
    CHECK_EQ(transfer.View().Metadata().bits,16u);
    RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
    CHECK(fb.SaveBMP(screenshots/"02-sample-ready.bmp"));
    check_progress("");
    const auto ready=fb;
    constexpr int waveform_start=263*640;
    constexpr int waveform_pixels=(455-263)*640;
    CHECK(std::memcmp(ready.PixelData()+waveform_start,loading.PixelData()+waveform_start,
        waveform_pixels*sizeof(Color))!=0);

    for(const auto identity:{"MIDI","Sine Synth"}) {
        panel.instrument_identity=identity;
        panel.instrument_number=2;
        panel.instrument_availability=panel.instrument_identity=="MIDI"?"External device":"Ready";
        panel.instrument_midi_channel=panel.instrument_identity=="MIDI"?3:0;
        RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
        CHECK(fb.SaveBMP(screenshots/(panel.instrument_identity=="MIDI"?"03-midi.bmp":"04-synth.bmp")));
        const auto blank=fb.PixelData()[456*640+9];
        bool empty=true;
        for(int y=264;y<454;++y)for(int x=1;x<639;++x) {
            const auto pixel=fb.PixelData()[y*640+x];
            empty=empty && pixel.r==blank.r && pixel.g==blank.g && pixel.b==blank.b;
        }
        CHECK(empty);
    }
    panel.instrument_number=0;
    transfer.Select(0,{},true);
    CHECK(next()>0); // CANCEL
    RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
    panel.instrument_identity="Sample";
    panel.instrument_number=4;
    transfer.Select(panel.instrument_number,panel.instrument_resource,true);
    CHECK(next()>0);
    unsigned revalidate_id=0;
    CHECK(std::sscanf(command,"BTWAVE1 GET 1 %u",&revalidate_id)==1);
    transfer.Response("BTWAVE1 META 1 "+std::to_string(revalidate_id)+" 25 68284 44100 1 16");
    CHECK_EQ(next(),0u); // No PCM requested for a revalidated resource.
    panel.sample_waveform=&transfer.View();
    RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
    CHECK_EQ(std::memcmp(fb.PixelData()+waveform_start,ready.PixelData()+waveform_start,
        waveform_pixels*sizeof(Color)),0);
    panel.instrument_resource="Samples/missing.wav";
    panel.instrument_name="missing.wav";
    panel.instrument_availability="Resource unavailable";
    transfer.Select(panel.instrument_number,panel.instrument_resource,true);
    CHECK(next()>0); // CANCEL
    CHECK(next()>0); // GET
    unsigned unavailable_id=0;
    CHECK(std::sscanf(command,"BTWAVE1 GET 1 %u",&unavailable_id)==1);
    transfer.Response("BTWAVE1 ERROR 1 "+std::to_string(unavailable_id));
    panel.sample_waveform=&transfer.View();
    CHECK_EQ(transfer.View().Status(),State::Unavailable);
    RenderMainScreen(fb,tune,pattern,view,nullptr,panel);
    CHECK(fb.SaveBMP(screenshots/"05-sample-unavailable.bmp"));
}

TEST_CASE(InstrumentIdentityProductionParsersAcceptZeroAndKeepStrictValidation) {
    for(unsigned raw:{0u,1u,98u}) {
        unsigned id=55,type=55;const auto get="BTINS1 GET 1 "+std::to_string(raw);
        CHECK(BroTracker::ParseInstrumentIdentityRequest(get.data(),get.size(),id));CHECK_EQ(id,raw);
        for(unsigned kind=0;kind<=3;++kind) {
            const auto state="BTINS1 STATE 1 "+std::to_string(raw)+" "+std::to_string(kind);
            CHECK(BroTracker::ParseInstrumentIdentity(state.data(),state.size(),id,type));CHECK_EQ(id,raw);CHECK_EQ(type,kind);
        }
    }
    for(const std::string line:std::initializer_list<std::string>{"BTINS1 GET 1 99","BTINS1 GET 1 255","BTINS1 GET 1 -1","BTINS1 GET 1 +0","BTINS1 GET 1 4294967296","BTINS1 GET 1 0 extra","BTINS1 GET 2 0","BTINS1 GET 01 0","BTINS1 GET 0 0","BTINS1 GET 1  0","BTINS1 GET 1 ","BTINS1 GET 1 0 ","BTINS1 GET 1 0\r",std::string("BTINS1 GET 1 0\0",15)}) {
        unsigned id=55;CHECK(!BroTracker::ParseInstrumentIdentityRequest(line.data(),line.size(),id));CHECK_EQ(id,55u);
    }
    for(const std::string line:std::initializer_list<std::string>{"BTINS1 STATE 1 99 1","BTINS1 STATE 1 255 1","BTINS1 STATE 1 -1 2","BTINS1 STATE 1 +0 1","BTINS1 STATE 1 0 4","BTINS1 STATE 1 0 -1","BTINS1 STATE 1 0 4294967296","BTINS1 STATE 1 4294967296 1","BTINS1 STATE 1 0 1 extra","BTINS1 STATE 2 0 1","BTINS1 STATE 01 0 1","BTINS1 STATE 0 0 1","BTINS1 STATE 1  0 1","BTINS1 STATE 1 0","BTINS1 STATE 1 0 1 ","BTINS1 STATE 1 0 1\r",std::string("BTINS1 STATE 1 0 1\0",19)}) {
        unsigned id=55,type=55;CHECK(!BroTracker::ParseInstrumentIdentity(line.data(),line.size(),id,type));CHECK_EQ(id,55u);CHECK_EQ(type,55u);
    }
    std::uint32_t request=55;const char* zero="BTPATTERN1 GET 1 0";
    CHECK(!BroTracker::SnapshotFields(zero,std::strlen(zero),"BTPATTERN1 GET 1 ",&request,1));CHECK_EQ(request,55u);
}

TEST_CASE(InstrumentDefinitionFactsHaveBoundedStrictVersionedWireFormat) {
    for(unsigned id:{0u,1u,2u,3u,4u,98u}) {
        const auto availability=id==1?BroTracker::InstrumentAvailability::ExternalUnknown:BroTracker::InstrumentAvailability::Ready;
        auto facts=BroTracker::DevelopmentInstrumentFacts(id,availability);char line[96];CHECK(BroTracker::FormatInstrumentFacts(facts,line,sizeof(line)));
        BroTracker::InstrumentFacts parsed;CHECK(BroTracker::ParseInstrumentFacts(line,std::strlen(line)-1,parsed));CHECK_EQ(parsed.id,id);CHECK_EQ(parsed.type,facts.type);CHECK_EQ(std::string(parsed.resource),std::string(facts.resource));
        const auto get="BTINS1 GET 2 "+std::to_string(id);unsigned raw=99;CHECK(BroTracker::ParseInstrumentFactsRequest(get.data(),get.size(),raw));CHECK_EQ(raw,id);
        CHECK(!BroTracker::ParseInstrumentIdentityRequest(get.data(),get.size(),raw));
    }
    for(const char* line:{"BTINS1 STATE 2 99 1 1 Samples/a.wav","BTINS1 STATE 2 0 4 1 -","BTINS1 STATE 2 0 1 8 Samples/a.wav","BTINS1 STATE 2 0 0 1 -","BTINS1 STATE 2 0 1 1 -","BTINS1 STATE 2 1 2 1 -","BTINS1 STATE 2 0 1 3 Samples/a.wav extra","BTINS1 STATE 02 0 1 1 Samples/a.wav","BTINS1 STATE 2 -1 1 1 Samples/a.wav","BTINS1 STATE 2 0 1 1 Samples/a.wav\r","BTINS1 STATE 2 0 1 1 "}) {
        BroTracker::InstrumentFacts out;out.id=77;CHECK(!BroTracker::ParseInstrumentFacts(line,std::strlen(line),out));CHECK_EQ(out.id,77u);
    }
}

TEST_CASE(InstrumentDefinitionAvailabilityUsesActualRendererWithoutInventingType) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));std::filesystem::create_directories("diagnostics/instrument-definitions");
    Framebuffer fb(640,480);Tune tune;Pattern pattern;auto view=ConnectedDraft();LocalPatternEditor editor;editor.Sync(view);
    HostPanelInformation panel;panel.instrument_number=1;panel.instrument_identity="Sample";panel.instrument_resource="Samples/test2.wav";
    for(auto status:{"Prepared","Resource unavailable","Preparation failed","No sample selected"}) {
        panel.instrument_availability=status;panel.instrument_resource=std::string(status)=="No sample selected"?"None":"Samples/test2.wav";
        RenderMainScreen(fb,tune,pattern,view,&editor,panel);CHECK(fb.SaveBMP((std::string("diagnostics/instrument-definitions/")+status+".bmp").c_str()));
    }
    panel.instrument_number=99;panel.instrument_identity="Undefined";panel.instrument_availability="Undefined";panel.instrument_resource="None";
    RenderMainScreen(fb,tune,pattern,view,&editor,panel);CHECK(fb.SaveBMP("diagnostics/instrument-definitions/Undefined.bmp"));
}

TEST_CASE(InstrumentCollectionCountProtocolIsBoundedAndDefinitionDerived) {
    CHECK_EQ(BroTracker::DevelopmentInstrumentCount(),5u);
    for(unsigned n:{0u,1u,5u,99u}) {unsigned count=77;const auto line="BTINS1 COLLECTION STATE 1 "+std::to_string(n);CHECK(BroTracker::ParseInstrumentCollectionCount(line.data(),line.size(),count));CHECK_EQ(count,n);}
    for(const char* line:{"BTINS1 COLLECTION STATE 1 100","BTINS1 COLLECTION STATE 01 5","BTINS1 COLLECTION STATE 2 5","BTINS1 COLLECTION STATE 1 -1","BTINS1 COLLECTION STATE 1 5 extra","BTINS1 COLLECTION STATE 1 5 ","BTINS1 COLLECTION STATE 1 4294967296"}) {unsigned count=77;CHECK(!BroTracker::ParseInstrumentCollectionCount(line,std::strlen(line),count));CHECK_EQ(count,77u);}
}

TEST_CASE(PatternTrailingSlotIsAnOrdinaryBoundedReference) {
    for(unsigned count:{0u,5u,98u,99u})for(bool populated:{false,true}) {
        auto view=ConnectedDraft();if(!populated)for(auto& row:view->device_pattern->pattern.cells)for(auto& cell:row)cell={NOTE_EMPTY,255};
        LocalPatternEditor editor;editor.Sync(view);editor.RestoreCursor({0,0,EditField::Instrument,false});editor.SetInstrumentCollection(true,true,count);
        const auto maximum=BroTracker::InstrumentSelectionMaximum(count);CHECK(editor.Apply(EditorAction::SetValue,maximum-1));CHECK_EQ(editor.Draft()->cells[0][0].instrument,maximum-1);
        CHECK(editor.Apply(EditorAction::Increment));CHECK_EQ(editor.Draft()->cells[0][0].instrument,maximum-1);CHECK(!editor.Apply(EditorAction::SetValue,maximum));CHECK(!editor.AssignInstrumentAt(editor.Cursor(),maximum));
        editor.SetInstrumentCollection(true,false,0);const auto before=*editor.Draft();for(auto action:{EditorAction::Increment,EditorAction::Decrement,EditorAction::SetValue})CHECK(!editor.Apply(action,0));CHECK(BroTracker::SamePattern(before,*editor.Draft()));
        editor.SetInstrumentCollection(false,false,0);CHECK(editor.Apply(EditorAction::SetValue,18));CHECK_EQ(editor.Draft()->cells[0][0].instrument,18u);
    }
}
TEST_CASE(TrailingSlotRendererShowsStoredNumberWithoutNewAction) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));std::filesystem::create_directories("diagnostics/trailing-instrument");
    for(unsigned count:{0u,5u}) {
        auto view=ConnectedDraft();for(auto& row:view->device_pattern->pattern.cells)for(auto& cell:row)cell={NOTE_EMPTY,255};
        LocalPatternEditor editor;editor.Sync(view);editor.RestoreCursor({0,0,EditField::Instrument,false});editor.SetInstrumentCollection(true,true,count);CHECK(editor.Apply(EditorAction::SetValue,count));CHECK_EQ(editor.Draft()->cells[0][0].instrument,count);
        BroTracker::SparsePreviewCell captured;CHECK(editor.TakeCapturedCell(0,captured));CHECK_EQ(captured.instrument,count);
        HostPanelInformation panel;Framebuffer fb(640,480);Tune tune;Pattern pattern;RenderMainScreen(fb,tune,pattern,view,&editor,panel);CHECK(fb.SaveBMP(count?"diagnostics/trailing-instrument/06-numbered.bmp":"diagnostics/trailing-instrument/01-empty-pool.bmp"));
    }
}
TEST_CASE(DefinitionDraftQualificationAndRuntimeCollectionAreExplicit) {
    BroTracker::InstrumentDefinitionDraft draft;CHECK(!draft.Qualifies());draft.explicit_type=true;CHECK(!draft.Qualifies());draft.sample="Samples/test2.wav";CHECK(draft.Qualifies());draft.sample=nullptr;
    for(unsigned type:{2u,3u}) {draft.type=type;draft.explicit_type=false;CHECK(!draft.Qualifies());draft.explicit_type=true;CHECK(draft.Qualifies());}
    BroTracker::InstrumentDefinitions definitions;CHECK_EQ(definitions.Count(),5u);CHECK(!definitions.Append(4,2,nullptr));CHECK_EQ(definitions.Count(),5u);CHECK(definitions.Append(5,2,nullptr));CHECK_EQ(definitions.Count(),6u);CHECK(definitions.At(5)->type==BroTracker::InstrumentType::MIDI);
    CHECK(!definitions.Append(6,1,nullptr));CHECK(definitions.Append(6,3,nullptr));CHECK(definitions.At(6)->type==BroTracker::InstrumentType::Synth);
}

TEST_CASE(PendingInstrumentCollectionStillAllowsClearWithCaptureAndUndo) {
    auto view=ConnectedDraft();auto& pattern=view->device_pattern->pattern;
    pattern.cells[3][1]={62,18};pattern.note_off_timing[3][1]=LocalNoteOffTiming::EndOfPosition;
    LocalPatternEditor editor;editor.Sync(view);editor.RestoreCursor({3,1,EditField::Instrument,false});editor.SetInstrumentCollection(true,false,0);
    const auto before=*editor.Draft();
    for(auto action:{EditorAction::Increment,EditorAction::Decrement,EditorAction::SetValue,EditorAction::AssignInstrument})CHECK(!editor.Apply(action,0));
    CHECK(!editor.AssignInstrumentAt(editor.Cursor(),0));CHECK(BroTracker::SamePattern(before,*editor.Draft()));CHECK(!editor.CanUndo());
    editor.SetLocked(true);CHECK(!editor.Apply(EditorAction::Clear));CHECK(BroTracker::SamePattern(before,*editor.Draft()));editor.SetLocked(false);
    CHECK(editor.Apply(EditorAction::Clear));CHECK_EQ(editor.Draft()->cells[3][1].instrument,255u);CHECK_EQ(editor.Draft()->cells[3][1].note,62u);
    CHECK(editor.Draft()->note_off_timing[3][1]==LocalNoteOffTiming::EndOfPosition);
    BroTracker::SparsePreviewCell captured;CHECK(editor.TakeCapturedCell(3*8+1,captured));CHECK_EQ(captured.row,3u);CHECK_EQ(captured.channel,1u);
    CHECK_EQ(captured.instrument,255u);CHECK_EQ(captured.note,62u);CHECK(captured.timing==LocalNoteOffTiming::EndOfPosition);
    CHECK(editor.CanUndo());CHECK(editor.Undo());CHECK(BroTracker::SamePattern(before,*editor.Draft()));CHECK(!editor.CanUndo());
    CHECK(editor.TakeCapturedCell(3*8+1,captured));CHECK_EQ(captured.instrument,18u);CHECK_EQ(captured.note,62u);CHECK(captured.timing==LocalNoteOffTiming::EndOfPosition);
    for(auto action:{EditorAction::Increment,EditorAction::Decrement,EditorAction::SetValue,EditorAction::AssignInstrument})CHECK(!editor.Apply(action,0));
    CHECK(!editor.AssignInstrumentAt(editor.Cursor(),0));CHECK(BroTracker::SamePattern(before,*editor.Draft()));
    // Instrument column on NOTE_OFF remains the timing editor, not reference Clear.
    auto off=*editor.Draft();off.cells[3][1].note=NOTE_OFF;CHECK(editor.RecoverDraft(off));
    CHECK(editor.Apply(EditorAction::Clear));CHECK_EQ(editor.Draft()->cells[3][1].instrument,18u);CHECK_EQ(editor.Draft()->cells[3][1].note,NOTE_OFF);
    CHECK(editor.Draft()->note_off_timing[3][1]==LocalNoteOffTiming::Arrival);
}

TEST_CASE(DefinitionCommitUsesProductionParserAndAtomicBindingAppend) {
    for(unsigned type:{2u,3u})for(bool development:{false,true}) {
        BroTracker::InstrumentDefinitions definitions(development);auto bindings=development?BroTracker::SelectDevelopmentFixture({}).bindings:BroTracker::VariableRateSampleBindings{};
        const auto initial=definitions.Count();const auto text="BTINS1 DEFINE 1 1 "+std::to_string(initial)+" "+std::to_string(type)+" -";
        BroTracker::InstrumentDefineRequest request;CHECK(BroTracker::ParseInstrumentDefine(text.data(),text.size(),request));
        auto p=BroTracker::MakeDevelopmentPattern();BroTracker::VariableRatePatternPlayer player;CHECK(player.Configure(15500,44100,p,bindings)==BroTracker::VariableRatePatternPlayerStatus::Success);
        const auto append=[&](const auto& binding){return player.AppendInstrumentBinding(binding);};
        CHECK_EQ(BroTracker::CommitInstrumentDefinition(definitions,bindings,request,false,append),3u);CHECK_EQ(definitions.Count(),initial);
        CHECK_EQ(BroTracker::CommitInstrumentDefinition(definitions,bindings,request,true,[](const auto&){return false;}),5u);CHECK_EQ(definitions.Count(),initial);
        CHECK_EQ(BroTracker::CommitInstrumentDefinition(definitions,bindings,request,true,append),0u);CHECK_EQ(definitions.Count(),initial+1);CHECK_EQ(BroTracker::InstrumentBindingIdentity(bindings,initial),type);
        CHECK_EQ(BroTracker::CommitInstrumentDefinition(definitions,bindings,request,true,append),2u);CHECK_EQ(definitions.Count(),initial+1);
    }
    BroTracker::InstrumentDefinitions definitions;auto bindings=BroTracker::SelectDevelopmentFixture({}).bindings;
    BroTracker::InstrumentDefineRequest sample;sample.request=1;sample.expected=5;sample.type=1;std::strcpy(sample.resource,"Samples/test2.wav");
    CHECK_EQ(BroTracker::CommitInstrumentDefinition(definitions,bindings,sample,true,[](const auto&){return true;}),0u);CHECK_EQ(definitions.Count(),6u);CHECK_EQ(BroTracker::InstrumentBindingIdentity(bindings,5),0u);CHECK(definitions.At(5)->type==BroTracker::InstrumentType::Sample);
    for(const char* line:{"BTINS1 DEFINE 1 0 5 2 -","BTINS1 DEFINE 1 1 99 2 -","BTINS1 DEFINE 1 1 5 4 -","BTINS1 DEFINE 1 1 5 1 -","BTINS1 DEFINE 01 1 5 2 -","BTINS1 DEFINE 1 1 5 2 - extra"}) {BroTracker::InstrumentDefineRequest r;CHECK(!BroTracker::ParseInstrumentDefine(line,std::strlen(line),r));}
    while(definitions.Count()<99)CHECK(definitions.Append(definitions.Count(),2,nullptr));CHECK(!definitions.Append(99,2,nullptr));
}
