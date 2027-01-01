#pragma once
#include <SDL.h>
#include "ui/bringup_controls.h"
#include "ui/local_pattern_editor.h"
#include "ui/editor_step_input.h"
#include "ui/navigation_repeat.h"
#include "ui/pattern_navigation.h"
#include "ui/tempo_repeat.h"
// Shared by the blocked main-loop path and fake-transport input integration tests.
inline bool AllowWindowsBlockedAction(BringUpAction action,const BringUpSerial& serial,const BringUpControls& controls) {
    return action==BringUpAction::Exit || action==BringUpAction::ResetStop ||
        (action==BringUpAction::PatternToggle && controls.InstrumentTransportAvailable()) ||
        (action==BringUpAction::InstrumentCancel && controls.InstrumentCancellationAvailable()) ||
        (controls.InstrumentScreen() && action>=BringUpAction::InstrumentSample && action<=BringUpAction::InstrumentActivate) ||
          ((!serial.UserActionsBlocked() || serial.RecoveryMenuAvailable() || controls.RecoveryScreen() || serial.BttMismatch()) &&
         (action==BringUpAction::ScreenLeft || action==BringUpAction::ScreenRight || action==BringUpAction::ScreenUp || action==BringUpAction::ScreenDown));
}
inline BringUpAction MapWindowsBrowserAction(const SDL_Event& event) {
    if(event.type!=SDL_KEYDOWN || event.key.repeat || (event.key.keysym.mod&(KMOD_CTRL|KMOD_SHIFT|KMOD_ALT|KMOD_GUI)))return BringUpAction::None;
    switch(event.key.keysym.sym) {
    case SDLK_p:return BringUpAction::BrowserAudition;
    case SDLK_RIGHT:return BringUpAction::BrowserFocus;
    case SDLK_UP:return BringUpAction::BrowserUp;case SDLK_DOWN:return BringUpAction::BrowserDown;
    case SDLK_RETURN:case SDLK_KP_ENTER:return BringUpAction::BrowserConfirm;
    case SDLK_BACKSPACE:return BringUpAction::BrowserBack;
    case SDLK_ESCAPE:return BringUpAction::BrowserCancel;default:return BringUpAction::None;
    }
}
inline BringUpAction MapWindowsInstrumentAction(const SDL_Event& event,BroTracker::ValueStepDirection direction=BroTracker::ValueStepDirection::Normal) {
    (void)direction; // Pattern value-step preference does not reverse Instrument Left/Right.
    if(event.type!=SDL_KEYDOWN || event.key.repeat)return BringUpAction::None;
    const auto key=event.key.keysym.sym;const auto mods=event.key.keysym.mod;
    if(mods&KMOD_CTRL)return key==SDLK_DOWN && !(mods&(KMOD_SHIFT|KMOD_ALT|KMOD_GUI))?BringUpAction::ScreenDown:BringUpAction::None;
    if(mods&(KMOD_ALT|KMOD_GUI))return BringUpAction::None;
    if(key==SDLK_TAB)return mods&KMOD_SHIFT?BringUpAction::InstrumentPreviousField:BringUpAction::InstrumentNextField;
    if(mods&KMOD_SHIFT)return BringUpAction::None;
    if(key==SDLK_UP)return BringUpAction::InstrumentPreviousField;
    if(key==SDLK_DOWN)return BringUpAction::InstrumentNextField;
    if(key==SDLK_LEFT)return BringUpAction::InstrumentDecrease;
    if(key==SDLK_RIGHT)return BringUpAction::InstrumentIncrease;
    if(key==SDLK_RETURN || key==SDLK_KP_ENTER)return BringUpAction::InstrumentActivate;
    return BringUpAction::None;
}
// Retired legacy file/publication shortcuts deliberately map to no action.
inline bool MapWindowsPublish(const SDL_Event&) {return false;}
inline BringUpSerial::FileAction MapWindowsFile(const SDL_Event&) {return BringUpSerial::FileAction::None;}
inline PatternNavigation MapWindowsPatternNavigation(SDL_Keycode key,SDL_Keymod modifiers) noexcept {
    if((modifiers&(KMOD_CTRL|KMOD_ALT|KMOD_GUI|KMOD_SHIFT)) || (key!=SDLK_PAGEUP && key!=SDLK_PAGEDOWN))
        return PatternNavigation::None;
    return PatternNavigationDirection(key==SDLK_PAGEDOWN);
}
// The shared controls own Stopped and Playing admission and activation.
inline PatternNavigation RouteWindowsPatternNavigation(const SDL_Event& event,bool paused) noexcept {
    if(event.type!=SDL_KEYDOWN || paused) return PatternNavigation::None;
    return MapWindowsPatternNavigation(event.key.keysym.sym,
        static_cast<SDL_Keymod>(event.key.keysym.mod));
}
constexpr unsigned kWindowsPatternModifiers=KMOD_SHIFT|KMOD_ALT|KMOD_CTRL|KMOD_GUI;
inline bool EndsWindowsPatternNavigation(const SDL_Event& event,SDL_Keycode key,unsigned modifiers) noexcept {
    if(event.type==SDL_WINDOWEVENT) return event.window.event==SDL_WINDOWEVENT_FOCUS_LOST;
    if(event.type!=SDL_KEYDOWN && event.type!=SDL_KEYUP) return false;
    const auto event_key=event.key.keysym.sym;
    return (event.key.keysym.mod&kWindowsPatternModifiers)!=modifiers ||
        (event.type==SDL_KEYUP && event_key==key) ||
        (event.type==SDL_KEYDOWN && !event.key.repeat && event_key!=key &&
            (event_key==SDLK_PAGEUP || event_key==SDLK_PAGEDOWN));
}
// Ignore OS repeat: at most one editor action per physical key press.
inline EditorAction MapWindowsEditorAction(const SDL_Event& event) {
    if (event.type != SDL_KEYDOWN || event.key.repeat ||
        (event.key.keysym.mod & (KMOD_CTRL | KMOD_GUI))) return EditorAction::None;
    if(event.key.keysym.mod & KMOD_ALT) {
        if(event.key.keysym.mod & KMOD_SHIFT) return EditorAction::None;
        if(event.key.keysym.sym==SDLK_UP) return EditorAction::Increment;
        if(event.key.keysym.sym==SDLK_DOWN) return EditorAction::Decrement;
        return EditorAction::None;
    }
    if (event.key.keysym.sym == SDLK_TAB)
        return event.key.keysym.mod & KMOD_SHIFT ? EditorAction::PreviousChannel : EditorAction::NextChannel;
    if (event.key.keysym.mod & KMOD_SHIFT) {
        if (event.key.keysym.sym == SDLK_UP) return EditorAction::PreviousBeat;
        if (event.key.keysym.sym == SDLK_DOWN) return EditorAction::NextBeat;
        return EditorAction::None;
    }
    switch (event.key.keysym.sym) {
    case SDLK_UP: return EditorAction::Up;
    case SDLK_DOWN: return EditorAction::Down;
    case SDLK_LEFT: return EditorAction::Left;
    case SDLK_RIGHT: return EditorAction::Right;
    case SDLK_o: return EditorAction::NoteOff;
    case SDLK_DELETE: return EditorAction::Clear;
    default: return EditorAction::None;
    }
}
class WindowsEditorInput {
public:
    explicit WindowsEditorInput(BroTracker::ValueStepDirection direction=BroTracker::ValueStepDirection::Normal) noexcept : repeat_(direction) {}
    void Cancel() noexcept {
        repeat_.Cancel(); navigation_.Cancel(); active_=-1; value_active_=false;
        for(unsigned i=0;i<5;++i) if(pressed_[i]) blocked_[i]=true;
    }
    bool Handle(const SDL_Event& event, std::uint32_t now, LocalPatternEditor& editor) noexcept {
        ObserveEditorContext(editor);
        if(!editor.Ready() || (editor.Locked() && !navigation_.Active()) || MapWindowsPublish(event)) Cancel();
        if(event.type==SDL_QUIT) { Cancel(); return false; }
        if(event.type==SDL_WINDOWEVENT) {
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) { focused_=false; Cancel(); }
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED) focused_=true;
            return false;
        }
        if(event.type!=SDL_KEYDOWN && event.type!=SDL_KEYUP) return false;
        const auto mods=std::uint16_t(event.key.keysym.mod & (KMOD_CTRL|KMOD_ALT|KMOD_GUI|KMOD_SHIFT));
        if(mods!=modifiers_) { Cancel(); modifiers_=mods; }
        const int index=Index(event.key.keysym.sym);
        if(event.type==SDL_KEYUP) {
            if(index>=0) { pressed_[index]=false; blocked_[index]=false; if(active_==index) Cancel(); }
            return false;
        }
        if(event.key.repeat) return false;
        if(index>=0) pressed_[index]=true;
        const auto action=MapWindowsEditorAction(event);
        if(action==EditorAction::None) { Cancel(); return false; }
        if(!focused_ || !editor.Ready()) { Cancel(); return true; }
        if(index>=0) {
            const bool value=action==EditorAction::Increment || action==EditorAction::Decrement;
            const int opposite=index<4 && !value ? (index^1) : -1;
            if(opposite>=0 && pressed_[opposite]) { Cancel(); return true; }
            if(blocked_[index]) return true;
            Cancel(); blocked_[index]=false; active_=index;
            if(action==EditorAction::Increment || action==EditorAction::Decrement) {
                if(editor.Locked()) { Cancel(); return true; }
                value_active_=true;repeat_.Begin(action,now,editor);
            } else navigation_.Begin(action,now,editor);
        } else { Cancel(); editor.Apply(action); }
        return true;
    }
    void Tick(std::uint32_t now, SDL_Keymod modifiers, LocalPatternEditor& editor) noexcept {
        ObserveEditorContext(editor);
        const auto mods=std::uint16_t(modifiers & (KMOD_CTRL|KMOD_ALT|KMOD_GUI|KMOD_SHIFT));
        if(mods!=modifiers_) { Cancel(); modifiers_=mods; }
        if(!focused_ || !editor.Ready()) { Cancel(); return; }
        if(navigation_.Active()) navigation_.Tick(now,editor);
        else if(editor.Locked()) Cancel();
        else repeat_.Tick(now,true,editor);
    }
