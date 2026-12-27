#pragma once

#include <optional>
#include "ui/host_config.h"
#include <string>
#include <vector>

namespace midi_connect {

using Destination = BroTracker::MidiConnectDestination;

struct Endpoint {
    unsigned id;
    std::wstring name;
    std::wstring path;
    std::wstring instance;
    std::wstring usb;
    bool operator==(const Endpoint& other) const
    {
        return id == other.id && name == other.name && path == other.path &&
               instance == other.instance && usb == other.usb;
    }
};

struct Profile {
    const wchar_t* label;
    const wchar_t* name;
    const wchar_t* usb;
};

inline constexpr Profile teensy{L"Teensy", L"BroTracker USB audio", L"16c0:048a"};
inline constexpr Profile fm1{L"FM-1", L"M-VAVE FM-1", L"4d4a:4155"};
inline constexpr Profile h4midi{L"H4MIDI", L"H4MIDI-WC", L"7104:2100"};

inline std::optional<Endpoint> select(const std::vector<Endpoint>& devices, Profile profile,
                                      std::wstring& status)
{
    std::vector<Endpoint> matches;
    bool mismatch = false;
    for (const auto& device : devices) {
        if (device.name != profile.name) continue;
        if (!device.usb.empty() && device.usb != profile.usb) {
            mismatch = true;
            continue;
        }
        matches.push_back(device);
    }
    status = std::wstring(profile.label) + L" [" + profile.name + L"]: ";
    if (matches.size() > 1) {
        status += L"ambiguous WinMM endpoints";
    } else if (matches.size() == 1) {
        const auto& device = matches.front();
        status += L"discovered '" + device.name + L"' (ID " + std::to_wstring(device.id) +
                  L", USB " + (device.usb.empty() ? L"identity unavailable" : device.usb) + L")";
        return device;
    } else {
        status += mismatch ? L"USB identity mismatch" : L"WinMM endpoint missing";
    }
    return {};
}

struct Route {
    Endpoint input;
    Endpoint output;
    bool operator==(const Route& other) const { return input == other.input && output == other.output; }
};

// The backend owns the handles, including any left open by a failed close.
template<class Backend>
class Keeper {
public:
    Keeper(Backend& backend, Destination destination)
        : backend_(backend), destination_(destination == Destination::Fm1 ? fm1 : h4midi) {}

    void step(unsigned long long now)
    {
        std::wstring input_status, output_status;
        const auto input = select(backend_.devices(true), teensy, input_status);
        const auto output = select(backend_.devices(false), destination_, output_status);
        const auto discovery = input_status + L"; " + output_status;
        if (discovery != discovery_) {
            backend_.log(discovery);
            discovery_ = discovery;
            delay_ = 1000;
            retry_ = now;
        }
        std::optional<Route> candidate;
        if (input && output) candidate = Route{*input, *output};
        const auto fault = backend_.fault();
        if (active_ && candidate && *active_ == *candidate && fault.empty()) return;
        if (active_) {
            backend_.log(fault.empty() ? L"Route invalidated by endpoint change" : fault);
            active_.reset();
            retry_ = now;
            delay_ = 1000;
        }
        if (now < retry_) return;
        auto error = backend_.close();
        if (error.empty() && candidate) {
            error = backend_.open(*candidate);
            if (error.empty()) {
                active_ = candidate;
                last_error_.clear();
                backend_.log(L"Native WinMM route established; MIDI delivery unverified");
                return;
            }
            const auto cleanup = backend_.close();
            if (!cleanup.empty()) error += L"; " + cleanup;
        }
        if (error != last_error_) {
            if (!error.empty()) backend_.log(error + L"; retrying");
            last_error_ = error;
        }
        retry_ = now + delay_;
        if (delay_ < 8000) delay_ *= 2;
    }

private:
    Backend& backend_;
    const Profile destination_;
    std::optional<Route> active_;
    std::wstring discovery_, last_error_;
    unsigned long long retry_ = 0, delay_ = 1000;
};

} // namespace midi_connect
