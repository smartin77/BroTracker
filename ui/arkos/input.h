#pragma once
#include <SDL.h>
#include "ui/sdl/handheld_exit_gesture.h"
#include "ui/editor_step_input.h"
#include "ui/navigation_repeat.h"
#include "ui/pattern_navigation.h"
#include "ui/tempo_repeat.h"
#include "ui/bringup_controls.h"
#include "ui/handheld_control_hints.h"

// Names are SDL semantic controls, not physical/raw indices or S/H layouts.
// Raw fallback requires bindings obtained from the selected SDL GameController.
enum class ArkOSInputStream { Controller, VerifiedRaw };
inline bool AllowArkOSBlockedTransport(BringUpAction transport,const BringUpSerial& serial,const BringUpControls& controls) {
    return (transport==BringUpAction::PatternToggle && controls.InstrumentTransportAvailable()) ||
        (controls.InstrumentScreen() && transport>=BringUpAction::InstrumentPreviousField && transport<=BringUpAction::InstrumentActivate) || (controls.WavPicker() && (transport==BringUpAction::BrowserBack || transport==BringUpAction::BrowserCancel)) || (controls.InstrumentScreen() && transport==BringUpAction::InstrumentTypeNext) || (transport==BringUpAction::InstrumentCancel && controls.InstrumentCancellationAvailable()) || transport==BringUpAction::Exit || (transport==BringUpAction::ResetStop && serial.StopAvailable()) ||
        ((!serial.UserActionsBlocked() || serial.RecoveryMenuAvailable() || controls.RecoveryScreen() || serial.BttMismatch() || serial.BttLoadInProgress()) &&
         (transport==BringUpAction::ScreenLeft || transport==BringUpAction::ScreenRight || transport==BringUpAction::ScreenUp || transport==BringUpAction::ScreenDown ||
          (controls.BrowserInputAvailable() && transport>=BringUpAction::BrowserUp)));
}
struct ArkOSInputResult {
    BringUpAction transport = BringUpAction::None;
    bool publish = false;
    bool restore = false;
    int mute_channel = -1;
    BringUpSerial::FileAction file = BringUpSerial::FileAction::None;
    PatternNavigation pattern=PatternNavigation::None;
};

inline PatternNavigation MapArkOSPatternNavigation(unsigned button,bool right_trigger) noexcept {
    if(!right_trigger) return PatternNavigation::None;
    switch(button) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return PatternNavigationDirection(false,false);
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return PatternNavigationDirection(true,false);
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return PatternNavigationDirection(false,true);
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return PatternNavigationDirection(true,true);
    default: return PatternNavigation::None;
    }
}

