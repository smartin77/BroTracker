#pragma once

#include "binary_pattern.h"
#include "device_facts.h"
#include "core/audio/wav_buffer_loader.h"
#include "midi_note_delay_service.h"
#include "wall_clock.h"

namespace BroTracker::BinaryTransport {

using BinaryPattern::Packet;
using BinaryUsb::Frame;
using BinaryUsb::RequestId;
using BinaryUsb::Result;

enum class Operation : uint8_t { Query, Start, Pause, Continue, Tempo, Mute, Volume, Gains, Diagnostics, Device, AudioSelect, MidiDelayGet, MidiDelaySet, ClockGet, ClockSet };
struct ClockUpdate {
    RequestId query = 0;
    uint32_t utc = 0;
    ClockQuality quality = ClockQuality::Unknown;
    uint16_t offset_code = 0;
};

struct Command {
    Operation operation = Operation::Query;
    uint32_t value = 0;
    Pcm16ChannelGains gains{};
    ClockUpdate clock{};
};

bool WriteCommand(const BinaryUsb::Host&, Packet&, RequestId, const Command&) noexcept;
Result Admit(BinaryUsb::Device&, const Frame&, Command&) noexcept;

enum class ClockResult : uint8_t { State, Applied, Kept, Stale, Invalid, Busy };
struct ClockReply {
    ClockResult result = ClockResult::Stale;
    uint32_t utc = 0;
    ClockQuality quality = ClockQuality::Unknown;
};

// The frame must have been accepted by Admit. Recheck its connection at use.
ClockResult ApplyClock(const BinaryUsb::Device&, WallClockDevice&, const Frame&,
                       const Command&, uint32_t now, bool can_write) noexcept;
bool WriteClockReply(const BinaryUsb::Device&, Packet&, RequestId, Operation, const ClockReply&) noexcept;
bool ReadClockReply(BinaryUsb::Host&, const Frame&, RequestId, Operation, ClockReply&) noexcept;

struct Position {
    uint32_t activation = 0;
    PatternTransportState transport = PatternTransportState::Stopped;
    PatternFault fault = PatternFault::None;
    ConsumedPatternPosition consumed{};
    uint8_t rows = 0, channels = 0;
};

Position FromSnapshot(const PatternBringUpStatus&) noexcept;
bool WritePosition(const BinaryUsb::Device&, Packet&, const Position&) noexcept;
bool ReadPosition(const BinaryUsb::Host&, const Frame&, uint32_t activation,
                  uint64_t origin, unsigned entry, Position&) noexcept;

struct Meter {
    std::array<uint16_t, 8> peaks{};
    uint8_t midi_activity = 0;
};

bool WriteMeter(const BinaryUsb::Device&, Packet&, const Meter&) noexcept;
bool ReadMeter(const BinaryUsb::Host&, const Frame&, Meter&) noexcept;
bool WritePerformance(const BinaryUsb::Device&, Packet&, const PatternPerformance&) noexcept;
bool ReadPerformance(const BinaryUsb::Host&, const Frame&, PatternPerformance&) noexcept;

// Only offer telemetry when reliable work and ownership reconciliation have
// yielded. A refused offer keeps no stale frame: next service samples again.
class Cadence {
public:
    bool PositionDue(uint32_t now, bool ready) noexcept { return Due(now, ready, 50, position_); }
    bool MeterDue(uint32_t now, bool ready) noexcept { return Due(now, ready, 40, meter_); }
    bool PerformanceDue(uint32_t now, bool ready) noexcept { return Due(now, true, 1000, performance_) && ready; }
    bool EventDue(uint32_t now) noexcept {return Due(now,true,1000,event_);}

private:
    static bool Due(uint32_t now, bool ready, uint32_t interval, uint32_t& last) noexcept {
        if (!ready || now - last < interval) return false;
        last = now;
        return true;
    }
    uint32_t position_ = 0, meter_ = 0, performance_ = 0, event_ = 0;
};

// Explicit GET counters. The foreground fills this from the same existing
// streaming, audio-memory and MIDI snapshots used by the text diagnostics.
struct Diagnostics {
    struct Voice {
        uint32_t position = 0, underruns = 0, eofs = 0, min_ready = 0, hash = 0;
        bool sample = false;
    };
    uint32_t reads = 0, io_errors = 0, p99_us = 0, max_read_us = 0, stale_reads = 0;
    uint32_t download_steps = 0, download_read_us = 0, download_acquire_us = 0;
    uint32_t path_bytes = 0, paths = 0, path_capacity = 0, path_limit = 0;
    uint32_t job_steps = 0, job_max_us = 0;
    uint32_t allocation_failures = 0, audio_blocks = 0, peak_audio_blocks = 0;
    uint32_t midi_submitted = 0, midi_busy = 0, midi_late = 0, midi_overflow = 0;
    uint32_t midi_disconnect = 0, midi_max_lateness_us = 0, midi_cleanup = 0;
    uint32_t midi_transport_failure = 0, midi_transfers = 0, midi_queued = 0;
    uint8_t midi_output = 0;
    std::array<Voice, kStreamVoiceCount> voices{};
    struct Tx {
        uint32_t used = 0, count = 0, peak_bytes = 0, peak_messages = 0, rejected = 0, storage_bytes = 0;
    } tx;
    bool tx_available = false;
};

bool WriteDiagnostics(const BinaryUsb::Device&, Packet&, RequestId, const Diagnostics&) noexcept;
bool ReadDiagnostics(BinaryUsb::Host&, const Frame&, RequestId, Diagnostics&) noexcept;

struct DeviceStatus {
    std::array<char, 11> board{};
    AudioOutputChoice route = AudioOutputChoice::Default;
    AudioInitialization initialization = AudioInitialization::Uninitialized;
    bool swap_channels = false;
    uint8_t midi_output = 0, midi_delay_intent = 0, midi_delay_effective = 0, condition = 0;
};

bool WriteDeviceStatus(const BinaryUsb::Device&, Packet&, RequestId, Operation, const DeviceStatus&) noexcept;
bool ReadDeviceStatus(BinaryUsb::Host&, const Frame&, RequestId, Operation, DeviceStatus&) noexcept;

enum class AudioSelectionResult : uint8_t {
    Selected, RestartRequired, ShieldEnableFailed, ShieldLineMuteFailed,
    ShieldVolumeFailed, ShieldUnmuteFailed, ShieldReadbackFailed,
    ShieldConfigurationMismatch, Failed
};

AudioSelectionResult AudioResult(const char* error) noexcept;

// Use the existing foreground audio selection owner and capture its committed
// facts after it returns. Invoke only after admitting the binary command.
template<class Select, class Snapshot>
bool ApplyAudioSelection(const Command& command, Select&& select, Snapshot&& snapshot, DeviceStatus& status) {
    if (command.operation != Operation::AudioSelect || command.value > 7) return false;
    const auto result = AudioResult(select(AudioOutputChoice(command.value & 3), (command.value & 4) != 0));
    status = snapshot();
    status.condition = uint8_t(result);
    return true;
}

// Foreground under the same MIDI exclusion as the text command. The packet
// request ID supplies the correlation formerly carried in the MIDI line.
template<class Output>
bool ApplyMidiDelay(const Command& command, RequestId request, bool connected,
                    PatternTransportState transport, const Output& output,
                    MidiOutput& midi, DeviceStatus& status) {
    if (!request || (command.operation != Operation::MidiDelayGet &&
        command.operation != Operation::MidiDelaySet)) return false;
    const auto reply = ApplyMidiDelayRequest(
        {request, command.value, command.operation == Operation::MidiDelaySet},
        connected, transport == PatternTransportState::Stopped, output, midi);
    status.route = output.Active();
    status.initialization = output.Initialization();
    status.midi_delay_intent = uint8_t(reply.intent);
    status.midi_delay_effective = uint8_t(reply.effective);
    status.condition = uint8_t(reply.condition);
    return true;
}

struct Preparation {
    std::string_view path{};
    uint64_t frames = 0, capacity = 0, address = 0;
    uint32_t sample_rate = 0, checksum = 0;
    uint8_t status = 0;
    WavBufferStatus validation = WavBufferStatus::IoError;
    bool attempted = false, sd_ready = false, checksum_valid = false;
};

struct Inspection {
    std::string_view path{};
    WavMetadata metadata{};
    uint8_t open_status = 0;
    WavBufferStatus validation = WavBufferStatus::IoError;
    bool sd_ready = false;
};

struct InspectionTotal {
    uint64_t bytes = 0;
    bool valid = false;
};

// Decoded paths borrow the receive buffer until the next input byte.
bool WritePreparation(const BinaryUsb::Device&, Packet&, const Preparation&) noexcept;
bool ReadPreparation(const BinaryUsb::Host&, const Frame&, Preparation&) noexcept;
bool WriteInspection(const BinaryUsb::Device&, Packet&, const Inspection&) noexcept;
bool ReadInspection(const BinaryUsb::Host&, const Frame&, Inspection&) noexcept;
bool WriteInspectionTotal(const BinaryUsb::Device&, Packet&, const InspectionTotal&) noexcept;
bool ReadInspectionTotal(const BinaryUsb::Host&, const Frame&, InspectionTotal&) noexcept;

template<class Prepared>
Preparation StartupPreparation(const Prepared& source, std::string_view path) noexcept {
    return {path, source.view.frame_count, source.capacity, source.address, source.view.sample_rate_hz,
        source.pcm_checksum, uint8_t(source.result.status), source.result.load_status,
        source.attempted, source.sd_ready, source.checksum_valid};
}

// Main-owned cursor over immutable boot evidence. An admitted or partial
// frame belongs to the existing TX owner. The next record waits until the
// caller grants capacity after control and ownership traffic.
class StartupReports {
public:
    bool Begin(uint64_t epoch) noexcept {
        if (!epoch || epoch == epoch_) return false;
        epoch_ = epoch;
        index_ = 0;
        return true;
    }

