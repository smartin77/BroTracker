#include "test_framework.h"
#include "ui/sdl/dev_input_trace.h"
#include "ui/sdl/file_browser_input.h"
#include <string>
#include <cstring>
#include <algorithm>
using namespace BroTracker;
namespace {
struct Capture {
    FILE* file=std::tmpfile();
    Capture(){ConfigureHostLogging(HostLogMode::Debug);SetHostTraceFile(file);}
    ~Capture(){SetHostTraceFile(nullptr);std::fclose(file);ConfigureHostLogging(HostLogMode::Basic);}
    std::string Read(){std::fflush(file);const auto at=std::ftell(file);std::rewind(file);std::string s;char b[2048];while(std::fgets(b,sizeof(b),file))s+=b;std::fseek(file,at,SEEK_SET);return s;}
};
SDL_Event Key(Uint32 type,SDL_Scancode scan,SDL_Keycode key,SDL_Keymod modifiers=KMOD_NONE,bool repeat=false) {
    SDL_Event e{};e.type=type;e.key.keysym.scancode=scan;e.key.keysym.sym=key;e.key.keysym.mod=modifiers;e.key.repeat=repeat;return e;
}
size_t Count(const std::string& s,const std::string& token){size_t n=0,at=0;while((at=s.find(token,at))!=s.npos){++n;at+=token.size();}return n;}
}
TEST_CASE(DevInput_overlapping_keys_modifiers_repeat_and_release_are_observed_before_filtering) {
    Capture c;DevInputTrace t;
    t.Observe(c.file,Key(SDL_KEYDOWN,SDL_SCANCODE_LCTRL,SDLK_LCTRL,KMOD_LCTRL));
    t.Observe(c.file,Key(SDL_KEYDOWN,SDL_SCANCODE_LEFT,SDLK_LEFT,KMOD_LCTRL));
    CHECK(t.Held().find("80,")!=std::string::npos);CHECK(t.Held().find("224,")!=std::string::npos);
    t.Observe(c.file,Key(SDL_KEYDOWN,SDL_SCANCODE_LEFT,SDLK_LEFT,KMOD_LCTRL,true));
    t.Observe(c.file,Key(SDL_KEYUP,SDL_SCANCODE_LEFT,SDLK_LEFT,KMOD_LCTRL));
    CHECK(t.Held().find("80,")==std::string::npos);CHECK(t.Held().find("224,")!=std::string::npos);
    t.Observe(c.file,Key(SDL_KEYUP,SDL_SCANCODE_LCTRL,SDLK_LCTRL));
    CHECK(t.Held().find("keys=[]")!=std::string::npos);
    auto text=c.Read();CHECK_EQ(Count(text,"raw keyboard"),5u);CHECK(text.find("repeat=1 fresh=0 was_held=1")!=text.npos);
    CHECK(text.find("modifiers="+std::to_string(KMOD_LCTRL))!=text.npos);CHECK(text.find("utc=")!=text.npos);
}
TEST_CASE(DevInput_focus_loss_resets_held_inputs_and_removal_clears_only_the_removed_controller) {
    Capture c;DevInputTrace t;t.Observe(c.file,Key(SDL_KEYDOWN,SDL_SCANCODE_A,SDLK_a));
    SDL_Event e{};e.type=SDL_CONTROLLERBUTTONDOWN;e.cbutton.which=7;e.cbutton.button=SDL_CONTROLLER_BUTTON_A;t.Observe(c.file,e);
    e.cbutton.which=9;t.Observe(c.file,e);e={};e.type=SDL_CONTROLLERDEVICEREMOVED;e.cdevice.which=7;t.Observe(c.file,e);
    CHECK(t.Held().find("7:0")==std::string::npos);CHECK(t.Held().find("9:0")!=std::string::npos);CHECK(t.Held().find("4,")!=std::string::npos);
    e={};e.type=SDL_MOUSEBUTTONDOWN;e.button.button=SDL_BUTTON_LEFT;e.button.x=42;e.button.y=91;t.Observe(c.file,e);
    e={};e.type=SDL_WINDOWEVENT;e.window.event=SDL_WINDOWEVENT_FOCUS_LOST;t.Observe(c.file,e);
    CHECK_EQ(t.Held(),std::string("keys=[] mouse=[] controllers=[] raw_joysticks=[]"));
    const auto text=c.Read();CHECK(text.find("reset focus-lost before=")!=text.npos);CHECK(text.find("reset controller-removed device=7")!=text.npos);
    CHECK(text.find("x=42 y=91")!=text.npos);
}
TEST_CASE(DevInput_basic_mode_disables_tracking_formatting_and_trace_records) {
    Capture c;ConfigureHostLogging(HostLogMode::Basic);DevInputTrace t;
    CHECK(!t.Observe(c.file,Key(SDL_KEYDOWN,SDL_SCANCODE_A,SDLK_a)));CHECK(t.Held().empty());
    DevTraceRequest request(c.file,"disabled");request.Detail("should not format %u",1u);request.Result(false,"ignored");
    CHECK_EQ(NextHostTraceId(),0u);CHECK_EQ(HostTraceRequestCount(),0u);CHECK(c.Read().empty());
    HostLog(c.file,HostLogLevel::Basic,"normal","ordinary logging");const auto text=c.Read();CHECK(text.find("ordinary logging")!=text.npos);CHECK(text.find("trace_seq=")==text.npos);
}
TEST_CASE(DevInput_modal_dispatch_records_one_raw_event_and_change_only_state) {
    Capture c;BringUpSerial serial(c.file,std::unique_ptr<SerialTransport>(MakeSerialTransport()));BringUpControls controls(serial,c.file);
    DevInputTrace tracker;FileBrowserInput browser;
    controls.text_entry.Begin("a",TextEntry::Source::Keyboard,{24,[](char){return true;},[](const std::string&){return std::string{};},"invalid"});
    const auto e=Key(SDL_KEYDOWN,SDL_SCANCODE_LEFT,SDLK_LEFT);
    {DevInputEvent input(tracker,c.file,e,controls);CHECK(browser.Handle(e,controls,1,[](int,int,int&,int&){return false;}));input.Decision("modal text","handled");}
    const auto text=c.Read();CHECK_EQ(Count(text,"raw keyboard"),1u);CHECK(text.find("text_modal=1")!=text.npos);
    CHECK(!controls.TraceTransition("unchanged frame"));CHECK_EQ(Count(c.Read(),"Trace state:"),Count(text,"Trace state:"));
    controls.Request(BringUpAction::None,"test-noop",2);CHECK(c.Read().find("no-observable-change")!=std::string::npos);
}
TEST_CASE(DevInput_continuous_motion_and_axis_noise_do_not_emit_raw_records) {
    Capture c;DevInputTrace t;SDL_Event e{};e.type=SDL_MOUSEMOTION;
    for(unsigned i=0;i<100;++i){e.motion.x=i;CHECK(!t.Observe(c.file,e));}
    e.type=SDL_CONTROLLERAXISMOTION;for(unsigned i=0;i<100;++i)CHECK(!t.Observe(c.file,e));CHECK(c.Read().empty());
}
TEST_CASE(DevInput_request_parent_ids_preserve_existing_protocol_payload_once) {
    Capture c;const auto input=NextHostTraceId();
    {HostTraceScope root(input);DevTraceRequest request(c.file,"sample-confirm");CHECK(HostTraceCause()!=input);
        request.Detail("selected=%s","Samples/test.wav");HostLog(c.file,HostLogLevel::Debug,"USB bring-up","TX complete: TEST REQUEST 1");request.Result(true,"queued");}
    const auto text=c.Read();CHECK(text.find("parent="+std::to_string(input))!=text.npos);CHECK_EQ(Count(text,"TEST REQUEST 1"),1u);
    CHECK(text.find("admission=accepted")!=text.npos);CHECK(text.find("trace_seq=")!=text.npos);
}

