#include "test_framework.h"
#include "ui/arkos/input.h"
#include "ui/wav_browser.h"
#include "ui/sdl/file_browser_input.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
using namespace BroTracker;
namespace {
std::optional<LivePlaybackView> PatternView() {
    LivePlaybackView view; view.telemetry_available=true; view.position.rows=32; view.position.channels=2;
    DevicePatternSnapshot snapshot; snapshot.version=2; snapshot.transfer_id=1; snapshot.tempo_hundredths=12753;
    snapshot.pattern.active_rows=32; snapshot.pattern.active_channels=2;
    snapshot.pattern.cells[0][0]={60,0}; snapshot.pattern.cells[0][1]={62,1}; view.device_pattern=snapshot; return view;
}
struct InputFixture {
    LocalPatternEditor editor;
    ArkOSEditorInput input;
    std::uint32_t now=0;
    explicit InputFixture(ValueStepDirection direction=ValueStepDirection::Normal):input(direction) {
        editor.Sync(PatternView()); input.Select(7);
    }
    ArkOSInputResult Edge(unsigned button,bool down=true,SDL_JoystickID id=7) {
        SDL_Event event{}; event.type=down ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
        event.cbutton.which=id; event.cbutton.button=static_cast<Uint8>(button);
        return input.Handle(event,now,true,editor);
    }
    ArkOSInputResult ExitPair() {
        Edge(SDL_CONTROLLER_BUTTON_BACK); Edge(SDL_CONTROLLER_BUTTON_START);
        Edge(SDL_CONTROLLER_BUTTON_BACK,false); Edge(SDL_CONTROLLER_BUTTON_START,false);
        ++now;Edge(SDL_CONTROLLER_BUTTON_START);const auto result=Edge(SDL_CONTROLLER_BUTTON_BACK);
        Edge(SDL_CONTROLLER_BUTTON_START,false);Edge(SDL_CONTROLLER_BUTTON_BACK,false);return result;
    }
    ArkOSInputResult Tap(unsigned button) { const auto result=Edge(button); const auto released=Edge(button,false); return button==SDL_CONTROLLER_BUTTON_START?released:result; }
};
struct Transport : SerialTransport {
    std::string rx,tx;
    bool Open(FILE*,const char*) override {return true;}
    void Close() override {}
    bool Healthy() override {return true;}
    int Read(char* out,unsigned n) override {n=static_cast<unsigned>(std::min<std::size_t>(n,rx.size())); std::memcpy(out,rx.data(),n); rx.erase(0,n); return static_cast<int>(n);}
    int Write(const char* data,unsigned n) override {tx.append(data,n); return static_cast<int>(n);}
    const char* Error() const override {return "test";}
};
}
std::unique_ptr<SerialTransport> MakeSerialTransport() { return std::make_unique<Transport>(); }
TEST_CASE(ArkOSPlainNavigationAndChordConsumption) {
    InputFixture f;
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN); CHECK_EQ(f.editor.Cursor().row,1);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_UP); CHECK_EQ(f.editor.Cursor().row,0);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); CHECK(f.editor.Cursor().field==EditField::Instrument);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); CHECK_EQ(f.editor.Cursor().channel,1); CHECK(f.editor.Cursor().field==EditField::Note);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_LEFT); CHECK_EQ(f.editor.Cursor().channel,0); CHECK(f.editor.Cursor().field==EditField::Instrument);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_LEFT); CHECK(f.editor.Cursor().field==EditField::Note);
    const auto before=*f.editor.Draft(); f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    CHECK(SamePattern(before,*f.editor.Draft()));
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); CHECK_EQ(f.editor.Cursor().channel,1); CHECK(f.editor.Cursor().field==EditField::Note);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_LEFT); CHECK_EQ(f.editor.Cursor().channel,0);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_UP); CHECK_EQ(f.editor.Cursor().row,0); CHECK_EQ(f.editor.Draft()->cells[0][0].note,61);
    f.Tap(SDL_CONTROLLER_BUTTON_X); CHECK(f.editor.Dirty()); CHECK_EQ(f.editor.Draft()->cells[0][0].note,61);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::None);
    f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::PatternToggle);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_B).transport==BringUpAction::ResetStop);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_B).transport==BringUpAction::ResetStop);
    f.Tap(SDL_CONTROLLER_BUTTON_X); CHECK_EQ(f.editor.Draft()->cells[0][0].note,NOTE_OFF);
    f.Tap(SDL_CONTROLLER_BUTTON_Y); CHECK_EQ(f.editor.Draft()->cells[0][0].note,NOTE_EMPTY); CHECK_EQ(f.editor.Draft()->cells[0][0].instrument,255);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_A).file==BringUpSerial::FileAction::None);
    CHECK(!f.Tap(SDL_CONTROLLER_BUTTON_BACK).publish); // Select alone has no action.
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER).transport==BringUpAction::None);
}
TEST_CASE(ArkOSSharedValueDirectionRepeatAndOffTiming) {
    for(const auto direction:{ValueStepDirection::Normal,ValueStepDirection::Reversed}) {
        InputFixture f(direction); f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP); CHECK_EQ(f.editor.Draft()->cells[0][0].note,direction==ValueStepDirection::Normal?61:59);
        f.input.Tick(399,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,direction==ValueStepDirection::Normal?61:59);
        f.input.Tick(400,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,direction==ValueStepDirection::Normal?62:58);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false); f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false);
        f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); CHECK(f.editor.Cursor().field==EditField::Instrument);
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER); f.Tap(SDL_CONTROLLER_BUTTON_DPAD_UP);
        CHECK_EQ(f.editor.Draft()->cells[0][0].instrument,direction==ValueStepDirection::Normal?1:255);
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false); f.Tap(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        f.Tap(SDL_CONTROLLER_BUTTON_X); f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER); f.Tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        CHECK(f.editor.OffTiming(0,0)==NoteOffTiming::EndOfPosition);
        f.Tap(SDL_CONTROLLER_BUTTON_DPAD_UP); CHECK(f.editor.OffTiming(0,0)==NoteOffTiming::Arrival);
    }
    InputFixture f; CHECK(f.editor.Apply(EditorAction::SetValue,126)); f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP); CHECK_EQ(f.editor.Draft()->cells[0][0].note,127);
    f.input.Tick(400,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,NOTE_OFF);
    f.input.Tick(799,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,NOTE_OFF);
    f.input.Tick(800,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,24);
}
TEST_CASE(ArkOSReleaseOrderingOppositionFocusDisconnectAndLock) {
    InputFixture f;
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN); CHECK_EQ(f.editor.Cursor().row,1);
    f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER); f.input.Tick(500,true,f.editor);
    CHECK_EQ(f.editor.Draft()->cells[1][0].note,NOTE_EMPTY); // Modifier must not rearm held navigation.
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    CHECK_EQ(f.editor.Draft()->cells[1][0].note,60);
    f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false); f.input.Tick(1000,true,f.editor);
    CHECK_EQ(f.editor.Cursor().row,1); CHECK_EQ(f.editor.Draft()->cells[1][0].note,60);
    f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER); f.input.Tick(1500,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[1][0].note,60);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
    CHECK_EQ(f.editor.Draft()->cells[1][0].note,61);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN); f.input.Tick(2000,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[1][0].note,61);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.input.Tick(2500,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[1][0].note,61);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
    CHECK_EQ(f.editor.Draft()->cells[1][0].note,62);
    f.editor.SetLocked(true); f.input.Tick(3000,true,f.editor); f.editor.SetLocked(false);
    f.input.Tick(3500,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[1][0].note,62);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
    f.input.Tick(4000,false,f.editor); f.input.Tick(4500,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[1][0].note,63);
    SDL_Event focus{}; focus.type=SDL_WINDOWEVENT; focus.window.event=SDL_WINDOWEVENT_FOCUS_LOST;
    f.input.Handle(focus,4600,true,f.editor); focus.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;
    f.input.Handle(focus,4700,true,f.editor); f.input.Tick(5000,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[1][0].note,63);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
    SDL_Event removal{}; removal.type=SDL_CONTROLLERDEVICEREMOVED; removal.cdevice.which=7;
    f.input.Handle(removal,5100,true,f.editor); CHECK_EQ(f.input.Device(),-1);
    f.input.Tick(6000,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[1][0].note,64);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::None);
}
TEST_CASE(ArkOSIdentityAndVerifiedRawFallbackAvoidDuplicates) {
    InputFixture f;
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_START,true,8).transport==BringUpAction::None);
    SDL_Event raw{}; raw.type=SDL_JOYBUTTONDOWN; raw.jbutton.which=7; raw.jbutton.button=0;
    CHECK(f.input.Handle(raw,0,true,f.editor).transport==BringUpAction::None);
    SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
    bindings[SDL_CONTROLLER_BUTTON_B].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;
    bindings[SDL_CONTROLLER_BUTTON_B].value.button=9;
    const unsigned masks[]={SDL_HAT_UP,SDL_HAT_DOWN,SDL_HAT_LEFT,SDL_HAT_RIGHT};
    for(unsigned i=0;i<4;++i) { auto& b=bindings[SDL_CONTROLLER_BUTTON_DPAD_UP+i]; b.bindType=SDL_CONTROLLER_BINDTYPE_HAT; b.value.hat.hat=0; b.value.hat.hat_mask=masks[i]; }
    f.input.Select(7,ArkOSInputStream::VerifiedRaw,bindings);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_B).transport==BringUpAction::None);
    raw.jbutton.button=9; CHECK(f.input.Handle(raw,0,true,f.editor).transport==BringUpAction::ResetStop);
    CHECK(f.input.Handle(raw,0,true,f.editor).transport==BringUpAction::None);
    raw.type=SDL_JOYBUTTONUP; f.input.Handle(raw,0,true,f.editor);
    raw.type=SDL_JOYHATMOTION; raw.jhat.which=7; raw.jhat.hat=0; raw.jhat.value=SDL_HAT_DOWN;
    f.input.Handle(raw,0,true,f.editor); CHECK_EQ(f.editor.Cursor().row,1);
    f.input.Handle(raw,0,true,f.editor); CHECK_EQ(f.editor.Cursor().row,1);
    raw.jhat.value=SDL_HAT_UP; f.input.Handle(raw,0,true,f.editor); CHECK_EQ(f.editor.Cursor().row,0);
    raw.jhat.which=8; raw.jhat.value=SDL_HAT_DOWN; f.input.Handle(raw,0,true,f.editor); CHECK_EQ(f.editor.Cursor().row,0);
}
TEST_CASE(ArkOSPublicationUsesExistingCapabilityGatesAndTransportStopExit) {
    auto* transport=new Transport; BringUpSerial serial(nullptr,std::unique_ptr<SerialTransport>(transport));
    BringUpControls controls(serial,nullptr); InputFixture f;
    controls.Tick(0); transport->rx="BTTEST1 STATE IDLE\n"; controls.Tick(1);
    CHECK(serial.Connected()); CHECK(!serial.Publish(f.editor,2)); // A without discovery does not bypass gates.
    const auto stop=f.Tap(SDL_CONTROLLER_BUTTON_B); controls.Request(stop.transport,"B",3); controls.Tick(4);
    CHECK(transport->tx.find("BTTEST1 STOP\n")!=std::string::npos);
    transport->rx="BTTEST1 STOPPED\n"; controls.Tick(5); CHECK(!controls.Quit());
    const auto exit=f.ExitPair();
    CHECK(!exit.publish); controls.Request(exit.transport,"double Select+Start",6);controls.Tick(7);CHECK(controls.Quit());
}