    bool Pending(uint64_t epoch, unsigned preparation_count, unsigned inspection_count) const noexcept {
        return epoch && epoch == epoch_ && index_ <= preparation_count + inspection_count;
    }

    template<class Inspect, class Send>
    bool Step(const BinaryUsb::Device& device, Packet& packet, const Preparation* preparation,
              unsigned preparation_count, const Inspect& inspection, const char* const* paths,
              unsigned inspection_count, Send&& send) {
        if (!Pending(device.ReadyEpoch(), preparation_count, inspection_count)) return false;
        bool written;
        if (index_ < preparation_count) {
            written = WritePreparation(device, packet, preparation[index_]);
        } else if (index_ - preparation_count < inspection_count) {
            const unsigned file = index_ - preparation_count;
            const auto& source = inspection.files[file];
            written = WriteInspection(device, packet, {paths[file], source.metadata,
                uint8_t(source.open_status), source.validation, inspection.sd_ready});
        } else {
            InspectionTotal total;
            total.valid = inspection.Total(total.bytes);
            written = WriteInspectionTotal(device, packet, total);
        }
        if (!written || !send(packet.frame)) return false;
        ++index_;
        return true;
    }

private:
    uint64_t epoch_ = 0;
    unsigned index_ = 0;
};

struct Event {
    uint32_t failures = 0, allocation_failures = 0;
    PatternFault fault = PatternFault::None, last_fault = PatternFault::None;
    PatternPlayerStatus player_error = PatternPlayerStatus::Success;
    uint8_t midi_output = 0;
};

bool WriteEvent(const BinaryUsb::Device&, Packet&, const Event&) noexcept;
bool ReadEvent(const BinaryUsb::Host&, const Frame&, Event&) noexcept;

struct Reply {
    PatternRequestStatus admission = PatternRequestStatus::Accepted;
    PatternPlayerStatus application = PatternPlayerStatus::Success;
    Position position{};
    uint32_t tempo = 0, published_tempo = 0, volume_current = 0;
    uint8_t mute = 0, volume = 0;
    Pcm16ChannelGains gains{};
};

Reply FromSnapshot(const PatternBringUpStatus&, PatternRequestStatus, PatternPlayerStatus) noexcept;
bool WriteReply(const BinaryUsb::Device&, Packet&, RequestId, Operation, const Reply&) noexcept;
bool ReadReply(BinaryUsb::Host&, const Frame&, RequestId, Operation, Reply&) noexcept;

template<class Control>
PatternRequestStatus Submit(Control& controller, const Command& command, uint32_t& application_id) {
    const auto state = controller.Snapshot();
    application_id = 0;
    switch (command.operation) {
    case Operation::Query: return PatternRequestStatus::Accepted;
    case Operation::Start: return controller.Submit(PatternRequest::Start);
    case Operation::Pause: return controller.Submit(PatternRequest::Pause);
    case Operation::Continue: return controller.Submit(PatternRequest::Continue);
    case Operation::Tempo:
        application_id = state.next_tempo_id;
        return controller.SubmitTempo(command.value, application_id);
    case Operation::Mute:
        application_id = state.next_mute_id;
        return controller.SubmitMute(command.value, application_id);
    case Operation::Volume:
        application_id = state.next_volume_id;
        return controller.SubmitVolume(command.value, application_id);
    case Operation::Gains:
        application_id = state.next_gain_id;
        return controller.SubmitGains(command.gains, application_id);
    default: return PatternRequestStatus::InvalidRequest;
    }
}

// A single foreground transport mutation, independent of the priority STOP
// request. Route all existing audio acknowledgements before submitting new
// transport work. Device IDs come from that audio owner's boot-scoped counters.
class Completion {
public:
    template<class Control>
    bool Begin(Control& controller, uint64_t epoch, RequestId request,
               const Command& command, bool allowed) {
        if (request_ || !epoch || !request || command.operation > Operation::Gains) return false;
        epoch_ = epoch;
        request_ = request;
        operation_ = command.operation;
        admission_ = allowed ? Submit(controller, command, application_id_) : PatternRequestStatus::InvalidRequest;
        ready_ = admission_ != PatternRequestStatus::Accepted || operation_ == Operation::Query;
        return true;
    }

