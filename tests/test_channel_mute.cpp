#include "test_framework.h"
#include "pattern_render_reference.h"
#include "ui/svg_image.h"
#include "bringup/host_channel_mute.h"
#include "bringup/midi_output.h"
#include "bringup/pattern_control.h"
#include "bringup/variable_rate_player_adapter.h"
#include "bringup/pattern_fixture.h"
#include "ui/pattern_screen.h"
#include "ui/text_renderer.h"
#include <vector>
#include <tuple>
#include <cstring>
using namespace BroTracker;
namespace {
LivePlaybackView MuteView() {
    LivePlaybackView v;v.telemetry_available=true;v.position.rows=32;v.position.channels=8;
    DevicePatternSnapshot s;s.transfer_id=1;s.tempo_hundredths=15500;s.pattern.active_rows=32;s.pattern.active_channels=8;
    v.device_pattern=s;v.mute_mask=0;return v;
}
}
TEST_CASE(HeaderNavigationHasDistinctTargetAndNoPatternHistoryOrPreviewChanges) {
    LocalPatternEditor e;e.Sync(MuteView());auto before=*e.Draft();
    CHECK(e.Apply(EditorAction::Right));CHECK(e.Cursor().field==EditField::Instrument);
    CHECK(e.Apply(EditorAction::PreviousBeat));CHECK(e.Cursor().header);CHECK_EQ(e.Cursor().row,0);
    CHECK(!e.Apply(EditorAction::Up));CHECK(!e.Apply(EditorAction::PreviousBeat));
    CHECK(!e.Apply(EditorAction::Left));CHECK(e.Apply(EditorAction::Right));CHECK_EQ(e.Cursor().channel,1);
    CHECK(e.Cursor().field==EditField::Instrument);CHECK(e.Apply(EditorAction::NextChannel));
    CHECK_EQ(e.Cursor().channel,2);CHECK(e.Cursor().field==EditField::Instrument);
    CHECK(!e.Apply(EditorAction::Increment));CHECK(!e.Apply(EditorAction::NoteOff));CHECK(!e.Apply(EditorAction::Clear));
    CHECK(e.Apply(EditorAction::NextBeat));CHECK(!e.Cursor().header);CHECK_EQ(e.Cursor().row,0);
    CHECK(e.Cursor().field==EditField::Instrument);
    for(unsigned r=1;r<32;++r) CHECK(e.Apply(EditorAction::Down));
    CHECK(!e.Apply(EditorAction::Down));CHECK(!e.Cursor().header);
    CHECK(SamePattern(before,*e.Draft()));CHECK(!e.Dirty());CHECK(!e.CanUndo());
    SparsePreviewCell cell;for(unsigned i=0;i<kSparsePreviewCellCapacity;++i) CHECK(!e.TakeCapturedCell(i,cell));
    CHECK(e.SelectHeader(7));CHECK(!e.Apply(EditorAction::Right));CHECK(e.Apply(EditorAction::Down));CHECK(!e.Cursor().header);
}
TEST_CASE(MuteHostCoalescesIndependentTogglesAndReconnectNeverReplaysIntent) {
    HostChannelMute h;auto rx=[&](const char* s){return h.Response(s,std::strlen(s));};
    CHECK(!h.Toggle(0));CHECK(rx("BTMUTE1 CAP 1"));CHECK(rx("BTMUTE1 STATE 1 0 1 0"));
    CHECK(h.Toggle(0));CHECK(h.Begin());char line[96];std::size_t length=0;
    CHECK(h.FormatLine(line,sizeof(line),length));CHECK_EQ(std::string(line),"BTMUTE1 SET 1 1 1\n");
    h.BeforeWrite(0);h.LineComplete();CHECK(h.Toggle(1));CHECK(h.Toggle(2));
    CHECK_EQ(h.Mask(),0);CHECK(rx("BTMUTE1 SUBMITTED 1 1"));CHECK(rx("BTMUTE1 APPLIED 1 1"));
    CHECK(rx("BTMUTE1 STATE 1 1 2 1"));CHECK_EQ(h.Mask(),1);CHECK(h.Begin());
    CHECK(h.FormatLine(line,sizeof(line),length));CHECK_EQ(std::string(line),"BTMUTE1 SET 1 2 7\n");
    h.LineComplete();CHECK(rx("BTMUTE1 REJECTED 1 2"));CHECK(std::strstr(h.Status(),"rejected"));
    CHECK(rx("BTMUTE1 STATE 1 1 2 1"));CHECK(h.Toggle(7));h.Disconnect();
    CHECK(!h.Toggle(0));CHECK(rx("BTMUTE1 CAP 1"));CHECK(rx("BTMUTE1 STATE 1 1 2 1"));CHECK(!h.Begin());
    CHECK_EQ(h.Mask(),1);CHECK(!rx("BTMUTE1 STATE 1 1 2 256"));
    CHECK(h.Toggle(0));CHECK(h.Begin());h.BeforeWrite(100);h.LineComplete();h.Tick(5100);
    CHECK(std::strstr(h.Status(),"uncertain"));CHECK(!h.Toggle(4));CHECK(h.NeedsRead(5100));
    CHECK(rx("BTMUTE1 STATE 1 2 3 0"));CHECK_EQ(h.Mask(),0);CHECK(h.Available());CHECK(!h.Begin());
}
TEST_CASE(HeaderViewportHitTestingUsesActualOutputAndPadding) {
    for(int scale:{1,2,3}) {
        int x=-1,y=-1;
        CHECK(PatternGrid::WindowToFrame(56*scale,42*scale,640*scale,480*scale,1280*scale,960*scale,0,0,1280*scale,960*scale,x,y));
        CHECK_EQ(PatternGrid::HeaderAt(x,y),0);
        CHECK(PatternGrid::WindowToFrame(156,92,840,580,1680,1160,200,100,1280,960,x,y));
        CHECK_EQ(x,56);CHECK_EQ(y,42);CHECK_EQ(PatternGrid::HeaderAt(x,y),0);
    }
    int x,y;CHECK(!PatternGrid::WindowToFrame(0,0,840,580,1680,1160,200,100,1280,960,x,y));
    CHECK_EQ(PatternGrid::HeaderAt(56,54),-1);CHECK_EQ(PatternGrid::HeaderAt(29,42),-1);
    CHECK_EQ(PatternGrid::HeaderAt(83,42),-1);CHECK_EQ(PatternGrid::HeaderAt(452,42),7);
}
TEST_CASE(MuteSuppressesInstrumentChangesReleasesSharedMidiAndUnmutesWithoutCatchup) {
    RealtimePattern p;p.active_rows=4;p.active_channels=2;
    p.cells[0][0]={69,1};p.cells[0][1]={69,1};
    p.cells[1][0]={NOTE_EMPTY,2}; // Must NOT select Synth when muted.
    p.cells[2][0]={72,kNoInstrumentUpdate};p.cells[3][1]={NOTE_OFF,kNoInstrumentUpdate};
    VariableRatePatternPlayer player;CHECK_EQ(player.Configure(30000,44100,p,SelectDevelopmentFixture({}).bindings),VariableRatePatternPlayerStatus::Success);
    CHECK_EQ(player.Start(),VariableRatePatternPlayerStatus::Success);std::int16_t pcm[128];
    MidiOutput midi;midi.Lifecycle(true,1);midi.TakeAbortRequest();midi.Service(0,[](const auto*,unsigned){return true;});midi.ConfirmTransfers();
    std::vector<std::uint32_t> words;
    auto consume=[&](unsigned frames){
        const auto base=player.GetNextSamplePosition();CHECK_EQ(player.Render(pcm,frames),VariableRatePatternPlayerStatus::Success);
        auto b=player.TakeMidiCommands();const unsigned now=unsigned(base*1000000/44100);CHECK(midi.Enqueue(b,base,now));
        midi.Service(now+2900,[&](const auto* w,unsigned n){words.insert(words.end(),w,w+n);return true;});midi.ConfirmTransfers();
        return b;
    };
    consume(1);CHECK_EQ(words.size(),1);CHECK_EQ(player.SetMuteMask(1),VariableRatePatternPlayerStatus::Success);
    auto release=consume(1);CHECK_EQ(release.count,1);CHECK_EQ(release.commands[0].action,VariableRateVoiceAction::Release);
    CHECK_EQ(words.size(),1); // Peer still owns shared 69.
    while(player.GetNextSamplePosition()<2300) consume(std::min<std::uint64_t>(128,2300-player.GetNextSamplePosition()));
    CHECK_EQ(player.SetMuteMask(0),VariableRatePatternPlayerStatus::Success);
    CHECK_EQ(player.ReplaceWorkingPattern(p),VariableRatePatternPlayerStatus::Success);
    CHECK_EQ(consume(1).count,0);
    bool midi72=false;
    while(player.GetNextSamplePosition()<4500) {auto b=consume(std::min<std::uint64_t>(128,4500-player.GetNextSamplePosition()));for(unsigned i=0;i<b.count;++i) if(b.commands[i].synth_note==72) {midi72=true;CHECK_EQ(b.commands[i].action,VariableRateVoiceAction::TriggerMidi);}}
    CHECK(midi72); // Retained MIDI selection, not suppressed Synth selection.
    CHECK_EQ(player.SetMuteMask(3),VariableRatePatternPlayerStatus::Success);consume(1);
    CHECK(std::find(words.end()-2,words.end(),midi.Pack(false,72))!=words.end());
}
TEST_CASE(MuteSampleFadeSynthReleaseAndBlockPartitionIndependence) {
std::vector<std::int16_t> data(20000,12000);
    auto run=[&](unsigned block,InstrumentType type) {
        VariableRateSampleBindings bindings;bindings.count=1;bindings.bindings[0]={0,60,{data.data(),data.size(),44100},type};
        RealtimePattern p;p.active_rows=4;p.active_channels=1;p.cells[0][0]={60,0};
        VariableRatePatternPlayer player;CHECK_EQ(player.Configure(12500,44100,p,bindings),VariableRatePatternPlayerStatus::Success);CHECK_EQ(player.Start(),VariableRatePatternPlayerStatus::Success);
        std::vector<std::int16_t> audio;std::int16_t out[128];
        for(unsigned pos=0;pos<2000;) {
            if(pos==512) CHECK_EQ(player.SetMuteMask(1),VariableRatePatternPlayerStatus::Success);
            if(pos==1500) CHECK_EQ(player.SetMuteMask(0),VariableRatePatternPlayerStatus::Success);
            unsigned n=std::min(block,2000-pos);if(pos<512) n=std::min(n,512-pos);else if(pos<1500)n=std::min(n,1500-pos);
            CHECK_EQ(player.Render(out,n),VariableRatePatternPlayerStatus::Success);audio.insert(audio.end(),out,out+n);player.TakeMidiCommands();pos+=n;
        }
        CHECK_EQ(player.GetNextSamplePosition(),2000);return audio;
    };
    for(auto type:{InstrumentType::Sample,InstrumentType::Synth}) {
        const auto a=run(128,type);CHECK(a==run(1,type));CHECK(a==run(97,type));
        CHECK(a[512]!=0);for(unsigned i=1300;i<2000;++i) CHECK_EQ(a[i],0);
        if(type==InstrumentType::Sample) {CHECK_EQ(a[511],12000);CHECK(a[513]<a[512]);CHECK_EQ(a[600],0);}
    }
}
TEST_CASE(MuteAudioBoundaryPrecedesTransportAndPersistsThroughPublicationAndCoreErrors) {
    using C=BasicPatternBringUpControl<VariableRateBringUpPlayer,VariableRateSampleBindings>;
    auto f=SelectDevelopmentFixture({});C c;CHECK_EQ(c.InitializeAudio(15500,44100,f.pattern,f.bindings),PatternPlayerStatus::Success);
    CHECK_EQ(c.SubmitMute(1,1),PatternRequestStatus::Accepted);CHECK_EQ(c.SubmitMute(5,2),PatternRequestStatus::Accepted);
    CHECK_EQ(c.Snapshot().mute_mask,0);CHECK_EQ(c.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    std::int16_t out[128];c.AudioBlock(out,128,true);CHECK_EQ(c.Snapshot().mute_mask,5);CHECK_EQ(c.Snapshot().applied_mute_id,2);
    for(auto action:{PatternRequest::Pause,PatternRequest::Continue,PatternRequest::Stop}) {CHECK_EQ(c.Submit(action),PatternRequestStatus::Accepted);c.AudioBlock(out,128,true);CHECK_EQ(c.Snapshot().mute_mask,5);}
    CHECK_EQ(c.SubmitPattern(f.pattern,1,16000),PatternRequestStatus::Accepted);c.AudioBlock(out,128,true);
    CHECK_EQ(c.Snapshot().mute_mask,5);CHECK_EQ(c.Snapshot().tempo,16000);
    CHECK_EQ(c.SubmitMute(0,2),PatternRequestStatus::InvalidRequest);
    c.AudioBlock(nullptr,128,false);CHECK_EQ(c.Snapshot().fault,PatternFault::Allocation);CHECK_EQ(c.Snapshot().mute_mask,5);
}
TEST_CASE(HeaderMutePngIsNativeCenteredAndPreservesSelectionSeparatorAndMeters) {
    using namespace PatternRenderReference;
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));auto live=MuteView();LocalPatternEditor editor;editor.Sync(live);CHECK(editor.SelectHeader(0));
    live.channel_meter_levels.fill(.75f);
    Tune tune;Pattern pattern;Framebuffer base(640,480),muted(640,480);
    RenderMainScreen(base,tune,pattern,live,&editor);live.mute_mask=255;RenderMainScreen(muted,tune,pattern,live,&editor);
    PngImage icon;CHECK(icon.Load("assets/icons/disable-cross-1.png"));
    CHECK(icon.Width()>0&&icon.Width()<=49);CHECK(icon.Height()>0&&icon.Height()<=26);
    Framebuffer expected=base;
    for(unsigned ch=0;ch<8;++ch) {
        const int left=30+53*ch,x=left+(53-icon.Width())/2,y=29+(26-icon.Height())/2;
        CHECK(std::abs((x-left)-(left+53-x-icon.Width()))<=1);
        CHECK(std::abs((y-29)-(55-y-icon.Height()))<=1);
        CHECK(icon.Draw(expected,x,y)); // Native cached RGBA, source-over on the actual number.
        expected.FilledRectangle(left,55,53,2,{12,30,12});
        for(int row:{55,56}) {
            CHECK(Is(base.PixelData()[row*640+left],Color{0,96,0}));
            for(int col=left;col<left+53;++col)CHECK(Is(muted.PixelData()[row*640+col],Color{12,30,12}));
        }
        for(int col=left;col<left+53;++col) {
            CHECK(Is(base.PixelData()[54*640+col],Color{64,64,64}));
            CHECK(Is(muted.PixelData()[54*640+col],Color{64,64,64}));
        }
    }
    expected.Rectangle(32,31,49,22,{255,160,64}); // Selection remains above artwork.
    CHECK(!SameRect(base,muted,30,30,424,24)); // Missing artwork cannot silently pass.
    CHECK(SameRect(expected,muted,0,0,640,480)); // Includes glyph alpha, borders and all untouched pixels.
    CHECK(Is(muted.PixelData()[31*640+32],Color{255,160,64}));
}