TEST_CASE(ArkOSAUsesStoppedPausedCapabilityGatesWithoutChangingDraft) {
    for(const auto state:{"IDLE","PLAYING","PAUSED"}) for(const bool paused_cap:{false,true}) {
        auto* port=new Transport; BringUpSerial serial(nullptr,std::unique_ptr<SerialTransport>(port));
        InputFixture f; unsigned now=0;
        auto tick=[&](){serial.Tick(now++);};
        tick(); tick();
        port->rx=std::string("BTTEST1 STATE ")+state+"\nBTPATTERN1 SNAPCAP 2\nBTPUBLISH1 CAP 1\nBTPUBLISH1 NEXT 1 1\n"+
            "BTPATTERN1 POS 2 "+std::string(!std::strcmp(state,"PLAYING")?"1":"0")+" 0 0 0 0 32 2 "+
            (!std::strcmp(state,"PAUSED")?"1":"0")+"\n"+(paused_cap?"BTPUBLISH1 PAUSEDCAP 1\n":"");
        for(unsigned i=0;i<10;++i) tick();
        // Sender borrows pattern metadata, so retain its source throughout transfer.
        const auto source=PatternView()->device_pattern->pattern;
        PatternSnapshotSender stable(source,12753); CHECK(stable.Begin(1,0,2));
        while(stable.HasData()) {std::size_t n; const auto* line=stable.Data(n); port->rx.append(line,n); tick(); stable.Consume(n);}
        serial.SyncEditor(f.editor,now); // Complete the initial host/editor readback barrier before Publish.
        CHECK(f.editor.Apply(EditorAction::Increment)); const auto draft=*f.editor.Draft();
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);CHECK(!f.Tap(SDL_CONTROLLER_BUTTON_A).publish);f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false);
        const bool accepted=serial.Publish(f.editor,now);
        CHECK_EQ(accepted,!std::strcmp(state,"IDLE") || (!std::strcmp(state,"PAUSED") && paused_cap));
        CHECK(SamePattern(draft,*f.editor.Draft()));
        CHECK(!serial.StartPending());
    }
}

TEST_CASE(ArkOSActiveCleanExitWaitsForStopAndPreservesDraft) {
    auto* port=new Transport; BringUpSerial serial(nullptr,std::unique_ptr<SerialTransport>(port));
    BringUpControls controls(serial,nullptr); InputFixture f;
    controls.Tick(0); port->rx="BTTEST1 STATE PLAYING\n"; controls.Tick(1);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN); f.Tap(SDL_CONTROLLER_BUTTON_X);
    const auto draft=*f.editor.Draft();
    const auto result=f.ExitPair();
    controls.Request(result.transport,"double Select+Start",2); CHECK(controls.Exiting()); CHECK(!controls.StopPending());CHECK(!controls.Quit());
    controls.Tick(3);CHECK(port->tx.find("BTTEST1 STOP\n")!=std::string::npos);
    CHECK(port->tx.find("BTTEST1 START\n")==std::string::npos); CHECK(SamePattern(draft,*f.editor.Draft()));
    port->rx="BTTEST1 STOPPED\n";controls.Tick(4);CHECK(controls.Quit());
}

TEST_CASE(ArkOSRawHatMixedBindingTypesAndIndices) {
    InputFixture f;
    SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
    auto& up=bindings[SDL_CONTROLLER_BUTTON_DPAD_UP];
    up.bindType=SDL_CONTROLLER_BINDTYPE_HAT; up.value.hat.hat=0; up.value.hat.hat_mask=SDL_HAT_UP;
    auto& down=bindings[SDL_CONTROLLER_BUTTON_DPAD_DOWN];
    down.bindType=SDL_CONTROLLER_BINDTYPE_HAT; down.value.hat.hat=0; down.value.hat.hat_mask=SDL_HAT_DOWN;
    auto& left=bindings[SDL_CONTROLLER_BUTTON_DPAD_LEFT];
    left.bindType=SDL_CONTROLLER_BINDTYPE_BUTTON; left.value.button=0;
    // Right stays NONE; neither Button nor None may be interpreted as a hat.
    f.input.Select(7,ArkOSInputStream::VerifiedRaw,bindings);
    const auto draft=*f.editor.Draft();
    SDL_Event event{}; event.type=SDL_JOYHATMOTION; event.jhat.which=7; event.jhat.hat=0;
    event.jhat.value=SDL_HAT_DOWN; f.input.Handle(event,0,true,f.editor); CHECK_EQ(f.editor.Cursor().row,1);
    event.jhat.value=SDL_HAT_UP; f.input.Handle(event,1,true,f.editor); CHECK_EQ(f.editor.Cursor().row,0);
    // Down->Up must release first, otherwise opposing-direction protection blocks Up.
    event.jhat.value=SDL_HAT_RIGHT; f.input.Handle(event,2,true,f.editor);
    CHECK_EQ(f.editor.Cursor().channel,0); CHECK(f.editor.Cursor().field==EditField::Note);
    event.jhat.value=SDL_HAT_LEFT; f.input.Handle(event,3,true,f.editor);
    CHECK_EQ(f.editor.Cursor().channel,0); CHECK(f.editor.Cursor().field==EditField::Note);
    event.jhat.hat=1; event.jhat.value=SDL_HAT_DOWN; f.input.Handle(event,4,true,f.editor);
    CHECK_EQ(f.editor.Cursor().row,0); CHECK(SamePattern(draft,*f.editor.Draft()));
    event.type=SDL_JOYBUTTONDOWN; event.jbutton.which=7; event.jbutton.button=0;
    f.input.Handle(event,5,true,f.editor); // Button binding still works through its own event branch.
    CHECK_EQ(f.editor.Cursor().channel,0); CHECK(f.editor.Cursor().field==EditField::Note);
}

TEST_CASE(ArkOSNavigationRepeatThresholdsAndStalls) {
    InputFixture f; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN); CHECK_EQ(f.editor.Cursor().row,1);
    f.input.Tick(349,true,f.editor); CHECK_EQ(f.editor.Cursor().row,1);
    f.input.Tick(350,true,f.editor); CHECK_EQ(f.editor.Cursor().row,2);
    f.input.Tick(449,true,f.editor); CHECK_EQ(f.editor.Cursor().row,2);
    f.input.Tick(450,true,f.editor); CHECK_EQ(f.editor.Cursor().row,3);
    f.input.Tick(939,true,f.editor); CHECK_EQ(f.editor.Cursor().row,4); // One action after a stall.
    f.input.Tick(999,true,f.editor); CHECK_EQ(f.editor.Cursor().row,4); // Still 100 ms interval.
    f.input.Tick(1000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,5); // Now 60 ms.
    f.input.Tick(1059,true,f.editor); CHECK_EQ(f.editor.Cursor().row,5);
    f.input.Tick(1060,true,f.editor); CHECK_EQ(f.editor.Cursor().row,6);
    f.input.Tick(1959,true,f.editor); CHECK_EQ(f.editor.Cursor().row,7);
    f.input.Tick(1999,true,f.editor); CHECK_EQ(f.editor.Cursor().row,7);
    f.input.Tick(2000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,8); // Now 40 ms.
    f.input.Tick(2039,true,f.editor); CHECK_EQ(f.editor.Cursor().row,8);
    f.input.Tick(2040,true,f.editor); CHECK_EQ(f.editor.Cursor().row,9);
    f.input.Tick(6000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,10);
    f.input.Tick(6000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,10);
    f.input.Tick(6039,true,f.editor); CHECK_EQ(f.editor.Cursor().row,10);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.input.Tick(9000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,10);
    CHECK(!f.editor.Dirty()); CHECK(!f.editor.CanUndo());
}
TEST_CASE(ArkOSNavigationRepeatBoundsFieldsAndChannelWrapping) {
    InputFixture f; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    CHECK(f.editor.Cursor().field==EditField::Instrument);
    f.input.Tick(350,true,f.editor); CHECK_EQ(f.editor.Cursor().channel,1); CHECK(f.editor.Cursor().field==EditField::Note);
    f.input.Tick(450,true,f.editor); CHECK(f.editor.Cursor().field==EditField::Instrument);
    f.input.Tick(550,true,f.editor); CHECK_EQ(f.editor.Cursor().channel,1); CHECK(f.editor.Cursor().field==EditField::Instrument);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false);
    f.now=600; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    f.input.Tick(950,true,f.editor); CHECK_EQ(f.editor.Cursor().channel,0); CHECK(f.editor.Cursor().field==EditField::Instrument);
    f.input.Tick(1050,true,f.editor); CHECK(f.editor.Cursor().field==EditField::Note);
    f.input.Tick(1150,true,f.editor); CHECK_EQ(f.editor.Cursor().channel,0); CHECK(f.editor.Cursor().field==EditField::Note);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT,false); f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    f.now=1200; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT); CHECK_EQ(f.editor.Cursor().channel,1);
    f.input.Tick(1550,true,f.editor); CHECK_EQ(f.editor.Cursor().channel,0); CHECK(f.editor.Cursor().field==EditField::Note);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT,false); f.now=1600; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    CHECK_EQ(f.editor.Cursor().channel,1); f.input.Tick(1950,true,f.editor); CHECK_EQ(f.editor.Cursor().channel,0);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false); f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false);
    for(unsigned row=0;row<31;++row) f.Tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    f.now=2000; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN); f.input.Tick(2350,true,f.editor); CHECK_EQ(f.editor.Cursor().row,31);
    CHECK(!f.editor.Dirty());
}
TEST_CASE(ArkOSNavigationRepeatLockModifierOppositionAndSingleStream) {
    InputFixture f; f.editor.SetLocked(true); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    f.input.Tick(350,true,f.editor); CHECK_EQ(f.editor.Cursor().row,2);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    f.now=500; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); f.input.Tick(850,true,f.editor);
    CHECK_EQ(f.editor.Cursor().channel,0); CHECK(f.editor.Cursor().field==EditField::Note);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false); f.now=900; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
    f.input.Tick(1300,true,f.editor); CHECK_EQ(f.editor.Cursor().row,2); CHECK_EQ(f.editor.Draft()->cells[2][0].note,NOTE_EMPTY);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false); f.editor.SetLocked(false);
    f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false); f.now=1400; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    CHECK_EQ(f.editor.Cursor().row,3); f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    f.input.Tick(2000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,3); CHECK_EQ(f.editor.Draft()->cells[3][0].note,NOTE_EMPTY);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.now=2100; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    CHECK_EQ(f.editor.Draft()->cells[3][0].note,60);
    f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false); f.input.Tick(2600,true,f.editor);
    CHECK_EQ(f.editor.Cursor().row,3); CHECK_EQ(f.editor.Draft()->cells[3][0].note,60);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.now=2700; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    CHECK_EQ(f.editor.Cursor().row,4); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
    f.input.Tick(3100,true,f.editor); CHECK_EQ(f.editor.Cursor().row,4);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false); f.input.Tick(3500,true,f.editor); CHECK_EQ(f.editor.Cursor().row,4);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.now=3600; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    CHECK_EQ(f.editor.Cursor().row,5); f.editor.SetLocked(true); f.input.Tick(3950,true,f.editor); CHECK_EQ(f.editor.Cursor().row,6);
}
TEST_CASE(ArkOSNavigationRepeatCancellationAndTimestampWrap) {
    for(unsigned scenario=0;scenario<5;++scenario) {
        InputFixture f; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        SDL_Event event{};
        if(scenario==0) {event.type=SDL_WINDOWEVENT;event.window.event=SDL_WINDOWEVENT_FOCUS_LOST;f.input.Handle(event,100,true,f.editor);
            event.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;f.input.Handle(event,200,true,f.editor);}
        if(scenario==1) {event.type=SDL_CONTROLLERDEVICEREMOVED;event.cdevice.which=7;f.input.Handle(event,100,true,f.editor);}
        if(scenario==2) f.input.Tick(100,false,f.editor);
        if(scenario==3) {CHECK(f.ExitPair().transport==BringUpAction::Exit);}
        if(scenario==4) {event.type=SDL_QUIT;CHECK(f.input.Handle(event,100,true,f.editor).transport==BringUpAction::Exit);}
        f.input.Tick(1000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,1);
    }
    InputFixture f; f.now=UINT32_MAX-100; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    f.input.Tick(248,true,f.editor); CHECK_EQ(f.editor.Cursor().row,1);
    f.input.Tick(249,true,f.editor); CHECK_EQ(f.editor.Cursor().row,2);
}

