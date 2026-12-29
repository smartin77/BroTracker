#include "binary_instrument.h"
#include "core/audio/wav_buffer_loader.h"

namespace BroTracker::BinaryInstrument {
namespace {

using BinaryUsb::Message;
constexpr unsigned kPrefix = 1, kWave = 6, kMetadata = 44, kData = kWaveBlockPrefix;
static_assert(kData + kBlockBytes <= Bulk::kPayload);

uint64_t Read(const uint8_t* p, unsigned width = 4) noexcept {
    uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i) value |= uint64_t(p[i]) << (8 * i);
    return value;
}

void Write(uint8_t* p, uint64_t value, unsigned width = 4) noexcept {
    for (unsigned i = 0; i < width; ++i) p[i] = uint8_t(value >> (8 * i));
}

bool ValidSource(const WaveformSource& s) noexcept {
    return s.token && s.frames && s.Bytes() <= UINT32_MAX &&
        WavBufferDetail::SupportsIntegerPcm(1, s.channels, s.bits, s.rate, true, true, true, true);
}

bool ValidFingerprint(const WaveformSource& source, const WaveformFingerprint& facts) noexcept {
    const auto bytes = source.Bytes();
    return facts.prefix_bytes == std::min<uint64_t>(4096, bytes) &&
        facts.file_bytes >= uint64_t(facts.pcm_offset) + bytes;
}

bool ValidCommand(const Command& c) noexcept {
    switch (c.operation) {
    case Operation::Identity:
    case Operation::Parameters:
        return c.slot < 99 && !c.transfer && !c.offset && !c.count && c.path.empty();
    case Operation::AuditionStart:
        return !c.slot && !c.transfer && !c.offset && !c.count && ValidSamplePath(c.path);
    case Operation::WaveOpen:
        return c.slot < 99 && !c.transfer && !c.offset && !c.count && ValidSamplePath(c.path);
    case Operation::WaveNext:
    case Operation::WaveResume:
        return !c.slot && c.transfer && !c.count && c.path.empty();
    case Operation::WaveRange:
        return !c.slot && c.transfer && c.count && c.count <= kBlockBytes && c.path.empty();
    case Operation::WaveCancel:
    case Operation::AuditionCancel:
        return !c.slot && c.transfer && !c.offset && !c.count && c.path.empty();
    default: return false;
    }
}

unsigned CommandSize(const Command& c) noexcept {
    switch (c.operation) {
    case Operation::Identity:
    case Operation::Parameters: return 2;
    case Operation::WaveOpen: return 2 + unsigned(c.path.size());
    case Operation::WaveCancel:
    case Operation::AuditionCancel: return 5;
    case Operation::AuditionStart: return 1 + unsigned(c.path.size());
    case Operation::WaveNext:
    case Operation::WaveResume: return 9;
    case Operation::WaveRange: return 11;
    default: return 0;
    }
}

bool Match(const BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation op) noexcept {
    return frame.request == id && host.MatchInstrument(frame) && frame.body.data[0] == uint8_t(op);
}

}

bool WriteCommand(const BinaryUsb::Host& host, Packet& packet, RequestId id, const Command& c) noexcept {
    if (!ValidCommand(c)) return false;
    packet.Init(Message::InstrumentCommand, id, CommandSize(c));
    auto* p = packet.data;
    p[0] = uint8_t(c.operation);
    if (c.operation <= Operation::WaveOpen || c.operation == Operation::Parameters) {
        p[1] = c.slot;
        if (!c.path.empty()) std::memcpy(p + 2, c.path.data(), c.path.size());
    } else if (c.operation == Operation::AuditionStart) {
        std::memcpy(p + 1, c.path.data(), c.path.size());
    } else {
        Write(p + 1, c.transfer);
        if (c.operation != Operation::WaveCancel && c.operation != Operation::AuditionCancel) Write(p + 5, c.offset);
        if (c.operation == Operation::WaveRange) Write(p + 9, c.count, 2);
    }
    return host.StampInstrument(packet.frame);
}