TEST_CASE(MuteCancelsDeferredOffAndRetainsExactReleaseTargetsAcrossPartitions) {
    using E=std::tuple<std::uint64_t,VariableRateVoiceAction,Note>;
    auto run=[](unsigned block) {
        RealtimePattern p;p.active_rows=4;p.active_channels=1;p.cells[0][0]={69,1};
        p.cells[1][0]={NOTE_OFF,kNoInstrumentUpdate};p.note_off_timing[1][0]=NoteOffTiming::EndOfPosition;
        p.cells[2][0]={72,kNoInstrumentUpdate};VariableRatePatternPlayer player;
        CHECK_EQ(player.Configure(30000,44100,p,SelectDevelopmentFixture({}).bindings),VariableRatePatternPlayerStatus::Success);
        CHECK_EQ(player.Start(),VariableRatePatternPlayerStatus::Success);std::int16_t out[128];std::vector<E> events;
        for(unsigned pos=0;pos<5000;) {
            if(pos==3000) CHECK_EQ(player.SetMuteMask(1),VariableRatePatternPlayerStatus::Success);
            if(pos==3500) CHECK_EQ(player.SetMuteMask(0),VariableRatePatternPlayerStatus::Success);
            unsigned n=std::min(block,5000-pos);if(pos<3000)n=std::min(n,3000-pos);else if(pos<3500)n=std::min(n,3500-pos);
            CHECK_EQ(player.Render(out,n),VariableRatePatternPlayerStatus::Success);auto b=player.TakeMidiCommands();
            for(unsigned i=0;i<b.count;++i) events.emplace_back(pos+b.commands[i].sample_offset,b.commands[i].action,b.commands[i].synth_note);
            pos+=n;
        }
        return events;
    };
    const auto a=run(128);CHECK(a==run(1));CHECK(a==run(97));CHECK_EQ(a.size(),3);
    CHECK_EQ(std::get<0>(a[1]),3000);CHECK_EQ(std::get<1>(a[1]),VariableRateVoiceAction::Release);
    CHECK_EQ(std::get<0>(a[2]),4410);CHECK_EQ(std::get<1>(a[2]),VariableRateVoiceAction::TriggerMidi);
}

