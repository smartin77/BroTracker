#include "binary_instrument.h"
#include "core/audio/wav_buffer_loader.h"

namespace BroTracker::BinaryInstrument {
namespace {

using BinaryUsb::Message;
constexpr unsigned kPrefix = 17, kStatus = 18, kWave = 22, kMetadata = 60, kData = kWaveBlockPrefix;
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
    case Operation::Parameters: return 18;
    case Operation::WaveOpen: return 18 + unsigned(c.path.size());
    case Operation::WaveCancel:
    case Operation::AuditionCancel: return 21;
    case Operation::AuditionStart: return 17 + unsigned(c.path.size());
    case Operation::WaveNext:
    case Operation::WaveResume: return 25;
    case Operation::WaveRange: return 27;
    default: return 0;
    }
}

bool Match(const BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation op) noexcept {
    return frame.request == id && host.MatchInstrument(frame) && frame.body.data[16] == uint8_t(op);
}

}

bool WriteCommand(const BinaryUsb::Host& host, Packet& packet, RequestId id, const Command& c) noexcept {
    if (!ValidCommand(c)) return false;
    packet.Init(Message::InstrumentCommand, id, CommandSize(c), host.Boot());
    auto* p = packet.data;
    p[16] = uint8_t(c.operation);
    if (c.operation <= Operation::WaveOpen || c.operation == Operation::Parameters) {
        p[17] = c.slot;
        if (!c.path.empty()) std::memcpy(p + 18, c.path.data(), c.path.size());
    } else if (c.operation == Operation::AuditionStart) {
        std::memcpy(p + 17, c.path.data(), c.path.size());
    } else {
        Write(p + 17, c.transfer);
        if (c.operation != Operation::WaveCancel && c.operation != Operation::AuditionCancel) Write(p + 21, c.offset);
        if (c.operation == Operation::WaveRange) Write(p + 25, c.count, 2);
    }
    return host.StampInstrument(packet.frame);
}

BinaryUsb::Result Admit(BinaryUsb::Device& device, const Frame& frame, Command& out) noexcept {
    using BinaryUsb::Result;
    const auto size = frame.body.size;
    if (frame.message != Message::InstrumentCommand || !frame.body.data ||
        size < kPrefix || size > Bulk::kPayload) return Result::Ignored;
    const auto* p = frame.body.data;
    Command c{Operation(p[16])};
    switch (c.operation) {
    case Operation::Identity:
    case Operation::Parameters:
    case Operation::WaveOpen:
        if (size < 18) return Result::Ignored;
        c.slot = p[17];
        c.path = {reinterpret_cast<const char*>(p + 18), std::size_t(size - 18)};
        break;
    case Operation::AuditionStart:
        c.path = {reinterpret_cast<const char*>(p + 17), std::size_t(size - 17)};
        break;
    case Operation::WaveRange:
    case Operation::WaveNext:
    case Operation::WaveResume:
    case Operation::WaveCancel:
    case Operation::AuditionCancel:
        if (size != CommandSize(c)) return Result::Ignored;
        c.transfer = uint32_t(Read(p + 17));
        if (c.operation != Operation::WaveCancel && c.operation != Operation::AuditionCancel) c.offset = uint32_t(Read(p + 21));
        if (c.operation == Operation::WaveRange) c.count = uint16_t(Read(p + 25, 2));
        break;
    default: return Result::Ignored;
    }
    if (!ValidCommand(c)) return Result::Ignored;
    const auto result = device.AdmitInstrument(frame);
    if (result == Result::Accepted) out = c;
    return result;
}

bool WriteIdentity(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
                   const InstrumentFacts& facts) noexcept {
    if (!ValidInstrumentFacts(facts)) return false;
    const auto size = unsigned(std::strlen(facts.resource));
    packet.Init(Message::InstrumentReply, id, 21 + size, device.Boot());
    auto* p = packet.data;
    p[16] = uint8_t(Operation::Identity);
    p[17] = uint8_t(Status::Ok);
    p[18] = uint8_t(facts.id);
    p[19] = uint8_t(facts.type);
    p[20] = uint8_t(facts.availability);
    std::memcpy(p + 21, facts.resource, size);
    packet.frame.epoch = epoch;
    return device.StampInstrument(packet.frame);
}