TEST_CASE(ArkOSNavigationAndValueStreamReplacementPreservesValueSchedule) {
    InputFixture f; f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP); CHECK_EQ(f.editor.Draft()->cells[0][0].note,61);
    f.now=10; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); CHECK_EQ(f.editor.Cursor().channel,1);
    f.input.Tick(359,true,f.editor); CHECK_EQ(f.editor.Cursor().channel,1);
    f.input.Tick(360,true,f.editor); CHECK_EQ(f.editor.Cursor().channel,0);
    f.input.Tick(400,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,61);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false);
    f.now=500; f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP); CHECK_EQ(f.editor.Draft()->cells[0][0].note,62);
    f.input.Tick(850,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,62);
    f.input.Tick(899,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,62);
    f.input.Tick(900,true,f.editor); CHECK_EQ(f.editor.Draft()->cells[0][0].note,63);
    CHECK_EQ(f.editor.Cursor().channel,0);
}

TEST_CASE(ArkOSTempoChordBothModifierOrdersRepeatOppositesReleaseAndRemoval) {
    for(auto direction:{ValueStepDirection::Normal,ValueStepDirection::Reversed}) {
        InputFixture f(direction); const auto pattern=*f.editor.Draft(); const auto cursor=f.editor.Cursor();
        f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        CHECK_EQ(f.input.TakeTempoStep(),5);CHECK_EQ(f.editor.Cursor().channel,cursor.channel);CHECK_EQ(f.editor.Cursor().field,cursor.field);
        CHECK(SamePattern(pattern,*f.editor.Draft()));
        f.input.Tick(400,true,f.editor);CHECK_EQ(f.input.TakeTempoStep(),5);
        f.input.Tick(1500,true,f.editor);CHECK_EQ(f.input.TakeTempoStep(),25);
        f.input.Tick(3000,true,f.editor);CHECK_EQ(f.input.TakeTempoStep(),100);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT);CHECK_EQ(f.input.TakeTempoStep(),0);
        f.input.Tick(4000,true,f.editor);CHECK_EQ(f.input.TakeTempoStep(),0);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT,false); f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,false);
        f.input.Tick(5000,true,f.editor);CHECK_EQ(f.editor.Cursor().channel,cursor.channel);CHECK_EQ(f.editor.Cursor().field,cursor.field);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT);const auto before=f.editor.Cursor(); // navigation before the modifier is pressed
        f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);CHECK_EQ(f.input.TakeTempoStep(),-5);
        f.input.Tick(5400,true,f.editor);CHECK_EQ(f.editor.Cursor().channel,before.channel);CHECK_EQ(f.editor.Cursor().field,before.field);
        SDL_Event removed{};removed.type=SDL_CONTROLLERDEVICEREMOVED;removed.cdevice.which=7;
        f.input.Handle(removed,5500,true,f.editor);f.input.Tick(6000,true,f.editor);CHECK_EQ(f.input.TakeTempoStep(),0);
    }
}
TEST_CASE(ArkOSTempoVerifiedRawButtonsAndHatConsumeChord) {
    InputFixture f; SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
    bindings[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;
    bindings[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER].value.button=4;
    for(auto b:{SDL_CONTROLLER_BUTTON_DPAD_LEFT,SDL_CONTROLLER_BUTTON_DPAD_RIGHT}) {
        bindings[b].bindType=SDL_CONTROLLER_BINDTYPE_HAT;bindings[b].value.hat.hat=0;
        bindings[b].value.hat.hat_mask=b==SDL_CONTROLLER_BUTTON_DPAD_LEFT?SDL_HAT_LEFT:SDL_HAT_RIGHT;
    }
    f.input.Select(7,ArkOSInputStream::VerifiedRaw,bindings);const auto before=f.editor.Cursor();
    SDL_Event e{};e.type=SDL_JOYBUTTONDOWN;e.jbutton.which=7;e.jbutton.button=4;f.input.Handle(e,0,true,f.editor);
    e={};e.type=SDL_JOYHATMOTION;e.jhat.which=7;e.jhat.hat=0;e.jhat.value=SDL_HAT_RIGHT;
    f.input.Handle(e,1,true,f.editor);CHECK_EQ(f.input.TakeTempoStep(),5);
    f.input.Tick(401,true,f.editor);CHECK_EQ(f.input.TakeTempoStep(),5);
    CHECK_EQ(f.editor.Cursor().channel,before.channel);CHECK_EQ(f.editor.Cursor().field,before.field);
    e={};e.type=SDL_JOYBUTTONUP;e.jbutton.which=7;e.jbutton.button=4;f.input.Handle(e,402,true,f.editor);
    f.input.Tick(1000,true,f.editor);CHECK_EQ(f.input.TakeTempoStep(),0);CHECK_EQ(f.editor.Cursor().field,before.field);
}

TEST_CASE(ArkOSBeatChordsRepeatModifierOrdersAndCancellation) {
    for (auto direction : {ValueStepDirection::Normal, ValueStepDirection::Reversed}) {
        InputFixture f(direction); f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        const auto pattern=*f.editor.Draft();
        f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        CHECK_EQ(f.editor.Cursor().row,4); CHECK_EQ(f.input.TakeTempoStep(),0);
        f.input.Tick(349,true,f.editor); CHECK_EQ(f.editor.Cursor().row,4);
        f.input.Tick(350,true,f.editor); CHECK_EQ(f.editor.Cursor().row,8);
        f.input.Tick(450,true,f.editor); CHECK_EQ(f.editor.Cursor().row,12);
        f.input.Tick(1000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,16);
        f.input.Tick(1059,true,f.editor); CHECK_EQ(f.editor.Cursor().row,16);
        f.input.Tick(1060,true,f.editor); CHECK_EQ(f.editor.Cursor().row,20);
        f.input.Tick(2000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,24);
        f.input.Tick(2040,true,f.editor); CHECK_EQ(f.editor.Cursor().row,28);
        f.input.Tick(10000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,28);
        f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,false); f.input.Tick(11000,true,f.editor);
        CHECK_EQ(f.editor.Cursor().row,28);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
        CHECK_EQ(f.editor.Cursor().row,27); // Plain navigation before modifier.
        f.now=12000; f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER); CHECK_EQ(f.editor.Cursor().row,24);
        f.input.Tick(12350,true,f.editor); CHECK_EQ(f.editor.Cursor().row,20);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN); f.input.Tick(13000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,20);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false); f.input.Tick(14000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,20);
        f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false); f.Tap(SDL_CONTROLLER_BUTTON_DPAD_UP); CHECK_EQ(f.editor.Cursor().row,16);
        // R1 wins vertical chords over L1 editing, with no data or tempo change.
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER); f.Tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN); CHECK_EQ(f.editor.Cursor().row,20);
        CHECK_EQ(f.input.TakeTempoStep(),0); CHECK_EQ(f.editor.Cursor().channel,0);
        CHECK(f.editor.Cursor().field==EditField::Instrument); CHECK(SamePattern(pattern,*f.editor.Draft()));
        CHECK(!f.editor.Dirty()); CHECK(!f.editor.CanUndo());
    }
    for (unsigned scenario=0; scenario<5; ++scenario) {
        InputFixture f; f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER); f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
        SDL_Event e{};
        if(scenario==0) {e.type=SDL_WINDOWEVENT;e.window.event=SDL_WINDOWEVENT_FOCUS_LOST;f.input.Handle(e,100,true,f.editor);
            e.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;f.input.Handle(e,200,true,f.editor);}
        if(scenario==1) {e.type=SDL_CONTROLLERDEVICEREMOVED;e.cdevice.which=7;f.input.Handle(e,100,true,f.editor);}
        if(scenario==2) f.input.Tick(100,false,f.editor);
        if(scenario==3) f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,false);
        if(scenario==4) f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false);
        f.input.Tick(5000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,4); CHECK_EQ(f.input.TakeTempoStep(),0);
    }
}
TEST_CASE(ArkOSBeatVerifiedRawButtonAndHatPaths) {
    for (bool hat : {false,true}) {
        InputFixture f; SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
        bindings[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;
        bindings[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER].value.button=4;
        for(auto b:{SDL_CONTROLLER_BUTTON_DPAD_UP,SDL_CONTROLLER_BUTTON_DPAD_DOWN}) {
            bindings[b].bindType=hat?SDL_CONTROLLER_BINDTYPE_HAT:SDL_CONTROLLER_BINDTYPE_BUTTON;
            if(hat) {bindings[b].value.hat.hat=0;bindings[b].value.hat.hat_mask=b==SDL_CONTROLLER_BUTTON_DPAD_UP?SDL_HAT_UP:SDL_HAT_DOWN;}
            else bindings[b].value.button=b==SDL_CONTROLLER_BUTTON_DPAD_UP?5:6;
        }
        f.input.Select(7,ArkOSInputStream::VerifiedRaw,bindings);
        const auto send=[&](bool modifier,bool down,unsigned now,bool up=false) {
            SDL_Event e{};
            if(modifier || !hat) {e.type=down?SDL_JOYBUTTONDOWN:SDL_JOYBUTTONUP;e.jbutton.which=7;e.jbutton.button=modifier?4:up?5:6;}
            else {e.type=SDL_JOYHATMOTION;e.jhat.which=7;e.jhat.hat=0;e.jhat.value=down?(up?SDL_HAT_UP:SDL_HAT_DOWN):SDL_HAT_CENTERED;}
            f.input.Handle(e,now,true,f.editor);
        };
        const auto before=*f.editor.Draft(); send(true,true,0); send(false,true,1);
        CHECK_EQ(f.editor.Cursor().row,4); f.input.Tick(351,true,f.editor); CHECK_EQ(f.editor.Cursor().row,8);
        send(true,false,352); f.input.Tick(1000,true,f.editor); CHECK_EQ(f.editor.Cursor().row,8);
        send(false,false,1001); send(false,true,1002,true); CHECK_EQ(f.editor.Cursor().row,7);
        send(true,true,1003); CHECK_EQ(f.editor.Cursor().row,4);
        CHECK_EQ(f.input.TakeTempoStep(),0); CHECK(SamePattern(before,*f.editor.Draft()));
        SDL_Event removed{}; removed.type=SDL_JOYDEVICEREMOVED;removed.jdevice.which=7;
        f.input.Handle(removed,1100,true,f.editor); f.input.Tick(1500,true,f.editor); CHECK_EQ(f.editor.Cursor().row,4);
    }
}

TEST_CASE(ArkOSHeaderAConsumesPublishAndRetainsTempoIncludingVerifiedRaw) {
    InputFixture f;
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_UP);CHECK(f.editor.Cursor().header);
    const auto result=f.Tap(SDL_CONTROLLER_BUTTON_A);CHECK_EQ(result.mute_channel,0);CHECK(!result.publish);
    f.Edge(SDL_CONTROLLER_BUTTON_A);CHECK_EQ(f.Edge(SDL_CONTROLLER_BUTTON_A).mute_channel,-1);f.Edge(SDL_CONTROLLER_BUTTON_A,false);
    f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);CHECK_EQ(f.input.TakeTempoStep(),5);f.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false);CHECK_EQ(f.editor.Cursor().channel,0);
    f.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,false);f.Tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN);CHECK(!f.editor.Cursor().header);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_A).file==BringUpSerial::FileAction::None);CHECK(!f.editor.Dirty());CHECK(!f.editor.CanUndo());
    SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
    bindings[SDL_CONTROLLER_BUTTON_A].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;bindings[SDL_CONTROLLER_BUTTON_A].value.button=9;
    f.input.Select(7,ArkOSInputStream::VerifiedRaw,bindings);CHECK(f.editor.SelectHeader(1));
    SDL_Event e{};e.type=SDL_JOYBUTTONDOWN;e.jbutton.which=7;e.jbutton.button=9;
    const auto raw=f.input.Handle(e,0,true,f.editor);CHECK_EQ(raw.mute_channel,1);CHECK(!raw.publish);
    CHECK_EQ(f.input.Handle(e,1,true,f.editor).mute_channel,-1);
}