TEST_CASE(DevInput_controller_and_mouse_release_preserve_other_held_inputs) {
    Capture c;DevInputTrace t;SDL_Event e{};
    e.type=SDL_CONTROLLERBUTTONDOWN;e.cbutton.which=2;e.cbutton.button=SDL_CONTROLLER_BUTTON_A;t.Observe(c.file,e);
    e.cbutton.button=SDL_CONTROLLER_BUTTON_B;t.Observe(c.file,e);
    e.type=SDL_CONTROLLERBUTTONUP;t.Observe(c.file,e);
    CHECK(t.Held().find("2:0,")!=std::string::npos);CHECK(t.Held().find("2:1,")==std::string::npos);
    e={};e.type=SDL_MOUSEBUTTONDOWN;e.button.button=SDL_BUTTON_RIGHT;t.Observe(c.file,e);
    e.type=SDL_MOUSEBUTTONUP;t.Observe(c.file,e);CHECK(t.Held().find("mouse=[]")!=std::string::npos);
    CHECK(c.Read().find("raw controller up")!=std::string::npos);CHECK(c.Read().find("raw mouse up")!=std::string::npos);
}
TEST_CASE(DevInput_control_characters_cannot_create_fake_log_lines) {
    Capture c;HostLog(c.file,HostLogLevel::Debug,"Trace input","text=one\ntwo\r");
    const auto text=c.Read();CHECK(text.find("one\\x0atwo\\x0d")!=std::string::npos);CHECK_EQ(Count(text,"\n"),1u);
}