private:
    void ObserveEditorContext(const LocalPatternEditor& editor) noexcept {
        if(context_revision_!=editor.ContextRevision()) {
            if(value_active_) Cancel();
            context_revision_=editor.ContextRevision();
        }
    }
    std::uint32_t context_revision_=0;
    bool value_active_=false;
    static int Index(SDL_Keycode key) noexcept {
        switch(key) {
        case SDLK_UP:return 0; case SDLK_DOWN:return 1;
        case SDLK_LEFT:return 2; case SDLK_RIGHT:return 3;
        case SDLK_TAB:return 4;
        default:return -1;
        }
    }
    EditorStepInput repeat_;
    NavigationRepeat navigation_;
    bool pressed_[5]{},blocked_[5]{};
    int active_=-1;
    std::uint16_t modifiers_=0;
    bool focused_=true;
};
inline BringUpAction MapWindowsAction(const SDL_Event& event) {
    if (event.type == SDL_QUIT) return BringUpAction::Exit;
    if (event.type != SDL_KEYDOWN || event.key.repeat) return BringUpAction::None;
    const auto key = event.key.keysym.sym;
    const auto modifiers = event.key.keysym.mod;
    if (key == SDLK_x && (modifiers & KMOD_CTRL)) return BringUpAction::Exit;
    if((modifiers & KMOD_CTRL) && !(modifiers & (KMOD_SHIFT|KMOD_ALT|KMOD_GUI))) {
        if(key==SDLK_UP)return BringUpAction::ScreenUp;
        if(key==SDLK_DOWN)return BringUpAction::ScreenDown;
        if(key==SDLK_LEFT)return BringUpAction::ScreenLeft;
        if(key==SDLK_RIGHT)return BringUpAction::ScreenRight;
    }
    if (modifiers & (KMOD_CTRL | KMOD_ALT | KMOD_GUI)) return BringUpAction::None;
    if (key == SDLK_SPACE) return BringUpAction::PatternToggle;
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER) return BringUpAction::ResetStop;
    return BringUpAction::None;
}