#ifdef __linux__
#include "ui/arkos/volume_input.h"
TEST_CASE(ArkOSVolumeDiscardsPreGrabEventsAndRefusesUnboundedBacklog) {
    unsigned calls=0;CHECK(ArkOSVolume::DiscardBeforeArm([&](){return ++calls<3?1:0;}));CHECK_EQ(calls,3u);
    calls=0;CHECK(!ArkOSVolume::DiscardBeforeArm([&](){++calls;return 1;}));CHECK_EQ(calls,8u);
    calls=0;CHECK(!ArkOSVolume::DiscardBeforeArm([&](){++calls;return -1;}));CHECK_EQ(calls,1u);
}
TEST_CASE(ArkOSVolumeKernelRepeatIsIgnoredAndReleaseSurvives) {
    bool up=false,down=false;VolumeRepeat repeat;input_event e{};e.type=EV_KEY;e.code=KEY_VOLUMEUP;e.value=1;
    CHECK(ArkOSVolume::UpdateKey(e,up,down));CHECK_EQ(repeat.Edge(up,down,0),1);
    e.value=2;CHECK(!ArkOSVolume::UpdateKey(e,up,down));CHECK_EQ(repeat.Tick(399),0);CHECK_EQ(repeat.Tick(400),1);
    e.value=0;CHECK(ArkOSVolume::UpdateKey(e,up,down));CHECK_EQ(repeat.Edge(up,down,401),0);CHECK_EQ(repeat.Tick(1000),0);
    e.code=KEY_POWER;e.value=1;CHECK(!ArkOSVolume::UpdateKey(e,up,down));CHECK(!up && !down);
}
TEST_CASE(ArkOSVolumeProfileRejectsSharedPowerKeyboardAndWrongDevice) {
    const auto types=(1ul<<EV_SYN)|(1ul<<EV_KEY)|(1ul<<EV_REP);
    CHECK(ArkOSVolume::VolumeOnlyEvents(types));CHECK(!ArkOSVolume::VolumeOnlyEvents(types|(1ul<<EV_SW)));
    CHECK(!ArkOSVolume::VolumeOnlyEvents(types|(1ul<<EV_ABS)));
    unsigned long bits[ArkOSVolume::Words]{};
    bits[KEY_VOLUMEUP/ArkOSVolume::WordBits]|=1ul<<(KEY_VOLUMEUP%ArkOSVolume::WordBits);
    CHECK(!ArkOSVolume::Eligible("odroidgo3-keys",bits));
    bits[KEY_VOLUMEDOWN/ArkOSVolume::WordBits]|=1ul<<(KEY_VOLUMEDOWN%ArkOSVolume::WordBits);
    CHECK(ArkOSVolume::Eligible("odroidgo3-keys",bits));CHECK(!ArkOSVolume::Eligible("GO-Super Gamepad",bits));
    bits[KEY_POWER/ArkOSVolume::WordBits]|=1ul<<(KEY_POWER%ArkOSVolume::WordBits);
    CHECK(!ArkOSVolume::Eligible("odroidgo3-keys",bits));
}
#endif

TEST_CASE(ArkOSFileActionsConsumeSelectStartChordOnceInEitherOrder) {
    for(bool select_first:{false,true}) {
        InputFixture f;
        const auto first=select_first?SDL_CONTROLLER_BUTTON_BACK:SDL_CONTROLLER_BUTTON_START;
        const auto second=select_first?SDL_CONTROLLER_BUTTON_START:SDL_CONTROLLER_BUTTON_BACK;
        CHECK(f.Edge(first).transport==BringUpAction::None);
        auto request=f.Edge(second);CHECK(request.file==BringUpSerial::FileAction::None);CHECK(request.transport==BringUpAction::None);
        for(unsigned i=0;i<10;++i)CHECK(f.Edge(second).file==BringUpSerial::FileAction::None);
        CHECK(f.Edge(second,false).transport==BringUpAction::None);
        CHECK(f.Edge(second).file==BringUpSerial::FileAction::None); // One still-held chord.
        CHECK(f.Edge(first,false).transport==BringUpAction::None);CHECK(f.Edge(second,false).transport==BringUpAction::None);
        f.Edge(first);request=f.Edge(second);CHECK(request.file==BringUpSerial::FileAction::None);CHECK(request.transport==BringUpAction::Exit);
        f.Edge(first,false);f.Edge(second,false);
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        const auto load=f.Tap(SDL_CONTROLLER_BUTTON_Y);CHECK(load.file==BringUpSerial::FileAction::None);CHECK(!load.restore);
        CHECK(!f.Tap(SDL_CONTROLLER_BUTTON_A).publish);
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false);
        CHECK(f.Tap(SDL_CONTROLLER_BUTTON_A).file==BringUpSerial::FileAction::None);
    }
    InputFixture f;SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
    bindings[SDL_CONTROLLER_BUTTON_BACK].bindType=bindings[SDL_CONTROLLER_BUTTON_START].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;
    bindings[SDL_CONTROLLER_BUTTON_BACK].value.button=8;bindings[SDL_CONTROLLER_BUTTON_START].value.button=9;
    f.input.Select(7,ArkOSInputStream::VerifiedRaw,bindings);
    SDL_Event e{};e.type=SDL_JOYBUTTONDOWN;e.jbutton.which=7;e.jbutton.button=9;
    CHECK(f.input.Handle(e,0,true,f.editor).transport==BringUpAction::None);
    e.jbutton.button=8;CHECK(f.input.Handle(e,1,true,f.editor).file==BringUpSerial::FileAction::None);
    e.type=SDL_JOYBUTTONUP;e.jbutton.button=9;CHECK(f.input.Handle(e,2,true,f.editor).transport==BringUpAction::None);
}

