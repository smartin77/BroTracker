#include "ui/sdl/dev_input_trace.h"
#include "ui/sdl/btt_export_mode.h"
// BroTracker Terminal: Windows presentation/input client; Teensy is the engine.
#include <SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include "input.h"
#include "ui/sdl/file_browser_input.h"
#include "serial_service_limits.h"
#include "ui/host_config.h"
#include "ui/bringup_serial.h"
#include "ui/sdl/host_paths.h"
#include "diagnostics.h"
#include "ui/sdl/host_diagnostics.h"
#include "audio_bridge.h"
#include "bringup/diagnostic_channel_gains.h"
#include "core/constants.h"
#include "core/tune_loader.h"
#include "renderer/framebuffer.h"
#include "ui/pattern_screen.h"
#include "ui/host_warning.h"
#include "ui/text_renderer.h"
#include "ui/sdl/sdl_display_backend.h"
#include "window_placement.h"

namespace {
int ReportFailure(FILE* log, const std::string& detail, const std::string& log_path) {
    WindowsDiagnostic(log, "Terminal error", detail.c_str());
    const std::string message = detail + "\n\n" +
        (log_path.empty() ? "Log path unavailable." : "Log: " + log_path);
    // Native dialog works even when SDL video or logging could not initialize.
    const int count = MultiByteToWideChar(CP_UTF8, 0, message.c_str(), -1, nullptr, 0);
    std::wstring wide(count ? count : 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, message.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
    MessageBoxW(nullptr, wide.c_str(), L"BroTracker Terminal - Error", MB_OK | MB_ICONERROR);
    return 1;
}
}
int main(int argc, char* argv[]) try {
    if(const auto result=BttExportMode::Run(argc,argv))return *result;
    // Keep the host-wide name alive through destruction of the CDC and audio workers.
    SetLastError(ERROR_SUCCESS);
    const auto instance_handle=CreateMutexExW(nullptr,L"Global\\BroTracker.Terminal.Interactive",0,SYNCHRONIZE);
    const auto instance_error=GetLastError();
    const std::unique_ptr<void,decltype(&CloseHandle)> instance(instance_handle,CloseHandle);
    if(instance_error==ERROR_ALREADY_EXISTS || (!instance && instance_error==ERROR_ACCESS_DENIED))
        return 0;
    if(!instance)return ReportFailure(nullptr,"Could not reserve the BroTracker Terminal instance.", "");
    HostWarningPresentation warning_presentation(SDL_GetTicks());
    char* preference_path = SDL_GetPrefPath("BroTracker", "BroTracker Terminal");
    if (!preference_path) return ReportFailure(nullptr, std::string("No writable log location: ") + SDL_GetError(), "");
    const auto preference_directory = std::filesystem::u8path(preference_path);
    const std::filesystem::path log_path = preference_directory / "brotracker-terminal.log";
    SDL_free(preference_path);
    const auto config_path=RuntimeConfigPath();
    const auto host_config=BroTracker::LoadHostConfig(config_path,BroTracker::UseSafeConfig(argc,argv));
    BroTracker::ConfigureHostLogging(host_config.config.logging_mode);
    const char* append=std::getenv("BROTRACKER_APPEND_LOG");
    const auto plan=BroTracker::PrepareHostLog(log_path,host_config.config,append && std::strcmp(append,"1")==0);
    std::unique_ptr<FILE,decltype(&std::fclose)> log(plan.use_stderr?nullptr:_wfopen(log_path.c_str(),plan.append?L"a":L"w"),&std::fclose);
    FILE* log_file=log ? log.get() : stderr;
    if(!log) {
        OutputDebugStringA("BTX log unavailable; continuing with stderr. Check user log directory permissions. Previous log was not truncated.\n");
        BroTracker::HostLog(log_file,BroTracker::HostLogLevel::Basic,"Logging","Cannot open resolved log; using stderr. Check directory permissions; startup continues");
    }
    std::setvbuf(log_file,nullptr,_IONBF,0);
    BroTracker::LogHostStartup(log_file,"Windows",host_config,config_path,plan);
    BroTracker::LogHostSystem(log_file);
    auto failure = [&](const char* message) {
        return ReportFailure(log_file, std::string(message) + ": " + SDL_GetError(), log_path.u8string());
    };
    // Prefer packaged assets beside the executable; also allow repository-root
    // development runs without maintaining another copy of the resources.
    char* base = SDL_GetBasePath();
    if (base) {
        auto directory = std::filesystem::u8path(base);
        SDL_free(base);
        if (std::filesystem::exists(directory / "assets/fonts/brotracker.btf"))
            std::filesystem::current_path(directory);
    }
    if (!LoadUiFont("assets/fonts/brotracker.btf")) return failure("Font load failed");
    Tune tune = LoadTuneFromJson("assets/dummy_my_tune.json");
    if (tune.patterns.empty()) return failure("Tune load failed");
    const auto warning_assets=RuntimeAssetsPath();
    WarningRenderer warning_renderer(warning_assets);
    WarningText warning_text;warning_text.Select(warning_assets,host_config.config.language);
    Framebuffer framebuffer(SCREEN_WIDTH, SCREEN_HEIGHT);
    BroTracker::WindowsWindowPlacement placement(preference_directory/"windows-window.state",log_file,
        !BroTracker::UseSafeConfig(argc,argv));
#if BROTRACKER_WINDOWS_EMPTY_TITLE
    SdlDisplayBackend display("", false);
#else
    SdlDisplayBackend display("BroTracker Terminal", false);
#endif
    display.BeforeShow([](SDL_Window* window,void* context){
        static_cast<BroTracker::WindowsWindowPlacement*>(context)->BeforeShow(window);
    },&placement);
    if (!display.Initialize(640, 480)) return failure("SDL initialization failed");
    placement.Observe(display.Window());
    LogSdlHostDiagnostics(log_file);
    std::unique_ptr<WindowsAudioBridge> audio;
    try { audio = std::make_unique<WindowsAudioBridge>(log_file); }
    catch (const std::exception& error) {
        WindowsDiagnostic(log_file, "Windows audio disabled", error.what());
    }
    BringUpSerial serial(log_file);
    serial.EnableWaveformDiskCache(host_config.config.waveform_cache_bytes);
    serial.SetAudioOutputPreference(host_config.config.audio_output);
    serial.SetSwapChannelsPreference(host_config.config.swap_channels);
    serial.SetMidiNoteDelay(host_config.config.midi_delay_ms,host_config.config.midi_delay_ms_invalid);
    serial.SetStartupPattern(host_config.config.startup_pattern);
    serial.ConfigureStartupFallback(host_config.config.new_pattern_length);
    if(host_config.config.startup_pattern_invalid)serial.SetStartupPattern("invalid.filename");
    BroTracker::DiagnosticChannelGainRequest diagnostic_gains(std::getenv("BROTRACKER_DIAGNOSTIC_CHANNEL_GAINS"));
    if(diagnostic_gains.Configuration()==BroTracker::DiagnosticGainConfiguration::Invalid)
        WindowsDiagnostic(log_file, "Invalid BROTRACKER_DIAGNOSTIC_CHANNEL_GAINS", "Expected exactly eight comma-separated Q16 values 0..65536; nothing will be sent");
    WindowsTempoInput tempo_input;
    LocalPatternEditor editor;
    WindowsScreenInput screen_input;
    WindowsEditorInput editor_input(host_config.config.value_step_direction);
    SDL_Keycode held_pattern_key=SDLK_UNKNOWN;
    unsigned held_pattern_modifiers=0;
    FileBrowserInput browser_input;
    TextEntryController text_controller(browser_input);
    BringUpControls controls(serial, log_file);
    controls.SetConfirmLoadReplace(host_config.config.confirm_load_replace);
    BroTracker::HostLogf(log_file,BroTracker::HostLogLevel::Debug,"Controls", "Controls: Space START/PAUSE/CONTINUE when supported (legacy START/RESTART); Enter STOP/reset (stay); Ctrl+X/window close EXIT; Ctrl+Left/Right Load / Save; capability-gated automatic preview\n");
    WindowsHeaderInput header_input;
    bool display_failed = false;
    auto logged_tune_title = BroTracker::TuneTitleState::Normal;
    DevInputTrace dev_input_trace;
    BroTracker::SetHostTraceFile(log_file);
    while (!controls.Quit()) {
        controls.Tick(SDL_GetTicks());
        warning_presentation.ObserveConnection(serial.Connected());
        serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor);
        BroTracker::Pcm16ChannelGains diagnostic_request;
        if(diagnostic_gains.TakeRequest(serial.Connected(),serial.ChannelGainsSupported(),serial.ChannelGainsSynchronized(),diagnostic_request)) {
            const bool accepted=serial.RequestChannelGains(diagnostic_request);
            WindowsDiagnostic(log_file,"Diagnostic channel gains",accepted ? "One complete request accepted; no automatic retry/reconnect replay" : "Request not accepted; no retry");
        }
        if (audio) audio->PollDiagnostics();
        if(serial.UserActionsBlocked() || controls.PatternInputBlocked() || controls.PatternCellsBlocked()) editor_input.Cancel();
        if(serial.UserActionsBlocked() || controls.PatternInputBlocked()) tempo_input.Cancel();
        SDL_Event event;
        while (!controls.Quit() && SDL_PollEvent(&event)) {
            if(event.type==SDL_WINDOWEVENT && event.window.windowID==SDL_GetWindowID(display.Window()) &&
               (event.window.event==SDL_WINDOWEVENT_MOVED || event.window.event==SDL_WINDOWEVENT_SIZE_CHANGED ||
                event.window.event==SDL_WINDOWEVENT_RESTORED))placement.Observe(display.Window());
            DevInputEvent input_event(dev_input_trace,log_file,event,controls);
            text_controller.Observe(event);
            if(EndsWindowsPatternNavigation(event,held_pattern_key,held_pattern_modifiers)) {
                held_pattern_key=SDLK_UNKNOWN;
                controls.EndPatternNavigation();
            }
            if(event.type==SDL_KEYUP && event.key.keysym.sym==SDLK_LEFT)
                controls.ReleaseInstrumentFineTune(BringUpAction::InstrumentDecrease);
            if(event.type==SDL_KEYUP && event.key.keysym.sym==SDLK_RIGHT)
                controls.ReleaseInstrumentFineTune(BringUpAction::InstrumentIncrease);
            if((event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) ||
               (event.type==SDL_KEYDOWN && (event.key.keysym.mod&(KMOD_CTRL|KMOD_SHIFT|KMOD_ALT|KMOD_GUI))))
                controls.ReleaseInstrumentFineTune();
            const auto mapped_screen_action=screen_input.Handle(event);
            if(mapped_screen_action==BringUpAction::Exit) {
                serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor);
                const char* source=event.type==SDL_QUIT?"window close":"Ctrl+X";
                input_event.Decision("Exit");WindowsDiagnostic(log_file,"Transport input",source);controls.Request(BringUpAction::Exit,source,SDL_GetTicks());continue;
            }
            if(controls.text_entry.active) {
                editor_input=WindowsEditorInput(host_config.config.value_step_direction);
                tempo_input=WindowsTempoInput{};
            }
            if(browser_input.Handle(event,controls,SDL_GetTicks(),[&](int x,int y,int& fx,int& fy) {
                return display.MouseEventToFramebuffer(x,y,fx,fy);
            })){input_event.Decision("shared browser/modal","handled-or-filtered");continue;}
            if(serial.UserActionsBlocked() || controls.PatternInputBlocked()) {
                input_event.Decision("serial/screen readiness barrier","blocked");
                editor_input.Cancel();tempo_input.Cancel();
                // Track physical releases/presses against an unready sink; never mutate the retained editor.
                LocalPatternEditor blocked_editor;
                (void)editor_input.Handle(event,SDL_GetTicks(),blocked_editor);
                (void)tempo_input.Handle(event,SDL_GetTicks(),false);
                (void)header_input.Handle(event,0,0,false);
                if(controls.InstrumentScreen() && !controls.WavPicker()) {
                    const auto field=MapWindowsInstrumentAction(event,host_config.config.value_step_direction);
                    if(event.type==SDL_KEYDOWN)
                        BroTracker::HostLogf(log_file,BroTracker::HostLogLevel::Debug,"Instrument input",
                            "key=%d scan=%d modifiers=%u repeat=%u slot=%u focus=%d draft_type=%u action=%u",
                            int(event.key.keysym.sym),int(event.key.keysym.scancode),unsigned(event.key.keysym.mod),
                            unsigned(event.key.repeat),controls.InstrumentNumber(),controls.InstrumentFocus(),
                            controls.InstrumentDraftTypeCode(),unsigned(field));
                    if(field!=BringUpAction::None){controls.Request(field,"Instrument field",SDL_GetTicks());continue;}
                    if((event.type==SDL_KEYDOWN || event.type==SDL_KEYUP) && (event.key.keysym.mod&KMOD_CTRL))continue;
                }
                if((!serial.UserActionsBlocked() || controls.RecoveryScreen() || controls.WavPicker() || serial.BttLoadInProgress() || serial.BttMismatch()) && controls.BrowserInputAvailable()) {
                    const auto browser=MapWindowsBrowserAction(event);
                    if(browser!=BringUpAction::None){controls.Request(browser,"Pattern browser",SDL_GetTicks());continue;}
                }
                const auto action=mapped_screen_action;
                if(AllowWindowsBlockedAction(action,serial,controls))
                    controls.Request(action,"warning input",SDL_GetTicks());
                continue;
            }
            if(event.type==SDL_KEYDOWN && serial.Playing()) {
                const auto pattern_action=MapWindowsPatternNavigation(event.key.keysym.sym,
                    static_cast<SDL_Keymod>(event.key.keysym.mod));
                if(pattern_action!=PatternNavigation::None) {
                    if(!event.key.repeat && held_pattern_key!=event.key.keysym.sym) {
                        held_pattern_key=event.key.keysym.sym;
                        held_pattern_modifiers=event.key.keysym.mod&kWindowsPatternModifiers;
                        editor_input.Cancel();
                        controls.BeginPatternNavigation(pattern_action,SDL_GetTicks());
                    }
                    input_event.Decision("PAT navigation");continue;
                }
            }
            int mouse_x=0,mouse_y=0;
            const bool mouse=event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP;
            const bool mapped=mouse && display.MouseEventToFramebuffer(event.button.x,event.button.y,mouse_x,mouse_y);
            const int header=header_input.Handle(event,mouse_x,mouse_y,mapped && !controls.PatternCellsBlocked(),
                controls.PatternCellsBlocked()?nullptr:&editor);
            if(header>=0) {
                // Share physical arrow tracking so releasing Alt cannot rearm navigation.
                if(event.type==SDL_KEYDOWN) {(void)editor_input.Handle(event,SDL_GetTicks(),editor);editor_input.Cancel();}
                input_event.Decision("header/mute");if(editor.SelectHeader(unsigned(header))) (void)serial.ToggleChannelMute(unsigned(header));continue;
            }
            if(tempo_input.Handle(event,SDL_GetTicks(),serial.TempoAvailable())) {
                input_event.Decision("tempo");
                if(const auto step=tempo_input.TakeStep()) (void)serial.StepTempo(step);
                continue;
            }
            const auto screen_action=mapped_screen_action;
            if(screen_action==BringUpAction::ScreenLeft || screen_action==BringUpAction::ScreenRight || screen_action==BringUpAction::ScreenUp || screen_action==BringUpAction::ScreenDown) {
                (void)editor_input.Handle(event,SDL_GetTicks(),editor);editor_input.Cancel();tempo_input.Cancel();
                serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor);
                input_event.Decision("screen navigation");controls.Request(screen_action,"Ctrl+Left/Right",SDL_GetTicks());continue;
            }
            if(controls.PatternCellsBlocked()) {
                LocalPatternEditor read_only;
                (void)editor_input.Handle(event,SDL_GetTicks(),read_only);
            } else if (editor_input.Handle(event, SDL_GetTicks(), editor)) {input_event.Decision("editor");continue;}
            const auto action = mapped_screen_action;
            if (action != BringUpAction::None) {
                const char* source = event.type == SDL_QUIT ? "window close" :
                    action == BringUpAction::PatternToggle ? "Space" : action == BringUpAction::ResetStop ? "Enter" : "Ctrl+X";
                input_event.Decision("transport");WindowsDiagnostic(log_file, "Transport input", source);
                controls.Request(action, source, SDL_GetTicks());
            }
        }
        serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor); // Capture edits before incoming recovery replies.
        // Service freshly queued transport before rendering/presenting the UI.
        controls.Tick(SDL_GetTicks());
        warning_presentation.ObserveConnection(serial.Connected());
        serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor);
        if(const auto step=tempo_input.Tick(SDL_GetTicks(),serial.TempoAvailable() && !controls.PatternInputBlocked())) (void)serial.StepTempo(step);
        if(!serial.UserActionsBlocked() && !controls.PatternInputBlocked() && !controls.PatternCellsBlocked())editor_input.Tick(SDL_GetTicks(), SDL_GetModState(), editor);
        else editor_input.Cancel();
        HostPanelInformation panel{serial.Status(), controls.StopPending() ?
            (controls.Exiting() ? "Saving session, then EXIT" : "STOP pending; please wait") :
            serial.SupportsPatternTransport() ? "Space: START/PAUSE/CONTINUE | Enter: STOP | Ctrl+X: EXIT | KP +/-: BPM | Ctrl+Left: Load/Save" :
            "Space: START/RESTART | Enter: STOP | Ctrl+X: EXIT | KP +/-: BPM | Ctrl+Left: Load/Save", serial.PublicationStatus(), diagnostic_gains.Status(), serial.MidiStatus()};
        if(controls.Exiting())panel.publication_status=controls.ExitStatus();
        controls.DescribePattern(panel);
        if (panel.tune_title_state != logged_tune_title) {
            logged_tune_title = panel.tune_title_state;
            using Title = BroTracker::TuneTitleState;
            BroTracker::HostLog(log_file, BroTracker::HostLogLevel::Basic, "USB startup",
                logged_tune_title == Title::Loading ? "Tune title: Loading..." :
                logged_tune_title == Title::Unavailable ? "Tune title: Tune unavailable" :
                "Tune title: normal");
        }
        panel.btt_destination=serial.BttDestination();
        panel.midi_status+=std::string(" | ")+serial.MidiDelayStatus();
        panel.text=warning_text;
        panel.instrument_original_number=controls.OriginalInstrumentNumber();
        panel.instrument_modified=controls.InstrumentVisitModified();
        panel.instrument_identity=controls.InstrumentDraftType().empty()?serial.InstrumentIdentity():controls.InstrumentDraftType();
        panel.instrument_availability=serial.InstrumentAvailabilityText();panel.instrument_resource=controls.InstrumentAssignedResource();
        panel.instrument_name=controls.CacheInstrumentName(panel.instrument_resource);
        panel.instrument_midi_channel=controls.InstrumentMidiChannel();
        panel.instrument_tuning=controls.InstrumentSampleTuning();
        panel.instrument_tuning_editable=controls.InstrumentSampleTuningEditable();
        panel.instrument_number=controls.InstrumentScreen() && !controls.WavPicker()?controls.InstrumentNumber():0;
        panel.instrument_focus=controls.InstrumentFocus();panel.instrument_load_warning=controls.InstrumentLoadWarning();
        panel.sample_browser_confirmation=controls.ReplacementConfirming();panel.browser_directory=controls.BrowserDisplayDirectory();panel.sample_picker=controls.WavPicker();panel.instrument_load_available=controls.InstrumentLoadAvailable();
        panel.instrument_candidate=controls.InstrumentDraftResource();
        panel.load_save_screen=controls.LoadSaveScreen();
        panel.pattern_browser_text=controls.BrowserText();
        panel.pattern_browser_list=controls.BrowserList();
        panel.load_save_action=controls.LoadSaveAction();panel.load_save_enabled=controls.LoadSaveEnabled();
        panel.load_save_name_visible=controls.SaveNameVisible();panel.load_save_focus=controls.LoadSaveFocus();panel.load_save_show_all=controls.ShowAllFiles();
        panel.load_save_name=controls.SaveName();panel.text_entry=&controls.text_entry;
        panel.tune_save_confirmation=controls.TuneSaveConfirming();panel.tune_save_ok_selected=controls.TuneSaveOkSelected();
        if(controls.RecoveryScreen())panel.sample_browser_confirmation=true;
        panel.transport_hints=controls.LoadSaveScreen()?std::string("Up/Down: select | Enter: Select/Confirm | ")+
            (controls.BrowserConfirming()?"Backspace / Ctrl+Left: Cancel | Esc: Cancel":"Backspace / Ctrl+Left: Back | Esc: Cancel")+" | Ctrl+Right: Pattern | Ctrl+X: EXIT":
            "Ctrl+Left: Load / Save | "+panel.transport_hints;
        panel.sample_waveform=&serial.SelectWaveform(panel.instrument_identity=="Sample"?panel.instrument_number:0,
            panel.instrument_number?controls.AcknowledgedSamplePath():std::string_view{});
        panel.waveform_deferred=serial.WaveformDeferred();
        if(panel.instrument_number) {
            panel.instrument_status=controls.ScreenStatus();
            panel.instrument_transport=serial.Playing()?"PLAYING":serial.Paused()?"PAUSED":serial.MidiRecoveryStopped()?"STOPPED":"";
            const char* focus_hint=panel.instrument_focus==1 && panel.instrument_load_available?"Enter: Browse | ":
                panel.instrument_focus==BringUpControls::RootNoteField?"Left/Right: Root Note | ":
                panel.instrument_focus==BringUpControls::FineTuneField?"Left/Right: Fine Tune | ":
                panel.instrument_focus==3?"Left/Right: Channel | ":panel.instrument_focus==2?"Left/Right: Slot | ":panel.instrument_focus==0?"Left/Right: Type | ":"";
            panel.transport_hints=std::string("Up/Down: Field | ")+focus_hint+
                "Ctrl+Down: Keep | Esc: Roll back | Space: Play/Pause/Continue";
        }
        if(*controls.ScreenStatus())panel.publication_status=std::string(controls.ScreenStatus())+" | "+panel.publication_status;
        panel.volume_status=serial.VolumeStatus();
        panel.row_numbering=host_config.config.row_numbering;
        RenderMainScreen(framebuffer, tune, tune.patterns.front(), serial.PlaybackView(SDL_GetTicks()), &editor, panel);
        DrawHostWarning(framebuffer,serial,warning_renderer,warning_text,warning_presentation,SDL_GetTicks(),controls.Exiting());
        if (!controls.Quit() && !display_failed && !display.Present(framebuffer)) {
            WindowsDiagnostic(log_file, "Terminal error", SDL_GetError()); display_failed = true;
            controls.Request(BringUpAction::Exit, "display error", SDL_GetTicks());
        }
        const bool fast_serial=serial.PatternTarget().Sending() || controls.Exiting();
        const auto service_passes=fast_serial?kWindowsTargetIdleServicePasses:kWindowsSerialIdleServicePasses;
        const auto service_slice=fast_serial?kWindowsTargetServiceSliceMs:kWindowsSerialServiceSliceMs;
        for(unsigned pass=0;pass<service_passes && !controls.Quit();++pass) {
            SDL_Delay(service_slice);
            // Capture already accepted edits before processing recovery replies.
            serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor);
            controls.Tick(SDL_GetTicks());
            warning_presentation.ObserveConnection(serial.Connected());
            serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor);
        }
    }
    if (audio) audio->Stop(); // Join the host audio worker before the shared log closes.
    if(!display_failed){placement.Observe(display.Window());placement.Save();}
    BroTracker::HostLog(log_file,BroTracker::HostLogLevel::Basic,"Terminal","BroTracker Terminal clean shutdown");
    // Serial worker is destroyed (and handle closed) before the shared FILE.
    return display_failed ? ReportFailure(log_file, "Presentation failed; terminal closed; device playback may continue", log_path.u8string()) : 0;
}

catch (const std::exception& error) {
    return ReportFailure(nullptr, error.what(), "");
}