TEST_CASE(MuteReleaseDoesNotBlanketDisableRendererOrTurnMidiSinkFaultIntoCoreError) {
    VariableRateVoiceBlockRenderer renderer;CHECK_EQ(renderer.Configure(44100),VariableRateBlockStatus::Success);
    std::int16_t sample[256];for(auto& x:sample)x=10000;
    std::int16_t storage[8][128];VariableRateVoiceOutputs out;for(unsigned c=0;c<8;++c)out.channels[c]=storage[c];
    VariableRateVoiceCommandBatch b;b.count=1;b.commands[0]={0,0,VariableRateVoiceAction::Trigger,{sample,256,44100}};
    CHECK_EQ(renderer.Render(out,64,b),VariableRateBlockStatus::Success);
    b.commands[0].action=VariableRateVoiceAction::Release;CHECK_EQ(renderer.Render(out,128,b),VariableRateBlockStatus::Success);
    CHECK_EQ(storage[0][127],0);
    b.commands[0].action=VariableRateVoiceAction::Trigger;CHECK_EQ(renderer.Render(out,64,b),VariableRateBlockStatus::Success);
    CHECK_EQ(storage[0][0],10000); // A future manual path can issue commands after release.
    using C=BasicPatternBringUpControl<VariableRateBringUpPlayer,VariableRateSampleBindings>;
    C control;auto f=SelectDevelopmentFixture({});f.pattern.cells[0][2]={69,1};
    CHECK_EQ(control.InitializeAudio(15500,44100,f.pattern,f.bindings),PatternPlayerStatus::Success);
    CHECK_EQ(control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);MidiOutput midi;midi.Lifecycle(true,1);
    std::int16_t pcm[128];control.AudioBlock(pcm,128,true);CollectMidiBlock(control,midi,0);midi.TransportFailure(true);
    CHECK_EQ(control.SubmitMute(4,1),PatternRequestStatus::Accepted);control.AudioBlock(pcm,128,true);CollectMidiBlock(control,midi,2903);
    CHECK(midi.Faulted());CHECK(control.Snapshot().running);CHECK_EQ(control.Snapshot().fault,PatternFault::None);
    CHECK_EQ(control.Snapshot().next_sample,256);CHECK_EQ(control.Snapshot().mute_mask,4);
}

