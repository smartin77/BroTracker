#pragma once
#include <SDL.h>
#include "ui/host_logging.h"
#include <set>
#include <map>
#include <sstream>
#include <optional>

// Observer only: never normalizes, consumes or changes the application event.
class DevInputTrace {
    std::set<int> keys_,mouse_;
    std::map<int,std::set<int>> controllers_,joysticks_;
public:
    std::string Held()const {
        if(!BroTracker::HostDebugLogging())return {};
        std::ostringstream s;s<<"keys=[";for(int k:keys_)s<<k<<',';s<<"] mouse=[";
        for(int b:mouse_)s<<b<<',';s<<"] controllers=[";
        for(const auto& d:controllers_)for(int b:d.second)s<<d.first<<':'<<b<<',';
        s<<"] raw_joysticks=[";for(const auto& d:joysticks_)for(int b:d.second)s<<d.first<<':'<<b<<',';s<<']';return s.str();
    }
    bool Observe(FILE* log,const SDL_Event& e) {
        if(!BroTracker::HostDebugLogging())return false;
        const auto update=[](auto& set,int value,bool down){if(down)set.insert(value);else set.erase(value);};
        switch(e.type) {
        case SDL_KEYDOWN:case SDL_KEYUP:
        {
            const bool was_held=keys_.count(int(e.key.keysym.scancode));
            update(keys_,int(e.key.keysym.scancode),e.type==SDL_KEYDOWN);
            BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","raw keyboard %s scan=%d key=%d name=%s repeat=%u fresh=%u was_held=%u modifiers=%u held=%s",
                e.type==SDL_KEYDOWN?"down":"up",int(e.key.keysym.scancode),int(e.key.keysym.sym),SDL_GetKeyName(e.key.keysym.sym),unsigned(e.key.repeat),unsigned(e.type==SDL_KEYDOWN&&!e.key.repeat&&!was_held),unsigned(was_held),unsigned(e.key.keysym.mod),Held().c_str());return true;
        }
        case SDL_CONTROLLERBUTTONDOWN:case SDL_CONTROLLERBUTTONUP:
            update(controllers_[e.cbutton.which],e.cbutton.button,e.type==SDL_CONTROLLERBUTTONDOWN);
            BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","raw controller %s device=%d button=%u held=%s",
                e.type==SDL_CONTROLLERBUTTONDOWN?"down":"up",int(e.cbutton.which),unsigned(e.cbutton.button),Held().c_str());return true;
        case SDL_JOYBUTTONDOWN:case SDL_JOYBUTTONUP:
            update(joysticks_[e.jbutton.which],e.jbutton.button,e.type==SDL_JOYBUTTONDOWN);
            BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","raw joystick %s device=%d button=%u held=%s",
                e.type==SDL_JOYBUTTONDOWN?"down":"up",int(e.jbutton.which),unsigned(e.jbutton.button),Held().c_str());return true;
        case SDL_MOUSEBUTTONDOWN:case SDL_MOUSEBUTTONUP:
            update(mouse_,e.button.button,e.type==SDL_MOUSEBUTTONDOWN);
            BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","raw mouse %s button=%u clicks=%u x=%d y=%d held=%s",
                e.type==SDL_MOUSEBUTTONDOWN?"down":"up",unsigned(e.button.button),unsigned(e.button.clicks),e.button.x,e.button.y,Held().c_str());return true;
        case SDL_CONTROLLERDEVICEREMOVED:case SDL_JOYDEVICEREMOVED:
            controllers_.erase(e.cdevice.which);joysticks_.erase(e.cdevice.which);
            BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","reset controller-removed device=%d held=%s",int(e.cdevice.which),Held().c_str());return true;
        case SDL_WINDOWEVENT:
            if(e.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                const auto before=Held();keys_.clear();mouse_.clear();controllers_.clear();joysticks_.clear();
                BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","reset focus-lost before=%s held=%s",before.c_str(),Held().c_str());return true;
            }
            if(e.window.event==SDL_WINDOWEVENT_FOCUS_GAINED){BroTracker::HostLog(log,BroTracker::HostLogLevel::Debug,"Trace input","focus-gained");return true;}
            return false;
        case SDL_MOUSEWHEEL:BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","raw wheel x=%d y=%d direction=%u",e.wheel.x,e.wheel.y,e.wheel.direction);return true;
        case SDL_TEXTINPUT:BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","raw text=%s",e.text.text);return true;
        case SDL_JOYHATMOTION:BroTracker::HostLogf(log,BroTracker::HostLogLevel::Debug,"Trace input","raw hat device=%d hat=%u value=%u",int(e.jhat.which),unsigned(e.jhat.hat),unsigned(e.jhat.value));return true;
        case SDL_QUIT:BroTracker::HostLog(log,BroTracker::HostLogLevel::Debug,"Trace input","raw quit");return true;
        default:return false;
        }
    }
};

template<class Controls> class DevInputEvent {
    FILE* log_;Controls& controls_;std::optional<BroTracker::HostTraceScope> scope_;
    const SDL_Event& event_;std::uint64_t requests_=0;
    bool recorded_=false;const char* route_="unmapped/release";const char* decision_="ignored";
public:
    DevInputEvent(DevInputTrace& tracker,FILE* log,const SDL_Event& event,Controls& controls):log_(log),controls_(controls),event_(event) {
        if(!BroTracker::HostDebugLogging())return;
        BroTracker::SetHostTraceFile(log);
        scope_.emplace(BroTracker::NextHostTraceId());
        requests_=BroTracker::HostTraceRequestCount();
        recorded_=tracker.Observe(log,event);
        if(recorded_)BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace input","before %s",controls_.TraceInputContext().c_str());
    }
    void Decision(const char* route,const char* result="handled"){if(BroTracker::HostDebugLogging()){route_=route;decision_=result;}}
    ~DevInputEvent(){
        if(!BroTracker::HostDebugLogging())return;
        const bool changed=controls_.TraceTransition(recorded_?"input":"pointer/axis/window event");
        const bool requested=BroTracker::HostTraceRequestCount()!=requests_;
        if(!recorded_ && (changed||requested)) {
            if(event_.type==SDL_MOUSEMOTION)BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace input","coalesced motion triggering state/action x=%d y=%d",event_.motion.x,event_.motion.y);
            else if(event_.type==SDL_CONTROLLERAXISMOTION || event_.type==SDL_JOYAXISMOTION)BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace input","coalesced axis triggering state/action type=%u device=%d axis=%u value=%d",unsigned(event_.type),int(event_.jaxis.which),unsigned(event_.jaxis.axis),int(event_.jaxis.value));
        }
        if(requested && std::string_view(decision_)=="ignored"){decision_="handled-request; see admission";route_="resolved application request";}
        if(recorded_)BroTracker::HostLogf(log_,BroTracker::HostLogLevel::Debug,"Trace input","decision=%s route=%s after %s",decision_,route_,controls_.TraceInputContext().c_str());
    }
};