    void Applied(const PatternAppliedRequest&) noexcept;
    void Update(const PatternBringUpStatus&) noexcept;

    template<class Send>
    bool SendResult(BinaryUsb::Device& device, Packet& packet, const PatternBringUpStatus& state, Send&& send) {
        if (!request_) return false;
        if (epoch_ != device.ReadyEpoch()) {
            *this = {};
            return false;
        }
        Update(state);
        if (!ready_ || !WriteReply(device, packet, request_, operation_, FromSnapshot(state, admission_, application_)) ||
            !send(packet.frame)) return false;
        device.FinishPattern(epoch_, request_);
        *this = {};
        return true;
    }

    bool Pending() const noexcept { return request_ != 0; }

private:
    uint64_t epoch_ = 0;
    uint32_t application_id_ = 0;
    RequestId request_ = 0;
    Operation operation_ = Operation::Query;
    PatternRequestStatus admission_ = PatternRequestStatus::Accepted;
    PatternPlayerStatus application_ = PatternPlayerStatus::Success;
    bool ready_ = false;
};

// Foreground state for the foundation priority request. The caller invokes
// Submit under the existing audio exclusion, routes TakeApplied notifications
// in order and runs production cancellation/checkpoint hooks before delivery.
class StopCompletion {
public:
    Result Admit(BinaryUsb::Device& device, const Frame& frame) noexcept {
        const auto result = device.AdmitStop(frame);
        if (result == Result::Accepted) Track(frame.epoch, frame.request);
        return result;
    }