TEST_CASE(MuteRejectedFrozenRequestPreservesIndependentLaterChannelToggles) {
    HostChannelMute h;auto rx=[&](const char* s){return h.Response(s,std::strlen(s));};
    CHECK(rx("BTMUTE1 CAP 1"));CHECK(rx("BTMUTE1 STATE 1 0 1 0"));
    CHECK(h.Toggle(0));CHECK(h.Begin());h.LineComplete();CHECK(h.Toggle(1));
    CHECK(rx("BTMUTE1 REJECTED 1 1"));CHECK(std::strstr(h.Status(),"rejected"));
    CHECK(rx("BTMUTE1 STATE 1 0 1 0"));CHECK(h.Begin());char line[96];std::size_t n=0;
    CHECK(h.FormatLine(line,sizeof(line),n));CHECK_EQ(std::string(line),"BTMUTE1 SET 1 2 2\n");
}

TEST_CASE(ChannelNumbersUseNativeTerminusBoldAndPreserveSelectionClearance) {
    using namespace PatternRenderReference;
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));auto live=MuteView();LocalPatternEditor editor;editor.Sync(live);editor.SelectHeader(6);
    Tune tune;Pattern pattern;Framebuffer image(640,480),expected(640,480);expected.Clear(background);
    RenderMainScreen(image,tune,pattern,live,&editor);
    for(unsigned channel=0;channel<8;++channel) {
        ChannelNumber(expected,channel);
        const int left=30+53*channel;unsigned ink=0;
        CHECK(SameRect(image,expected,left+18,34,17,17));
        for(int y=34;y<51;++y)for(int x=left+18;x<left+35;++x)ink+=Is(expected.PixelData()[y*640+x],purple);
        CHECK(ink>0);
        CHECK_EQ((53-ChannelFace().cell)/2,22);CHECK_EQ(29+(26-ChannelFace().line)/2,35);
    }
    CHECK(Is(image.PixelData()[31*640+30+6*53+2],Color{255,160,64}));
}
TEST_CASE(ConfiguredRowModesUseSharedRowPathAndLeavePatternAndSelectionPixelsUnchanged) {
    CHECK(LoadUiFont("assets/fonts/brotracker.btf"));auto live=MuteView();LocalPatternEditor editor;editor.Sync(live);editor.SelectHeader(6);
    Tune tune;Pattern pattern;Framebuffer baseline(640,480);RenderMainScreen(baseline,tune,pattern,live,&editor);
    for(auto mode:{RowNumbering::D1,RowNumbering::D0,RowNumbering::H1,RowNumbering::H0}) {
        HostPanelInformation host;host.row_numbering=mode;Framebuffer actual(640,480);RenderMainScreen(actual,tune,pattern,live,&editor,host);
        Framebuffer expected(640,480);expected.Clear({16,16,16});
        PatternRenderReference::Counter(expected,RowNumberingName(mode));
        for(unsigned row=0;row<32;++row) {
            const Color color=PatternGrid::IsBeatRow(row)?Color{130,130,196}:Color{78,78,118};
            DrawCenteredFixedText(expected,0,29,64+13*row,FormatRowNumber(row,mode),color);
        }
        for(int y=30;y<=53;++y) for(int x=2;x<28;++x) CHECK(std::memcmp(actual.PixelData()+y*640+x,expected.PixelData()+y*640+x,sizeof(Color))==0);
        for(int y=64;y<477;++y) for(int x=2;x<28;++x) CHECK(std::memcmp(actual.PixelData()+y*640+x,expected.PixelData()+y*640+x,sizeof(Color))==0);
        for(int y=29;y<478;++y) for(int x=30;x<454;++x) CHECK(std::memcmp(actual.PixelData()+y*640+x,baseline.PixelData()+y*640+x,sizeof(Color))==0);
    }
}