TEST_CASE(ArkOSOfflineExitSurvivesTicksAndUnavailableEditor) {
    for(bool ready:{false,true}) {
        InputFixture f;if(!ready)f.editor.Sync(std::nullopt);
        const auto edge=[&](unsigned button,bool down) {
            SDL_Event e{};e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;
            e.cbutton.which=7;e.cbutton.button=button;
            return f.input.Handle(e,++f.now,false,f.editor);
        };
        edge(SDL_CONTROLLER_BUTTON_BACK,true);edge(SDL_CONTROLLER_BUTTON_START,true);
        f.input.Tick(++f.now,false,f.editor);
        CHECK(edge(SDL_CONTROLLER_BUTTON_START,false).transport==BringUpAction::None);
        edge(SDL_CONTROLLER_BUTTON_BACK,false);edge(SDL_CONTROLLER_BUTTON_START,true);
        CHECK(edge(SDL_CONTROLLER_BUTTON_BACK,true).transport==BringUpAction::Exit);
        edge(SDL_CONTROLLER_BUTTON_START,false);edge(SDL_CONTROLLER_BUTTON_BACK,false);
        edge(SDL_CONTROLLER_BUTTON_START,true);f.input.Tick(++f.now,false,f.editor);
        CHECK(edge(SDL_CONTROLLER_BUTTON_START,false).transport==BringUpAction::None);
    }
}
TEST_CASE(ArkOSLoadThenTestChordAndStandaloneStartRemainAvailable) {
    for(bool select_first:{false,true}) {
        InputFixture f;f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        CHECK(f.Tap(SDL_CONTROLLER_BUTTON_Y).file==BringUpSerial::FileAction::None);
        f.editor.ResetContext(true);f.input.Tick(++f.now,true,f.editor);
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false);f.editor.Sync(PatternView());
        const auto first=select_first?SDL_CONTROLLER_BUTTON_BACK:SDL_CONTROLLER_BUTTON_START;
        const auto second=select_first?SDL_CONTROLLER_BUTTON_START:SDL_CONTROLLER_BUTTON_BACK;
        f.Edge(first);CHECK(f.Edge(second).file==BringUpSerial::FileAction::None);
        f.Edge(first,false);f.input.Tick(++f.now,true,f.editor);f.Edge(second,false);
        CHECK(f.Tap(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::PatternToggle);
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        CHECK(f.Tap(SDL_CONTROLLER_BUTTON_Y).file==BringUpSerial::FileAction::None);
        f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false);
        CHECK(f.Tap(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::PatternToggle);
    }
}

TEST_CASE(WarningBarrierCancelsStartAcrossUnlockAndPreservesExit) {
    ArkOSEditorInput input;LocalPatternEditor editor;editor.Sync(PatternView());input.Select(42);
    auto edge=[&](unsigned b,bool down) {SDL_Event e{};e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;e.cbutton.which=42;e.cbutton.button=b;return input.Handle(e,100,true,editor);};
    input.SetActionBarrier(true);edge(SDL_CONTROLLER_BUTTON_START,true);
    input.SetActionBarrier(false);
    CHECK(edge(SDL_CONTROLLER_BUTTON_START,false).transport==BringUpAction::None);
    input.SetActionBarrier(true);edge(SDL_CONTROLLER_BUTTON_BACK,true);edge(SDL_CONTROLLER_BUTTON_START,true);
    edge(SDL_CONTROLLER_BUTTON_BACK,false);edge(SDL_CONTROLLER_BUTTON_START,false);
    edge(SDL_CONTROLLER_BUTTON_START,true);CHECK(edge(SDL_CONTROLLER_BUTTON_BACK,true).transport==BringUpAction::Exit);
    edge(SDL_CONTROLLER_BUTTON_BACK,false);edge(SDL_CONTROLLER_BUTTON_START,false);
    CHECK(edge(SDL_CONTROLLER_BUTTON_A,true).file==BringUpSerial::FileAction::None);
}

TEST_CASE(SynchronizationBarrierAllowsConnectedStopAndCancelsHeldStartOnUnlock) {
    ArkOSEditorInput input;LocalPatternEditor editor;editor.Sync(PatternView());input.Select(42);
    auto edge=[&](unsigned b,bool down) {SDL_Event e{};e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;e.cbutton.which=42;e.cbutton.button=b;return input.Handle(e,100,true,editor);};
    input.SetActionBarrier(true,true);CHECK(edge(SDL_CONTROLLER_BUTTON_B,true).transport==BringUpAction::ResetStop);
    edge(SDL_CONTROLLER_BUTTON_B,false);edge(SDL_CONTROLLER_BUTTON_START,true);
    input.SetActionBarrier(false,true);CHECK(edge(SDL_CONTROLLER_BUTTON_START,false).transport==BringUpAction::None);
    input.SetActionBarrier(true,false);CHECK(edge(SDL_CONTROLLER_BUTTON_B,true).transport==BringUpAction::None);
    edge(SDL_CONTROLLER_BUTTON_B,false);input.SetActionBarrier(true,true,true);
    edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,true);CHECK(!edge(SDL_CONTROLLER_BUTTON_X,true).restore);
    CHECK(!edge(SDL_CONTROLLER_BUTTON_A,true).publish);
}

TEST_CASE(ArkOSSelectScreenChordsConsumeDirectionsAndRespectBarriers) {
    InputFixture f;f.editor.RestoreCursor({12,1,EditField::Instrument,false});const auto cursor=f.editor.Cursor();
    f.Edge(SDL_CONTROLLER_BUTTON_BACK);
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT).transport==BringUpAction::ScreenLeft);
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT).transport==BringUpAction::None);
    f.input.Tick(2000,true,f.editor);CHECK_EQ(f.editor.Cursor().row,cursor.row);CHECK_EQ(f.editor.Cursor().channel,cursor.channel);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT,false);
    f.input.SetActionBarrier(true,true,false,false,true); // Screen pending/view: permit screen actions, no editor actions.
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT).transport==BringUpAction::ScreenRight);
    f.input.SetActionBarrier(true,true); // Disconnect/SD/recovery warning: no screen navigation.
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_DPAD_LEFT).transport==BringUpAction::None);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_B).transport==BringUpAction::ResetStop);
    f.input.SetActionBarrier(false);
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_START).file==BringUpSerial::FileAction::None); // Select+Start unchanged.
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_START,false).transport==BringUpAction::None);
    f.Edge(SDL_CONTROLLER_BUTTON_BACK,false);
    CHECK_EQ(f.editor.Cursor().row,cursor.row);CHECK_EQ(f.editor.Cursor().channel,cursor.channel);CHECK(f.editor.Cursor().field==cursor.field);
    for(auto shoulder:{SDL_CONTROLLER_BUTTON_LEFTSHOULDER,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER}) {
        InputFixture other;other.Edge(SDL_CONTROLLER_BUTTON_BACK);other.Edge(shoulder);
        CHECK(other.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT).transport==BringUpAction::None);
        if(shoulder==SDL_CONTROLLER_BUTTON_LEFTSHOULDER)CHECK_EQ(other.editor.Cursor().channel,1u);
        else CHECK_EQ(other.input.TakeTempoStep(),5);
        other.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false);
    }
}
TEST_CASE(ArkOSSelectRawHatScreenChordReturnsActionAndConsumesHold) {
    InputFixture f;SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
    bindings[SDL_CONTROLLER_BUTTON_BACK].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;
    bindings[SDL_CONTROLLER_BUTTON_BACK].value.button=2;
    for(auto direction:{SDL_CONTROLLER_BUTTON_DPAD_LEFT,SDL_CONTROLLER_BUTTON_DPAD_RIGHT}) {
        bindings[direction].bindType=SDL_CONTROLLER_BINDTYPE_HAT;bindings[direction].value.hat.hat=0;
        bindings[direction].value.hat.hat_mask=direction==SDL_CONTROLLER_BUTTON_DPAD_LEFT?SDL_HAT_LEFT:SDL_HAT_RIGHT;
    }
    f.input.Select(7,ArkOSInputStream::VerifiedRaw,bindings);
    SDL_Event e{};e.type=SDL_JOYBUTTONDOWN;e.jbutton.which=7;e.jbutton.button=2;f.input.Handle(e,0,true,f.editor);
    e={};e.type=SDL_JOYHATMOTION;e.jhat.which=7;e.jhat.hat=0;e.jhat.value=SDL_HAT_LEFT;
    CHECK(f.input.Handle(e,1,true,f.editor).transport==BringUpAction::ScreenLeft);
    CHECK(f.input.Handle(e,2,true,f.editor).transport==BringUpAction::None);
    e.jhat.value=SDL_HAT_RIGHT;CHECK(f.input.Handle(e,3,true,f.editor).transport==BringUpAction::ScreenRight);
    CHECK_EQ(f.editor.Cursor().channel,0u);CHECK(f.editor.Cursor().field==EditField::Note);
}

TEST_CASE(ArkOSPatternBrowserConsumesActionsWithoutEditingAndKeepsSelectNavigation) {
    InputFixture f;const auto original=*f.editor.Draft();const auto cursor=f.editor.Cursor();
    f.input.SetActionBarrier(true,true,false,false,true,true);
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN).transport==BringUpAction::BrowserDown);
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN).transport==BringUpAction::None);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_DPAD_LEFT).transport==BringUpAction::None);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT).transport==BringUpAction::BrowserFocus);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_A).transport==BringUpAction::BrowserConfirm);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_B).transport==BringUpAction::BrowserBack);
    f.Edge(SDL_CONTROLLER_BUTTON_BACK);CHECK(f.Tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT).transport==BringUpAction::ScreenRight);
    CHECK(SamePattern(original,*f.editor.Draft()));CHECK_EQ(f.editor.Cursor().row,cursor.row);
    f.input.SetActionBarrier(true,true);f.Edge(SDL_CONTROLLER_BUTTON_BACK,false);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_A).transport==BringUpAction::None);
}

TEST_CASE(ArkOSInstrumentChordConsumesUpAndKeepsShoulderPrecedence) {
    for(auto direction:{SDL_CONTROLLER_BUTTON_DPAD_UP,SDL_CONTROLLER_BUTTON_DPAD_DOWN}) {
        InputFixture f;const auto cursor=f.editor.Cursor();f.Edge(SDL_CONTROLLER_BUTTON_BACK);
        CHECK(f.Edge(direction).transport==(direction==SDL_CONTROLLER_BUTTON_DPAD_UP?BringUpAction::ScreenUp:BringUpAction::ScreenDown));
        CHECK(f.Edge(direction).transport==BringUpAction::None);f.input.Tick(3000,true,f.editor);
        CHECK_EQ(f.editor.Cursor().row,cursor.row);f.Edge(SDL_CONTROLLER_BUTTON_BACK,false);f.input.Tick(6000,true,f.editor);
        CHECK_EQ(f.editor.Cursor().row,cursor.row);
        for(auto shoulder:{SDL_CONTROLLER_BUTTON_LEFTSHOULDER,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER}) {
            InputFixture other;other.Edge(SDL_CONTROLLER_BUTTON_BACK);other.Edge(shoulder);
            CHECK(other.Edge(direction).transport==BringUpAction::None);
        }
    }
}

