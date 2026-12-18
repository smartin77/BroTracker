#pragma once
#include <SDL.h>
#include "ui/editor_step_input.h"
#include "ui/navigation_repeat.h"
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
};

static_assert(SDL_CONTROLLER_BUTTON_MAX <= 32, "Handheld held-state mask must cover all SDL buttons");
class ArkOSEditorInput {
public:
    explicit ArkOSEditorInput(BroTracker::ValueStepDirection direction = BroTracker::ValueStepDirection::Normal) noexcept
        : repeat_(direction),value_direction_(direction) {}
    void Select(SDL_JoystickID id, ArkOSInputStream stream = ArkOSInputStream::Controller,
                const SDL_GameControllerButtonBind* bindings = nullptr) noexcept {
        Cancel(); id_=id; stream_=stream;
        for(unsigned i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i) {
            pressed_[i]=false; bindings_[i]=bindings ? bindings[i] : SDL_GameControllerButtonBind{};
        }
        blocked_=0; focused_=true;start_pending_=chord_used_=false;
    }
    void SetActionBarrier(bool blocked,bool stop_available=false,bool recovery_available=false,bool publication_readback_available=false,bool screen_navigation_available=false,bool browser_available=false,bool instrument_cancel_available=false) noexcept {
        if(blocked!=action_barrier_) {Cancel();start_pending_=false;chord_used_=false;}
        action_barrier_=blocked;stop_available_=stop_available;recovery_available_=recovery_available;
        publication_readback_available_=publication_readback_available;screen_navigation_available_=screen_navigation_available;browser_available_=browser_available;instrument_cancel_available_=instrument_cancel_available;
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
        blocked_=0;start_pending_=chord_used_=instrument_start_=false;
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
        if(!connected || !focused_ || !editor.Ready()) {
            // EXIT is local: preserve L1+Start until release even without Teensy/session data.
            if(!focused_ || (!instrument_transport_ && !pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER])) start_pending_=false;
            Cancel(); return;
        }
        if(pressed_[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] && !navigation_.Active()) {tempo_step_=tempo_repeat_.Tick(now);return;}
        if(repeat_direction_<0) return;
        if(navigation_.Active()) {
            navigation_.Tick(now,editor);
        } else {
            if(editor.Locked()) { Cancel(); return; }
            repeat_.Tick(now,pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER],editor);
        }
    }
    ArkOSInputResult Handle(const SDL_Event& event, std::uint32_t now,
                           bool connected, LocalPatternEditor& editor) noexcept {
        if(!connected && !instrument_transport_ && !pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER])start_pending_=false;
        if(!connected || !editor.Ready() || (editor.Locked() && !navigation_.Active())) Cancel();
        if(event.type==SDL_QUIT) { Cancel(); return {BringUpAction::Exit,false}; }
        if(event.type==SDL_WINDOWEVENT) {
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) { focused_=false; start_pending_=false; Cancel(); }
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
                        if(action.transport!=BringUpAction::None)result=action;
                    }
                }
            return result;
        }
        return {};
    }