TEST_CASE(MuteSessionBoundariesDuplicatesAndIdentityExhaustion) {
    HostChannelMute h;auto rx=[&](const char* s){return h.Response(s,std::strlen(s));};
    CHECK(rx("BTMUTE1 CAP 1"));CHECK(rx("BTMUTE1 STATE 1 7 8 3"));
    CHECK(h.Toggle(2));CHECK(h.Begin());h.BeforeWrite(100);h.LineComplete();
    CHECK(rx("BTMUTE1 SUBMITTED 1 8"));CHECK(rx("BTMUTE1 SUBMITTED 1 8"));
    CHECK(rx("BTMUTE1 APPLIED 1 8"));CHECK(rx("BTMUTE1 STATE 1 8 9 7"));
    CHECK(rx("BTMUTE1 STATE 1 8 9 7"));CHECK(!h.Begin());
    CHECK(!rx("BTMUTE1 APPLIED 1 8"));CHECK_EQ(h.Mask(),7);
    CHECK(h.Toggle(4));CHECK(h.Begin());h.BeforeWrite(101);h.LineComplete();
    CHECK(!rx("BTMUTE1 REJECTED 1 8"));CHECK(!rx("BTMUTE1 APPLIED 1 8"));
    // Old GET snapshot before request9 applies is legal in ordered CDC.
    CHECK(rx("BTMUTE1 STATE 1 8 10 7"));CHECK_EQ(h.Mask(),7);
    CHECK(rx("BTMUTE1 STATE 1 9 10 23"));CHECK_EQ(h.Mask(),23);CHECK(!h.Begin());
    // A boot/connection boundary explicitly discards old identities and intent.
    h.Disconnect();CHECK(!h.Known());CHECK(!rx("BTMUTE1 STATE 1 0 1 0"));
    CHECK(rx("BTMUTE1 CAP 1"));CHECK(rx("BTMUTE1 STATE 1 0 1 0"));CHECK_EQ(h.Mask(),0);CHECK(!h.Begin());
    h.Disconnect();CHECK(rx("BTMUTE1 CAP 1"));CHECK(rx("BTMUTE1 STATE 1 4294967294 4294967295 0"));
    CHECK(h.Toggle(0));CHECK(h.Begin());h.LineComplete();
    CHECK(rx("BTMUTE1 STATE 1 4294967295 0 1"));CHECK(!h.Toggle(1));CHECK(!h.Begin());
    h.Disconnect();CHECK(rx("BTMUTE1 CAP 1"));CHECK(rx("BTMUTE1 STATE 1 0 1 0"));CHECK(h.Toggle(1));CHECK(h.Begin());
}
TEST_CASE(MuteGeneratedOrderedRepliesConvergeToIndependentParityModel) {
    // Fixed LCG seed; reference is simply parity of user toggles, not host logic.
    constexpr unsigned seed=0xB70C2026u;unsigned random=seed;
    auto next=[&](){random=random*1664525u+1013904223u;return random;};
    HostChannelMute h;auto rx=[&](const std::string& s){return h.Response(s.data(),s.size());};
    CHECK(rx("BTMUTE1 CAP 1"));CHECK(rx("BTMUTE1 STATE 1 0 1 0"));
    unsigned expected=0,id=0;
    for(unsigned round=0;round<256;++round) {
        for(unsigned n=1+next()%16;n;--n) {const auto ch=next()%8;expected^=1u<<ch;CHECK(h.Toggle(ch));}
        if(!h.Begin()) {CHECK_EQ(h.Mask(),expected);continue;}
        char line[96];std::size_t length=0;CHECK(h.FormatLine(line,sizeof(line),length));
        unsigned frozen=0;CHECK_EQ(std::sscanf(line,"BTMUTE1 SET 1 %u %u",&id,&frozen),2);
        h.BeforeWrite(round);h.LineComplete();
        for(unsigned n=next()%16;n;--n) {const auto ch=next()%8;expected^=1u<<ch;CHECK(h.Toggle(ch));}
        const auto applied="BTMUTE1 STATE 1 "+std::to_string(id)+" "+std::to_string(id+1)+" "+std::to_string(frozen);
        CHECK(rx(applied));CHECK(rx(applied)); // duplicate must not discard later intent
        if(h.Begin()) {
            CHECK(h.FormatLine(line,sizeof(line),length));unsigned settled=0;
            CHECK_EQ(std::sscanf(line,"BTMUTE1 SET 1 %u %u",&id,&settled),2);CHECK_EQ(settled,expected);h.LineComplete();
            CHECK(rx("BTMUTE1 STATE 1 "+std::to_string(id)+" "+std::to_string(id+1)+" "+std::to_string(settled)));
        }
        CHECK_EQ(h.Mask(),expected);CHECK(!h.Begin());
    }
}

