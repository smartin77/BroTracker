#include "ui/sdl/dev_input_trace.h"
#include "ui/sdl/btt_export_mode.h"
#include "volume_input.h"
#include "tools/alsa_bridge/listening_control.h"
/*
 * BroTracker
 *
 * Description: BroTracker Terminal (BTX) for ArkOS/Linux.
 *
 * Copyright (C) smARTin and BroTracker contributors
 * License: GPL-3.0
 */

#include <SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ui/bringup_serial.h"
#include "ui/midi_status_exchange.h"
#include "ui/host_config.h"
#include "ui/sdl/host_paths.h"
#include "ui/host_logging.h"
#include "ui/sdl/host_diagnostics.h"
#include "ui/bringup_controls.h"
#include "ui/arkos/input.h"
#include "ui/sdl/file_browser_input.h"

#include "core/constants.h"
#include "core/logger.h"
#include "core/tune_loader.h"
#include "renderer/framebuffer.h"
#include "ui/pattern_screen.h"
#include "ui/host_warning.h"
#include "ui/text_renderer.h"
#include "ui/sdl/sdl_display_backend.h"
#include "ui/arkos/diagnostic_status.h"
#include "ui/arkos/offline_click_mode.h"

namespace
{
constexpr const char* kBringUpLogPath =
    "/tmp/brotracker-arkos.log";

void WriteBringUpDiagnostic(
    FILE* log,
    const char* message)
{
    if (log == nullptr)
        return;

    BroTracker::HostLog(log,BroTracker::ClassifyHostDiagnostic("ArkOS",message),"ArkOS",message);
}

void WriteBringUpDiagnostic(
    FILE* log,
    const char* message,
    int value)
{
    if (log == nullptr)
        return;

    BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"ArkOS","%s%d",message,value);
}

void WriteSdlFailure(
    FILE* log,
    const char* message)
{
    if (log == nullptr)
        return;

    BroTracker::HostLogf(log,BroTracker::HostLogLevel::Basic,"ArkOS error","%s: %s",message,SDL_GetError());
}
} // namespace

