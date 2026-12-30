#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <setupapi.h>
#include "teensy_identity.h"
#include "diagnostics.h"
#include "serial_write_limits.h"
#include "serial_receive_policy.h"
#include "ui/serial_transport.h"
#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cstring>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <vector>

namespace {
// Device setup class Ports. Only present CDC nodes with the expected USB ID
// are considered; unrelated COM ports are never opened or sent probes.
constexpr GUID ports_class{0x4d36e978,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}};
class WindowsSerialTransport final : public SerialTransport {
    std::atomic<OpenState> state_{OpenState::Failed};
    std::atomic<bool> stop_{false};
    std::atomic<bool> binary_{false};
    std::thread worker_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::array<char, 4096> rx_{};
    unsigned head_ = 0, size_ = 0;
    std::array<char, kWindowsSerialBinaryCapacity> tx_{};
    unsigned tx_size_ = 0;
    int tx_result_ = 0;
    char error_[256]{};
    std::string last_discovery_;
    FILE* log_ = nullptr;
    void Log(const char* message) {
        WindowsDiagnostic(log_, "Windows CDC", message);
    }
    void Fail(const char* operation, DWORD code = GetLastError()) {
        char description[160]{};
        FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr, code, 0, description, sizeof(description), nullptr);
        std::snprintf(error_, sizeof(error_), "%s: Win32 %lu %s", operation,
                      static_cast<unsigned long>(code), description);
        Log(error_);
    }
    std::wstring Discover() {
        HDEVINFO devices = SetupDiGetClassDevsW(&ports_class, nullptr, nullptr, DIGCF_PRESENT);
        if (devices == INVALID_HANDLE_VALUE) { Fail("enumeration failed"); return {}; }
        std::vector<std::wstring> matches;
        for (DWORD i = 0; !stop_; ++i) {
            SP_DEVINFO_DATA info{}; info.cbSize = sizeof(info);
            if (!SetupDiEnumDeviceInfo(devices, i, &info)) break;
            wchar_t identity[512]{};
            if (!SetupDiGetDeviceInstanceIdW(devices, &info, identity, 512, nullptr) ||
                !IsTeensyIdentity(identity)) continue;
            HKEY key = SetupDiOpenDevRegKey(devices, &info, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
            if (key == INVALID_HANDLE_VALUE) continue;
            wchar_t port[64]{}; DWORD bytes = sizeof(port), type = 0;
            LONG result = RegQueryValueExW(key, L"PortName", nullptr, &type,
                                           reinterpret_cast<BYTE*>(port), &bytes);
            RegCloseKey(key);
            if (result != ERROR_SUCCESS || type != REG_SZ || bytes >= sizeof(port)) continue;
            std::wstring name(port);
            if (name.size() <= 3 || name.substr(0, 3) != L"COM" ||
                name.find_first_not_of(L"0123456789", 3) != std::wstring::npos) continue;
            char line[768];
            std::snprintf(line, sizeof(line), "discovered %ls -> %ls", identity, port);
            Log(line);
            matches.push_back(name);
        }
        SetupDiDestroyDeviceInfoList(devices);
        if (matches.size() != 1) {
            const std::string reason = matches.empty() ? "waiting: no Teensy CDC device present" :
                "ambiguous: multiple Teensy CDC devices; refusing to choose";
            if (reason != last_discovery_) { Log(reason.c_str()); last_discovery_ = reason; }
            return {};
        }
        last_discovery_.clear();
        return L"\\\\.\\" + matches.front();
    }
    void Run() {
        Log("discovery begin");
        const std::wstring device = Discover();
        Log("discovery end");
        if (device.empty() || stop_) { state_ = OpenState::Failed; return; }
        Log("COM open begin");
        HANDLE port = CreateFileW(device.c_str(), GENERIC_READ | GENERIC_WRITE,
                                  0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (port == INVALID_HANDLE_VALUE) { Fail("open failed (port may be busy or removed)"); state_ = OpenState::Failed; return; }
        Log("COM open complete; configuration begin");
        DCB config{}; config.DCBlength = sizeof(config);
        bool configured = GetCommState(port, &config);
        config.BaudRate = CBR_115200; config.ByteSize = 8; config.Parity = NOPARITY;
        config.StopBits = ONESTOPBIT; config.fBinary = TRUE; config.fParity = FALSE;
        config.fOutxCtsFlow = config.fOutxDsrFlow = FALSE;
        config.fDtrControl = DTR_CONTROL_ENABLE; config.fRtsControl = RTS_CONTROL_ENABLE;
        config.fDsrSensitivity = config.fOutX = config.fInX = config.fAbortOnError = FALSE;
        // All OS serial calls occur on this worker, never the SDL thread.
        // Reads return immediately; writes have a finite driver timeout.
        COMMTIMEOUTS timeouts{}; timeouts.ReadIntervalTimeout = MAXDWORD;
        timeouts.WriteTotalTimeoutConstant = 100;
        configured = configured && SetCommState(port, &config) &&
            SetCommTimeouts(port, &timeouts) && PurgeComm(port, PURGE_RXCLEAR | PURGE_TXCLEAR);
        if (!configured || stop_) {
            if (!configured) Fail("CDC configuration failed");
            CloseHandle(port);
            state_ = OpenState::Failed;
            return;
        }
        Log("opened identified Teensy; 115200 8N1, DTR/RTS enabled");
        state_ = OpenState::Opened;
#ifndef BROTRACKER_BTX_BINARY_ONLY
        bool first_state = true;
        char received_line[256]{}; unsigned received_used = 0;
#endif
        while (!stop_) {
            char outgoing[kWindowsSerialBinaryCapacity]{}; unsigned outgoing_size = 0;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (tx_size_ && !tx_result_) {
                    outgoing_size = tx_size_;
                    std::memcpy(outgoing, tx_.data(), outgoing_size);
                }
            }
            if (outgoing_size) {
#ifndef BROTRACKER_BTX_BINARY_ONLY
                if (std::strncmp(outgoing, "BTTEST1 HELLO", 12) == 0) Log("HELLO WriteFile begin");
#endif
                DWORD written = 0;
                if (!WriteFile(port, outgoing, outgoing_size, &written, nullptr) || written == 0) {
                    Fail("write failed/timeout"); break;
                }
#ifndef BROTRACKER_BTX_BINARY_ONLY
                if (std::strncmp(outgoing, "BTTEST1 HELLO", 12) == 0) Log("HELLO WriteFile complete");
#endif
                std::lock_guard<std::mutex> lock(mutex_);
                tx_result_ = static_cast<int>(written);
            }
            char incoming[512];
            bool read_failed = false, received_any = false, receive_full = false;
            // Drain queued driver data before sleeping. Check for UI writes
            // between batches and leave unread bytes in the driver when the
            // bounded queue cannot accept a full batch.
            for (unsigned batch = 0; batch < 4; ++batch) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (stop_ || (tx_size_ && !tx_result_)) break;
                    if (rx_.size() - size_ < sizeof(incoming)) { receive_full = true; break; }
                }
                DWORD count = 0;
                if (!ReadFile(port, incoming, sizeof(incoming), &count, nullptr)) {
                    Fail("read failed/disconnected"); read_failed = true; break;
                }
                if (!count) break;
                received_any = true;
#ifndef BROTRACKER_BTX_BINARY_ONLY
                // Timestamp only startup landmarks and the first protocol state.
                // The shared parser still owns handshake/command semantics.
                for (DWORD i = 0; !binary_ && i < count; ++i) {
                    const char c = incoming[i];
                    if (c == '\r') continue;
                    if (c == '\n') {
                        received_line[received_used] = '\0';
                        if (first_state && std::strncmp(received_line, "BTTEST1 STATE ", 14) == 0) {
                            Log(received_line); first_state = false;
                        } else if (std::strcmp(received_line, "USB AUDIO: ENABLED") == 0 ||
                                   std::strstr(received_line, "playback armed Samples/test.wav")) Log(received_line);
                        received_used = 0;
                    } else if (received_used + 1 < sizeof(received_line)) received_line[received_used++] = c;
                }
#endif
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    const auto tail = (head_ + size_) % rx_.size();
                    const auto first = std::min<std::size_t>(count, rx_.size() - tail);
                    std::memcpy(rx_.data() + tail, incoming, first);
                    std::memcpy(rx_.data(), incoming + first, count - first);
                    size_ += count;
                }
            }
            if (read_failed) break;
            // Return through stop/TX arbitration after each bounded batch, but
            // never impose a 5-ms rate limit while raw input is still queued.
            if (!WindowsSerialReceiveWait(received_any, receive_full)) continue;
            std::unique_lock<std::mutex> wait_lock(mutex_);
            wake_.wait_for(wait_lock,std::chrono::milliseconds(5),[this,receive_full] {
                return stop_ || (tx_size_ && !tx_result_) ||
                    (receive_full && rx_.size() - size_ >= 512);
            });
        }
        CloseHandle(port);
        Log("serial handle closed");
        state_ = OpenState::Failed;
    }