BinaryUsb::Result Admit(BinaryUsb::Device& device, const Frame& frame, Command& out) noexcept {
    using BinaryUsb::Result;
    const auto size = frame.body.size;
    if (frame.message != Message::InstrumentCommand || !frame.body.data ||
        size < kPrefix || size > Bulk::kPayload) return Result::Ignored;
    const auto* p = frame.body.data;
    Command c{Operation(p[0])};
    switch (c.operation) {
    case Operation::Identity:
    case Operation::Parameters:
    case Operation::WaveOpen:
        if (size < 2) return Result::Ignored;
        c.slot = p[1];
        c.path = {reinterpret_cast<const char*>(p + 2), std::size_t(size - 2)};
        break;
    case Operation::AuditionStart:
        c.path = {reinterpret_cast<const char*>(p + 1), std::size_t(size - 1)};
        break;
    case Operation::WaveRange:
    case Operation::WaveNext:
    case Operation::WaveResume:
    case Operation::WaveCancel:
    case Operation::AuditionCancel:
        if (size != CommandSize(c)) return Result::Ignored;
        c.transfer = uint32_t(Read(p + 1));
        if (c.operation != Operation::WaveCancel && c.operation != Operation::AuditionCancel) c.offset = uint32_t(Read(p + 5));
        if (c.operation == Operation::WaveRange) c.count = uint16_t(Read(p + 9, 2));
        break;
    default: return Result::Ignored;
    }
    if (!ValidCommand(c)) return Result::Ignored;
    const auto result = device.AdmitInstrument(frame);
    if (result == Result::Accepted) out = c;
    return result;
}

bool WriteIdentity(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint64_t epoch,
                   const InstrumentFacts& facts) noexcept {
    if (!ValidInstrumentFacts(facts)) return false;
    const auto size = unsigned(std::strlen(facts.resource));
    packet.Init(Message::InstrumentReply, id, 5 + size);
    auto* p = packet.data;
    p[0] = uint8_t(Operation::Identity);
    p[1] = uint8_t(Status::Ok);
    p[2] = uint8_t(facts.id);
    p[3] = uint8_t(facts.type);
    p[4] = uint8_t(facts.availability);
    std::memcpy(p + 5, facts.resource, size);
    packet.frame.epoch = epoch;
    return device.StampInstrument(packet.frame);
}

bool ReadIdentity(const BinaryUsb::Host& host, const Frame& frame, RequestId id, unsigned slot,
                  InstrumentFacts& out) noexcept {
    if (!Match(host, frame, id, Operation::Identity) || frame.body.size < 6 ||
        frame.body.size > 5 + kSamplePathMaximum) return false;
    const auto* p = frame.body.data;
    const auto size = frame.body.size - 5;
    if (p[1] != uint8_t(Status::Ok) || p[2] != slot || std::memchr(p + 5, 0, size)) return false;
    InstrumentFacts facts{};
    facts.id = p[2];
    facts.type = p[3];
    facts.availability = InstrumentAvailability(p[4]);
    std::memcpy(facts.resource, p + 5, size);
    if (!ValidInstrumentFacts(facts)) return false;
    out = facts;
    return true;
}

Parameters ReadParameters(const InstrumentDefinitions& definitions, unsigned slot) noexcept {
    const auto* definition = definitions.At(slot);
    if (!definition) return {slot};
    const auto type = InstrumentTypeCode(definition->type);
    return {slot, type, type == 2 ? unsigned(definition->midi_channel) : 0,
            type == 1 ? ResolveSampleTuning(definition->tuning) : SampleTuning{}};
}

namespace {
bool ValidParameters(const Parameters& p) noexcept {
    if (p.slot >= 99 || p.type > 3) return false;
    if (p.type == 2) return p.midi_channel >= 1 && p.midi_channel <= 16 && p.tuning == SampleTuning{};
    return !p.midi_channel && (p.type == 1 ? p.tuning.Valid() : p.tuning == SampleTuning{});
}
}

bool WriteParameters(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint64_t epoch,
                     const Parameters& value) noexcept {
    if (!ValidParameters(value)) return false;
    packet.Init(Message::InstrumentReply, id, 7);
    auto* p = packet.data;
    p[0] = uint8_t(Operation::Parameters);
    p[1] = uint8_t(Status::Ok);
    p[2] = uint8_t(value.slot);
    p[3] = uint8_t(value.type);
    p[4] = uint8_t(value.midi_channel);
    p[5] = uint8_t(value.tuning.root);
    p[6] = uint8_t(value.tuning.cents);
    packet.frame.epoch = epoch;
    return device.StampInstrument(packet.frame);
}

bool ReadParameters(const BinaryUsb::Host& host, const Frame& frame, RequestId id, unsigned slot,
                    Parameters& out) noexcept {
    if (!Match(host, frame, id, Operation::Parameters) || frame.body.size != 7) return false;
    const auto* p = frame.body.data;
    const Parameters value{p[2], p[3], p[4], {p[5], p[6]}};
    if (p[1] != uint8_t(Status::Ok) || value.slot != slot || !ValidParameters(value)) return false;
    out = value;
    return true;
}