bool ReadIdentity(const BinaryUsb::Host& host, const Frame& frame, RequestId id, unsigned slot,
                  InstrumentFacts& out) noexcept {
    if (!Match(host, frame, id, Operation::Identity) || frame.body.size < 22 ||
        frame.body.size > 21 + kSamplePathMaximum) return false;
    const auto* p = frame.body.data;
    const auto size = frame.body.size - 21;
    if (p[17] != uint8_t(Status::Ok) || p[18] != slot || std::memchr(p + 21, 0, size)) return false;
    InstrumentFacts facts{};
    facts.id = p[18];
    facts.type = p[19];
    facts.availability = InstrumentAvailability(p[20]);
    std::memcpy(facts.resource, p + 21, size);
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

bool WriteParameters(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
                     const Parameters& value) noexcept {
    if (!ValidParameters(value)) return false;
    packet.Init(Message::InstrumentReply, id, 23, device.Boot());
    auto* p = packet.data;
    p[16] = uint8_t(Operation::Parameters);
    p[17] = uint8_t(Status::Ok);
    p[18] = uint8_t(value.slot);
    p[19] = uint8_t(value.type);
    p[20] = uint8_t(value.midi_channel);
    p[21] = uint8_t(value.tuning.root);
    p[22] = uint8_t(value.tuning.cents);
    packet.frame.epoch = epoch;
    return device.StampInstrument(packet.frame);
}

bool ReadParameters(const BinaryUsb::Host& host, const Frame& frame, RequestId id, unsigned slot,
                    Parameters& out) noexcept {
    if (!Match(host, frame, id, Operation::Parameters) || frame.body.size != 23) return false;
    const auto* p = frame.body.data;
    const Parameters value{p[18], p[19], p[20], {p[21], p[22]}};
    if (p[17] != uint8_t(Status::Ok) || value.slot != slot || !ValidParameters(value)) return false;
    out = value;
    return true;
}

bool WriteWave(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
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
    packet.Init(Message::InstrumentReply, id, size, device.Boot());
    auto* p = packet.data;
    p[16] = uint8_t(op);
    p[17] = uint8_t(reply.status);
    Write(p + 18, reply.transfer);
    if (size == kMetadata && op == Operation::WaveOpen) {
        Write(p + 22, reply.source.token);
        Write(p + 26, reply.source.frames);
        Write(p + 30, reply.source.rate);
        p[34] = uint8_t(reply.source.channels);
        p[35] = uint8_t(reply.source.bits);
        Write(p + 36, reply.fingerprint.file_bytes, 8);
        Write(p + 44, reply.fingerprint.prefix_digest, 8);
        Write(p + 52, reply.fingerprint.pcm_offset);
        Write(p + 56, reply.fingerprint.prefix_bytes);
    } else if (size > kData) {
        Write(p + 22, reply.source.token);
        Write(p + 26, reply.offset);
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
    if (p[17] > uint8_t(Status::Failed) || Read(p + 18) != transfer) return false;
    WaveReply reply{Status(p[17]), transfer};
    if (op == Operation::WaveOpen && transfer != id) return false;
    if (reply.status != Status::Ok || op == Operation::WaveCancel) {
        if (size != kWave) return false;
    } else if (op == Operation::WaveOpen) {
        if (size != kMetadata) return false;
        reply.source = {uint32_t(Read(p + 22)), uint32_t(Read(p + 26)), uint32_t(Read(p + 30)), p[34], p[35]};
        if (!ValidSource(reply.source)) return false;
        reply.fingerprint = {Read(p + 36, 8), Read(p + 44, 8),
                             uint32_t(Read(p + 52)), uint32_t(Read(p + 56))};
        if (!ValidFingerprint(reply.source, reply.fingerprint)) return false;
    } else {
        if (size <= kData || size - kData > kBlockBytes || size - kData > limit ||
            !ValidSource(source) || Read(p + 22) != source.token || Read(p + 26) != offset ||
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

bool WriteAuditionResult(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
                         Operation op, const AuditionResult& result) noexcept {
    if (!ValidAuditionResult(op, id, result)) return false;
    packet.Init(Message::InstrumentReply, id, 23, device.Boot());
    auto* p = packet.data;
    p[16] = uint8_t(op);
    p[17] = uint8_t(result.status);
    Write(p + 18, result.target);
    p[22] = result.detail;
    packet.frame.epoch = epoch;
    return device.StampInstrument(packet.frame);
}

bool ReadAuditionResult(const BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation op,
                        RequestId target, AuditionResult& out) noexcept {
    if (!Match(host, frame, id, op) || frame.body.size != 23) return false;
    const auto* p = frame.body.data;
    const AuditionResult result{Status(p[17]), uint32_t(Read(p + 18)), p[22]};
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
constexpr unsigned kVisitBytes = 50;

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
    p[16] = uint8_t(value.operation);
    Write(p + 17, value.tune);
    Write(p + 21, value.visit);
    Write(p + 25, value.stable);
    for (unsigned i = 0; i < value.process.size(); ++i) Write(p + 29 + i * 4, value.process[i]);
    p[45] = value.slot;
    p[46] = uint8_t(value.tuning.root);
    p[47] = uint8_t(value.tuning.cents);
    p[48] = value.type;
    p[49] = value.midi_channel;
    if (!value.path.empty()) std::memmove(p + kVisitBytes, value.path.data(), value.path.size());
}
}

bool WriteVisit(const BinaryUsb::Host& host, Packet& packet, RequestId id,
                const VisitRequest& value) noexcept {
    if (!ValidVisit(value)) return false;
    packet.Init(Message::InstrumentCommand, id, kVisitBytes + unsigned(value.path.size()), host.Boot());
    EncodeVisit(packet.data, value);
    return host.StampInstrument(packet.frame);
}

BinaryUsb::Result AdmitVisit(BinaryUsb::Device& device, const Frame& frame, VisitRequest& out) noexcept {
    if (frame.message != Message::InstrumentCommand || frame.body.size < kVisitBytes ||
        frame.body.size > kVisitBytes + kSamplePathMaximum || !frame.body.data)
        return BinaryUsb::Result::Ignored;
    const auto* p = frame.body.data;
    VisitRequest value{Operation(p[16]), uint32_t(Read(p + 17)), uint32_t(Read(p + 21)),
                       uint32_t(Read(p + 25))};
    for (unsigned i = 0; i < value.process.size(); ++i) value.process[i] = uint32_t(Read(p + 29 + i * 4));
    value.slot = p[45];
    value.tuning = {p[46], p[47]};
    value.type = p[48];
    value.midi_channel = p[49];
    value.path = {reinterpret_cast<const char*>(p + kVisitBytes), std::size_t(frame.body.size - kVisitBytes)};
    if (!ValidVisit(value)) return BinaryUsb::Result::Ignored;
    const auto result = device.AdmitInstrument(frame);
    if (result == BinaryUsb::Result::Accepted) out = value;
    return result;
}

bool WriteVisitResult(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
                      const VisitRequest& value, unsigned result, unsigned count) noexcept {
    const bool stopped = value.operation >= Operation::Define && value.operation <= Operation::Replace;
    if (!ValidVisit(value) || count > 99 || result > (value.operation == Operation::Collection ? 99u : 9u)) return false;
    const auto size = kVisitBytes + unsigned(value.path.size());
    packet.Init(Message::InstrumentReply, id, size + 1 + stopped, device.Boot());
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
    if (std::memcmp(p + 16, copy + 16, kVisitBytes - 16) || status > (expected.operation == Operation::Collection ? 99 : 9) ||
        (!expected.path.empty() && std::memcmp(p + kVisitBytes, expected.path.data(), expected.path.size())))
        return false;
    result = status;
    if (count && stopped) *count = p[result_at + 1];
    return true;
}

void WaveTransfer::Open(uint32_t epoch, RequestId transfer, unsigned slot, const WaveformSource& source) noexcept {
    Reset();
    if (!epoch || !transfer || slot >= 99) return;
    epoch_ = epoch;
    pull_.Begin(transfer, slot, ValidSource(source) ? source.token : 0);
}

bool WaveTransfer::Credit(uint32_t epoch, const Command& c, const WaveformSource& source) noexcept {
    if (!epoch || epoch != epoch_ || !ValidSource(source) || source.token != pull_.token ||
        !ValidCommand(c) || c.offset >= source.Bytes() || c.offset % source.Stride()) return false;
    switch (c.operation) {
    case Operation::WaveNext: return pull_.Next(c.transfer, c.offset);
    case Operation::WaveResume: return pull_.Next(c.transfer, c.offset, true);
    case Operation::WaveRange: return pull_.Range(c.transfer, c.offset, c.count, source);
    default: return false;
    }
}

bool WaveTransfer::Cancel(uint32_t epoch, RequestId transfer) noexcept {
    if (!epoch || epoch != epoch_ || !transfer || pull_.id != transfer) return false;
    Reset();
    return true;
}

unsigned WaveTransfer::ReadSize(uint32_t epoch, const WaveformSource& source, bool playing,
                                uint32_t elapsed) const noexcept {
    if (!epoch || epoch != epoch_ || pull_.pending != WaveformPull::Reply::Data ||
        !ValidSource(source) || source.token != pull_.token) return 0;
    const auto budget = WaveformByteBudget(playing, elapsed);
    return WaveformReadBytes(source, pull_.cursor, std::min({budget, pull_.limit, kBlockBytes}));
}

}