private:
    ArkOSInputResult Button(unsigned b,bool down,std::uint32_t now,bool connected,LocalPatternEditor& editor) noexcept {
        if(b>=SDL_CONTROLLER_BUTTON_MAX || pressed_[b]==down) return {};
        pressed_[b]=down;
        if(down && (b==SDL_CONTROLLER_BUTTON_BACK || b==SDL_CONTROLLER_BUTTON_LEFTSHOULDER ||
           b==SDL_CONTROLLER_BUTTON_RIGHTSHOULDER))instrument_start_=false;
        // Select must precede the direction. Shoulders retain their existing
        // channel/tempo bindings, and BACK+START retains its independent chord.
        const bool horizontal=b>=SDL_CONTROLLER_BUTTON_DPAD_UP && b<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
        if(horizontal && pressed_[SDL_CONTROLLER_BUTTON_BACK] &&
           !pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] && !pressed_[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER]) {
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
        if(instrument_fields_ && pressed_[SDL_CONTROLLER_BUTTON_BACK]) {Cancel();start_pending_=false;return {};}
        if(instrument_fields_ && down && focused_ && !pressed_[SDL_CONTROLLER_BUTTON_BACK] && !pressed_[SDL_CONTROLLER_BUTTON_START] && !pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] && !pressed_[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER]) {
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
           !pressed_[SDL_CONTROLLER_BUTTON_BACK] && !pressed_[SDL_CONTROLLER_BUTTON_START] &&
           !pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] && !pressed_[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER]) {
            Cancel();return {BringUpAction::InstrumentCancel,false};
        }
        if(action_barrier_ && browser_available_ && down && focused_ &&
           !pressed_[SDL_CONTROLLER_BUTTON_BACK] && !pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] && !pressed_[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER]) {
            const bool was_blocked=(blocked_ & (1u<<b))!=0;Cancel();
            if(!was_blocked) {
                if(b==SDL_CONTROLLER_BUTTON_DPAD_UP)return {BringUpAction::BrowserUp,false};
                if(b==SDL_CONTROLLER_BUTTON_DPAD_DOWN)return {BringUpAction::BrowserDown,false};
                if(b==SDL_CONTROLLER_BUTTON_X && wav_audition_ && !pressed_[SDL_CONTROLLER_BUTTON_START])return {BringUpAction::BrowserAudition,false};
                if(b==SDL_CONTROLLER_BUTTON_DPAD_RIGHT)return {BringUpAction::BrowserFocus,false};
                if(b==SDL_CONTROLLER_BUTTON_A)return {BringUpAction::BrowserConfirm,false};
                if(b==SDL_CONTROLLER_BUTTON_B)return {BringUpAction::BrowserBack,false};
            }
        }
        if(action_barrier_) {
            Cancel();
            // Keep existing connected STOP and explicit recovery chords, never normal actions.
            if(down && focused_ && b==SDL_CONTROLLER_BUTTON_B && stop_available_)return {BringUpAction::ResetStop,false};
            if(b==SDL_CONTROLLER_BUTTON_START) {
                if(down) {
                    start_pending_=focused_;
                    instrument_start_=focused_ && instrument_transport_ &&
                        !pressed_[SDL_CONTROLLER_BUTTON_BACK] && !pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] &&
                        !pressed_[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER];
                } else {
                    const bool exit=start_pending_ && pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER];
                    const bool toggle=start_pending_ && instrument_start_ && instrument_transport_;
                    start_pending_=instrument_start_=false;
                    if(exit)return {BringUpAction::Exit,false};
                    if(toggle)return {BringUpAction::PatternToggle,false};
                }
            }
            if(!down)blocked_ &= ~(1u<<b);
            return {};
        }
        if(b==SDL_CONTROLLER_BUTTON_START || b==SDL_CONTROLLER_BUTTON_BACK) {
            Cancel();
            if(!focused_)return {};
            if(pressed_[SDL_CONTROLLER_BUTTON_START] && pressed_[SDL_CONTROLLER_BUTTON_BACK]) {
                start_pending_=false;
                chord_used_=true;return {};
            }
            if(b==SDL_CONTROLLER_BUTTON_START) {
                if(down && !chord_used_)start_pending_=true;
                if(!down && start_pending_) {
                    start_pending_=false;
                    return {pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER]?BringUpAction::Exit:BringUpAction::PatternToggle,false};
                }
            }
            if(!pressed_[SDL_CONTROLLER_BUTTON_START] && !pressed_[SDL_CONTROLLER_BUTTON_BACK])chord_used_=false;
            return {};
        }
        const auto r1=SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        const auto left=SDL_CONTROLLER_BUTTON_DPAD_LEFT, right=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
        const auto up=SDL_CONTROLLER_BUTTON_DPAD_UP, down_button=SDL_CONTROLLER_BUTTON_DPAD_DOWN;
        if((b==r1 && down && (pressed_[up] || pressed_[down_button])) ||
           ((b==up || b==down_button) && pressed_[r1])) {
            const bool blocked = (blocked_ & (1u<<b)) != 0;
            Cancel();
            if(!down) blocked_ &= ~(1u<<b);
            if(down && connected && focused_ && editor.Ready() && pressed_[up]!=pressed_[down_button] &&
               (b==r1 || !blocked)) {
                const auto direction = pressed_[up] ? up : down_button;
                blocked_ &= ~(1u<<direction); repeat_direction_=direction;
                navigation_.Begin(pressed_[up] ? EditorAction::PreviousBeat : EditorAction::NextBeat,now,editor);
            }
            return {};
        }
        if(b==r1 || ((b==left || b==right) && pressed_[r1])) {
            Cancel(); // Also blocks held editor directions until physical release.
            if(!down && b!=r1) blocked_ &= ~(1u<<b);
            if(connected && focused_ && pressed_[r1] && pressed_[left]!=pressed_[right] && down)
                tempo_step_=tempo_repeat_.Begin(pressed_[right]?1:-1,now);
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
        const bool modifier=pressed_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER];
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
    bool wav_audition_=false;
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
    bool focused_=true,start_pending_=false,chord_used_=false;
    unsigned blocked_=0;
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