bool WriteWave(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint64_t epoch,
               Operation op, const WaveReply& reply) noexcept {
    if (op <= Operation::Identity || op > Operation::WaveCancel || !reply.transfer ||
        reply.status > Status::Failed) return false;
    unsigned size = kWave;
    const bool success = reply.status == Status::Ok;
    if (success && op == Operation::WaveOpen) {
        if (!ValidSource(reply.source) || id != reply.transfer ||
            !ValidFingerprint(reply.source, reply.fingerprint)) return false;
        size = kMetadata;
    } else if (success && op != Operation::WaveCancel) {
        if (!reply.pcm.data || !reply.pcm.size || reply.pcm.size > kBlockBytes ||
            !ValidSource(reply.source) ||
            WaveformReadBytes(reply.source, reply.offset, reply.pcm.size) != reply.pcm.size) return false;
        size = kData + reply.pcm.size;
    }
    packet.Init(Message::InstrumentReply, id, size);
    auto* p = packet.data;
    p[0] = uint8_t(op);
    p[1] = uint8_t(reply.status);
    Write(p + 2, reply.transfer);
    if (size == kMetadata && op == Operation::WaveOpen) {
        Write(p + 6, reply.source.token);
        Write(p + 10, reply.source.frames);
        Write(p + 14, reply.source.rate);
        p[18] = uint8_t(reply.source.channels);
        p[19] = uint8_t(reply.source.bits);
        Write(p + 20, reply.fingerprint.file_bytes, 8);
        Write(p + 28, reply.fingerprint.prefix_digest, 8);
        Write(p + 36, reply.fingerprint.pcm_offset);
        Write(p + 40, reply.fingerprint.prefix_bytes);
    } else if (size > kData) {
        Write(p + 6, reply.source.token);
        Write(p + 10, reply.offset);
        if (p + kData != reply.pcm.data)
            std::memmove(p + kData, reply.pcm.data, reply.pcm.size);
    }
    packet.frame.epoch = epoch;
    return device.StampInstrument(packet.frame);
}

bool ReadWave(const BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation op,
              RequestId transfer, const WaveformSource& source, uint32_t offset, unsigned limit,
              WaveReply& out) noexcept {
    if (op <= Operation::Identity || op > Operation::WaveCancel || !transfer ||
        !Match(host, frame, id, op) || frame.body.size < kWave) return false;
    const auto* p = frame.body.data;
    const auto size = frame.body.size;
    if (p[1] > uint8_t(Status::Failed) || Read(p + 2) != transfer) return false;
    WaveReply reply{Status(p[1]), transfer};
    if (op == Operation::WaveOpen && transfer != id) return false;
    if (reply.status != Status::Ok || op == Operation::WaveCancel) {
        if (size != kWave) return false;
    } else if (op == Operation::WaveOpen) {
        if (size != kMetadata) return false;
        reply.source = {uint32_t(Read(p + 6)), uint32_t(Read(p + 10)), uint32_t(Read(p + 14)), p[18], p[19]};
        if (!ValidSource(reply.source)) return false;
        reply.fingerprint = {Read(p + 20, 8), Read(p + 28, 8),
                             uint32_t(Read(p + 36)), uint32_t(Read(p + 40))};
        if (!ValidFingerprint(reply.source, reply.fingerprint)) return false;
    } else {
        if (size <= kData || size - kData > kBlockBytes || size - kData > limit ||
            !ValidSource(source) || Read(p + 6) != source.token || Read(p + 10) != offset ||
            WaveformReadBytes(source, offset, size - kData) != size - kData) return false;
        reply.source = source;
        reply.offset = offset;
        reply.pcm = {p + kData, uint16_t(size - kData)};
    }
    out = reply;
    return true;
}

namespace {
bool ValidAuditionResult(Operation op, RequestId id, const AuditionResult& result) noexcept {
    if (!result.target || result.status > Status::Failed) return false;
    if (op == Operation::AuditionCancel) return !result.detail;
    if (op != Operation::AuditionStart || result.target != id) return false;
    if (result.status != Status::Failed) return !result.detail;
    return result.detail == 0 || result.detail == 4 || result.detail == 8 ||
        result.detail == 9 || result.detail == 10;
}
}

bool WriteAuditionResult(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint64_t epoch,
                         Operation op, const AuditionResult& result) noexcept {
    if (!ValidAuditionResult(op, id, result)) return false;
    packet.Init(Message::InstrumentReply, id, 7);
    auto* p = packet.data;
    p[0] = uint8_t(op);
    p[1] = uint8_t(result.status);
    Write(p + 2, result.target);
    p[6] = result.detail;
    packet.frame.epoch = epoch;
    return device.StampInstrument(packet.frame);
}