TEST_CASE(GeneratedCoreActionsRemainPartitionIndependentAcrossMutePreviewTempoAndTransport) {
    // xorshift32 uses mixed high bits; vary channels, pitches and tempos.
    for(unsigned seed:{0xB70C2026u,0x13579BDFu,0xDEADBEEFu,0x51A7E123u}) {
        unsigned random=seed;auto next=[&](){random^=random<<13;random^=random>>17;random^=random<<5;return random;};
        const unsigned channel=(next()>>16)%8,pitch=60+(next()>>16)%24,tempo=15000+(next()>>16)%1000;
        struct Result {std::vector<std::int16_t> pcm;std::vector<std::tuple<unsigned,unsigned,unsigned,unsigned>> events;};
        auto run=[&](unsigned partition) {
            RealtimePattern p;p.active_rows=4;p.active_channels=8;
            for(unsigned c=0;c<8;++c) {
                p.cells[0][c]={static_cast<Note>(pitch),1};p.cells[1][c]={NOTE_EMPTY,2};
                p.cells[2][c]={72,kNoInstrumentUpdate};p.cells[3][c]={NOTE_OFF,kNoInstrumentUpdate};
                p.note_off_timing[3][c]=NoteOffTiming::EndOfPosition;
            }
            VariableRatePatternPlayer player;CHECK_EQ(player.Configure(15500,44100,p,SelectDevelopmentFixture({}).bindings),VariableRatePatternPlayerStatus::Success);
            CHECK_EQ(player.Start(),VariableRatePatternPlayerStatus::Success);
            Result result;std::int16_t pcm[128];bool muted=false,retained=false;
            const unsigned boundaries[]={3000,4250,4266,4300,9000,9200,20000,20500,40000};
            for(unsigned wall=0;wall<40000;) {
                if(wall==3000){CHECK_EQ(player.SetMuteMask(1u<<channel),VariableRatePatternPlayerStatus::Success);muted=true;}
                if(wall==4250)CHECK_EQ(player.ReplaceWorkingPattern(p),VariableRatePatternPlayerStatus::Success);
                if(wall==4266)CHECK_EQ(player.RequestTempo(tempo),VariableRatePatternPlayerStatus::Success);
                if(wall==4300){CHECK_EQ(player.SetMuteMask(0),VariableRatePatternPlayerStatus::Success);muted=false;}
                if(wall==9000)CHECK_EQ(player.Pause(),VariableRatePatternPlayerStatus::Success);
                if(wall==9200)CHECK_EQ(player.Continue(),VariableRatePatternPlayerStatus::Success);
                if(wall==20000)player.Stop();
                if(wall==20500){CHECK_EQ(player.ReplacePattern(p),VariableRatePatternPlayerStatus::Success);CHECK_EQ(player.Start(),VariableRatePatternPlayerStatus::Success);}
                unsigned count=std::min(partition,40000-wall);for(auto at:boundaries)if(at>wall){count=std::min(count,at-wall);break;}
                CHECK_EQ(player.Render(pcm,count),VariableRatePatternPlayerStatus::Success);
                result.pcm.insert(result.pcm.end(),pcm,pcm+count);const auto commands=player.TakeMidiCommands();
                for(unsigned i=0;i<commands.count;++i){const auto& c=commands.commands[i];
                    result.events.emplace_back(wall+c.sample_offset,c.channel,unsigned(c.action),unsigned(c.synth_note));
                    if(muted && c.channel==channel)CHECK(c.action==VariableRateVoiceAction::Release);
                    if(wall<9000 && c.channel==channel && c.synth_note==72){CHECK(c.action==VariableRateVoiceAction::TriggerMidi);retained=true;}
                }
                wall+=count;
            }
            CHECK(retained);
            // Deferred row-end OFF must actually execute, not just be cancelled
            // by the transport actions. At loop boundary OFF precedes retrigger.
            bool boundary_off=false;
            for(std::size_t i=0;i<result.events.size();++i) if(std::get<2>(result.events[i])==unsigned(VariableRateVoiceAction::Stop)) {
                for(std::size_t j=i+1;j<result.events.size() && std::get<0>(result.events[j])==std::get<0>(result.events[i]);++j)
                    if(std::get<1>(result.events[j])==std::get<1>(result.events[i]) && std::get<2>(result.events[j])==unsigned(VariableRateVoiceAction::TriggerMidi)) boundary_off=true;
            }
            CHECK(boundary_off);return result;
        };
        const auto reference=run(1);for(unsigned block:{17u,97u,128u}){const auto actual=run(block);CHECK(actual.pcm==reference.pcm);CHECK(actual.events==reference.events);}
    }
}

