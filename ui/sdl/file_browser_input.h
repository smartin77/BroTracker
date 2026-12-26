#pragma once
#include <SDL.h>
#include <limits>
#include "ui/sdl/handheld_exit_gesture.h"
#include "ui/bringup_controls.h"

// Owns modal release barriers and the selected controller stream on both hosts.
class FileBrowserInput {
    bool held_[SDL_CONTROLLER_BUTTON_MAX]{},blocked_[SDL_CONTROLLER_BUTTON_MAX]{};
    bool focused_=true,swallow_double_click_=false;
    bool blocked_keys_[SDL_NUM_SCANCODES]{},held_keys_[SDL_NUM_SCANCODES]{};
    SDL_JoystickID device_=-1;
    bool raw_=false;
    HandheldExitGesture exit_gesture_;
    bool exit_gesture_consumed_=false;
    SDL_GameControllerButtonBind bindings_[SDL_CONTROLLER_BUTTON_MAX]{};
public:
    bool ExitGestureConsumed() const noexcept {return exit_gesture_consumed_;}
    std::uint32_t HeldButtons() const noexcept {
        std::uint32_t mask=0;
        for(unsigned b=0;b<SDL_CONTROLLER_BUTTON_MAX;++b)if(held_[b])mask|=1u<<b;
        return mask;
    }
    void SelectController(SDL_GameController* controller,bool raw=false) {
        SDL_GameControllerButtonBind bindings[SDL_CONTROLLER_BUTTON_MAX]{};
        for(int i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i)bindings[i]=SDL_GameControllerGetBindForButton(controller,SDL_GameControllerButton(i));
        Select(SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller)),raw,bindings);
    }
    void Select(SDL_JoystickID device,bool raw=false,const SDL_GameControllerButtonBind* bindings=nullptr) {
        device_=device;raw_=raw;exit_gesture_.SelectDevice();
        for(int i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i){held_[i]=blocked_[i]=false;bindings_[i]=bindings?bindings[i]:SDL_GameControllerButtonBind{};}
    }
    template<class MapPoint>
    bool Handle(const SDL_Event& incoming,BringUpControls& controls,std::uint32_t now,MapPoint map) {
        exit_gesture_consumed_=false;
        SDL_Event event=incoming;
        if((event.type==SDL_CONTROLLERDEVICEREMOVED && event.cdevice.which==device_) ||
           (event.type==SDL_JOYDEVICEREMOVED && event.jdevice.which==device_)) Select(-1);
        const auto trace_filter=[](const char* reason){
            if(BroTracker::HostDebugLogging())BroTracker::HostLog(BroTracker::HostTraceFile(),BroTracker::HostLogLevel::Debug,"Trace input filter",reason);
        };
        // Normalize only the explicitly selected, verified raw stream.
        if(raw_ && (event.type==SDL_JOYBUTTONDOWN || event.type==SDL_JOYBUTTONUP) && event.jbutton.which==device_) {
            for(int i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i)if(bindings_[i].bindType==SDL_CONTROLLER_BINDTYPE_BUTTON && bindings_[i].value.button==event.jbutton.button) {
                const bool down=event.type==SDL_JOYBUTTONDOWN;
                event={};event.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;event.cbutton.which=device_;event.cbutton.button=i;break;
            }
        } else if(raw_ && event.type==SDL_JOYHATMOTION && event.jhat.which==device_) {
            bool consumed=false;
            for(bool down:{false,true})for(int i=SDL_CONTROLLER_BUTTON_DPAD_UP;i<=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;++i) {
                const auto b=bindings_[i];if(b.bindType!=SDL_CONTROLLER_BINDTYPE_HAT || b.value.hat.hat!=event.jhat.hat)continue;
                const bool desired=(event.jhat.value&b.value.hat.hat_mask)!=0;
                if(desired!=down || desired==held_[i])continue;
                SDL_Event normalized{};normalized.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;normalized.cbutton.which=device_;normalized.cbutton.button=i;
                // Normalized events use the same path without accepting duplicate raw input.
                const bool saved=raw_;raw_=false;consumed=Handle(normalized,controls,now,map)||consumed;raw_=saved;
            }
            return consumed || controls.text_entry.active;
        } else if(raw_ && (event.type==SDL_CONTROLLERBUTTONDOWN || event.type==SDL_CONTROLLERBUTTONUP))return controls.text_entry.active;
        if(event.type==SDL_WINDOWEVENT) {
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                focused_=false;exit_gesture_.Reset();for(int i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i)blocked_[i]=held_[i];
                for(int i=1;i<SDL_NUM_SCANCODES;++i)blocked_keys_[i]=held_keys_[i];
            }
            if(event.window.event==SDL_WINDOWEVENT_FOCUS_GAINED)focused_=true;
        }
        const bool button=event.type==SDL_CONTROLLERBUTTONDOWN || event.type==SDL_CONTROLLERBUTTONUP;
        if(button) {
            if(event.cbutton.which!=device_ || event.cbutton.button>=SDL_CONTROLLER_BUTTON_MAX)return controls.text_entry.active;
            const int b=event.cbutton.button;const bool down=event.type==SDL_CONTROLLERBUTTONDOWN;
            const auto gesture=exit_gesture_.Button(b,down,now,focused_);
            const bool duplicate=held_[b]==down;held_[b]=down;
            if(gesture.consumed) {
                exit_gesture_consumed_=true;
                if(!down)blocked_[b]=false;
                if(gesture.exit)controls.Request(BringUpAction::Exit,"double Select+Start",now);
                return true;
            }
            if(!down){const bool blocked=blocked_[b];blocked_[b]=false;if(blocked){trace_filter("consumed controller release clearing modal barrier");return true;}}
            if(down && (duplicate || blocked_[b] || !focused_)){trace_filter(duplicate?"blocked duplicate controller down":blocked_[b]?"blocked modal-release controller barrier":"blocked controller while unfocused");return true;}
        }
        if(swallow_double_click_ && event.type==SDL_MOUSEBUTTONUP){trace_filter("consumed mouse release after modal confirmation");return true;}
        if(swallow_double_click_ && event.type==SDL_MOUSEBUTTONDOWN) {
            if(event.button.clicks>1){trace_filter("blocked post-confirmation double click");return true;}
            swallow_double_click_=false;
        }
        const bool keyboard=event.type==SDL_KEYDOWN || event.type==SDL_KEYUP;
        const int scan=keyboard?event.key.keysym.scancode:0;
        if(keyboard && scan>0 && scan<SDL_NUM_SCANCODES)held_keys_[scan]=event.type==SDL_KEYDOWN;
        if(keyboard && scan>0 && scan<SDL_NUM_SCANCODES && blocked_keys_[scan]) {
            if(event.type==SDL_KEYUP)blocked_keys_[scan]=false;
            trace_filter("blocked keyboard modal-release barrier");return true;
        }
        if(!focused_ && (button || keyboard || event.type==SDL_TEXTINPUT)){trace_filter("unfocused input filtered by browser; see outer route");return controls.text_entry.active;}
        const bool before=controls.text_entry.active;
        const bool confirm_before=controls.TuneSaveConfirming();
        const bool consumed=Route(event,controls,now,map);
        if((before && !controls.text_entry.active) || confirm_before!=controls.TuneSaveConfirming()) {
            swallow_double_click_=event.type==SDL_MOUSEBUTTONDOWN;
            for(int i=0;i<SDL_CONTROLLER_BUTTON_MAX;++i)blocked_[i]=held_[i];
            for(int i=1;i<SDL_NUM_SCANCODES;++i)blocked_keys_[i]=held_keys_[i];
        }
        if(controls.text_entry.active || (controls.GeneralLoadSaveScreen() && controls.SaveNameFocused()))SDL_StartTextInput();
        else SDL_StopTextInput();
        return consumed;
    }