bool ReadAuditionResult(const BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation op,
                        RequestId target, AuditionResult& out) noexcept {
    if (!Match(host, frame, id, op) || frame.body.size != 7) return false;
    const auto* p = frame.body.data;
    const AuditionResult result{Status(p[1]), uint32_t(Read(p + 2)), p[6]};
    if (result.target != target || !ValidAuditionResult(op, id, result)) return false;
    out = result;
    return true;
}

bool AuditionClient::Start(BinaryUsb::Host& host, Packet& packet, RequestId id,
                           const Command& command) noexcept {
    if (command.operation != Operation::AuditionStart ||
        (epoch_ == host.ReadyEpoch() && id <= current_) ||
        !WriteCommand(host, packet, id, command)) return false;
    if (current_ && epoch_ == host.ReadyEpoch()) host.FinishInstrument(current_);
    epoch_ = host.ReadyEpoch();
    current_ = id;
    return true;
}

bool AuditionClient::Receive(BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation op,
                             RequestId target, AuditionResult& result) noexcept {
    AuditionResult settled;
    if (!ReadAuditionResult(host, frame, id, op, target, settled) ||
        !host.FinishInstrument(id)) return false;
    if (epoch_ != host.ReadyEpoch() || current_ != target) return false;
    if (op == Operation::AuditionCancel && settled.status == Status::Ok) {
        host.FinishInstrument(target);
        current_ = 0;
    }
    result = settled;
    return true;
}

namespace {
constexpr unsigned kVisitBytes = 34;

bool ValidVisit(const VisitRequest& command) noexcept {
    if (command.operation >= Operation::Collection && command.operation <= Operation::Replace) {
        if (command.tune || command.visit || command.stable || command.midi_channel ||
            command.process != LiveInstrumentVisit::ProcessIdentity{} || command.tuning != SampleTuning{})
            return false;
        if (command.operation == Operation::Collection)
            return !command.slot && !command.type && command.path.empty();
        return command.slot < 99 && (command.type == 1 ? ValidSamplePath(command.path) :
            command.operation != Operation::Relink && (command.type == 2 || command.type == 3) &&
            command.path.empty());
    }
    if (!command.tune || !command.visit || command.process == LiveInstrumentVisit::ProcessIdentity{})
        return false;
    if (command.operation == Operation::VisitReplace)
        return command.stable && command.slot < 99 && command.tuning == SampleTuning{} &&
            (command.type == 1 ? !command.midi_channel && ValidSamplePath(command.path) :
                (command.type == 2 || command.type == 3) && command.path.empty() &&
                command.midi_channel <= (command.type == 2 ? 16 : 0));
    if (command.type || command.midi_channel || !command.path.empty()) return false;
    switch (command.operation) {
    case Operation::VisitBegin:
    case Operation::VisitKeep:
    case Operation::VisitRecover:
        return !command.stable && !command.slot && command.tuning == SampleTuning{};
    case Operation::VisitRestore:
        return command.stable && command.slot < 99 && command.tuning == SampleTuning{};
    case Operation::VisitTune:
        return command.stable && command.slot < 99 && command.tuning.Valid();
    default: return false;
    }
}

void EncodeVisit(uint8_t* p, const VisitRequest& value) noexcept {
    p[0] = uint8_t(value.operation);
    Write(p + 1, value.tune);
    Write(p + 5, value.visit);
    Write(p + 9, value.stable);
    for (unsigned i = 0; i < value.process.size(); ++i) Write(p + 13 + i * 4, value.process[i]);
    p[29] = value.slot;
    p[30] = uint8_t(value.tuning.root);
    p[31] = uint8_t(value.tuning.cents);
    p[32] = value.type;
    p[33] = value.midi_channel;
    if (!value.path.empty()) std::memmove(p + kVisitBytes, value.path.data(), value.path.size());
}
}

bool WriteVisit(const BinaryUsb::Host& host, Packet& packet, RequestId id,
                const VisitRequest& value) noexcept {
    if (!ValidVisit(value)) return false;
    packet.Init(Message::InstrumentCommand, id, kVisitBytes + unsigned(value.path.size()));
    EncodeVisit(packet.data, value);
    return host.StampInstrument(packet.frame);
}