TEST_CASE(DevInput_modal_release_barrier_explains_suppressed_key_without_duplicate_raw_event) {
    Capture c;BringUpSerial serial(c.file,std::unique_ptr<SerialTransport>(MakeSerialTransport()));BringUpControls controls(serial,c.file);
    DevInputTrace tracker;FileBrowserInput browser;
    controls.text_entry.Begin("a",TextEntry::Source::Keyboard,{24,[](char){return true;},[](const std::string&){return std::string{};},"invalid"});
    const auto map=[](int,int,int&,int&){return false;};
    auto e=Key(SDL_KEYDOWN,SDL_SCANCODE_ESCAPE,SDLK_ESCAPE);
    {DevInputEvent input(tracker,c.file,e,controls);CHECK(browser.Handle(e,controls,1,map));}
    CHECK(!controls.text_entry.active);
    e=Key(SDL_KEYDOWN,SDL_SCANCODE_ESCAPE,SDLK_ESCAPE,KMOD_NONE,true);
    {DevInputEvent input(tracker,c.file,e,controls);CHECK(browser.Handle(e,controls,2,map));}
    e=Key(SDL_KEYUP,SDL_SCANCODE_ESCAPE,SDLK_ESCAPE);
    {DevInputEvent input(tracker,c.file,e,controls);CHECK(browser.Handle(e,controls,3,map));}
    const auto text=c.Read();CHECK_EQ(Count(text,"raw keyboard"),3u);CHECK(text.find("blocked keyboard modal-release barrier")!=text.npos);
}

TEST_CASE(DevInput_production_serial_trace_preserves_bytes_and_distinguishes_queue_write_and_rx) {
    struct Peer final:SerialTransport {
        std::string bytes,rx="UNRECOGNIZED REPLY\n";unsigned writes=0;bool open=false;
        bool Open(FILE*,const char*)override{open=true;return true;}void Close()override{open=false;}
        bool Healthy()override{return open;}const char* Error()const override{return "test";}
        int Read(char* out,unsigned n)override{const auto count=std::min<unsigned>(n,rx.size());std::memcpy(out,rx.data(),count);rx.erase(0,count);return int(count);}
        int Write(const char* data,unsigned n)override{if(!writes++)return 0;const auto count=std::min<unsigned>(n,3);bytes.append(data,count);return int(count);}
    };
    Capture c;std::string debug_bytes;
    {auto peer=std::make_unique<Peer>();auto* p=peer.get();BringUpSerial serial(c.file,std::move(peer));
        for(unsigned n=0;n<40;++n)serial.Tick(n);debug_bytes=p->bytes;}
    const auto text=c.Read();CHECK(text.find("stage=queued-to-adapter")!=text.npos);
    CHECK(text.find("stage=backpressured-or-asynchronous-pending")!=text.npos);
    CHECK(text.find("stage=adapter-accepted-partial")!=text.npos);CHECK(text.find("stage=adapter-completed")!=text.npos);
    CHECK_EQ(Count(text,"UNRECOGNIZED REPLY"),1u);CHECK_EQ(Count(text,"TX complete:"),1u);
    ConfigureHostLogging(HostLogMode::Basic);
    {auto peer=std::make_unique<Peer>();auto* p=peer.get();BringUpSerial serial(c.file,std::move(peer));
        for(unsigned n=0;n<40;++n)serial.Tick(n);CHECK_EQ(p->bytes,debug_bytes);}
}