    // The shared BTT link has already admitted this request.
    bool Track(BinaryUsb::ConnectionSessionId epoch, RequestId request) noexcept {
        if (!epoch || !request || (phase_ != Phase::Idle && epoch == epoch_)) return false;
        *this = {};
        epoch_ = epoch;
        request_ = request;
        phase_ = Phase::Queued;
        return true;
    }

    template<class Control>
    void Submit(BinaryUsb::Device& device, Control& controller) {
        if (phase_ != Phase::Queued) return;
        if (epoch_ != device.ReadyEpoch()) {
            *this = {};
            return;
        }
        if (controller.SubmitStop(application_id_) == PatternRequestStatus::Accepted)
            phase_ = Phase::Submitted;
    }

    bool Applied(const PatternAppliedRequest& applied) noexcept {
        if (phase_ != Phase::Submitted || applied.request != PatternRequest::Stop ||
            applied.publication_id != application_id_) return false;
        result_ = applied.result == PatternPlayerStatus::Success ? Result::Completed : Result::OutcomeUnknown;
        phase_ = Phase::Applied;
        return true;
    }

    template<class Control>
    bool TakeApplied(Control& controller, PatternAppliedRequest& applied) noexcept {
        return phase_ == Phase::Submitted && controller.TakeAppliedStop(application_id_, applied) && Applied(applied);
    }

    template<class Link>
    bool SendLinkResult(Link& link) {
        if (phase_ != Phase::Applied || !link.CompleteStop({epoch_, request_}, result_)) return false;
        *this = {};
        return true;
    }

    template<class Send>
    bool SendResult(BinaryUsb::Device& device, Send&& send) {
        BinaryUsb::Control reply;
        if (phase_ != Phase::Applied || !device.StopResult(epoch_, request_, result_, reply) ||
            !send(reply.View())) return false;
        device.ObserveStop(epoch_, request_, result_);
        *this = {};
        return true;
    }

private:
    enum class Phase : uint8_t { Idle, Queued, Submitted, Applied };
    uint64_t epoch_ = 0;
    RequestId request_ = 0;
    uint32_t application_id_ = 0;
    Phase phase_ = Phase::Idle;
    Result result_ = Result::Ignored;
};

}
