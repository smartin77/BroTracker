#include <windows.h>
#include <mmsystem.h>
#include <cstdlib>
#include <fstream>
#include <cstring>
#include <iostream>
#include <vector>

namespace {
std::vector<std::string> calls;
unsigned input_id = 1, output_id = 2;
bool source_present = true, output_present = true, ambiguous = false;
MMRESULT connect_result = 0, start_result = 0, output_close_result = 0;
DWORD_PTR midi_callback = 0;
HMIDIIN input_handle = reinterpret_cast<HMIDIIN>(100);
HMIDIOUT output_handle = reinterpret_cast<HMIDIOUT>(101);

void require(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

UINT fake_input_count() { return input_id + 1; }
UINT fake_output_count() { return output_id + 3; }

MMRESULT fake_input_caps(UINT_PTR id, MIDIINCAPSW* caps, UINT)
{
    if (!source_present || (id != input_id && id != reinterpret_cast<UINT_PTR>(input_handle))) {
        wcscpy(caps->szPname, L"Other input");
    } else {
        wcscpy(caps->szPname, L"BroTracker USB audio");
    }
    return 0;
}

MMRESULT fake_output_caps(UINT_PTR id, MIDIOUTCAPSW* caps, UINT)
{
    if (id == output_id + 1) wcscpy(caps->szPname, L"H4MIDI-WC");
    else if (output_present && (id == output_id || (ambiguous && id == output_id + 2) ||
                                id == reinterpret_cast<UINT_PTR>(output_handle)))
        wcscpy(caps->szPname, L"M-VAVE FM-1");
    else wcscpy(caps->szPname, L"Other output");
    return 0;
}

MMRESULT fake_in_message(HMIDIIN, UINT, DWORD_PTR, DWORD_PTR) { return MMSYSERR_NOTSUPPORTED; }
MMRESULT fake_out_message(HMIDIOUT, UINT, DWORD_PTR, DWORD_PTR) { return MMSYSERR_NOTSUPPORTED; }

MMRESULT fake_in_open(HMIDIIN* handle, UINT id, DWORD_PTR callback, DWORD_PTR, DWORD)
{
    calls.push_back("open input");
    require(id == input_id, "Stale input ID");
    midi_callback = callback;
    *handle = input_handle;
    return 0;
}

MMRESULT fake_out_open(HMIDIOUT* handle, UINT id, DWORD_PTR, DWORD_PTR, DWORD)
{
    calls.push_back("open output");
    require(id == output_id, "Wrong destination or stale output ID");
    *handle = output_handle;
    return 0;
}

MMRESULT fake_connect(HMIDI in, HMIDIOUT out, LPVOID)
{
    calls.push_back("connect");
    require(reinterpret_cast<HMIDIIN>(in) == input_handle && out == output_handle, "Wrong route handles");
    return connect_result;
}
MMRESULT fake_disconnect(HMIDI in, HMIDIOUT out, LPVOID)
{
    calls.push_back("disconnect");
    require(reinterpret_cast<HMIDIIN>(in) == input_handle && out == output_handle, "Foreign route disconnected");
    return 0;
}
MMRESULT fake_start(HMIDIIN in)
{
    calls.push_back("start");
    require(in == input_handle, "Wrong started handle");
    return start_result;
}
MMRESULT fake_stop(HMIDIIN in)
{
    calls.push_back("stop");
    require(in == input_handle, "Foreign input stopped");
    return 0;
}
MMRESULT fake_in_close(HMIDIIN in)
{
    calls.push_back("close input");
    require(in == input_handle, "Foreign input closed");
    return 0;
}
MMRESULT fake_out_close(HMIDIOUT out)
{
    calls.push_back("close output");
    require(out == output_handle, "Foreign output closed");
    return output_close_result;
}
}

#define midiInGetNumDevs fake_input_count
#define midiOutGetNumDevs fake_output_count
#define midiInGetDevCapsW fake_input_caps
#define midiOutGetDevCapsW fake_output_caps
#define midiInMessage fake_in_message
#define midiOutMessage fake_out_message
#define midiInOpen fake_in_open
#define midiOutOpen fake_out_open
#define midiConnect fake_connect
#define midiDisconnect fake_disconnect
#define midiInStart fake_start
#define midiInStop fake_stop
#define midiInClose fake_in_close
#define midiOutClose fake_out_close
#define main midi_connect_main
#include "main.cpp"
#undef main

int main()
{
    const auto fixture = std::filesystem::absolute(
        L"midi-connect-config-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(fixture / "config");
    const auto path = BroTracker::ExecutableConfigPath(fixture);
    const auto legacy = path.parent_path() / "midi-connect.ini";
    const std::string base = "[btx]\nschema_version=1\nnew_pattern_length=64\n[audio]\noutput=pt8211\n";
    { std::ofstream file(legacy); file << "[midi_connect]\ndestination=fm1\n"; }
    require(load_config(path) == Destination::H4Midi, "Absent config did not select H4MIDI");
    for (const auto* section : {"", "[midi_connect]\n", "[midi_connect]\ndestination=h4midi\n",
                               "[midi_connect]\ndestination=fm1\n"}) {
        const auto text = base + section + "[logging]\nmode=debug\n";
        { std::ofstream file(path, std::ios::binary); file << text; }
        const auto expected = std::string(section).find("fm1") == std::string::npos
                              ? Destination::H4Midi : Destination::Fm1;
        require(load_config(path) == expected, "Wrong destination from shared BTX config");
        std::ifstream file(path, std::ios::binary);
        require(std::string(std::istreambuf_iterator<char>(file), {}) == text, "User config changed");
    }
    for (const auto* invalid : {"destination=\n", "destination=other\n",
                                "destination=fm1\ndestination=h4midi",
                                "destination=fm1\n[midi_connect]", "unexpected=fm1"}) {
        { std::ofstream file(path); file << base << "[midi_connect]\n" << invalid; }
        try {
            load_config(path);
            require(false, "Accepted invalid MIDI Connect settings");
        } catch (const std::runtime_error&) {}
    }
    require(std::filesystem::exists(legacy), "Removed legacy config");
    std::filesystem::remove(path);
    std::filesystem::remove(legacy);
    std::filesystem::remove(path.parent_path());
    std::filesystem::remove(fixture);
    // Hold the real process guard before invoking the runner.
    Handle instance(CreateMutexW(nullptr, FALSE, L"Global\\BroTracker.MIDIConnect.WinMM"));
    require(instance.get() && GetLastError() != ERROR_ALREADY_EXISTS, "Cannot acquire test process guard");
    try {
        run();
        require(false, "Second instance was admitted");
    } catch (const std::runtime_error& error) {
        require(std::string(error.what()).find("already running") != std::string::npos, "Wrong guard error");
    }
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stop_event = stop.get();

    WinMM backend;
    Keeper keeper(backend, Destination::Fm1);
    using Sequence = std::vector<std::string>;
    const Sequence opened{"open output", "open input", "connect", "start"};
    const Sequence closed{"stop", "disconnect", "close input", "close output"};
    Sequence replaced = closed;
    replaced.insert(replaced.end(), opened.begin(), opened.end());
    const auto expect = [](const Sequence& expected, const char* message) {
        require(calls == expected, message);
        calls.clear();
    };

    source_present = false;
    keeper.step(0);
    expect({}, "Opened without source");
    source_present = true;
    output_present = false;
    keeper.step(1000);
    expect({}, "Fell back to H4MIDI");
    output_present = true;
    ambiguous = true;
    keeper.step(2000);
    expect({}, "Opened ambiguous output");
    ambiguous = false;
    connect_result = MIDIERR_NOTREADY;
    keeper.step(3000);
    expect({"open output", "open input", "connect", "close input", "close output"},
           "Incorrect connect failure cleanup");
    keeper.step(3500);
    expect({}, "Retried ahead of backoff");
    connect_result = 0;
    start_result = MMSYSERR_ERROR;
    keeper.step(4000);
    expect({"open output", "open input", "connect", "start", "disconnect", "close input", "close output"},
           "Incorrect start failure cleanup");
    start_result = 0;
    keeper.step(6000);
    expect(opened, "Failed to recover using the selected FM-1");
    keeper.step(7000);
    expect({}, "Replaced a healthy route");
    input_id = 4;
    output_id = 6;
    keeper.step(8000);
    expect(replaced, "Failed to reconnect with refreshed IDs");
    reinterpret_cast<void (CALLBACK*)(HMIDIIN, UINT, DWORD_PTR, DWORD_PTR, DWORD_PTR)>(midi_callback)(
        input_handle, MIM_ERROR, 0, 0, 0);
    keeper.step(9000);
    expect(replaced, "Failed to revalidate and recover after WinMM input error");
    keeper.step(10000);
    expect({}, "Repeated a historical transport failure");
    output_close_result = MIDIERR_STILLPLAYING;
    require(!backend.close().empty(), "Failed close was ignored");
    expect(closed, "Wrong shutdown order");
    output_close_result = 0;
    require(backend.close().empty(), "Could not retry owned close");
    expect({"close output"}, "Cleanup repeated already released resources");
    require(backend.close().empty(), "Idempotent close failed");
    expect({}, "Second shutdown touched resources");
    std::wstring status;
    const auto default_port = select(backend.devices(false), h4midi, status);
    require(default_port && default_port->id == output_id + 1, "Wrong H4MIDI port identity");
    auto wrong = *default_port;
    wrong.usb = L"4d4a:4155";
    require(!select({wrong}, h4midi, status), "Accepted contradictory USB identity");

    std::cout << "Windows MIDI Connect regression checks passed\n";
}