TEST_CASE(InstrumentCancelUsesOnlyUnmodifiedBAndPreservesStopCombinations) {
    for(bool connected:{false,true})for(int modifier:{-1,int(SDL_CONTROLLER_BUTTON_BACK),int(SDL_CONTROLLER_BUTTON_START),int(SDL_CONTROLLER_BUTTON_LEFTSHOULDER),int(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)}) {
        InputFixture f;f.input.SetActionBarrier(true,true,false,false,false,false,true);
        LocalPatternEditor sink;
        const auto edge=[&](unsigned button,bool down=true) {
            SDL_Event e{};e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;e.cbutton.which=7;e.cbutton.button=button;
            return f.input.Handle(e,0,connected,sink).transport;
        };
        if(modifier>=0)edge(modifier);
        CHECK(edge(SDL_CONTROLLER_BUTTON_B)==(modifier<0?BringUpAction::InstrumentCancel:BringUpAction::ResetStop));
        CHECK(edge(SDL_CONTROLLER_BUTTON_B)==BringUpAction::None);edge(SDL_CONTROLLER_BUTTON_B,false);
        CHECK(edge(SDL_CONTROLLER_BUTTON_B)==(modifier<0?BringUpAction::InstrumentCancel:BringUpAction::ResetStop));
    }
}

TEST_CASE(HandheldPatternTrailingSlotStoresSixAndCannotAdvanceToSeven) {
    InputFixture f;f.editor.SetInstrumentCollection(true,true,5);f.editor.RestoreCursor({0,0,EditField::Instrument,false});
    CHECK(f.editor.Apply(EditorAction::SetValue,4));const auto before=*f.editor.Draft();f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_UP);CHECK_EQ(f.editor.Draft()->cells[0][0].instrument,5u);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_UP);CHECK_EQ(f.editor.Draft()->cells[0][0].instrument,5u);
    CHECK(f.Tap(SDL_CONTROLLER_BUTTON_B).transport==BringUpAction::ResetStop);CHECK_EQ(f.editor.Draft()->cells[0][0].instrument,5u);
}

TEST_CASE(HandheldInstrumentDirectTypeShortcutIsRetired) {
    for(int modifier:{-1,int(SDL_CONTROLLER_BUTTON_BACK),int(SDL_CONTROLLER_BUTTON_START),int(SDL_CONTROLLER_BUTTON_LEFTSHOULDER),int(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)}) {
        InputFixture f;f.input.SetActionBarrier(true,true,false,false,false,false,true);
        if(modifier>=0)f.Edge(modifier);
        CHECK(f.Edge(SDL_CONTROLLER_BUTTON_X).transport==BringUpAction::None);
        CHECK(f.Edge(SDL_CONTROLLER_BUTTON_X).transport==BringUpAction::None);
    }
}

TEST_CASE(ArkOSInstrumentFocusedFieldsUseNormalAndVerifiedRawControlsWithoutPatternEdits) {
    for(auto direction:{ValueStepDirection::Normal,ValueStepDirection::Reversed})for(bool raw:{false,true}) {
        InputFixture f(direction);SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
        for(unsigned b=0;b<SDL_CONTROLLER_BUTTON_MAX;++b){bindings[b].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;bindings[b].value.button=b;}
        f.input.Select(7,raw?ArkOSInputStream::VerifiedRaw:ArkOSInputStream::Controller,bindings);
        f.input.SetActionBarrier(true,true,false,false,true,true,true);f.input.SetInstrumentFields(true);
        const auto before=*f.editor.Draft();
        const auto edge=[&](unsigned button,bool down) {
            SDL_Event e{};
            if(raw){e.type=down?SDL_JOYBUTTONDOWN:SDL_JOYBUTTONUP;e.jbutton.which=7;e.jbutton.button=button;}
            else{e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;e.cbutton.which=7;e.cbutton.button=button;}
            return f.input.Handle(e,f.now,true,f.editor).transport;
        };
        const auto tap=[&](unsigned b){const auto action=edge(b,true);CHECK(edge(b,true)==BringUpAction::None);edge(b,false);return action;};
        CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN)==BringUpAction::InstrumentNextField);
        CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_UP)==BringUpAction::InstrumentPreviousField);
        CHECK(tap(SDL_CONTROLLER_BUTTON_A)==BringUpAction::InstrumentActivate);
        CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_LEFT)==BringUpAction::InstrumentDecrease);
        CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)==BringUpAction::InstrumentIncrease);
        for(auto b:{SDL_CONTROLLER_BUTTON_X,SDL_CONTROLLER_BUTTON_Y})CHECK(tap(b)==BringUpAction::None);
        edge(SDL_CONTROLLER_BUTTON_BACK,true);
        CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_UP)==BringUpAction::None);CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_LEFT)==BringUpAction::None);CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)==BringUpAction::None);
        edge(SDL_CONTROLLER_BUTTON_BACK,false);
        edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,true);
        CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_UP)==BringUpAction::None);
        CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN)==BringUpAction::None);
        edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER,false);
        edge(SDL_CONTROLLER_BUTTON_BACK,true);CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN)==BringUpAction::ScreenDown);edge(SDL_CONTROLLER_BUTTON_BACK,false);
        CHECK(tap(SDL_CONTROLLER_BUTTON_B)==BringUpAction::InstrumentCancel);CHECK(SamePattern(before,*f.editor.Draft()));
    }
}

TEST_CASE(HandheldWavBrowserAOpensParentAndNestedFileBCancelsWithoutPatternEdits) {
    for(bool raw:{false,true}) {
        InputFixture f;SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
        for(unsigned b=0;b<SDL_CONTROLLER_BUTTON_MAX;++b){bindings[b].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;bindings[b].value.button=b;}
        f.input.Select(7,raw?ArkOSInputStream::VerifiedRaw:ArkOSInputStream::Controller,bindings);f.input.SetActionBarrier(true,true,false,false,true,true);
        const auto before=*f.editor.Draft();WavBrowser browser;WavBrowsePage page;std::strcpy(page.directory,"/Nested");page.count=1;page.scanned=1;page.done=true;std::strcpy(page.entries[0].name,"tone.wav");page.entries[0].facts={WavBufferStatus::Success,44100,1,1,16,true};browser.Begin("/Nested");CHECK(browser.Accept(page));
        const auto tap=[&](unsigned b){
            SDL_Event e{};e.type=raw?SDL_JOYBUTTONDOWN:SDL_CONTROLLERBUTTONDOWN;
            if(raw){e.jbutton.which=7;e.jbutton.button=b;}else{e.cbutton.which=7;e.cbutton.button=b;}
            const auto action=f.input.Handle(e,0,true,f.editor).transport;CHECK(f.input.Handle(e,0,true,f.editor).transport==BringUpAction::None);
            e.type=raw?SDL_JOYBUTTONUP:SDL_CONTROLLERBUTTONUP;f.input.Handle(e,0,true,f.editor);return action;
        };
        std::string path;CHECK(tap(SDL_CONTROLLER_BUTTON_A)==BringUpAction::BrowserConfirm);CHECK_EQ(browser.Select(path),1u);CHECK_EQ(path,std::string("/"));
        CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN)==BringUpAction::BrowserDown);browser.Move(1);CHECK(tap(SDL_CONTROLLER_BUTTON_A)==BringUpAction::BrowserConfirm);CHECK_EQ(browser.Select(path),2u);CHECK_EQ(path,std::string("Nested/tone.wav"));
        CHECK(tap(SDL_CONTROLLER_BUTTON_B)==BringUpAction::BrowserBack);CHECK(SamePattern(before,*f.editor.Draft()));
        SDL_Event modifier{};modifier.type=raw?SDL_JOYBUTTONDOWN:SDL_CONTROLLERBUTTONDOWN;
        if(raw){modifier.jbutton.which=7;modifier.jbutton.button=SDL_CONTROLLER_BUTTON_BACK;}else{modifier.cbutton.which=7;modifier.cbutton.button=SDL_CONTROLLER_BUTTON_BACK;}
        f.input.Handle(modifier,0,true,f.editor);CHECK(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN)==BringUpAction::ScreenDown);
        modifier.type=raw?SDL_JOYBUTTONUP:SDL_CONTROLLERBUTTONUP;f.input.Handle(modifier,0,true,f.editor);
    }
}

TEST_CASE(ArkOSManualBrowserAuditionUsesXEdgesWithoutEditingPattern) {
    for(bool raw:{false,true}) {
        InputFixture f;SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
        for(unsigned b=0;b<SDL_CONTROLLER_BUTTON_MAX;++b){bindings[b].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;bindings[b].value.button=b;}
        f.input.Select(7,raw?ArkOSInputStream::VerifiedRaw:ArkOSInputStream::Controller,bindings);
        f.input.SetActionBarrier(true,true,false,false,true,true,false);f.input.SetWavAudition(true);
        const auto before=*f.editor.Draft();
        const auto edge=[&](unsigned b,bool down){SDL_Event e{};
            if(raw){e.type=down?SDL_JOYBUTTONDOWN:SDL_JOYBUTTONUP;e.jbutton.which=7;e.jbutton.button=b;}
            else{e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;e.cbutton.which=7;e.cbutton.button=b;}
            return f.input.Handle(e,0,true,f.editor).transport;};
        CHECK(edge(SDL_CONTROLLER_BUTTON_X,true)==BringUpAction::BrowserAudition);
        CHECK(edge(SDL_CONTROLLER_BUTTON_X,true)==BringUpAction::None);
        f.input.Tick(10000,true,f.editor);CHECK(SamePattern(before,*f.editor.Draft()));
        edge(SDL_CONTROLLER_BUTTON_X,false);CHECK(edge(SDL_CONTROLLER_BUTTON_X,true)==BringUpAction::BrowserAudition);
        edge(SDL_CONTROLLER_BUTTON_X,false);f.input.SetWavAudition(false);
        CHECK(edge(SDL_CONTROLLER_BUTTON_X,true)==BringUpAction::None);
        edge(SDL_CONTROLLER_BUTTON_X,false);CHECK(edge(SDL_CONTROLLER_BUTTON_A,true)==BringUpAction::BrowserConfirm);
    }
}