class WindowsTempoInput {
public:
    void Cancel() noexcept { step_=0; repeat_.Cancel(); for(unsigned i=0;i<2;++i) if(held_[i]) blocked_[i]=true; }
    bool Handle(const SDL_Event& event,std::uint32_t now,bool available) noexcept {
        if(!available) Cancel();
        if(event.type==SDL_WINDOWEVENT) {
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {focused_=false;Cancel();}
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED) focused_=true;
        }
        if(event.type!=SDL_KEYDOWN && event.type!=SDL_KEYUP) return false;
        int index=event.key.keysym.sym==SDLK_KP_MINUS?0:event.key.keysym.sym==SDLK_KP_PLUS?1:-1;
        if(index<0) return false;
        if(event.type==SDL_KEYUP) {held_[index]=blocked_[index]=false;repeat_.Cancel();return true;}
        if(event.key.repeat || held_[index]) return true;
        held_[index]=true;
        if(held_[1-index]) {Cancel();return true;}
        if(available && focused_ && !blocked_[index]) step_=repeat_.Begin(index?1:-1,now);
        return true;
    }
    int TakeStep() noexcept {const auto step=step_;step_=0;return step;}
    int Tick(std::uint32_t now,bool available) noexcept {if(!available || !focused_) {Cancel();return 0;} return repeat_.Tick(now);}