static_assert(SDL_CONTROLLER_BUTTON_MAX <= 32, "Handheld held-state mask must cover all SDL buttons");
class ArkOSEditorInput {
public:
    explicit ArkOSEditorInput(BroTracker::ValueStepDirection direction = BroTracker::ValueStepDirection::Normal) noexcept
        : repeat_(direction),value_direction_(direction) {}
    // Production shares the browser/modal detector, which observes every event first.
    void UseSharedExitRoute() noexcept { shared_exit_route_=true; }
    void Select(SDL_JoystickID id, ArkOSInputStream stream = ArkOSInputStream::Controller,
                const SDL_GameControllerButtonBind* bindings = nullptr) noexcept {
        Cancel(); exit_gesture_.SelectDevice(); id_=id; stream_=stream;
        for(unsigned i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i) {
            pressed_[i]=false; bindings_[i]=bindings ? bindings[i] : SDL_GameControllerButtonBind{};
        }
        blocked_=consumed_blocked_=0; focused_=true;start_pending_=false;
        pattern_trigger_=false;pattern_direction_=-1;
    }
    void SetActionBarrier(bool blocked,bool stop_available=false,bool recovery_available=false,bool publication_readback_available=false,bool screen_navigation_available=false,bool browser_available=false,bool instrument_cancel_available=false) noexcept {
        if(blocked!=action_barrier_) {Cancel();start_pending_=false;}
        action_barrier_=blocked;stop_available_=stop_available;recovery_available_=recovery_available;
        publication_readback_available_=publication_readback_available;screen_navigation_available_=screen_navigation_available;browser_available_=browser_available;instrument_cancel_available_=instrument_cancel_available;
    }
    void SetPatternTrigger(bool held) noexcept {
        if(pattern_trigger_!=held) {
            Cancel();
            pattern_direction_=-1;
        }
        pattern_trigger_=held;
    }
    bool PatternNavigationHeld() const noexcept {
        return focused_ && pattern_trigger_ && pattern_direction_>=0 && Held(unsigned(pattern_direction_)) &&
            !Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) && !Held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) &&
            !Held(SDL_CONTROLLER_BUTTON_BACK) && !Held(SDL_CONTROLLER_BUTTON_START);
    }
    void SetWavAudition(bool enabled)noexcept {wav_audition_=enabled;}
    void SetInstrumentFields(bool enabled)noexcept {instrument_fields_=enabled;}
    void SetInstrumentTransport(bool enabled)noexcept {
        if(enabled!=instrument_transport_)instrument_start_=false;
        instrument_transport_=enabled;
    }
    // Shared modal input owns these presses/releases; discard old chord/repeat state.
    void ResetForTextEntry() noexcept {
        Cancel();for(auto& pressed:pressed_)pressed=false;
        blocked_=consumed_blocked_=0;start_pending_=instrument_start_=false;
    }
    // Observe the shared route's physical snapshot without dispatching actions.
    // Released buttons clear their barriers; held buttons require a fresh release.
    void ConsumeExitChord(std::uint32_t held) noexcept {
        Cancel();start_pending_=instrument_start_=false;
        consumed_blocked_=held;
        blocked_&=held;
        for(unsigned b=0;b<SDL_CONTROLLER_BUTTON_MAX;++b)pressed_[b]=(held & (1u<<b))!=0;
    }
    SDL_JoystickID Device() const noexcept { return id_; }
    void SelectController(SDL_GameController* controller, ArkOSInputStream stream) noexcept {
        SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
        for(unsigned i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i)
            bindings[i]=SDL_GameControllerGetBindForButton(controller,static_cast<SDL_GameControllerButton>(i));
        Select(SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller)),stream,bindings);
    }
    int TakeTempoStep() noexcept {const auto step=tempo_step_;tempo_step_=0;return step;}
    void Cancel() noexcept {
        tempo_repeat_.Cancel(); tempo_step_=0;
        repeat_.Cancel(); navigation_.Cancel(); repeat_direction_=-1;
        for(unsigned b=SDL_CONTROLLER_BUTTON_DPAD_UP;b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;++b)
            if(pressed_[b]) blocked_|=1u<<b;
    }
    void Tick(std::uint32_t now, bool connected, LocalPatternEditor& editor) noexcept {
        ObservePage(editor);
        if(!connected || !focused_ || !editor.Ready()) {
            // Exit detection is local and remains available without Teensy/session data.
            if(!focused_ || (!instrument_transport_ && !Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER))) start_pending_=false;
            Cancel(); return;
        }
        if(Held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) && !navigation_.Active()) {tempo_step_=tempo_repeat_.Tick(now);return;}
        if(repeat_direction_<0) return;
        if(navigation_.Active()) {
            navigation_.Tick(now,editor);
        } else {
            if(editor.Locked()) { Cancel(); return; }
            repeat_.Tick(now,Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER),editor);
        }
    }
    ArkOSInputResult Handle(const SDL_Event& event, std::uint32_t now,
                           bool connected, LocalPatternEditor& editor) noexcept {
        ObservePage(editor);
        if(!connected && !instrument_transport_ && !Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER))start_pending_=false;
        if(!connected || !editor.Ready() || (editor.Locked() && !navigation_.Active())) Cancel();
        if(event.type==SDL_QUIT) { Cancel(); return {BringUpAction::Exit,false}; }
        if(event.type==SDL_WINDOWEVENT) {
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) { focused_=false; start_pending_=false; exit_gesture_.Reset(); Cancel(); }
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED) focused_=true;
            return {};
        }
        if((event.type==SDL_CONTROLLERDEVICEREMOVED && event.cdevice.which==id_) ||
           (event.type==SDL_JOYDEVICEREMOVED && event.jdevice.which==id_)) { Select(-1); return {}; }
        if(id_<0) return {};
        if(stream_==ArkOSInputStream::Controller) {
            if((event.type!=SDL_CONTROLLERBUTTONDOWN && event.type!=SDL_CONTROLLERBUTTONUP) || event.cbutton.which!=id_) return {};
            return Button(event.cbutton.button,event.type==SDL_CONTROLLERBUTTONDOWN,now,connected,editor);
        }
        // Exactly one input stream: controller duplicates and raw axes are ignored.
        if((event.type==SDL_JOYBUTTONDOWN || event.type==SDL_JOYBUTTONUP) && event.jbutton.which==id_) {
            for(unsigned b=0;b<SDL_CONTROLLER_BUTTON_MAX;++b)
                if(bindings_[b].bindType==SDL_CONTROLLER_BINDTYPE_BUTTON && bindings_[b].value.button==event.jbutton.button)
                    return Button(b,event.type==SDL_JOYBUTTONDOWN,now,connected,editor);
        }
        if(event.type==SDL_JOYHATMOTION && event.jhat.which==id_) {
            ArkOSInputResult result;
            // Release old hat directions before arming new ones (e.g. Down->Up).
            for(const bool down : {false,true})
                for(unsigned b=SDL_CONTROLLER_BUTTON_DPAD_UP;b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;++b) {
                    const auto binding=bindings_[b];
                    if(binding.bindType!=SDL_CONTROLLER_BINDTYPE_HAT) continue;
                    if(binding.value.hat.hat!=event.jhat.hat) continue;
                    const bool desired=(event.jhat.value & binding.value.hat.hat_mask)!=0;
                    if(desired==down) {
                        const auto action=Button(b,down,now,connected,editor);
                        if(action.transport!=BringUpAction::None || action.pattern!=PatternNavigation::None)result=action;
                    }
                }
            return result;
        }
        return {};
    }