TEST_CASE(HandheldExitRequiresTwoActivationEdgesAndFullRelease) {
    for(bool select_first:{false,true})for(bool release_select_first:{false,true}) {
        InputFixture f;const auto before=*f.editor.Draft();const auto cursor=f.editor.Cursor();
        const auto first=select_first?SDL_CONTROLLER_BUTTON_BACK:SDL_CONTROLLER_BUTTON_START;
        const auto second=select_first?SDL_CONTROLLER_BUTTON_START:SDL_CONTROLLER_BUTTON_BACK;
        const auto release=release_select_first?first:second;
        const auto remaining=release==first?second:first;
        f.now=100;CHECK(f.Edge(first).transport==BringUpAction::None);
        f.now=200;CHECK(f.Edge(second).transport==BringUpAction::None);
        f.now=300;
        for(unsigned i=0;i<10;++i)CHECK(f.Edge(second).transport==BringUpAction::None);
        CHECK(f.Edge(release,false).transport==BringUpAction::None);
        CHECK(f.Edge(release).transport==BringUpAction::None); // Not a full release.
        CHECK(f.Edge(release,false).transport==BringUpAction::None);
        CHECK(f.Edge(remaining,false).transport==BringUpAction::None);
        f.now=599;CHECK(f.Edge(second).transport==BringUpAction::None);
        f.now=600;CHECK(f.Edge(first).transport==BringUpAction::Exit); // Inclusive 400 ms.
        CHECK(f.Edge(second,false).transport==BringUpAction::None);
        CHECK(f.Edge(first,false).transport==BringUpAction::None);
        CHECK(f.editor.Cursor().row==cursor.row && f.editor.Cursor().field==cursor.field);
        CHECK(SamePattern(before,*f.editor.Draft()));
        CHECK(f.Tap(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::PatternToggle);
    }
}
TEST_CASE(HandheldExitLongHoldTimeoutAndMonotonicWrap) {
    InputFixture f;
    f.Edge(SDL_CONTROLLER_BUTTON_START);CHECK(f.Edge(SDL_CONTROLLER_BUTTON_BACK).transport==BringUpAction::None);
    f.input.Tick(10000,true,f.editor);f.now=10000;
    for(unsigned i=0;i<10;++i)CHECK(f.Edge(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::None);
    f.Edge(SDL_CONTROLLER_BUTTON_START,false);f.Edge(SDL_CONTROLLER_BUTTON_BACK,false);
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_BACK).transport==BringUpAction::None);
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::None); // Late is new first.
    f.Edge(SDL_CONTROLLER_BUTTON_BACK,false);f.Edge(SDL_CONTROLLER_BUTTON_START,false);
    f.now=10400;f.Edge(SDL_CONTROLLER_BUTTON_START);
    CHECK(f.Edge(SDL_CONTROLLER_BUTTON_BACK).transport==BringUpAction::Exit);
    InputFixture wrap;wrap.now=UINT32_MAX-100;
    wrap.Edge(SDL_CONTROLLER_BUTTON_BACK);wrap.Edge(SDL_CONTROLLER_BUTTON_START);
    wrap.Edge(SDL_CONTROLLER_BUTTON_START,false);wrap.Edge(SDL_CONTROLLER_BUTTON_BACK,false);
    wrap.now=299;wrap.Edge(SDL_CONTROLLER_BUTTON_START);
    CHECK(wrap.Edge(SDL_CONTROLLER_BUTTON_BACK).transport==BringUpAction::Exit);
    InputFixture boundary;boundary.Edge(SDL_CONTROLLER_BUTTON_BACK);boundary.Edge(SDL_CONTROLLER_BUTTON_START);
    boundary.Edge(SDL_CONTROLLER_BUTTON_BACK,false);boundary.Edge(SDL_CONTROLLER_BUTTON_START,false);
    boundary.now=401;boundary.Edge(SDL_CONTROLLER_BUTTON_BACK);
    CHECK(boundary.Edge(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::None);
}
TEST_CASE(HandheldExitResetCancelsFirstActivationAndIncompleteHeldChord) {
    for(unsigned reset:{0u,1u,2u})for(bool held:{false,true}) {
        InputFixture f;f.Edge(SDL_CONTROLLER_BUTTON_START);f.Edge(SDL_CONTROLLER_BUTTON_BACK);
        if(!held){f.Edge(SDL_CONTROLLER_BUTTON_BACK,false);f.Edge(SDL_CONTROLLER_BUTTON_START,false);}
        SDL_Event e{};
        if(reset==0) {
            e.type=SDL_WINDOWEVENT;e.window.event=SDL_WINDOWEVENT_FOCUS_LOST;f.input.Handle(e,10,true,f.editor);
            e.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;f.input.Handle(e,11,true,f.editor);
        } else if(reset==1) {
            e.type=SDL_CONTROLLERDEVICEREMOVED;e.cdevice.which=7;f.input.Handle(e,10,true,f.editor);f.input.Select(7);
        } else f.input.Select(7);
        if(held){f.Edge(SDL_CONTROLLER_BUTTON_BACK,false);f.Edge(SDL_CONTROLLER_BUTTON_START,false);}
        f.now=100;f.Edge(SDL_CONTROLLER_BUTTON_BACK);
        CHECK(f.Edge(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::None);
        f.Edge(SDL_CONTROLLER_BUTTON_START,false);f.Edge(SDL_CONTROLLER_BUTTON_BACK,false);
        f.now=200;f.Edge(SDL_CONTROLLER_BUTTON_START);
        CHECK(f.Edge(SDL_CONTROLLER_BUTTON_BACK).transport==BringUpAction::Exit);
    }
}
TEST_CASE(HandheldObsoleteExitConsumesBothPressAndReleaseOrders) {
    for(bool start_first:{false,true})for(bool shoulder_release_first:{false,true}) {
        InputFixture f;
        auto first=start_first?SDL_CONTROLLER_BUTTON_START:SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        auto second=start_first?SDL_CONTROLLER_BUTTON_LEFTSHOULDER:SDL_CONTROLLER_BUTTON_START;
        CHECK(f.Edge(first).transport==BringUpAction::None);CHECK(f.Edge(second).transport==BringUpAction::None);
        first=shoulder_release_first?SDL_CONTROLLER_BUTTON_LEFTSHOULDER:SDL_CONTROLLER_BUTTON_START;
        second=shoulder_release_first?SDL_CONTROLLER_BUTTON_START:SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        CHECK(f.Edge(first,false).transport==BringUpAction::None);CHECK(f.Edge(second,false).transport==BringUpAction::None);
        CHECK(f.Tap(SDL_CONTROLLER_BUTTON_START).transport==BringUpAction::PatternToggle);
    }
}
TEST_CASE(HandheldExitPrecedesInstrumentAndAllActionBarriers) {
    for(bool instrument:{false,true})for(bool blocked:{false,true})for(bool ready:{false,true}) {
        InputFixture f;if(!ready)f.editor.Sync(std::nullopt);
        f.input.SetInstrumentFields(instrument);f.input.SetInstrumentTransport(instrument);
        f.input.SetActionBarrier(blocked);
        CHECK(f.ExitPair().transport==BringUpAction::Exit);
    }
}

TEST_CASE(SharedHostExitRoutingConsumesChordsBeforeEditorAndBlockedActions) {
    for(bool raw:{false,true})for(bool blocked:{false,true})for(bool select_first:{false,true}) {
        BringUpSerial serial(nullptr,std::make_unique<Transport>());BringUpControls controls(serial,nullptr);
        InputFixture f;f.input.UseSharedExitRoute();f.input.SetActionBarrier(blocked);
        FileBrowserInput browser;SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
        for(unsigned b=0;b<SDL_CONTROLLER_BUTTON_MAX;++b){bindings[b].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;bindings[b].value.button=b+4;}
        browser.Select(7,raw,bindings);if(raw)f.input.Select(7,ArkOSInputStream::VerifiedRaw,bindings);
        unsigned transport=0,navigation=0;
        auto send=[&](SDL_Event e,unsigned now) {
            if(browser.Handle(e,controls,now,[](int,int,int&,int&){return false;})){if(browser.ExitGestureConsumed())f.input.ConsumeExitChord(browser.HeldButtons());return;}
            const auto result=f.input.Handle(e,now,true,f.editor);
            if(result.transport==BringUpAction::PatternToggle)++transport;
            if(result.transport==BringUpAction::ScreenLeft)++navigation;
            CHECK(result.transport!=BringUpAction::Exit); // Browser is the sole production detector.
        };
        auto edge=[&](unsigned b,bool down,unsigned now){SDL_Event e{};
            if(raw){e.type=down?SDL_JOYBUTTONDOWN:SDL_JOYBUTTONUP;e.jbutton.which=7;e.jbutton.button=b+4;}
            else {e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;e.cbutton.which=7;e.cbutton.button=b;}
            send(e,now);
        };
        // The global observer must preserve a standalone Start, including duplicate downs.
        edge(SDL_CONTROLLER_BUTTON_START,true,10);edge(SDL_CONTROLLER_BUTTON_START,true,11);
        edge(SDL_CONTROLLER_BUTTON_START,false,12);
        CHECK_EQ(transport,blocked?0u:1u);transport=0;
        if(!blocked) {
            edge(SDL_CONTROLLER_BUTTON_BACK,true,20);edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT,true,21);
            edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT,false,22);edge(SDL_CONTROLLER_BUTTON_BACK,false,23);
            CHECK_EQ(navigation,1u);navigation=0;
        }
        const auto first=select_first?SDL_CONTROLLER_BUTTON_BACK:SDL_CONTROLLER_BUTTON_START;
        const auto second=select_first?SDL_CONTROLLER_BUTTON_START:SDL_CONTROLLER_BUTTON_BACK;
        auto chord=[&](unsigned now){edge(first,true,now);edge(second,true,now);edge(first,false,now+1);edge(second,false,now+2);};
        if(!blocked)edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,true,90);
        chord(100);CHECK(!controls.Exiting() && !controls.Quit());
        if(!blocked) {
            const auto row=f.editor.Cursor().row;edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,true,103);
            f.input.Tick(10000,true,f.editor);CHECK_EQ(f.editor.Cursor().row,row);
            edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false,104);edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,true,105);
            CHECK_EQ(f.editor.Cursor().row,row+1);edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false,106);
        }
        // Focus loss must cancel the first activation in the shared route as well.
        SDL_Event focus{};focus.type=SDL_WINDOWEVENT;focus.window.event=SDL_WINDOWEVENT_FOCUS_LOST;send(focus,110);
        focus.window.event=SDL_WINDOWEVENT_FOCUS_GAINED;send(focus,111);chord(120);
        CHECK(!controls.Exiting() && !controls.Quit());
        // Device removal/reselection must cancel it again.
        SDL_Event removal{};removal.type=raw?SDL_JOYDEVICEREMOVED:SDL_CONTROLLERDEVICEREMOVED;
        if(raw)removal.jdevice.which=7;else removal.cdevice.which=7;send(removal,130);
        browser.Select(7,raw,bindings);f.input.Select(7,raw?ArkOSInputStream::VerifiedRaw:ArkOSInputStream::Controller,bindings);
        chord(140);CHECK(!controls.Exiting() && !controls.Quit());
        chord(540);CHECK(controls.Exiting() || controls.Quit());
        CHECK_EQ(transport,0u);CHECK_EQ(navigation,0u);
    }
}

TEST_CASE(SelectStartDoubleActivationRemainsOrderIndependentWithShoulderHeld) {
    InputFixture f;f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
    CHECK(f.ExitPair().transport==BringUpAction::Exit);
}

