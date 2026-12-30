#include "binary_transport.h"
#include "pattern_telemetry.h"
#include "resource_path.h"
#include <algorithm>

namespace BroTracker::BinaryTransport {
namespace {
using BinaryUsb::Message;
constexpr unsigned kPrefix = 1, kPosition = 26, kReply = kPrefix + 2 + kPosition + 10 + 24;

struct Writer {
    uint8_t* cursor;
    void Put(uint64_t value, unsigned width = 1) noexcept {
        for (unsigned i = 0; i < width; ++i) *cursor++ = uint8_t(value >> (8 * i));
    }
};

struct Reader {
    const uint8_t* cursor;
    uint64_t Get(unsigned width = 1) noexcept {
        uint64_t value = 0;
        for (unsigned i = 0; i < width; ++i) value |= uint64_t(*cursor++) << (8 * i);
        return value;
    }
};

unsigned CommandSize(Operation operation) noexcept {
    switch (operation) {
    case Operation::Diagnostics:
    case Operation::Device:
    case Operation::MidiDelayGet:
    case Operation::ClockGet:
    case Operation::Query:
    case Operation::Start:
    case Operation::Pause:
    case Operation::Continue: return kPrefix;
    case Operation::Mute:
    case Operation::Volume:
    case Operation::AudioSelect:
    case Operation::MidiDelaySet: return kPrefix + 1;
    case Operation::Tempo: return kPrefix + 2;
    case Operation::Gains: return kPrefix + 24;
    case Operation::ClockSet: return kPrefix + 11;
    }
    return 0;
}

bool Valid(const Command& command) noexcept {
    switch (command.operation) {
    case Operation::Tempo: return ValidInteractiveTempo(command.value);
    case Operation::Mute: return command.value <= 255;
    case Operation::Volume: return command.value <= 100;
    case Operation::AudioSelect: return command.value <= 7;
    case Operation::MidiDelaySet: return command.value <= kMaximumMidiNoteDelayMs;
    case Operation::ClockSet:
        return command.value == 0 && unsigned(command.clock.quality) <= UINT8_MAX;
    case Operation::Gains:
        for (auto value : command.gains.channels)
            if (value > kPcm16UnityGain) return false;
        return true;
    default: return CommandSize(command.operation) && command.value == 0;
    }
}

constexpr uint32_t Diagnostics::*kCounters[] = {
    &Diagnostics::reads, &Diagnostics::io_errors, &Diagnostics::p99_us,
    &Diagnostics::max_read_us, &Diagnostics::stale_reads, &Diagnostics::download_steps,
    &Diagnostics::download_read_us, &Diagnostics::download_acquire_us, &Diagnostics::path_bytes,
    &Diagnostics::paths, &Diagnostics::path_capacity, &Diagnostics::path_limit,
    &Diagnostics::job_steps, &Diagnostics::job_max_us, &Diagnostics::allocation_failures,
    &Diagnostics::audio_blocks, &Diagnostics::peak_audio_blocks, &Diagnostics::midi_submitted,
    &Diagnostics::midi_busy, &Diagnostics::midi_late, &Diagnostics::midi_overflow,
    &Diagnostics::midi_disconnect, &Diagnostics::midi_max_lateness_us, &Diagnostics::midi_cleanup,
    &Diagnostics::midi_transport_failure, &Diagnostics::midi_transfers, &Diagnostics::midi_queued
};
constexpr unsigned kDiagnostics = kPrefix + 4 * (sizeof(kCounters) / sizeof(*kCounters)) + 1 + kStreamVoiceCount * 21;
constexpr unsigned kTxMetrics = 24;
static_assert(kDiagnostics + kTxMetrics <= Bulk::kPayload);

void PutPosition(Writer& out, const Position& position) noexcept {
    out.Put(position.activation, 4);
    out.Put(uint8_t(position.transport));
    out.Put(uint8_t(position.fault));
    out.Put(position.consumed.valid);
    out.Put(position.consumed.absolute_tick, 8);
    out.Put(position.consumed.loop_index, 8);
    out.Put(position.consumed.pattern_row);
    out.Put(position.rows);
    out.Put(position.channels);
}

bool Valid(const Position& position) noexcept {
    const auto& p = position.consumed;
    if (position.transport > PatternTransportState::Paused || position.fault > PatternFault::Allocation ||
        position.rows > kRealtimePatternRowCapacity || position.channels > kRealtimePatternChannelCapacity)
        return false;
    if (!p.valid) return !p.absolute_tick && !p.pattern_row && !p.loop_index;
    return position.transport != PatternTransportState::Stopped && position.channels &&
        p.pattern_row < position.rows;
}

bool GetPosition(Reader& in, Position& position) noexcept {
    position.activation = uint32_t(in.Get(4));
    position.transport = PatternTransportState(in.Get());
    position.fault = PatternFault(in.Get());
    const auto valid = in.Get();
    position.consumed = {valid == 1, in.Get(8), 0, 0};
    position.consumed.loop_index = in.Get(8);
    position.consumed.pattern_row = in.Get();
    position.rows = uint8_t(in.Get());
    position.channels = uint8_t(in.Get());
    return valid <= 1 && Valid(position);
}
}

bool WriteCommand(const BinaryUsb::Host& host, Packet& packet, RequestId id, const Command& command) noexcept {
    if (!Valid(command)) return false;
    Writer out{packet.Init(Message::TransportCommand, id, CommandSize(command.operation))};
    out.Put(uint8_t(command.operation));
    switch (command.operation) {
    case Operation::ClockSet:
        out.Put(command.clock.query, 4);
        out.Put(command.clock.utc, 4);
        out.Put(unsigned(command.clock.quality));
        out.Put(command.clock.offset_code, 2);
        break;
    case Operation::Gains:
        for (auto value : command.gains.channels) out.Put(value, 3);
        break;
    case Operation::Tempo: out.Put(command.value, 2); break;
    case Operation::AudioSelect:
    case Operation::MidiDelaySet:
    case Operation::Volume:
    case Operation::Mute: out.Put(command.value); break;
    default: break;
    }
    return host.StampTransport(packet.frame);
}

Result Admit(BinaryUsb::Device& device, const Frame& frame, Command& command) noexcept {
    if (frame.message != Message::TransportCommand || !frame.body.data ||
        frame.body.size < kPrefix) return Result::Ignored;
    Reader in{frame.body.data};
    Command next{Operation(in.Get())};
    if (frame.body.size != CommandSize(next.operation)) return Result::Ignored;
    switch (next.operation) {
    case Operation::ClockSet:
        next.clock.query = uint32_t(in.Get(4));
        next.clock.utc = uint32_t(in.Get(4));
        next.clock.quality = ClockQuality(in.Get());
        next.clock.offset_code = uint16_t(in.Get(2));
        break;
    case Operation::Gains:
        for (auto& value : next.gains.channels) value = uint32_t(in.Get(3));
        break;
    case Operation::Tempo: next.value = uint32_t(in.Get(2)); break;
    case Operation::AudioSelect:
    case Operation::MidiDelaySet:
    case Operation::Volume:
    case Operation::Mute: next.value = uint32_t(in.Get()); break;
    default: break;
    }
    if (!Valid(next)) return Result::Ignored;
    const auto result = device.AdmitTransport(frame);
    if (result == Result::Accepted) command = next;
    return result;
}

ClockResult ApplyClock(const BinaryUsb::Device& device, WallClockDevice& clock,
                       const Frame& frame, const Command& command, uint32_t now,
                       bool can_write) noexcept {
    if (!frame.epoch || frame.epoch != device.ReadyEpoch()) return ClockResult::Stale;
    if (command.operation == Operation::ClockGet)
        return clock.Query(frame.request, now, frame.epoch) ? ClockResult::State : ClockResult::Stale;
    if (command.operation != Operation::ClockSet) return ClockResult::Invalid;
    if (!can_write) return ClockResult::Busy;
    const auto& update = command.clock;
    switch (clock.Set(update.query, frame.epoch, update.utc, unsigned(update.quality),
                      update.offset_code, now)) {
    case WallClockDevice::Result::Applied: return ClockResult::Applied;
    case WallClockDevice::Result::Kept: return ClockResult::Kept;
    case WallClockDevice::Result::Invalid: return ClockResult::Invalid;
    case WallClockDevice::Result::Stale: return ClockResult::Stale;
    }
    return ClockResult::Invalid;
}

namespace {
bool ValidClockResult(Operation operation, ClockResult result) noexcept {
    if (operation == Operation::ClockGet)
        return result == ClockResult::State || result == ClockResult::Stale;
    return operation == Operation::ClockSet &&
        result >= ClockResult::Applied && result <= ClockResult::Busy;
}
}

bool WriteClockReply(const BinaryUsb::Device& device, Packet& packet, RequestId id,
                     Operation operation, const ClockReply& reply) noexcept {
    if (!id || !ValidClockResult(operation, reply.result) ||
        reply.quality > ClockQuality::Synchronized) return false;
    Writer out{packet.Init(Message::TransportReply, id, 7)};
    out.Put(uint8_t(operation));
    out.Put(uint8_t(reply.result));
    out.Put(reply.utc, 4);
    out.Put(unsigned(reply.quality));
    return device.StampTransport(packet.frame);
}

bool ReadClockReply(BinaryUsb::Host& host, const Frame& frame, RequestId id,
                    Operation operation, ClockReply& reply) noexcept {
    if (!id || frame.message != Message::TransportReply || frame.request != id ||
        !frame.body.data || frame.body.size != 7 || !host.MatchTransport(frame)) return false;
    Reader in{frame.body.data};
    if (Operation(in.Get()) != operation) return false;
    const ClockReply next{ClockResult(in.Get()), uint32_t(in.Get(4)), ClockQuality(in.Get())};
    if (!ValidClockResult(operation, next.result) || next.quality > ClockQuality::Synchronized ||
        !host.FinishPattern(id)) return false;
    reply = next;
    return true;
}

Position FromSnapshot(const PatternBringUpStatus& state) noexcept {
    return {state.pattern_context, state.transport, state.fault, state.position,
        uint8_t(state.active_rows), uint8_t(state.active_channels)};
}

bool WritePosition(const BinaryUsb::Device& device, Packet& packet, const Position& position) noexcept {
    if (!Valid(position)) return false;
    Writer out{packet.Init(Message::Telemetry, 0, kPrefix + kPosition)};
    out.Put(0);
    PutPosition(out, position);
    return device.StampTransport(packet.frame);
}

bool ReadPosition(const BinaryUsb::Host& host, const Frame& frame, uint32_t activation,
                  uint64_t origin, unsigned entry, Position& position) noexcept {
    if (frame.message != Message::Telemetry || frame.body.size != kPrefix + kPosition ||
        !host.MatchTransport(frame) || frame.body.data[0]) return false;
    Reader in{frame.body.data + kPrefix};
    Position next;
    if (!GetPosition(in, next) || next.activation != activation) return false;
    const auto& p = next.consumed;
    if (!MatchesPatternActivation({false, p.valid, p.absolute_tick, p.pattern_row, p.loop_index,
                                   next.rows, next.channels}, origin, entry)) return false;
    position = next;
    return true;
}

bool WriteMeter(const BinaryUsb::Device& device, Packet& packet, const Meter& meter) noexcept {
    Writer out{packet.Init(Message::Telemetry, 0, kPrefix + 17)};
    out.Put(1);
    for (auto peak : meter.peaks) out.Put(peak, 2);
    out.Put(meter.midi_activity);
    return device.StampTransport(packet.frame);
}

bool ReadMeter(const BinaryUsb::Host& host, const Frame& frame, Meter& meter) noexcept {
    if (frame.message != Message::Telemetry || frame.body.size != kPrefix + 17 ||
        !host.MatchTransport(frame) || frame.body.data[0] != 1) return false;
    Reader in{frame.body.data + kPrefix};
    for (auto& peak : meter.peaks) peak = uint16_t(in.Get(2));
    meter.midi_activity = uint8_t(in.Get());
    return true;
}

bool WritePerformance(const BinaryUsb::Device& device, Packet& packet, const PatternPerformance& perf) noexcept {
    Writer out{packet.Init(Message::Telemetry, 0, kPrefix + 24)};
    out.Put(2);
    for (auto count : {perf.callbacks, perf.steady_callbacks, perf.initialization_cycles,
                       perf.maximum_cycles, perf.over_budget, perf.budget_cycles}) out.Put(count, 4);
    return device.StampTransport(packet.frame);
}

bool ReadPerformance(const BinaryUsb::Host& host, const Frame& frame, PatternPerformance& perf) noexcept {
    if (frame.message != Message::Telemetry || frame.body.size != kPrefix + 24 ||
        !host.MatchTransport(frame) || frame.body.data[0] != 2) return false;
    Reader in{frame.body.data + kPrefix};
    PatternPerformance next{uint32_t(in.Get(4)), uint32_t(in.Get(4)), uint32_t(in.Get(4)),
                            uint32_t(in.Get(4)), uint32_t(in.Get(4)), uint32_t(in.Get(4))};
    if (next.steady_callbacks > next.callbacks || next.over_budget > next.steady_callbacks ||
        !next.budget_cycles) return false;
    perf = next;
    return true;
}

bool WriteDiagnostics(const BinaryUsb::Device& device, Packet& packet, RequestId id,
                      const Diagnostics& diagnostics) noexcept {
    Writer out{packet.Init(Message::TransportReply, id, kDiagnostics + (diagnostics.tx_available ? kTxMetrics : 0))};
    out.Put(uint8_t(Operation::Diagnostics));
    for (auto member : kCounters) out.Put(diagnostics.*member, 4);
    out.Put(diagnostics.midi_output);
    for (const auto& voice : diagnostics.voices) {
        for (auto count : {voice.position, voice.underruns, voice.eofs, voice.min_ready, voice.hash})
            out.Put(count, 4);
        out.Put(voice.sample);
    }
    if (diagnostics.tx_available) {
        const auto& tx = diagnostics.tx;
        for (auto value : {tx.used, tx.count, tx.peak_bytes, tx.peak_messages, tx.rejected, tx.storage_bytes})
            out.Put(value, 4);
    }
    return device.StampTransport(packet.frame);
}

bool ReadDiagnostics(BinaryUsb::Host& host, const Frame& frame, RequestId id,
                     Diagnostics& diagnostics) noexcept {
    if (frame.message != Message::TransportReply || frame.request != id ||
        (frame.body.size != kDiagnostics && frame.body.size != kDiagnostics + kTxMetrics) ||
        !host.MatchTransport(frame) ||
        frame.body.data[0] != uint8_t(Operation::Diagnostics)) return false;
    Reader in{frame.body.data + kPrefix};
    Diagnostics next;
    for (auto member : kCounters) next.*member = uint32_t(in.Get(4));
    next.midi_output = uint8_t(in.Get());
    for (auto& voice : next.voices) {
        voice.position = uint32_t(in.Get(4));
        voice.underruns = uint32_t(in.Get(4));
        voice.eofs = uint32_t(in.Get(4));
        voice.min_ready = uint32_t(in.Get(4));
        voice.hash = uint32_t(in.Get(4));
        const auto sample = in.Get();
        if (sample > 1) return false;
        voice.sample = sample != 0;
    }
    next.tx_available = frame.body.size == kDiagnostics + kTxMetrics;
    if (next.tx_available) next.tx = {uint32_t(in.Get(4)), uint32_t(in.Get(4)), uint32_t(in.Get(4)),
        uint32_t(in.Get(4)), uint32_t(in.Get(4)), uint32_t(in.Get(4))};
    host.FinishPattern(id);
    diagnostics = next;
    return true;
}

namespace {
constexpr unsigned kDeviceStatus = kPrefix + 17;

bool DeviceOperation(Operation operation) noexcept {
    return operation >= Operation::Device && operation <= Operation::MidiDelaySet;
}

bool Valid(const DeviceStatus& status) noexcept {
    const auto end = std::find(status.board.begin(), status.board.end(), '\0');
    return end != status.board.end() &&
        (end == status.board.begin() || ValidDeviceBoard({status.board.data(), size_t(end - status.board.begin())})) &&
        std::all_of(end, status.board.end(), [](char c) { return !c; }) &&
        status.route <= AudioOutputChoice::AudioShield && status.initialization <= AudioInitialization::Failed &&
        status.midi_delay_intent <= kMaximumMidiNoteDelayMs && status.midi_delay_effective <= kMaximumMidiNoteDelayMs;
}
}

AudioSelectionResult AudioResult(const char* error) noexcept {
    if (!error) return AudioSelectionResult::Selected;
    constexpr std::string_view errors[] = {
        "restart-required", "shield-enable-failed", "shield-line-mute-failed",
        "shield-volume-failed", "shield-unmute-failed", "shield-readback-failed",
        "shield-config-mismatch"
    };
    for (unsigned i = 0; i < sizeof(errors) / sizeof(*errors); ++i)
        if (error == errors[i]) return AudioSelectionResult(i + 1);
    return AudioSelectionResult::Failed;
}

bool WriteDeviceStatus(const BinaryUsb::Device& device, Packet& packet, RequestId id, Operation operation,
                       const DeviceStatus& status) noexcept {
    if (!DeviceOperation(operation) || !Valid(status)) return false;
    Writer out{packet.Init(Message::TransportReply, id, kDeviceStatus)};
    out.Put(uint8_t(operation));
    for (unsigned i = 0; i < 10; ++i) out.Put(uint8_t(status.board[i]));
    out.Put(uint8_t(status.route));
    out.Put(uint8_t(status.initialization));
    out.Put(status.swap_channels);
    out.Put(status.midi_output);
    out.Put(status.midi_delay_intent);
    out.Put(status.midi_delay_effective);
    out.Put(status.condition);
    return device.StampTransport(packet.frame);
}

bool ReadDeviceStatus(BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation operation,
                      DeviceStatus& status) noexcept {
    if (!DeviceOperation(operation) || frame.message != Message::TransportReply || frame.request != id ||
        frame.body.size != kDeviceStatus || !host.MatchTransport(frame) ||
        frame.body.data[0] != uint8_t(operation)) return false;
    Reader in{frame.body.data + kPrefix};
    DeviceStatus next;
    for (unsigned i = 0; i < 10; ++i) next.board[i] = char(in.Get());
    next.route = AudioOutputChoice(in.Get());
    next.initialization = AudioInitialization(in.Get());
    const auto swap = in.Get();
    next.swap_channels = swap != 0;
    next.midi_output = uint8_t(in.Get());
    next.midi_delay_intent = uint8_t(in.Get());
    next.midi_delay_effective = uint8_t(in.Get());
    next.condition = uint8_t(in.Get());
    if (swap > 1 || !Valid(next)) return false;
    host.FinishPattern(id);
    status = next;
    return true;
}

namespace {
enum class StartupKind : uint8_t { Preparation, Inspection, Total };
constexpr unsigned kPreparationBytes = kPrefix + 35, kInspectionBytes = kPrefix + 53;
constexpr unsigned kTotalBytes = kPrefix + 9;
constexpr unsigned kLastSdStatus = 4;
static_assert(kInspectionBytes + kSamplePathMaximum <= Bulk::kPayload);

bool StartupFrame(const BinaryUsb::Host& host, const Frame& frame, StartupKind kind,
                  unsigned minimum, unsigned maximum) noexcept {
    return frame.message == Message::StartupReport && frame.body.size >= minimum &&
        frame.body.size <= maximum && host.MatchTransport(frame) &&
        frame.body.data[0] == uint8_t(kind);
}

std::string_view StartupPath(const Frame& frame, unsigned prefix) noexcept {
    return {reinterpret_cast<const char*>(frame.body.data + prefix), frame.body.size - prefix};
}

bool WavStatusValid(uint8_t sd, WavBufferStatus wav) noexcept {
    return sd <= kLastSdStatus && wav <= WavBufferStatus::ChunkLimit;
}
}

bool WritePreparation(const BinaryUsb::Device& device, Packet& packet, const Preparation& report) noexcept {
    if ((!report.path.empty() && !ValidSamplePath(report.path)) ||
        !WavStatusValid(report.status, report.validation)) return false;
    Writer out{packet.Init(Message::StartupReport, 0, kPreparationBytes + unsigned(report.path.size()))};
    out.Put(uint8_t(StartupKind::Preparation));
    out.Put(unsigned(report.attempted) | (unsigned(report.sd_ready) << 1) | (unsigned(report.checksum_valid) << 2));
    out.Put(report.status);
    out.Put(uint8_t(report.validation));
    out.Put(report.frames, 8);
    out.Put(report.sample_rate, 4);
    out.Put(report.capacity, 8);
    out.Put(report.address, 8);
    out.Put(report.checksum, 4);
    for (char byte : report.path) out.Put(uint8_t(byte));
    return device.StampTransport(packet.frame);
}

bool ReadPreparation(const BinaryUsb::Host& host, const Frame& frame, Preparation& report) noexcept {
    if (!StartupFrame(host, frame, StartupKind::Preparation, kPreparationBytes,
        kPreparationBytes + kSamplePathMaximum)) return false;
    Reader in{frame.body.data + kPrefix};
    const auto flags = in.Get();
    const auto status = uint8_t(in.Get());
    const auto validation = WavBufferStatus(in.Get());
    const auto path = StartupPath(frame, kPreparationBytes);
    if (flags > 7 || !WavStatusValid(status, validation) || (!path.empty() && !ValidSamplePath(path))) return false;
    const auto frames = in.Get(8);
    const auto rate = uint32_t(in.Get(4));
    report = {path, frames, in.Get(8), in.Get(8), rate, uint32_t(in.Get(4)),
        status, validation, bool(flags & 1), bool(flags & 2), bool(flags & 4)};
    return true;
}

bool WriteInspection(const BinaryUsb::Device& device, Packet& packet, const Inspection& report) noexcept {
    if (!ValidSamplePath(report.path) || !WavStatusValid(report.open_status, report.validation)) return false;
    Writer out{packet.Init(Message::StartupReport, 0, kInspectionBytes + unsigned(report.path.size()))};
    out.Put(uint8_t(StartupKind::Inspection));
    const auto& m = report.metadata;
    out.Put(unsigned(m.file_known) | (unsigned(m.format_known) << 1) | (unsigned(m.data_known) << 2) |
        (unsigned(m.duration_known) << 3) | (unsigned(report.sd_ready) << 4));
    out.Put(report.open_status);
    out.Put(uint8_t(report.validation));
    out.Put(m.format, 2);
    out.Put(m.channels, 2);
    out.Put(m.bits, 2);
    out.Put(m.sample_rate, 4);
    for (auto value : {m.file_bytes, m.data_bytes, m.frames, m.duration_us, m.required_pcm_bytes}) out.Put(value, 8);
    for (char byte : report.path) out.Put(uint8_t(byte));
    return device.StampTransport(packet.frame);
}

bool ReadInspection(const BinaryUsb::Host& host, const Frame& frame, Inspection& report) noexcept {
    if (!StartupFrame(host, frame, StartupKind::Inspection, kInspectionBytes + 1,
        kInspectionBytes + kSamplePathMaximum)) return false;
    Reader in{frame.body.data + kPrefix};
    const auto flags = in.Get();
    Inspection next;
    next.open_status = uint8_t(in.Get());
    next.validation = WavBufferStatus(in.Get());
    next.path = StartupPath(frame, kInspectionBytes);
    if (flags > 31 || !WavStatusValid(next.open_status, next.validation) || !ValidSamplePath(next.path)) return false;
    auto& m = next.metadata;
    next.sd_ready = flags & 16;
    m.file_known = flags & 1;
    m.format_known = flags & 2;
    m.data_known = flags & 4;
    m.duration_known = flags & 8;
    m.format = uint16_t(in.Get(2));
    m.channels = uint16_t(in.Get(2));
    m.bits = uint16_t(in.Get(2));
    m.sample_rate = uint32_t(in.Get(4));
    m.file_bytes = in.Get(8);
    m.data_bytes = in.Get(8);
    m.frames = in.Get(8);
    m.duration_us = in.Get(8);
    m.required_pcm_bytes = in.Get(8);
    report = next;
    return true;
}

bool WriteInspectionTotal(const BinaryUsb::Device& device, Packet& packet, const InspectionTotal& total) noexcept {
    if (!total.valid && total.bytes) return false;
    Writer out{packet.Init(Message::StartupReport, 0, kTotalBytes)};
    out.Put(uint8_t(StartupKind::Total));
    out.Put(total.valid);
    out.Put(total.bytes, 8);
    return device.StampTransport(packet.frame);
}

bool ReadInspectionTotal(const BinaryUsb::Host& host, const Frame& frame, InspectionTotal& total) noexcept {
    if (!StartupFrame(host, frame, StartupKind::Total, kTotalBytes, kTotalBytes)) return false;
    Reader in{frame.body.data + kPrefix};
    const auto valid = in.Get();
    const auto bytes = in.Get(8);
    if (valid > 1 || (!valid && bytes)) return false;
    total = {bytes, valid == 1};
    return true;
}

bool WriteEvent(const BinaryUsb::Device& device, Packet& packet, const Event& event) noexcept {
    Writer out{packet.Init(Message::TransportEvent, 0, 13)};
    out.Put(event.failures, 4);
    out.Put(event.allocation_failures, 4);
    out.Put(uint8_t(event.fault));
    out.Put(uint8_t(event.last_fault));
    out.Put(uint8_t(event.player_error));
    out.Put(event.midi_output);
    // Keep the remaining byte reserved and zero for this contract.
    out.Put(0);
    return device.StampTransport(packet.frame);
}

bool ReadEvent(const BinaryUsb::Host& host, const Frame& frame, Event& event) noexcept {
    if (frame.message != Message::TransportEvent || !host.MatchTransport(frame)) return false;
    Reader in{frame.body.data};
    const Event next{uint32_t(in.Get(4)), uint32_t(in.Get(4)), PatternFault(in.Get()),
        PatternFault(in.Get()), PatternPlayerStatus(in.Get()), uint8_t(in.Get())};
    if (in.Get() || next.fault > PatternFault::Allocation || next.last_fault > PatternFault::Allocation ||
        next.player_error > PatternPlayerStatus::StalePreparation) return false;
    event = next;
    return true;
}

Reply FromSnapshot(const PatternBringUpStatus& state, PatternRequestStatus admission,
                   PatternPlayerStatus application) noexcept {
    return {admission, application, FromSnapshot(state), state.tempo, state.published_tempo,
        state.volume_current, uint8_t(state.mute_mask), uint8_t(state.volume_percent), state.gains};
}

bool WriteReply(const BinaryUsb::Device& device, Packet& packet, RequestId id, Operation operation,
                const Reply& reply) noexcept {
    if (operation > Operation::Gains || !CommandSize(operation) || !Valid(reply.position)) return false;
    Writer out{packet.Init(Message::TransportReply, id, kReply)};
    out.Put(uint8_t(operation));
    out.Put(uint8_t(reply.admission));
    out.Put(uint8_t(reply.application));
    PutPosition(out, reply.position);
    out.Put(reply.tempo, 2);
    out.Put(reply.published_tempo, 2);
    out.Put(reply.volume_current, 4);
    out.Put(reply.mute);
    out.Put(reply.volume);
    for (auto value : reply.gains.channels) out.Put(value, 3);
    return device.StampTransport(packet.frame);
}

bool ReadReply(BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation operation,
               Reply& reply) noexcept {
    if (frame.message != Message::TransportReply || frame.request != id ||
        frame.body.size != kReply || !host.MatchTransport(frame) ||
        (operation > Operation::Gains || !CommandSize(operation)) || frame.body.data[0] != uint8_t(operation)) return false;
    Reader in{frame.body.data + kPrefix};
    Reply next;
    next.admission = PatternRequestStatus(in.Get());
    next.application = PatternPlayerStatus(in.Get());
    if (next.admission > PatternRequestStatus::StalePreparation ||
        next.application > PatternPlayerStatus::StalePreparation || !GetPosition(in, next.position))
        return false;
    next.tempo = uint32_t(in.Get(2));
    next.published_tempo = uint32_t(in.Get(2));
    next.volume_current = uint32_t(in.Get(4));
    next.mute = uint8_t(in.Get());
    next.volume = uint8_t(in.Get());
    for (auto& value : next.gains.channels) value = uint32_t(in.Get(3));
    if (next.volume > 100 || !Valid({Operation::Gains, 0, next.gains})) return false;
    host.FinishPattern(id);
    reply = next;
    return true;
}
void Completion::Applied(const PatternAppliedRequest& applied) noexcept {
    if (!request_ || ready_) return;
    PatternRequest expected;
    switch (operation_) {
    case Operation::Start: expected = PatternRequest::Start; break;
    case Operation::Pause: expected = PatternRequest::Pause; break;
    case Operation::Continue: expected = PatternRequest::Continue; break;
    case Operation::Volume: expected = PatternRequest::MasterVolume; break;
    case Operation::Gains: expected = PatternRequest::Gains; break;
    default: return;
    }
    if (applied.request != expected || applied.publication_id != application_id_) return;
    application_ = applied.result;
    ready_ = true;
}

void Completion::Update(const PatternBringUpStatus& state) noexcept {
    if (!request_ || ready_) return;
    switch (operation_) {
    case Operation::Tempo:
        ready_ = state.settled_tempo_id >= application_id_;
        if (ready_ && state.applied_tempo_id != application_id_) application_ = PatternPlayerStatus::InvalidTransportState;
        break;
    case Operation::Mute:
        ready_ = state.applied_mute_id >= application_id_;
        if (ready_ && state.applied_mute_id != application_id_) application_ = PatternPlayerStatus::InvalidTransportState;
        break;
    default: break;
    }
}

}