TEST_CASE(SessionBootMuteUsesAcknowledgedAudioOwnerWithoutPlaybackOrReconnectWrites) {
    using C=BasicPatternBringUpControl<VariableRateBringUpPlayer,VariableRateSampleBindings>;
    C control;auto fixture=SelectDevelopmentFixture({});
    CHECK_EQ(control.InitializeAudio(15500,44100,fixture.pattern,fixture.bindings),PatternPlayerStatus::Success);
    CHECK_EQ(control.SubmitMute(165,1),PatternRequestStatus::Accepted);
    CHECK_EQ(control.Snapshot().mute_mask,0u);CHECK(!control.Snapshot().running);
    std::int16_t pcm[128];control.AudioBlock(pcm,128,true);
    CHECK_EQ(control.Snapshot().mute_mask,165u);CHECK_EQ(control.Snapshot().applied_mute_id,1u);CHECK(!control.Snapshot().running);
    HostChannelMute host;const auto receive=[&](const char* line){return host.Response(line,std::strlen(line));};
    CHECK(receive("BTMUTE1 CAP 1"));CHECK(receive("BTMUTE1 STATE 1 1 2 165"));CHECK(host.Synchronized());CHECK(!host.Begin());
    host.Disconnect();CHECK(receive("BTMUTE1 CAP 1"));CHECK(receive("BTMUTE1 STATE 1 8 9 17"));
    CHECK_EQ(host.Mask(),17u);CHECK(!host.Begin()); // Running device facts replace disk intent.
}