int main(int argc, char* argv[])
{
    if(const auto result=BttExportMode::Run(argc,argv))return *result;
    HostWarningPresentation warning_presentation(SDL_GetTicks());
    if(argc==2 && !std::strcmp(argv[1],"--offline-diagnostic-info")) {
        std::puts("{\"id\":\"btx-offline-clicks-v2\"}"); return 0;
    }
    if(argc==3 && !std::strcmp(argv[1],"--diagnostic-status")) return RunDiagnosticStatus(argv[2]);
    const char* diagnostic_directory=argc==3 && !std::strcmp(argv[1],"--offline-click-diagnostic") ? argv[2]:nullptr;
    OfflineClickMode diagnostic(diagnostic_directory);
    const char* diagnostic_status=diagnostic.Enabled()?std::getenv("BROTRACKER_DIAGNOSTIC_STATUS_FILE"):nullptr;
    const auto config_path=RuntimeConfigPath();
    const auto host_config=BroTracker::LoadHostConfig(config_path,BroTracker::UseSafeConfig(argc,argv));
    // Evidence retains its established per-user storage, independently of config.
    std::filesystem::path audible_base;
    if(host_config.config.bridge_audible_test) {
        char* evidence_directory=SDL_GetPrefPath("BroTracker","BroTracker Terminal");
        if(evidence_directory) {
            std::error_code error;
            audible_base=std::filesystem::weakly_canonical(
                std::filesystem::u8path(evidence_directory)/"diagnostics"/"bridge-audible",error);
            if(error) audible_base.clear(); // Evidence setup must not prevent normal playback.
        }
        SDL_free(evidence_directory);
    }
    // Launcher probes the same executable-relative config independently of recording.
    if(argc==2 && !std::strcmp(argv[1],"--capture-holdback-config")) {
        if(host_config.config.capture_holdback_frames_invalid)
            std::fprintf(stderr,"Invalid [audio] capture_holdback_frames: expected integer 0..128; using 0\n");
        std::printf("%u\n",host_config.config.capture_holdback_frames);
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--bridge-audible-config")) {
        if(!host_config.config.bridge_audible_test) return 2;
        const auto& base=audible_base;
        if(!base.is_absolute()) return 2;
        for(auto parent=base;!parent.empty();parent=parent.parent_path()) {
            if(std::filesystem::exists(parent/".git")){std::fprintf(stderr,"Refusing listening evidence inside a Git checkout\n");return 2;}
            if(parent==parent.parent_path())break;
        }
        std::puts(base.string().c_str());
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--offline-diagnostic-config")) {
        std::printf("path=%s\nroute=%s\ninvalid=%u\nstatus=%s\nrow_numbering=%s\n",config_path.string().c_str(),
            BroTracker::AudioOutputName(host_config.config.audio_output),unsigned(host_config.config.audio_output_invalid),
            BroTracker::HostConfigDiagnostic(host_config.status),BroTracker::RowNumberingName(host_config.config.row_numbering));
        return (host_config.status==BroTracker::HostConfigStatus::Loaded || host_config.status==BroTracker::HostConfigStatus::Missing)
            && !host_config.config.audio_output_invalid && (host_config.config.audio_output==BroTracker::AudioOutputChoice::Default || host_config.config.audio_output==BroTracker::AudioOutputChoice::Bridge) ? 0:2;
    }
    if(diagnostic.Enabled() && ((host_config.status!=BroTracker::HostConfigStatus::Loaded && host_config.status!=BroTracker::HostConfigStatus::Missing)
        || host_config.config.audio_output_invalid || (host_config.config.audio_output!=BroTracker::AudioOutputChoice::Default && host_config.config.audio_output!=BroTracker::AudioOutputChoice::Bridge))) {
        diagnostic.Fail("configuration-not-compatible-with-bridge"); diagnostic.SerialReleased(); return 2;
    }
    BroTracker::ConfigureHostLogging(host_config.config.logging_mode);
    const char* append=std::getenv("BROTRACKER_APPEND_LOG");
    const auto plan=BroTracker::PrepareHostLog(kBringUpLogPath,host_config.config,append && std::strcmp(append,"1")==0);
    FILE* bring_up_log=plan.use_stderr?nullptr:std::fopen(kBringUpLogPath,plan.append?"a":"w");
    const bool owns_log=bring_up_log!=nullptr;
    if(!bring_up_log) {bring_up_log=stderr; LogError("ArkOS log unavailable; using stderr. Check /tmp permissions; startup continues");}
    BroTracker::LogHostStartup(bring_up_log,"ArkOS/Linux",host_config,config_path,plan);
    BroTracker::LogHostSystem(bring_up_log);
    WriteBringUpDiagnostic(
        bring_up_log,
        "UI font load: start");

    if (!LoadUiFont("assets/fonts/brotracker.btf"))
    {
        WriteBringUpDiagnostic(
            bring_up_log,
            "UI font load: failure");
        LogError("Failed to load BroTracker font.");
        return 1;
    }

    WriteBringUpDiagnostic(
        bring_up_log,
        "UI font load: success");

    WriteBringUpDiagnostic(
        bring_up_log,
        "tune load: start");

    Tune tune = LoadTuneFromJson(
        "assets/dummy_my_tune.json");

    if (tune.patterns.empty())
    {
        WriteBringUpDiagnostic(
            bring_up_log,
            "tune load: failure");
        LogError("No patterns available.");
        return 1;
    }

    WriteBringUpDiagnostic(
        bring_up_log,
        "tune load: success");

    WriteBringUpDiagnostic(
        bring_up_log,
        "framebuffer creation: start");

    const auto warning_assets=RuntimeAssetsPath();
    WarningRenderer warning_renderer(warning_assets);
    WarningText warning_text;warning_text.Select(warning_assets,host_config.config.language);
    Framebuffer framebuffer(
        SCREEN_WIDTH,
        SCREEN_HEIGHT);

    WriteBringUpDiagnostic(
        bring_up_log,
        "framebuffer creation: success");

    SdlDisplayBackend display("BroTracker Terminal");

    WriteBringUpDiagnostic(
        bring_up_log,
        "SDL display initialization: start");

    if (!display.Initialize(
            framebuffer.Width(),
            framebuffer.Height()))
    {
        WriteSdlFailure(
            bring_up_log,
            "SDL display initialization: failure");
        LogError("Failed to initialize the SDL display backend.");
        return 1;
    }

    WriteBringUpDiagnostic(
        bring_up_log,
        "SDL display initialization: success");

    SDL_GameController* game_controller = nullptr;
    const int input_init_result = SDL_InitSubSystem(
        SDL_INIT_GAMECONTROLLER |
        SDL_INIT_JOYSTICK);
    const bool input_subsystems_initialized =
        input_init_result == 0;

    if (input_subsystems_initialized)
    {
        WriteBringUpDiagnostic(
            bring_up_log,
            "SDL input subsystem initialization: success");
    }
    else
    {
        WriteSdlFailure(
            bring_up_log,
            "SDL input subsystem initialization: failure");
    }

    if (input_subsystems_initialized)
    {
        const int joystick_count = SDL_NumJoysticks();

        WriteBringUpDiagnostic(
            bring_up_log,
            "detected joystick/controller count: ",
            joystick_count);

        if (joystick_count < 0)
        {
            WriteSdlFailure(
                bring_up_log,
                "joystick/controller detection: failure");
        }

        for (int device_index = 0;
             device_index < joystick_count;
             ++device_index)
        {
            if (SDL_IsGameController(device_index))
            {
                game_controller =
                    SDL_GameControllerOpen(device_index);

                if (game_controller != nullptr)
                {
                    WriteBringUpDiagnostic(
                        bring_up_log,
                        "controller open result: success, device index ",
                        device_index);
                    break;
                }

                WriteSdlFailure(
                    bring_up_log,
                    "controller open result: failure");
            }
            else
            {
                WriteBringUpDiagnostic(bring_up_log,
                    "unmapped joystick ignored; SDL GameController mapping required, device index ",
                    device_index);
            }
        }

        if (joystick_count == 0)
        {
            WriteBringUpDiagnostic(
                bring_up_log,
                "controller/joystick open result: no devices detected");
        }
        else if (game_controller == nullptr)
        {
            WriteBringUpDiagnostic(
                bring_up_log,
                "controller/joystick open result: no device opened");
        }
    }
    else
    {
        WriteBringUpDiagnostic(
            bring_up_log,
            "detected joystick/controller count: unavailable");
        WriteBringUpDiagnostic(
            bring_up_log,
            "controller/joystick open result: unavailable");
    }

    FileBrowserInput browser_input;
    ArkOSEditorInput editor_input(host_config.config.value_step_direction);
    editor_input.UseSharedExitRoute();
    auto select_controller = [&]() {
        if (!game_controller) return;
        const auto stream = SDL_GameControllerEventState(SDL_ENABLE)==SDL_ENABLE ?
            ArkOSInputStream::Controller : ArkOSInputStream::VerifiedRaw;
        SDL_JoystickEventState(SDL_ENABLE);
        editor_input.SelectController(game_controller,stream);
        browser_input.SelectController(game_controller,stream==ArkOSInputStream::VerifiedRaw);
        char guid[64];
        SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(SDL_GameControllerGetJoystick(game_controller)),guid,sizeof(guid));
        BroTracker::HostLogf(bring_up_log,BroTracker::HostLogLevel::Debug,"ArkOS input",
            "controller=%s guid=%s instance=%d stream=%s; raw fallback uses SDL button/hat bindings only",
            SDL_GameControllerName(game_controller),guid,editor_input.Device(),
            stream==ArkOSInputStream::Controller ? "controller" : "verified raw");
    };
    select_controller();
    WriteBringUpDiagnostic(bring_up_log,kArkOSEditorHints);
    LogSdlHostDiagnostics(bring_up_log);
    { // Serial is closed before diagnostic serial-release status is published.
    std::unique_ptr<listening::Mapping> audible;
    if(host_config.config.bridge_audible_test && !diagnostic.Enabled()) {
        audible=std::make_unique<listening::Mapping>();
        BroTracker::HostLogf(bring_up_log,BroTracker::HostLogLevel::Basic,"Listening",
            "evidence base=%s; control=%s; host replies are NOT audible onset",
            audible_base.empty()?"unavailable":audible_base.string().c_str(),audible->Enabled()?"available":"unavailable; launcher required");
    }
    BringUpSerial serial(bring_up_log);
    serial.EnableWaveformDiskCache(host_config.config.waveform_cache_bytes);
    if(audible) serial.SetTransportObserver([](void* context,const char* event,std::uint32_t){
        const unsigned kind=!std::strcmp(event,"START")?listening::Start:!std::strcmp(event,"CONTINUE")?listening::Continue:
            !std::strcmp(event,"PAUSE")?listening::Pause:!std::strcmp(event,"DISCONNECT")?listening::Disconnect:
            !std::strcmp(event,"RECONNECT")?listening::Reconnect:!std::strcmp(event,"ERROR")?listening::Error:listening::Stop;
        static_cast<listening::Mapping*>(context)->Publish(kind);
    },audible.get());
    std::uint32_t next_audible_observation=0;
    serial.SetAudioOutputPreference(diagnostic.Enabled()?BroTracker::AudioOutputChoice::Bridge:host_config.config.audio_output);
    serial.SetSwapChannelsPreference(host_config.config.swap_channels);
    serial.SetMidiNoteDelay(host_config.config.midi_delay_ms,host_config.config.midi_delay_ms_invalid);
    BroTracker::MidiStatusExchange midi_exchange(BroTracker::MidiRuntimeDirectory(),bring_up_log);
    serial.SetStartupPattern(host_config.config.startup_pattern);
    serial.ConfigureStartupFallback(host_config.config.new_pattern_length);
    if(host_config.config.startup_pattern_invalid)serial.SetStartupPattern("invalid.filename");
    LocalPatternEditor editor;
    BringUpControls controls(serial, bring_up_log);
    DevInputTrace dev_input_trace;
    BroTracker::SetHostTraceFile(bring_up_log);
    controls.SetConfirmLoadReplace(host_config.config.confirm_load_replace);

    WriteBringUpDiagnostic(
        bring_up_log,
        "entering event loop");

    LinuxVolumeInput volume_input;
    DiagnosticCancelInput diagnostic_cancel;
    while (!controls.Quit() && !diagnostic.Exit())
    {
        controls.Tick(SDL_GetTicks());
        warning_presentation.ObserveConnection(serial.Connected());
        serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor);
        ConfigureArkOSInputBarrier(editor_input,serial,controls);
        if(audible && serial.Playing() && SDL_GetTicks()-next_audible_observation>=1000) {
            next_audible_observation=SDL_GetTicks();const auto view=serial.PlaybackView(SDL_GetTicks());
            if(view) audible->Publish(listening::Observation,view->tempo_hundredths,view->position.tick);
        }
        diagnostic.Tick(serial,SDL_GetTicks());
        if(diagnostic.Exit()) break;
        SDL_Event event;

        while (!controls.Quit() && SDL_PollEvent(&event) != 0)
        {
            DevInputEvent input_event(dev_input_trace,bring_up_log,event,controls);
            if(event.type==SDL_WINDOWEVENT) {
                if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST){volume_input.Focus(false);controls.ReleaseInstrumentFineTune();}
                if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED)volume_input.Focus(true);
            }
            if(diagnostic.Enabled() && diagnostic_cancel.Accept(event,
                event.type==SDL_CONTROLLERBUTTONDOWN && SDL_GameControllerFromInstanceID(event.cbutton.which))) {
                RequestDiagnosticCancel("btx",event,diagnostic_status); diagnostic.Fail("cancelled"); break;
            }
            if (event.type == SDL_QUIT)
            {
                WriteBringUpDiagnostic(bring_up_log, "EXIT requested by SDL_QUIT");
                input_event.Decision("Exit");controls.Request(BringUpAction::Exit, "SDL_QUIT/display error", SDL_GetTicks());
                break;
            }
            if(diagnostic.Enabled()){input_event.Decision("diagnostic workload","blocked");continue;} // // unattended read-only workload; no edits or controller automation
            if(event.type==SDL_CONTROLLERDEVICEREMOVED && event.cdevice.which==editor_input.Device())
                controls.ReleaseInstrumentFineTune();
            if((event.type==SDL_CONTROLLERBUTTONDOWN || event.type==SDL_CONTROLLERBUTTONUP) &&
               event.cbutton.which==editor_input.Device()) {
                const auto button=event.cbutton.button;
                if(event.type==SDL_CONTROLLERBUTTONUP && button==SDL_CONTROLLER_BUTTON_DPAD_LEFT)
                    controls.ReleaseInstrumentFineTune(BringUpAction::InstrumentDecrease);
                if(event.type==SDL_CONTROLLERBUTTONUP && button==SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
                    controls.ReleaseInstrumentFineTune(BringUpAction::InstrumentIncrease);
                if(event.type==SDL_CONTROLLERBUTTONDOWN && (button==SDL_CONTROLLER_BUTTON_BACK ||
                   button==SDL_CONTROLLER_BUTTON_START || button==SDL_CONTROLLER_BUTTON_LEFTSHOULDER ||
                   button==SDL_CONTROLLER_BUTTON_RIGHTSHOULDER))controls.ReleaseInstrumentFineTune();
            }
            // Device lifecycle must be observed even when a modal consumes all input.
            if((event.type==SDL_CONTROLLERDEVICEREMOVED && event.cdevice.which==editor_input.Device()) ||
               (event.type==SDL_JOYDEVICEREMOVED && event.jdevice.which==editor_input.Device())) {
                editor_input.Select(-1);browser_input.Select(-1);
            }
            if (game_controller && editor_input.Device()<0) {
                SDL_GameControllerClose(game_controller); game_controller=nullptr;
                WriteBringUpDiagnostic(bring_up_log,"selected controller removed; held edits cancelled");
            }
            if (!game_controller && event.type==SDL_CONTROLLERDEVICEADDED && SDL_IsGameController(event.cdevice.which)) {
                game_controller=SDL_GameControllerOpen(event.cdevice.which); select_controller();
            }
            if(controls.text_entry.active)editor_input.ResetForTextEntry();
            if(browser_input.Handle(event,controls,SDL_GetTicks(),[&](int x,int y,int& fx,int& fy) {
                return display.MouseEventToFramebuffer(x,y,fx,fy);
            })){if(browser_input.ExitGestureConsumed())editor_input.ConsumeExitChord(browser_input.HeldButtons());input_event.Decision("shared browser/modal","handled-or-filtered");continue;}
            editor_input.SetPatternTrigger(game_controller &&
                SDL_GameControllerGetAxis(game_controller,SDL_CONTROLLER_AXIS_TRIGGERRIGHT)>=16384);
            LocalPatternEditor blocked_editor;
            const bool blocked=serial.UserActionsBlocked() || controls.PatternInputBlocked();
            if(blocked)editor_input.Cancel();
            auto result=editor_input.Handle(event,SDL_GetTicks(),!blocked,
                blocked || controls.PatternCellsBlocked()?blocked_editor:editor);
            if(blocked) {
                input_event.Decision("serial/screen readiness barrier","blocked");
                const auto transport=result.transport;
                const bool recovery=false;
                const bool publish=(recovery || (!controls.PatternInputBlocked() && serial.PublicationReadbackRetryAvailable())) && result.publish && !editor.Cursor().header;
                const bool restore=recovery && result.restore;
                result={};result.publish=publish;result.restore=restore;
                if(AllowArkOSBlockedTransport(transport,serial,controls))result.transport=transport;
                editor_input.Cancel();
            }
            if(result.pattern!=PatternNavigation::None) {
                input_event.Decision("PAT navigation");
                controls.BeginPatternNavigation(result.pattern,SDL_GetTicks());
            }
            if(result.mute_channel>=0) (void)serial.ToggleChannelMute(unsigned(result.mute_channel));
            if(const auto step=editor_input.TakeTempoStep()) (void)serial.StepTempo(step);
            if(result.transport!=BringUpAction::None) {
                input_event.Decision("mapped transport/action");controls.Request(result.transport,"ArkOS mapped input",SDL_GetTicks());
            }
        }
        editor_input.SetPatternTrigger(game_controller &&
            SDL_GameControllerGetAxis(game_controller,SDL_CONTROLLER_AXIS_TRIGGERRIGHT)>=16384);
        if(!editor_input.PatternNavigationHeld()) controls.EndPatternNavigation();
        if(controls.PatternCellsBlocked()) editor_input.Cancel();
        if(diagnostic.Enabled()) diagnostic_cancel.ObserveReleased(DiagnosticButtonsReleased(),SDL_GetTicks());
        if(const auto step=volume_input.Poll(SDL_GetTicks(),!diagnostic.Enabled() && serial.VolumeAvailable() && !controls.Exiting()))
            (void)serial.StepVolume(step);
        editor_input.Tick(SDL_GetTicks(),!serial.UserActionsBlocked() && !controls.PatternInputBlocked() && !controls.Exiting(),editor);
        if(const auto step=editor_input.TakeTempoStep()) (void)serial.StepTempo(step);
        serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor); // Observe edits before processing incoming recovery replies.
        controls.Tick(SDL_GetTicks()); // Fresh transport work precedes rendering.
        warning_presentation.ObserveConnection(serial.Connected());
        serial.SyncEditor(editor,SDL_GetTicks());controls.ObserveEditor(editor);
        HostPanelInformation panel{serial.Status(),
            controls.StopPending() ? (controls.Exiting() ? "STOP pending, then EXIT" : "STOP pending; please wait") :
            editor_input.Device()<0 ? "Mapped SDL controller required | waiting for controller" :
            serial.SupportsPatternTransport() ? kArkOSEditorHints : kArkOSLegacyEditorHints,
            serial.PublicationStatus(), {}, serial.MidiStatus()};
        midi_exchange.Tick(serial.MidiHealth(SDL_GetTicks()),serial.Playing()?"playing":serial.Paused()?"paused":serial.MidiRecoveryStopped()?"stopped":"unknown",BroTracker::MidiStatusExchange::Now());
        panel.midi_route_status=midi_exchange.route;panel.midi_usb_status=midi_exchange.usb;
        panel.midi_status+=std::string(" | ")+serial.MidiDelayStatus();
        controls.DescribePattern(panel);
        panel.btt_destination=serial.BttDestination();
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
        panel.transport_hints=controls.LoadSaveScreen()?std::string("Up/Down: select | A: Select/Confirm | ")+
            (controls.BrowserConfirming()?"B: Cancel":"B: Back")+" | Select+Right: Pattern | Select+Start twice (400ms): EXIT":
            "Select+Left: Load / Save | "+panel.transport_hints;
        panel.sample_waveform=&serial.SelectWaveform(panel.instrument_identity=="Sample"?panel.instrument_number:0,
            panel.instrument_number?controls.AcknowledgedSamplePath():std::string_view{});
        panel.waveform_deferred=serial.WaveformDeferred();
        if(panel.instrument_number) {
            panel.instrument_status=controls.ScreenStatus();
            panel.instrument_transport=serial.Playing()?"PLAYING":serial.Paused()?"PAUSED":serial.MidiRecoveryStopped()?"STOPPED":"";
            const char* focus_hint=panel.instrument_focus==1 && panel.instrument_load_available?"A: Browse | ":
                panel.instrument_focus==BringUpControls::RootNoteField?"Left/Right: Root Note | ":
                panel.instrument_focus==BringUpControls::FineTuneField?"Left/Right: Fine Tune | ":
                panel.instrument_focus==3?"Left/Right: Channel | ":panel.instrument_focus==2?"Left/Right: Slot | ":panel.instrument_focus==0?"Left/Right: Type | ":"";
            panel.transport_hints=std::string("D-pad U/D: Field | ")+focus_hint+
                "Select+Down: Keep | B: Roll back | Start: Play/Pause/Continue";
        }
        if(*controls.ScreenStatus())panel.publication_status=std::string(controls.ScreenStatus())+" | "+panel.publication_status;
        panel.volume_status=serial.VolumeStatus();
        if(serial.VolumeAvailable() && !volume_input.Captured())panel.volume_status+=" (OS keys)";
        panel.row_numbering=host_config.config.row_numbering;
        RenderMainScreen(framebuffer, tune, tune.patterns.front(), serial.PlaybackView(SDL_GetTicks()), &editor, panel);
        DrawHostWarning(framebuffer,serial,warning_renderer,warning_text,warning_presentation,SDL_GetTicks(),controls.Exiting());

        if(diagnostic_status) DrawDiagnosticStatus(framebuffer,diagnostic_status);
        if (!controls.Quit() && !display.Present(framebuffer))
        {
            WriteSdlFailure(
                bring_up_log,
                "event-loop framebuffer Present: failure");
            controls.Request(BringUpAction::Exit, "SDL_QUIT/display error", SDL_GetTicks());
        }

        SDL_Delay(16);
    }

    if(audible) audible->Publish(listening::Exit);
    } // BringUpControls and BringUpSerial destroyed: Linux Close() is synchronous.
    diagnostic.SerialReleased();
    if (game_controller != nullptr)
        SDL_GameControllerClose(game_controller);

    if (input_subsystems_initialized)
    {
        SDL_QuitSubSystem(
            SDL_INIT_GAMECONTROLLER |
            SDL_INIT_JOYSTICK);
    }

    WriteBringUpDiagnostic(
        bring_up_log,
        "normal shutdown");
    BroTracker::HostLog(bring_up_log,BroTracker::HostLogLevel::Basic,"Terminal","clean shutdown");

    if (owns_log)
        std::fclose(bring_up_log);

    return diagnostic.Failed()?2:0;
}