private:
    template<class MapPoint>
    bool Route(const SDL_Event& event,BringUpControls& controls,std::uint32_t now,MapPoint map) {
        auto& edit=controls.text_entry;
        const bool key=event.type==SDL_KEYDOWN;
        const bool controller=event.type==SDL_CONTROLLERBUTTONDOWN;
        const bool unmodified_controller=controller && !held_[SDL_CONTROLLER_BUTTON_BACK] &&
            !held_[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] && !held_[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] && !held_[SDL_CONTROLLER_BUTTON_START];
        const auto sym=key?event.key.keysym.sym:SDLK_UNKNOWN;
        // Global exit is coordinated by each host; drafts never commit on exit.
        if(key && sym==SDLK_x && (event.key.keysym.mod&KMOD_CTRL)){controls.Request(BringUpAction::Exit,"Ctrl+X",now);return true;}
        if(controls.TuneSaveConfirming()) {
            if(key && !event.key.repeat && !(event.key.keysym.mod&(KMOD_CTRL|KMOD_ALT|KMOD_GUI))) {
                if(sym==SDLK_ESCAPE || sym==SDLK_BACKSPACE)controls.ResolveTuneSave(false,now);
                else if(sym==SDLK_TAB)controls.SelectTuneSaveOk(!controls.TuneSaveOkSelected());
                else if(sym==SDLK_LEFT || sym==SDLK_UP)controls.SelectTuneSaveOk(true);
                else if(sym==SDLK_RIGHT || sym==SDLK_DOWN)controls.SelectTuneSaveOk(false);
                else if(sym==SDLK_RETURN || sym==SDLK_KP_ENTER)controls.ResolveTuneSave(controls.TuneSaveOkSelected(),now);
            }
            if(unmodified_controller) {
                const auto b=event.cbutton.button;
                if(b==SDL_CONTROLLER_BUTTON_B)controls.ResolveTuneSave(false,now);
                else if(b==SDL_CONTROLLER_BUTTON_A)controls.ResolveTuneSave(controls.TuneSaveOkSelected(),now);
                else if(b==SDL_CONTROLLER_BUTTON_DPAD_LEFT || b==SDL_CONTROLLER_BUTTON_DPAD_UP)controls.SelectTuneSaveOk(true);
                else if(b==SDL_CONTROLLER_BUTTON_DPAD_RIGHT || b==SDL_CONTROLLER_BUTTON_DPAD_DOWN)controls.SelectTuneSaveOk(false);
            }
            if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT) {
                int x,y;if(map(event.button.x,event.button.y,x,y))for(bool ok:{true,false})
                    if(TuneSaveButtonBounds(ok).Contains(x,y)) {
                        controls.SelectTuneSaveOk(ok);if(event.button.clicks==2)controls.ResolveTuneSave(ok,now);break;
                    }
            }
            return event.type!=SDL_QUIT && event.type!=SDL_WINDOWEVENT && event.type!=SDL_CONTROLLERDEVICEADDED &&
                event.type!=SDL_CONTROLLERDEVICEREMOVED && event.type!=SDL_JOYDEVICEADDED && event.type!=SDL_JOYDEVICEREMOVED;
        }
        if(!edit.active && key && sym==SDLK_s && (event.key.keysym.mod&KMOD_CTRL)) {
            if(!event.key.repeat) {
                if(controls.GeneralLoadSaveScreen() && controls.LoadSaveAction()==7 && controls.SaveNameFocused())controls.SaveNamedPattern(now);
                else controls.QuickSave(now);
            }
            return true;
        }
        if(!edit.active && controls.LoadSaveScreen() && key && event.key.repeat &&
            (sym==SDLK_RETURN || sym==SDLK_KP_ENTER))return true;
        if(!edit.active && controls.GeneralLoadSaveScreen() && !controls.BrowserLoading() && !controls.BrowserConfirming()) {
            if(unmodified_controller && event.cbutton.button==SDL_CONTROLLER_BUTTON_X && controls.SaveNameFocused()) {
                if(controls.LoadSaveAction()==5)controls.QuickSave(now);else controls.SaveNamedPattern(now);return true;
            }
            if(unmodified_controller && event.cbutton.button==SDL_CONTROLLER_BUTTON_Y && controls.SaveNameFocused()) {
                controls.BeginNameEdit(TextEntry::Source::Controller);return true;
            }
            const bool confirm=(key && (sym==SDLK_RETURN || sym==SDLK_KP_ENTER) && !event.key.repeat && !(event.key.keysym.mod&(KMOD_CTRL|KMOD_ALT|KMOD_GUI))) ||
                (unmodified_controller && event.cbutton.button==SDL_CONTROLLER_BUTTON_A);
            if(confirm && controls.SaveNameVisible() && (controls.SaveNameFocused() || controls.LoadSaveFocus()==LoadSaveSection::Actions)) {
                if(controls.LoadSaveAction()==5)controls.Request(BringUpAction::BrowserConfirm,"Save Tune Enter/A",now);
                else controls.BeginNameEdit(controller?TextEntry::Source::Controller:TextEntry::Source::Keyboard);
                return true;
            }
        }
        if(edit.active) {
            SDL_StartTextInput();
            const auto layout=edit.Geometry(LoadSaveNameBounds());
            auto activate=[&](std::size_t index){if(index<layout.keys.size()) {edit.selected=index;controls.ActivateTextKey(layout.keys[index]);}};
            if(event.type==SDL_TEXTINPUT)edit.Insert(event.text.text);
            if(key) {
                switch(sym) {
                case SDLK_ESCAPE:edit.Cancel();break;
                case SDLK_BACKSPACE:edit.Backspace();break;case SDLK_DELETE:edit.Delete();break;
                case SDLK_LEFT:if(edit.caret)--edit.caret;break;
                case SDLK_RIGHT:if(edit.caret<edit.draft.size())++edit.caret;break;
                case SDLK_HOME:edit.caret=0;break;case SDLK_END:edit.caret=edit.draft.size();break;
                case SDLK_TAB:if(!event.key.repeat)edit.selected=edit.selected==layout.keys.size()-2?layout.keys.size()-1:layout.keys.size()-2;break;
                case SDLK_RETURN:case SDLK_KP_ENTER:if(!event.key.repeat)activate(edit.selected);break;
                default:break;
                }
            }
            if(controller) {
                switch(event.cbutton.button){
                case SDL_CONTROLLER_BUTTON_B:edit.Cancel();break;
                case SDL_CONTROLLER_BUTTON_Y:edit.Backspace();break;
                case SDL_CONTROLLER_BUTTON_A:activate(edit.selected);break;
                case SDL_CONTROLLER_BUTTON_DPAD_LEFT:edit.Move(-1,0,layout);break;
                case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:edit.Move(1,0,layout);break;
                case SDL_CONTROLLER_BUTTON_DPAD_UP:edit.Move(0,-1,layout);break;
                case SDL_CONTROLLER_BUTTON_DPAD_DOWN:edit.Move(0,1,layout);break;
                default:break;
                }
            }
            if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT) {
                int x,y;if(map(event.button.x,event.button.y,x,y)) {
                    const auto field=LoadSaveNameBounds();
                    if(field.Contains(x,y)) {
                        const int cell=layout.compact?6:8;
                        const auto columns=std::size_t(std::max(1,(field.width-12)/cell));
                        edit.caret=std::min(edit.draft.size(),edit.Scroll(columns)+std::size_t(std::max(0,(x-field.x-6)/cell)));
                    } else for(std::size_t i=0;i<layout.keys.size();++i)
                        if(layout.keys[i].bounds.Contains(x,y)){activate(i);break;}
                }
            }
            if(!edit.active)SDL_StopTextInput();
            // Consume all modal events, including releases, wheel and navigation chords.
            return event.type!=SDL_QUIT && event.type!=SDL_CONTROLLERDEVICEADDED && event.type!=SDL_CONTROLLERDEVICEREMOVED && event.type!=SDL_WINDOWEVENT && event.type!=SDL_JOYDEVICEADDED && event.type!=SDL_JOYDEVICEREMOVED;
        }
        if(controls.LoadSaveScreen() && unmodified_controller) {
            BringUpAction action=BringUpAction::None;
            switch(event.cbutton.button){case SDL_CONTROLLER_BUTTON_DPAD_UP:action=BringUpAction::BrowserUp;break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN:action=BringUpAction::BrowserDown;break;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:action=BringUpAction::BrowserFocus;break;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT:if(!controls.WavPicker()){controls.CycleBrowserFocus(true);return true;}break;
            case SDL_CONTROLLER_BUTTON_A:action=BringUpAction::BrowserConfirm;break;
            case SDL_CONTROLLER_BUTTON_B:action=BringUpAction::BrowserBack;break;default:break;}
            if(action!=BringUpAction::None){controls.Request(action,"Shared browser controller",now);return true;}
        }
        if(controls.LoadSaveScreen() && key && !(event.key.keysym.mod&(KMOD_CTRL|KMOD_ALT|KMOD_GUI))) {
            BringUpAction action=BringUpAction::None;
            switch(sym){case SDLK_UP:action=BringUpAction::BrowserUp;break;case SDLK_DOWN:action=BringUpAction::BrowserDown;break;
            case SDLK_RETURN:case SDLK_KP_ENTER:if(!event.key.repeat)action=BringUpAction::BrowserConfirm;break;
            case SDLK_ESCAPE:if(!event.key.repeat)action=BringUpAction::BrowserCancel;break;
            case SDLK_BACKSPACE:if(!controls.SaveNameFocused())action=BringUpAction::BrowserBack;break;
            case SDLK_RIGHT:if(!controls.WavPicker())action=BringUpAction::BrowserFocus;break;default:break;}
            if(sym==SDLK_LEFT && !controls.WavPicker()){controls.CycleBrowserFocus(true);return true;}
            if(action!=BringUpAction::None){controls.Request(action,"Shared browser keyboard",now);return true;}
        }
        if(controls.GeneralLoadSaveScreen() && !controls.BrowserLoading() && !controls.BrowserConfirming()) {
            if(controls.SaveNameFocused())SDL_StartTextInput();
            if(event.type==SDL_TEXTINPUT && controls.SaveNameFocused()){controls.EditSaveName(event.text.text);return true;}
            if(event.type==SDL_KEYDOWN && event.key.keysym.sym==SDLK_TAB &&
               !(event.key.keysym.mod&(KMOD_CTRL|KMOD_ALT|KMOD_GUI))) {
                if(!event.key.repeat)controls.CycleBrowserFocus((event.key.keysym.mod&KMOD_SHIFT)!=0);return true;
            }
            if(event.type==SDL_KEYDOWN && controls.LoadSaveFocus()==LoadSaveSection::Filter && event.key.keysym.sym==SDLK_SPACE &&
               !(event.key.keysym.mod&(KMOD_CTRL|KMOD_SHIFT|KMOD_ALT|KMOD_GUI))) {
                if(!event.key.repeat)controls.ToggleShowAllFiles();return true;
            }
            if(event.type==SDL_KEYDOWN && controls.SaveNameFocused() && event.key.keysym.sym==SDLK_BACKSPACE){controls.EditSaveName({},true);return true;}
            if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT) {
                int x,y;if(map(event.button.x,event.button.y,x,y))controls.ClickFileList(x,y,event.button.clicks==2,now);
                return true;
            }
        }
        if(!controls.FileListNavigationAvailable())return false;
        if(event.type==SDL_KEYDOWN && !(event.key.keysym.mod&(KMOD_CTRL|KMOD_SHIFT|KMOD_ALT|KMOD_GUI))) {
            if(event.key.keysym.sym==SDLK_HOME || event.key.keysym.sym==SDLK_END) {
                controls.NavigateFileList(event.key.keysym.sym==SDLK_HOME?
                    std::numeric_limits<std::int64_t>::min():std::numeric_limits<std::int64_t>::max());
                return true;
            }
        }
        if(event.type==SDL_MOUSEWHEEL && event.wheel.y) {
            const std::int64_t steps=event.wheel.y;
            controls.NavigateFileList(event.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?steps:-steps);
            return true;
        }
        if(event.type==SDL_MOUSEBUTTONDOWN && event.button.button==SDL_BUTTON_LEFT) {
            int x,y;
            if(map(event.button.x,event.button.y,x,y))controls.ClickFileList(x,y,event.button.clicks==2,now);
            return true;
        }
        return false;
    }
};

class TextEntryController {
    SDL_GameController* controller_=nullptr;
    FileBrowserInput& input_;
    bool initialized_=false;
    void Open() {
        if(controller_)return;
        for(int i=0;i<SDL_NumJoysticks();++i)if(SDL_IsGameController(i)) {
            controller_=SDL_GameControllerOpen(i);
            if(controller_){input_.SelectController(controller_);break;}
        }
    }
public:
    explicit TextEntryController(FileBrowserInput& input):input_(input) {
        initialized_=SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER)==0;
        if(initialized_)Open();
    }
    ~TextEntryController(){if(controller_)SDL_GameControllerClose(controller_);if(initialized_)SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);}
    void Observe(const SDL_Event& event) {
        if(event.type==SDL_CONTROLLERDEVICEREMOVED && controller_ &&
           event.cdevice.which==SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller_))) {
            input_.Select(-1);SDL_GameControllerClose(controller_);controller_=nullptr;Open();
        }
        if(event.type==SDL_CONTROLLERDEVICEADDED)Open();
    }
};