namespace {
// Same shared-browser-first routing as the ArkOS event loop, including raw hats.
struct SharedChordPhysicalFixture {
    BringUpSerial serial{nullptr,std::make_unique<Transport>()};
    BringUpControls controls{serial,nullptr};
    InputFixture f;
    FileBrowserInput browser;
    unsigned mode=0,now=0,hat=SDL_HAT_CENTERED;
    int tempo_steps=0;
    SharedChordPhysicalFixture(unsigned stream):mode(stream) {
        SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
        for(unsigned b=0;b<SDL_CONTROLLER_BUTTON_MAX;++b){bindings[b].bindType=SDL_CONTROLLER_BINDTYPE_BUTTON;bindings[b].value.button=b+4;}
        if(mode==2)for(unsigned b=SDL_CONTROLLER_BUTTON_DPAD_UP;b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;++b) {
            bindings[b].bindType=SDL_CONTROLLER_BINDTYPE_HAT;bindings[b].value.hat.hat=0;
            bindings[b].value.hat.hat_mask=b==SDL_CONTROLLER_BUTTON_DPAD_UP?SDL_HAT_UP:b==SDL_CONTROLLER_BUTTON_DPAD_DOWN?SDL_HAT_DOWN:b==SDL_CONTROLLER_BUTTON_DPAD_LEFT?SDL_HAT_LEFT:SDL_HAT_RIGHT;
        }
        browser.Select(7,mode!=0,bindings);f.input.Select(7,mode?ArkOSInputStream::VerifiedRaw:ArkOSInputStream::Controller,bindings);
        f.input.UseSharedExitRoute();
    }
    void Send(const SDL_Event& event) {
        if(browser.Handle(event,controls,++now,[](int,int,int&,int&){return false;})) {
            if(browser.ExitGestureConsumed())f.input.ConsumeExitChord(browser.HeldButtons());
        } else CHECK(f.input.Handle(event,now,true,f.editor).transport==BringUpAction::None);
        const int step=f.input.TakeTempoStep();tempo_steps+=step<0?-step:step;
    }
    void Edge(unsigned b,bool down=true) {
        SDL_Event event{};
        if(mode==2 && b>=SDL_CONTROLLER_BUTTON_DPAD_UP && b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
            const unsigned mask=b==SDL_CONTROLLER_BUTTON_DPAD_UP?SDL_HAT_UP:b==SDL_CONTROLLER_BUTTON_DPAD_DOWN?SDL_HAT_DOWN:b==SDL_CONTROLLER_BUTTON_DPAD_LEFT?SDL_HAT_LEFT:SDL_HAT_RIGHT;
            if(down)hat|=mask;else hat&=~mask;
            event.type=SDL_JOYHATMOTION;event.jhat.which=7;event.jhat.hat=0;event.jhat.value=hat;
        } else if(mode) {event.type=down?SDL_JOYBUTTONDOWN:SDL_JOYBUTTONUP;event.jbutton.which=7;event.jbutton.button=b+4;}
        else {event.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;event.cbutton.which=7;event.cbutton.button=b;}
        Send(event);
    }
    void BeginChord(){Edge(SDL_CONTROLLER_BUTTON_BACK);Edge(SDL_CONTROLLER_BUTTON_START);}
    void EndChord(){Edge(SDL_CONTROLLER_BUTTON_START,false);Edge(SDL_CONTROLLER_BUTTON_BACK,false);}
    void Tick() {
        now+=500;f.input.Tick(now,true,f.editor);
        const int step=f.input.TakeTempoStep();tempo_steps+=step<0?-step:step;
    }
};
}
TEST_CASE(SharedExitConsumedR1ReleaseDoesNotBecomeLaterTempoOrBeatInput) {
    for(unsigned mode:{0u,1u,2u}) {
        SharedChordPhysicalFixture x(mode);x.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
        x.BeginChord();x.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,false);x.EndChord();
        x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);CHECK(x.f.editor.Cursor().field==EditField::Instrument);
        x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false);x.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        CHECK(x.f.editor.Cursor().field==EditField::Note);x.Edge(SDL_CONTROLLER_BUTTON_DPAD_LEFT,false);
        x.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);CHECK_EQ(x.f.editor.Cursor().row,1u);
        x.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false);x.Tick();CHECK_EQ(x.tempo_steps,0);
        CHECK(!x.controls.Exiting() && !x.controls.Quit());
    }
}
TEST_CASE(SharedExitConsumedDpadReleaseAllowsImmediateFreshPress) {
    for(unsigned mode:{0u,1u,2u}) {
        SharedChordPhysicalFixture x(mode);x.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);CHECK_EQ(x.f.editor.Cursor().row,1u);
        x.BeginChord();x.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false);x.EndChord();
        x.Tick();CHECK_EQ(x.f.editor.Cursor().row,1u);
        x.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN);CHECK_EQ(x.f.editor.Cursor().row,2u);
        x.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false);CHECK_EQ(x.tempo_steps,0);
    }
}
TEST_CASE(SharedExitStillHeldDirectionsAndShouldersRequirePhysicalRelease) {
    for(unsigned mode:{0u,1u,2u})for(bool press_during_chord:{false,true}) {
        SharedChordPhysicalFixture x(mode);
        if(!press_during_chord){x.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);}
        x.BeginChord();
        if(press_during_chord){x.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);}
        x.EndChord();const auto cursor=x.f.editor.Cursor();const int previous_steps=x.tempo_steps;
        x.Tick();x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);x.Tick();
        CHECK_EQ(x.tempo_steps,previous_steps);CHECK_EQ(x.f.editor.Cursor().channel,cursor.channel);CHECK(x.f.editor.Cursor().field==cursor.field);
        x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false);x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        CHECK_EQ(x.tempo_steps,previous_steps);CHECK(x.f.editor.Cursor().field==EditField::Instrument); // Held R1 is inert.
        x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,false);x.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,false);
        x.Edge(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);x.Edge(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
        CHECK(x.tempo_steps>previous_steps); // Both have now had their physical release.
    }
}

TEST_CASE(ArkOSPlaybackPageChangeBlocksHeldValueUntilPhysicalRelease) {
    auto view=PatternView();view->position.rows=64;view->position.version=2;
    view->device_pattern->pattern.active_rows=64;
    view->device_pattern->pattern.cells[15][0]={60,0};view->device_pattern->pattern.cells[47][0]={69,0};
    InputFixture f;f.editor.ResetContext();f.editor.Sync(view);f.editor.RestoreCursor({15,0,EditField::Note});
    f.Edge(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
    CHECK_EQ(f.editor.Draft()->cells[15][0].note,61);
    view->fresh=true;view->position.running=true;view->position.valid=true;
    view->position.row=32;view->position.tick=32*96;f.editor.Sync(view);
    CHECK_EQ(f.editor.Cursor().row,47u);f.input.Tick(400,true,f.editor);
    CHECK_EQ(f.editor.Draft()->cells[47][0].note,69);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);f.input.Tick(800,true,f.editor);
    CHECK_EQ(f.editor.Draft()->cells[47][0].note,69);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false);f.now=801;f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP);
    CHECK_EQ(f.editor.Draft()->cells[47][0].note,70);
}

TEST_CASE(ArkOSPATTriggerDirectionsMatchKeyboardNavigation) {
    CHECK_EQ(MapArkOSPatternNavigation(SDL_CONTROLLER_BUTTON_DPAD_UP,true),PatternNavigation::PreviousPattern);
    CHECK_EQ(MapArkOSPatternNavigation(SDL_CONTROLLER_BUTTON_DPAD_DOWN,true),PatternNavigation::NextPattern);
    CHECK_EQ(MapArkOSPatternNavigation(SDL_CONTROLLER_BUTTON_DPAD_LEFT,true),PatternNavigation::PreviousPage);
    CHECK_EQ(MapArkOSPatternNavigation(SDL_CONTROLLER_BUTTON_DPAD_RIGHT,true),PatternNavigation::NextPage);
    CHECK_EQ(MapArkOSPatternNavigation(SDL_CONTROLLER_BUTTON_DPAD_UP,false),PatternNavigation::None);
}

TEST_CASE(ArkOSR2DirectionalEdgesDoNotFallThroughToCellEditing) {
    InputFixture f;
    f.editor.RestoreCursor({4,0,EditField::Note});
    f.input.SetPatternTrigger(true);
    CHECK_EQ(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN).pattern,PatternNavigation::NextPattern);
    CHECK_EQ(f.editor.Cursor().row,4u);
    f.input.SetPatternTrigger(false);
    f.input.Tick(500,true,f.editor);
    CHECK_EQ(f.editor.Cursor().row,4u);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false);
    f.Tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    CHECK_EQ(f.editor.Cursor().row,5u);
}

TEST_CASE(ArkOSPATDirectionReversalDuringBarrierCancelsOldHold) {
    InputFixture f;
    f.input.SetPatternTrigger(true);
    CHECK_EQ(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN).pattern,PatternNavigation::NextPattern);
    f.input.SetActionBarrier(true);
    CHECK(f.input.PatternNavigationHeld());
    CHECK_EQ(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP).pattern,PatternNavigation::None);
    CHECK(!f.input.PatternNavigationHeld());
    f.input.SetActionBarrier(false);
    CHECK(!f.input.PatternNavigationHeld());
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_DOWN,false);
    f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP,false);
    CHECK_EQ(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP).pattern,PatternNavigation::PreviousPattern);
}

TEST_CASE(ArkOSMappedRawHatCarriesPATDirectionWithoutDuplicateControllerEdge) {
    InputFixture f;
    SDL_GameControllerButtonBind binds[SDL_CONTROLLER_BUTTON_MAX]{};
    binds[SDL_CONTROLLER_BUTTON_DPAD_UP].bindType=SDL_CONTROLLER_BINDTYPE_HAT;
    binds[SDL_CONTROLLER_BUTTON_DPAD_UP].value.hat={0,SDL_HAT_UP};
    f.input.Select(7,ArkOSInputStream::VerifiedRaw,binds);
    f.input.SetPatternTrigger(true);
    CHECK_EQ(f.Edge(SDL_CONTROLLER_BUTTON_DPAD_UP).pattern,PatternNavigation::None);
    SDL_Event event{};
    event.type=SDL_JOYHATMOTION;event.jhat.which=7;event.jhat.hat=0;event.jhat.value=SDL_HAT_UP;
    CHECK_EQ(f.input.Handle(event,0,true,f.editor).pattern,PatternNavigation::PreviousPattern);
    CHECK(f.input.PatternNavigationHeld());
    event.jhat.value=SDL_HAT_CENTERED;
    CHECK_EQ(f.input.Handle(event,1,true,f.editor).pattern,PatternNavigation::None);
    CHECK(!f.input.PatternNavigationHeld());
}