private:
    void ObservePage(const LocalPatternEditor& editor) noexcept {
        if(page_revision_!=editor.PageRevision()) {
            if(repeat_direction_>=0 && !navigation_.Active()) Cancel();
            page_revision_=editor.PageRevision();
        }
    }
    std::uint32_t page_revision_=0;
    bool Held(unsigned button) const noexcept {
        return pressed_[button] && !(consumed_blocked_ & (1u<<button));
    }
    ArkOSInputResult Button(unsigned b,bool down,std::uint32_t now,bool connected,LocalPatternEditor& editor) noexcept {
        if(b>=SDL_CONTROLLER_BUTTON_MAX || pressed_[b]==down) return {};
        pressed_[b]=down;
        if(!shared_exit_route_) {
            const auto gesture=exit_gesture_.Button(b,down,now,focused_);
            if(gesture.consumed) {Cancel();start_pending_=instrument_start_=false;return {gesture.exit?BringUpAction::Exit:BringUpAction::None,false};}
        }
        if(consumed_blocked_ & (1u<<b)) {
            if(!down) {consumed_blocked_&=~(1u<<b);blocked_&=~(1u<<b);}
            return {};
        }
        if(down && (b==SDL_CONTROLLER_BUTTON_BACK || b==SDL_CONTROLLER_BUTTON_LEFTSHOULDER ||
           b==SDL_CONTROLLER_BUTTON_RIGHTSHOULDER))instrument_start_=false;
        // Select must precede the direction. Shoulders retain their existing
        // channel/tempo bindings; exit chords are consumed before this route.
        const bool horizontal=b>=SDL_CONTROLLER_BUTTON_DPAD_UP && b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
        if(horizontal && Held(SDL_CONTROLLER_BUTTON_BACK) &&
           !Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) && !Held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) {
            const bool was_blocked=(blocked_ & (1u<<b))!=0;
            const auto opposite=b==SDL_CONTROLLER_BUTTON_DPAD_LEFT?SDL_CONTROLLER_BUTTON_DPAD_RIGHT:b==SDL_CONTROLLER_BUTTON_DPAD_RIGHT?SDL_CONTROLLER_BUTTON_DPAD_LEFT:b==SDL_CONTROLLER_BUTTON_DPAD_UP?SDL_CONTROLLER_BUTTON_DPAD_DOWN:SDL_CONTROLLER_BUTTON_DPAD_UP;
            Cancel();
            if(!down)blocked_ &= ~(1u<<b);
            if(down && !was_blocked && !pressed_[opposite] && focused_ &&
               (screen_navigation_available_ || (!action_barrier_ && connected && editor.Ready())))
                if(instrument_fields_ && b!=SDL_CONTROLLER_BUTTON_DPAD_DOWN)return {};
                else return {b==SDL_CONTROLLER_BUTTON_DPAD_LEFT?BringUpAction::ScreenLeft:b==SDL_CONTROLLER_BUTTON_DPAD_RIGHT?BringUpAction::ScreenRight:b==SDL_CONTROLLER_BUTTON_DPAD_UP?BringUpAction::ScreenUp:BringUpAction::ScreenDown,false};
            return {};
        }
        if(instrument_fields_ && Held(SDL_CONTROLLER_BUTTON_BACK)) {Cancel();start_pending_=false;return {};}
        if(instrument_fields_ && down && focused_ && !Held(SDL_CONTROLLER_BUTTON_BACK) && !Held(SDL_CONTROLLER_BUTTON_START) && !Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) && !Held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) {
            if(b>=SDL_CONTROLLER_BUTTON_DPAD_UP && b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
                Cancel();
                if(b==SDL_CONTROLLER_BUTTON_DPAD_UP)return {BringUpAction::InstrumentPreviousField,false};
                if(b==SDL_CONTROLLER_BUTTON_DPAD_DOWN)return {BringUpAction::InstrumentNextField,false};
                if(b==SDL_CONTROLLER_BUTTON_DPAD_LEFT)return {BringUpAction::InstrumentDecrease,false};
                if(b==SDL_CONTROLLER_BUTTON_DPAD_RIGHT)return {BringUpAction::InstrumentIncrease,false};
            }
            if(b==SDL_CONTROLLER_BUTTON_A){Cancel();return {BringUpAction::InstrumentActivate,false};}
        }
        if(instrument_cancel_available_ && b==SDL_CONTROLLER_BUTTON_B && down && focused_ &&
           !Held(SDL_CONTROLLER_BUTTON_BACK) && !Held(SDL_CONTROLLER_BUTTON_START) &&
           !Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) && !Held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) {
            Cancel();return {BringUpAction::InstrumentCancel,false};
        }
        if(action_barrier_ && browser_available_ && down && focused_ &&
           !Held(SDL_CONTROLLER_BUTTON_BACK) && !Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) && !Held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) {
            const bool was_blocked=(blocked_ & (1u<<b))!=0;Cancel();
            if(!was_blocked) {
                if(b==SDL_CONTROLLER_BUTTON_DPAD_UP)return {BringUpAction::BrowserUp,false};
                if(b==SDL_CONTROLLER_BUTTON_DPAD_DOWN)return {BringUpAction::BrowserDown,false};
                if(b==SDL_CONTROLLER_BUTTON_X && wav_audition_ && !Held(SDL_CONTROLLER_BUTTON_START))return {BringUpAction::BrowserAudition,false};
                if(b==SDL_CONTROLLER_BUTTON_DPAD_RIGHT)return {BringUpAction::BrowserFocus,false};
                if(b==SDL_CONTROLLER_BUTTON_A)return {BringUpAction::BrowserConfirm,false};
                if(b==SDL_CONTROLLER_BUTTON_B)return {BringUpAction::BrowserBack,false};
            }
        }
        if(action_barrier_) {
            if(down && b>=SDL_CONTROLLER_BUTTON_DPAD_UP && b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
                pattern_direction_=-1;
            Cancel();
            // Keep existing connected STOP and explicit recovery chords, never normal actions.
            if(down && focused_ && b==SDL_CONTROLLER_BUTTON_B && stop_available_)return {BringUpAction::ResetStop,false};
            if(b==SDL_CONTROLLER_BUTTON_START) {
                if(down) {
                    start_pending_=focused_;
                    instrument_start_=focused_ && instrument_transport_ &&
                        !Held(SDL_CONTROLLER_BUTTON_BACK) && !Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) &&
                        !Held(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
                } else {
                    const bool toggle=start_pending_ && instrument_start_ && instrument_transport_;
                    start_pending_=instrument_start_=false;
                    if(toggle)return {BringUpAction::PatternToggle,false};
                }
            }
            if(!down)blocked_ &= ~(1u<<b);
            return {};
        }
        if(b==SDL_CONTROLLER_BUTTON_START || b==SDL_CONTROLLER_BUTTON_BACK) {
            Cancel();
            if(!focused_)return {};
            if(b==SDL_CONTROLLER_BUTTON_START) {
                if(down)start_pending_=true;
                if(!down && start_pending_) {
                    start_pending_=false;
                    return {Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)?BringUpAction::None:BringUpAction::PatternToggle,false};
                }
            }
            return {};
        }
        const auto r1=SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        const auto left=SDL_CONTROLLER_BUTTON_DPAD_LEFT, right=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
        const auto up=SDL_CONTROLLER_BUTTON_DPAD_UP, down_button=SDL_CONTROLLER_BUTTON_DPAD_DOWN;
        if((b==r1 && down && (Held(up) || Held(down_button))) ||
           ((b==up || b==down_button) && Held(r1))) {
            const bool blocked = (blocked_ & (1u<<b)) != 0;
            Cancel();
            if(!down) blocked_ &= ~(1u<<b);
            if(down && connected && focused_ && editor.Ready() && Held(up)!=Held(down_button) &&
               (b==r1 || !blocked)) {
                const auto direction = Held(up) ? up : down_button;
                blocked_ &= ~(1u<<direction); repeat_direction_=direction;
                navigation_.Begin(Held(up) ? EditorAction::PreviousBeat : EditorAction::NextBeat,now,editor);
            }
            return {};
        }
        if(b==r1 || ((b==left || b==right) && Held(r1))) {
            Cancel(); // Also blocks held editor directions until physical release.
            if(!down && b!=r1) blocked_ &= ~(1u<<b);
            if(connected && focused_ && Held(r1) && Held(left)!=Held(right) && down)
                tempo_step_=tempo_repeat_.Begin(Held(right)?1:-1,now);
            return {};
        }
        const bool direction=b>=SDL_CONTROLLER_BUTTON_DPAD_UP && b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
        if(!down) {
            blocked_ &= ~(1u<<b);
            if(b==SDL_CONTROLLER_BUTTON_LEFTSHOULDER || repeat_direction_==static_cast<int>(b)) Cancel();
            return {};
        }
        if(b==SDL_CONTROLLER_BUTTON_LEFTSHOULDER) { Cancel(); return {}; }
        if(!focused_) { if(direction) blocked_|=1u<<b; return {}; }
        const bool modifier=Held(SDL_CONTROLLER_BUTTON_LEFTSHOULDER);
        if(direction && pattern_trigger_ && !modifier && !Held(SDL_CONTROLLER_BUTTON_BACK) &&
           !instrument_fields_ && !Held(SDL_CONTROLLER_BUTTON_START)) {
            const bool was_blocked=(blocked_ & (1u<<b))!=0;
            Cancel();
            ArkOSInputResult result;
            if(connected && !was_blocked) {
                result.pattern=MapArkOSPatternNavigation(b,true);
                pattern_direction_=static_cast<int>(b);
            }
            return result;
        }
        if(direction) {
            const unsigned opposite=b==SDL_CONTROLLER_BUTTON_DPAD_UP ? SDL_CONTROLLER_BUTTON_DPAD_DOWN :
                b==SDL_CONTROLLER_BUTTON_DPAD_DOWN ? SDL_CONTROLLER_BUTTON_DPAD_UP :
                b==SDL_CONTROLLER_BUTTON_DPAD_LEFT ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT : SDL_CONTROLLER_BUTTON_DPAD_LEFT;
            if(pressed_[opposite]) { Cancel(); blocked_|=(1u<<b)|(1u<<opposite); return {}; }
            if(blocked_ & (1u<<b)) return {};
            if(!connected || !editor.Ready()) { blocked_|=1u<<b; return {}; }
            if(modifier && (b==SDL_CONTROLLER_BUTTON_DPAD_UP || b==SDL_CONTROLLER_BUTTON_DPAD_DOWN)) {
                if(editor.Locked()) { blocked_|=1u<<b; return {}; }
                Cancel();
                // Cancel blocks already-held directions; this new physical edge is armed.
                blocked_ &= ~(1u<<b); repeat_direction_=static_cast<int>(b);
                repeat_.Begin(b==SDL_CONTROLLER_BUTTON_DPAD_UP ? EditorAction::Increment : EditorAction::Decrement,now,editor);
            } else {
                Cancel();
                const auto action=b==SDL_CONTROLLER_BUTTON_DPAD_UP ? EditorAction::Up :
                    b==SDL_CONTROLLER_BUTTON_DPAD_DOWN ? EditorAction::Down :
                    b==SDL_CONTROLLER_BUTTON_DPAD_LEFT ? (modifier ? EditorAction::PreviousChannel : EditorAction::Left) :
                    (modifier ? EditorAction::NextChannel : EditorAction::Right);
                blocked_ &= ~(1u<<b); repeat_direction_=static_cast<int>(b);
                navigation_.Begin(action,now,editor);
            }
            return {};
        }
        if(b==SDL_CONTROLLER_BUTTON_B) { Cancel(); return {BringUpAction::ResetStop,false}; }
        if(b==SDL_CONTROLLER_BUTTON_A && editor.Ready() && editor.Cursor().header) {Cancel();return {BringUpAction::None,false,false,int(editor.Cursor().channel)};}
        if(b==SDL_CONTROLLER_BUTTON_A) {Cancel();return {};}
        if(modifier && (b==SDL_CONTROLLER_BUTTON_X || b==SDL_CONTROLLER_BUTTON_Y)) {Cancel();return {};}
        if(b==SDL_CONTROLLER_BUTTON_X && !modifier && connected) { Cancel(); editor.Apply(EditorAction::NoteOff); }
        if(b==SDL_CONTROLLER_BUTTON_Y && connected) { Cancel(); editor.Apply(modifier ? EditorAction::Restore : EditorAction::Clear); return {BringUpAction::None,false,modifier}; }
        return {};
    }
    HandheldExitGesture exit_gesture_;
    bool shared_exit_route_=false;
    bool wav_audition_=false,pattern_trigger_=false;
    int pattern_direction_=-1;
    bool instrument_fields_=false,instrument_transport_=false,instrument_start_=false;
    BroTracker::ValueStepDirection value_direction_;
    bool action_barrier_=false,stop_available_=false,recovery_available_=false;
    bool publication_readback_available_=false,screen_navigation_available_=false,browser_available_=false,instrument_cancel_available_=false;
    TempoRepeat tempo_repeat_; int tempo_step_=0;
    EditorStepInput repeat_;
    NavigationRepeat navigation_;
    SDL_JoystickID id_=-1;
    ArkOSInputStream stream_=ArkOSInputStream::Controller;
    SDL_GameControllerButtonBind bindings_[SDL_CONTROLLER_BUTTON_MAX]{};
    bool pressed_[SDL_CONTROLLER_BUTTON_MAX]{};
    bool focused_=true,start_pending_=false;
    unsigned blocked_=0;
    std::uint32_t consumed_blocked_=0;
    int repeat_direction_=-1;
};

// Keep the production barrier setup available to input integration tests.
inline void ConfigureArkOSInputBarrier(ArkOSEditorInput& input,const BringUpSerial& serial,const BringUpControls& controls) {
    input.SetWavAudition(controls.WavPicker() && !controls.ReplacementConfirming());
    input.SetInstrumentFields(controls.InstrumentScreen() && !controls.WavPicker());
    input.SetInstrumentTransport(controls.InstrumentTransportAvailable());
    input.SetActionBarrier(serial.UserActionsBlocked() || controls.PatternInputBlocked(),serial.StopAvailable(),
        !controls.PatternInputBlocked() && serial.ReconnectRecoveryActionsAvailable(),
        !controls.PatternInputBlocked() && serial.PublicationReadbackRetryAvailable(),
        (!serial.UserActionsBlocked() && controls.PatternInputBlocked()) || serial.RecoveryMenuAvailable() || controls.RecoveryScreen() || serial.BttMismatch(),
        (!serial.UserActionsBlocked() || controls.RecoveryScreen() || controls.WavPicker() || serial.BttMismatch() || serial.BttLoadInProgress()) && controls.BrowserInputAvailable(),controls.InstrumentCancellationAvailable());
}
