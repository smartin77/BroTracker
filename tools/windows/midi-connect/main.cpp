#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <mmddk.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>

#include "keeper.h"

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <filesystem>
#include <stdexcept>
#include <iostream>

namespace {
using namespace midi_connect;

HANDLE stop_event, stopped_event;

BOOL WINAPI on_console(DWORD type)
{
    if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT && type != CTRL_CLOSE_EVENT)
        return FALSE;
    SetEvent(stop_event);
    if (type == CTRL_CLOSE_EVENT) WaitForSingleObject(stopped_event, 4000);
    return TRUE;
}

class Handle {
public:
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { if (value_) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE get() const { return value_; }

private:
    HANDLE value_;
};

void log(const std::wstring& message)
{
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t timestamp[32]{};
    swprintf(timestamp, 32, L"%04u-%02u-%02u %02u:%02u:%02u", time.wYear, time.wMonth,
             time.wDay, time.wHour, time.wMinute, time.wSecond);
    std::wcout << timestamp << L" " << message << std::endl;
}

std::wstring usb_identity(wchar_t* instance)
{
    DEVINST node;
    if (CM_Locate_DevNodeW(&node, instance, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) return {};
    do {
        wchar_t id[MAX_DEVICE_ID_LEN]{};
        if (CM_Get_Device_IDW(node, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) break;
        std::wstring value(id);
        std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) {
            return static_cast<wchar_t>(std::towlower(ch));
        });
        if (value.size() >= 21 && value.compare(0, 8, L"usb\\vid_") == 0 &&
            value.compare(12, 5, L"&pid_") == 0)
            return value.substr(8, 4) + L":" + value.substr(17, 4);
    } while (CM_Get_Parent(&node, node, 0) == CR_SUCCESS);
    return {};
}

void identify(Endpoint& endpoint, bool input)
{
    const auto query = [&](UINT message, DWORD_PTR data, DWORD_PTR size) {
        return input ? midiInMessage(reinterpret_cast<HMIDIIN>(UINT_PTR(endpoint.id)), message, data, size)
                     : midiOutMessage(reinterpret_cast<HMIDIOUT>(UINT_PTR(endpoint.id)), message, data, size);
    };
    ULONG size = 0;
    if (query(DRV_QUERYDEVICEINTERFACESIZE, reinterpret_cast<DWORD_PTR>(&size), 0) ||
        size < sizeof(wchar_t) || size > 65536 || size % sizeof(wchar_t)) return;
    std::vector<wchar_t> path(size / sizeof(wchar_t) + 1);
    if (query(DRV_QUERYDEVICEINTERFACE, reinterpret_cast<DWORD_PTR>(path.data()), size)) return;
    endpoint.path = path.data();
    wchar_t instance[MAX_DEVICE_ID_LEN]{};
    DEVPROPTYPE type = 0;
    size = sizeof(instance);
    if (CM_Get_Device_Interface_PropertyW(path.data(), &DEVPKEY_Device_InstanceId, &type,
                                           reinterpret_cast<PBYTE>(instance), &size, 0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_STRING) return;
    endpoint.instance = instance;
    endpoint.usb = usb_identity(instance);
}

std::vector<Endpoint> devices(bool input)
{
    std::vector<Endpoint> result;
    const auto count = input ? midiInGetNumDevs() : midiOutGetNumDevs();
    for (UINT id = 0; id < count; ++id) {
        MIDIINCAPSW in{};
        MIDIOUTCAPSW out{};
        const auto status = input ? midiInGetDevCapsW(id, &in, sizeof(in))
                                  : midiOutGetDevCapsW(id, &out, sizeof(out));
        if (status) continue;
        Endpoint endpoint{id, input ? in.szPname : out.szPname, {}, {}, {}};
        identify(endpoint, input);
        result.push_back(std::move(endpoint));
    }
    return result;
}

std::wstring mm_error(const wchar_t* operation, MMRESULT result, bool input)
{
    wchar_t detail[MAXERRORLENGTH]{};
    if (input) midiInGetErrorTextW(result, detail, MAXERRORLENGTH);
    else midiOutGetErrorTextW(result, detail, MAXERRORLENGTH);
    return std::wstring(operation) + L" failed (MMRESULT " + std::to_wstring(result) + L") " + detail;
}

class WinMM {
public:
    ~WinMM() { close(); }
    auto devices(bool input) { return ::devices(input); }
    void log(const std::wstring& message) { ::log(message); }

    std::wstring fault() const
    {
        if (removed_) return L"USB/PnP endpoint removal observed";
        if (midi_error_) return L"WinMM reported a MIDI input error";
        return {};
    }

    std::wstring open(const Route& route)
    {
        if (WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) return L"Shutdown requested";
        removed_ = midi_error_ = false;
        watch(route.input, input_watch_);
        watch(route.output, output_watch_);
        if (auto result = midiOutOpen(&output_, route.output.id, 0, 0, CALLBACK_NULL))
            return mm_error(L"midiOutOpen", result, false);
        if (auto result = midiInOpen(&input_, route.input.id, reinterpret_cast<DWORD_PTR>(on_midi),
                                     0, CALLBACK_FUNCTION))
            return mm_error(L"midiInOpen", result, true);

        // Recheck identity after opening because WinMM IDs can change during discovery.
        const auto inputs = devices(true);
        const auto outputs = devices(false);
        std::wstring status;
        const auto selected_input = select(inputs, teensy, status);
        const auto selected_output = select(outputs, route.output.name == fm1.name ? fm1 : h4midi, status);
        MIDIINCAPSW in{};
        MIDIOUTCAPSW out{};
        if (!selected_input || !(*selected_input == route.input) ||
            !selected_output || !(*selected_output == route.output) ||
            midiInGetDevCapsW(reinterpret_cast<UINT_PTR>(input_), &in, sizeof(in)) ||
            midiOutGetDevCapsW(reinterpret_cast<UINT_PTR>(output_), &out, sizeof(out)) ||
            route.input.name != in.szPname || route.output.name != out.szPname || removed_)
            return L"Endpoint identity changed or became unavailable while opening WinMM handles";

        if (auto result = midiConnect(reinterpret_cast<HMIDI>(input_), output_, nullptr))
            return mm_error(L"midiConnect", result, false);
        connected_ = true;
        if (auto result = midiInStart(input_)) return mm_error(L"midiInStart", result, true);
        started_ = true;
        return fault();
    }

    std::wstring close()
    {
        std::wstring error;
        if (started_) {
            const auto result = midiInStop(input_);
            if (result && result != MMSYSERR_INVALHANDLE) error = mm_error(L"midiInStop", result, true);
            started_ = false;
        }
        if (connected_) {
            const auto result = midiDisconnect(reinterpret_cast<HMIDI>(input_), output_, nullptr);
            if (!result || result == MMSYSERR_INVALHANDLE) connected_ = false;
            else error = mm_error(L"midiDisconnect", result, false);
        }
        if (input_) {
            const auto result = midiInClose(input_);
            if (!result || result == MMSYSERR_INVALHANDLE) {
                input_ = nullptr;
                connected_ = false;
            } else {
                error = mm_error(L"midiInClose", result, true);
            }
        }
        if (output_ && !input_) {
            const auto result = midiOutClose(output_);
            if (!result || result == MMSYSERR_INVALHANDLE) output_ = nullptr;
            else error = mm_error(L"midiOutClose", result, false);
        }
        if (input_watch_) CM_Unregister_Notification(input_watch_);
        if (output_watch_) CM_Unregister_Notification(output_watch_);
        input_watch_ = output_watch_ = nullptr;
        return error;
    }

private:
    static void CALLBACK on_midi(HMIDIIN, UINT message, DWORD_PTR, DWORD_PTR, DWORD_PTR)
    {
        if (message == MIM_ERROR || message == MIM_LONGERROR)
            midi_error_ = true;
    }

    static DWORD CALLBACK on_device(HCMNOTIFICATION, void*, CM_NOTIFY_ACTION action,
                                    PCM_NOTIFY_EVENT_DATA, DWORD)
    {
        if (action == CM_NOTIFY_ACTION_DEVICEINSTANCEREMOVED)
            removed_ = true;
        return ERROR_SUCCESS;
    }

    void watch(const Endpoint& endpoint, HCMNOTIFICATION& notification)
    {
        CM_NOTIFY_FILTER filter{};
        filter.cbSize = sizeof(filter);
        filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINSTANCE;
        if (!endpoint.instance.empty()) {
            endpoint.instance.copy(filter.u.DeviceInstance.InstanceId, MAX_DEVICE_ID_LEN - 1);
            if (CM_Register_Notification(&filter, nullptr, on_device, &notification) == CR_SUCCESS) return;
        }
        log(L"PnP removal notification unavailable for " + endpoint.name + L"; polling WinMM enumeration");
    }

    HMIDIIN input_ = nullptr;
    HMIDIOUT output_ = nullptr;
    HCMNOTIFICATION input_watch_ = nullptr, output_watch_ = nullptr;
    bool started_ = false, connected_ = false;
    inline static std::atomic<bool> removed_{false}, midi_error_{false};
};

std::filesystem::path config_path()
{
    wchar_t executable[32768]{};
    const auto length = GetModuleFileNameW(nullptr, executable, 32768);
    if (!length || length == 32768) throw std::runtime_error("Cannot resolve executable directory");
    return BroTracker::ExecutableConfigPath(std::filesystem::path(executable).parent_path());
}

Destination load_config(const std::filesystem::path& path)
{
    log(L"Configuration " + path.wstring());
    const auto settings = BroTracker::LoadHostConfig(path, false);
    using Status = BroTracker::HostConfigStatus;
    switch (settings.status) {
    case Status::Loaded:
    case Status::Missing:
        break;
    case Status::TooLarge:
        throw std::runtime_error("config.ini exceeds 8192 bytes");
    case Status::Invalid:
        throw std::runtime_error("Invalid shared BTX config.ini");
    default:
        throw std::runtime_error("Cannot read shared BTX config.ini");
    }
    if (settings.config.midi_connect_destination_invalid)
        throw std::runtime_error("[midi_connect] destination must be h4midi or fm1");
    return settings.config.midi_connect_destination;
}

int run()
{
    Handle instance(CreateMutexW(nullptr, FALSE, L"Global\\BroTracker.MIDIConnect.WinMM"));
    const auto error = GetLastError();
    if (error == ERROR_ALREADY_EXISTS) throw std::runtime_error("BroTracker MIDI Connect is already running");
    if (!instance.get()) throw std::runtime_error("Cannot create the MIDI Connect instance guard");

    const auto destination = load_config(config_path());
    log(destination == Destination::Fm1 ? L"Selected destination FM-1" : L"Selected destination H4MIDI");
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Handle stopped(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stop_event = stop.get();
    stopped_event = stopped.get();
    if (!stop_event || !stopped_event || !SetConsoleCtrlHandler(on_console, TRUE))
        throw std::runtime_error("Cannot initialize console shutdown handler");

    WinMM backend;
    Keeper keeper(backend, destination);
    do {
        keeper.step(GetTickCount64());
    } while (WaitForSingleObject(stop_event, 1000) == WAIT_TIMEOUT);

    const auto cleanup = backend.close();
    log(cleanup.empty() ? L"Stopped; owned WinMM route and handles released" : cleanup);
    SetEvent(stopped_event);
    SetConsoleCtrlHandler(on_console, FALSE);
    return cleanup.empty() ? 0 : 1;
}

} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc == 1) return run();
        const std::string command = argv[1];
        if (argc == 2 && command == "--list") {
            for (const bool input : {true, false}) {
                for (const auto& device : devices(input)) {
                    log(std::wstring(input ? L"Input " : L"Output ") + std::to_wstring(device.id) +
                        L" '" + device.name + L"' USB " +
                        (device.usb.empty() ? L"identity unavailable" : device.usb));
                }
            }
            return 0;
        }
        std::cout << "Usage: BroTrackerMidiConnect.exe [--list|--help]\n"
                     "Run without options to maintain the selected route. Press Ctrl+C to stop.\n";
        return argc == 2 && command == "--help" ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << "MIDI Connect: " << error.what() << '\n';
        return 1;
    }
}