public:
    ~WindowsSerialTransport() override { Close(); if (worker_.joinable()) worker_.join(); }
    bool Open(FILE* log, const char*) override {
        return RequestOpen(log, nullptr) == OpenState::Opened;
    }
    OpenState RequestOpen(FILE* log, const char*) override {
        const auto state = state_.load();
        if (state == OpenState::Opened && !stop_) return state;
        if (state != OpenState::Failed) return OpenState::Opening;
        if (worker_.joinable()) worker_.join(); // worker has already finished
        log_ = log; binary_ = false; stop_ = false; head_ = size_ = tx_size_ = 0; tx_result_ = 0;
        state_ = OpenState::Opening;
        worker_ = std::thread([this] { Run(); });
        return OpenState::Opening;
    }
    OpenState OpenProgress() override {
        const auto state = state_.load();
        return state == OpenState::Opened && stop_ ? OpenState::Opening : state;
    }
    void Close() override { stop_ = true; wake_.notify_one(); } // No UI-thread wait for serial I/O.
    bool Healthy() override { return state_ == OpenState::Opened && !stop_; }
    int Read(char* data, unsigned capacity) override {
        if (!Healthy()) return -1;
        std::lock_guard<std::mutex> lock(mutex_);
        const auto count = std::min(capacity, size_);
        const auto first = std::min<std::size_t>(count, rx_.size() - head_);
        std::memcpy(data, rx_.data() + head_, first);
        std::memcpy(data + first, rx_.data(), count - first);
        head_ = (head_ + count) % rx_.size();
        size_ -= count;
        if (count) wake_.notify_one(); // Release a queue-blocked reader promptly.
        return static_cast<int>(count);
    }
    int Write(const char* data, unsigned count) override {
        if (!Healthy()) return -1;
        std::lock_guard<std::mutex> lock(mutex_);
        if (tx_result_) { int result = tx_result_; tx_result_ = 0; tx_size_ = 0; return result; }
        if (!tx_size_) {
            count = WindowsSerialBinaryPrefix(count,binary_);
            std::memcpy(tx_.data(), data, count); tx_size_ = count; wake_.notify_one();
        }
        return 0;
    }
    void BinaryMode(bool enabled) override { binary_=enabled; }
    const char* Error() const override { return error_; }
};
}
std::unique_ptr<SerialTransport> MakeSerialTransport() { return std::make_unique<WindowsSerialTransport>(); }