private:
    TempoRepeat repeat_; bool held_[2]{},blocked_[2]{},focused_=true; int step_=0;
};

class WindowsHeaderInput {
public:
    int Handle(const SDL_Event& event,int x,int y,bool mapped,const LocalPatternEditor* editor=nullptr) noexcept {
        if(event.type==SDL_WINDOWEVENT) {
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {focused_=false;}
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED) focused_=true;
            return -1;
        }
        if(event.type==SDL_KEYDOWN || event.type==SDL_KEYUP) {
            const int key=event.key.keysym.sym==SDLK_UP?0:event.key.keysym.sym==SDLK_DOWN?1:-1;
            if(key<0)return -1;
            if(event.type==SDL_KEYUP){keys_[key]=false;return -1;}
            const bool old=keys_[key];keys_[key]=true;
            if(old || event.key.repeat || !focused_ || !editor || !editor->Ready() || !editor->Cursor().header ||
               !(event.key.keysym.mod&KMOD_ALT) ||
               (event.key.keysym.mod&(KMOD_CTRL|KMOD_SHIFT|KMOD_GUI)))return -1;
            return static_cast<int>(editor->Cursor().channel);
        }
        if(event.type==SDL_MOUSEBUTTONUP && event.button.button==SDL_BUTTON_LEFT) held_=false;
        if(event.type!=SDL_MOUSEBUTTONDOWN || event.button.button!=SDL_BUTTON_LEFT) return -1;
        const bool old=held_;held_=true;
        return !old && mapped && focused_ ? PatternGrid::HeaderAt(x,y) : -1;
    }
private: bool held_=false,focused_=true,keys_[2]{};
};

// Screen chords share physical arrow tracking across Pattern and other screens.
class WindowsScreenInput {
public:
    BringUpAction Handle(const SDL_Event& e) noexcept {
        if(e.type==SDL_QUIT)return BringUpAction::Exit; // Preserve window close before arrow-only filtering.
        if(e.type==SDL_WINDOWEVENT) {
            if(e.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                focused_=false;
                for(auto& held:held_)held=false; // KEYUP may be lost while another window owns focus.
            }
            if(e.window.event==SDL_WINDOWEVENT_FOCUS_GAINED)focused_=true;
        }
        if(e.type!=SDL_KEYDOWN && e.type!=SDL_KEYUP)return BringUpAction::None;
        const auto key=e.key.keysym.sym;
        const int i=key==SDLK_UP?0:key==SDLK_DOWN?1:key==SDLK_LEFT?2:key==SDLK_RIGHT?3:-1;
        if(focused_ && e.type==SDL_KEYDOWN && !e.key.repeat && (key==SDLK_ESCAPE || key==SDLK_BACKSPACE) &&
           !(e.key.keysym.mod&(KMOD_CTRL|KMOD_SHIFT|KMOD_ALT|KMOD_GUI)))return BringUpAction::InstrumentCancel;
        if(i<0)return MapWindowsAction(e);
        if(e.type==SDL_KEYUP) {held_[i]=false;return BringUpAction::None;}
        if(!focused_)return BringUpAction::None;
        if(e.key.repeat) {held_[i]=true;return BringUpAction::None;} // Still held after focus gain, never a new edge.
        if(held_[i])return BringUpAction::None;
        held_[i]=true;
        if(!focused_ || held_[i^1])return BringUpAction::None;
        return MapWindowsAction(e);
    }
private:
    bool held_[4]{},focused_=true;
};