BinaryUsb::Result AdmitVisit(BinaryUsb::Device& device, const Frame& frame, VisitRequest& out) noexcept {
    if (frame.message != Message::InstrumentCommand || frame.body.size < kVisitBytes ||
        frame.body.size > kVisitBytes + kSamplePathMaximum || !frame.body.data)
        return BinaryUsb::Result::Ignored;
    const auto* p = frame.body.data;
    VisitRequest value{Operation(p[0]), uint32_t(Read(p + 1)), uint32_t(Read(p + 5)),
                       uint32_t(Read(p + 9))};
    for (unsigned i = 0; i < value.process.size(); ++i) value.process[i] = uint32_t(Read(p + 13 + i * 4));
    value.slot = p[29];
    value.tuning = {p[30], p[31]};
    value.type = p[32];
    value.midi_channel = p[33];
    value.path = {reinterpret_cast<const char*>(p + kVisitBytes), std::size_t(frame.body.size - kVisitBytes)};
    if (!ValidVisit(value)) return BinaryUsb::Result::Ignored;
    const auto result = device.AdmitInstrument(frame);
    if (result == BinaryUsb::Result::Accepted) out = value;
    return result;
}

bool WriteVisitResult(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint64_t epoch,
                      const VisitRequest& value, unsigned result, unsigned count) noexcept {
    const bool stopped = value.operation >= Operation::Define && value.operation <= Operation::Replace;
    if (!ValidVisit(value) || count > 99 || result > (value.operation == Operation::Collection ? 99u : 9u)) return false;
    const auto size = kVisitBytes + unsigned(value.path.size());
    packet.Init(Message::InstrumentReply, id, size + 1 + stopped);
    EncodeVisit(packet.data, value);
    packet.data[size] = uint8_t(result);
    if (stopped) packet.data[size + 1] = uint8_t(count);
    packet.frame.epoch = epoch;
    return device.StampInstrument(packet.frame);
}

bool ReadVisitResult(const BinaryUsb::Host& host, const Frame& frame, RequestId id,
                     const VisitRequest& expected, uint32_t tune, uint32_t stable,
                     unsigned& result, unsigned* count) noexcept {
    const bool stopped = expected.operation >= Operation::Define && expected.operation <= Operation::Replace;
    if (!ValidVisit(expected) || expected.tune != tune || (expected.stable && expected.stable != stable) ||
        !Match(host, frame, id, expected.operation) ||
        frame.body.size != kVisitBytes + expected.path.size() + 1 + stopped) return false;
    uint8_t copy[kVisitBytes];
    auto fields = expected;
    fields.path = {};
    EncodeVisit(copy, fields);
    const auto* p = frame.body.data;
    const auto result_at = frame.body.size - 1 - stopped;
    const auto status = p[result_at];
    if (stopped && p[result_at + 1] > 99) return false;
    if (std::memcmp(p, copy, kVisitBytes) || status > (expected.operation == Operation::Collection ? 99 : 9) ||
        (!expected.path.empty() && std::memcmp(p + kVisitBytes, expected.path.data(), expected.path.size())))
        return false;
    result = status;
    if (count && stopped) *count = p[result_at + 1];
    return true;
}

void WaveTransfer::Open(uint64_t epoch, RequestId transfer, unsigned slot, const WaveformSource& source) noexcept {
    Reset();
    if (!epoch || !transfer || slot >= 99) return;
    epoch_ = epoch;
    pull_.Begin(transfer, slot, ValidSource(source) ? source.token : 0);
}

bool WaveTransfer::Credit(uint64_t epoch, const Command& c, const WaveformSource& source) noexcept {
    if (!epoch || epoch != epoch_ || !ValidSource(source) || source.token != pull_.token ||
        !ValidCommand(c) || c.offset >= source.Bytes() || c.offset % source.Stride()) return false;
    switch (c.operation) {
    case Operation::WaveNext: return pull_.Next(c.transfer, c.offset);
    case Operation::WaveResume: return pull_.Next(c.transfer, c.offset, true);
    case Operation::WaveRange: return pull_.Range(c.transfer, c.offset, c.count, source);
    default: return false;
    }
}

bool WaveTransfer::Cancel(uint64_t epoch, RequestId transfer) noexcept {
    if (!epoch || epoch != epoch_ || !transfer || pull_.id != transfer) return false;
    Reset();
    return true;
}

unsigned WaveTransfer::ReadSize(uint64_t epoch, const WaveformSource& source, bool playing,
                                uint32_t elapsed) const noexcept {
    if (!epoch || epoch != epoch_ || pull_.pending != WaveformPull::Reply::Data ||
        !ValidSource(source) || source.token != pull_.token) return 0;
    const auto budget = WaveformByteBudget(playing, elapsed);
    return WaveformReadBytes(source, pull_.cursor, std::min({budget, pull_.limit, kBlockBytes}));
}

}
