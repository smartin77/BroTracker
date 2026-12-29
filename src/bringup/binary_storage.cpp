#include "binary_storage.h"

namespace BroTracker::BinaryStorage {
namespace {
constexpr unsigned kQuery = 23, kPage = 27, kBind = 41, kOutcome = 16, kNamedReply = 58;

uint32_t Read(const uint8_t* p, unsigned width = 4) noexcept {
    uint32_t value = 0;
    for (unsigned i = 0; i < width; ++i) value |= uint32_t(p[i]) << (8 * i);
    return value;
}

void Write(uint8_t* p, uint32_t value, unsigned width = 4) noexcept {
    for (unsigned i = 0; i < width; ++i) p[i] = uint8_t(value >> (8 * i));
}

bool ValidQuery(const Query& q) noexcept {
    if (q.operation == Operation::CancelLoad || q.operation == Operation::CancelPatternRead)
        return q.offset && !q.fallback && !q.sample_metadata && q.directory.empty();
    if (q.operation > Operation::ReadPatternFile || q.offset % 32 || (q.fallback && q.offset))
        return false;
    if (q.operation >= Operation::SdStatus && q.offset) return false;
    if (q.operation == Operation::BindTune) {
        const auto& f = q.named;
        if (f.operation == Bulk::Id{} || f.length < 32 || f.length > 1048576 ||
            (f.present ? f.base_length < 32 || f.base_length > 1048576 : f.base_length || f.base_raw || f.base_btt))
            return false;
    }
    if (q.operation == Operation::TuneOutcome && q.named.operation == Bulk::Id{}) return false;
    if (q.operation == Operation::ReadPatternFile)
        return !q.fallback && !q.sample_metadata && ValidPatternTarget(q.directory);
    if (q.operation == Operation::InspectTune || q.operation == Operation::BindTune ||
        q.operation == Operation::LoadTune)
        return !q.fallback && !q.sample_metadata && ValidBttTarget(q.directory);
    if (q.operation == Operation::SampleBrowse) return ValidWavDirectory(q.directory);
    return !q.fallback && !q.sample_metadata && q.directory.empty();
}

unsigned Extra(Operation operation) noexcept {
    return operation == Operation::BindTune ? kBind : operation == Operation::TuneOutcome ? kOutcome : 0;
}

bool ReadEntry(Bulk::Bytes& records, Entry& entry) noexcept {
    if (records.size < 2) return false;
    const auto* p = records.data;
    const unsigned flags = p[0], length = p[1], facts = flags & 2 ? 11 : 0;
    if (flags > 2 || records.size < 2 + length + facts) return false;
    entry = {{reinterpret_cast<const char*>(p + 2), length}, flags == 1, {}};
    if (!WavEntryName(entry.name)) return false;
    if (facts) {
        p += 2 + length;
        if (p[0] > uint8_t(WavBufferStatus::ChunkLimit)) return false;
        entry.facts = {WavBufferStatus(p[0]), Read(p + 1), uint16_t(Read(p + 5, 2)),
                       uint16_t(Read(p + 7, 2)), uint16_t(Read(p + 9, 2)), true};
    }
    const auto consumed = 2 + length + facts;
    records = {records.data + consumed, uint16_t(records.size - consumed)};
    return true;
}
}

bool WriteQuery(const BinaryUsb::Host& host, Packet& packet, RequestId id, const Query& q) noexcept {
    if (!ValidQuery(q)) return false;
    packet.Init(BinaryUsb::Message::StorageCommand, id, kQuery + q.directory.size() + Extra(q.operation), host.Boot());
    auto* p = packet.data;
    p[16] = uint8_t(q.operation);
    Write(p + 17, q.offset);
    p[21] = unsigned(q.fallback) | (unsigned(q.sample_metadata) << 1);
    p[22] = uint8_t(q.directory.size());
    if (!q.directory.empty()) std::memcpy(p + kQuery, q.directory.data(), q.directory.size());
    p += kQuery + q.directory.size();
    if (Extra(q.operation)) std::memcpy(p, q.named.operation.data(), kOutcome);
    if (q.operation == Operation::BindTune) {
        const auto& f = q.named;
        Write(p + 16, f.length); Write(p + 20, f.raw); Write(p + 24, f.btt);
        p[28] = f.present;
        Write(p + 29, f.base_length); Write(p + 33, f.base_raw); Write(p + 37, f.base_btt);
    }
    return host.StampStorage(packet.frame);
}

BinaryUsb::Result Admit(BinaryUsb::Device& device, const Frame& frame, Query& out) noexcept {
    if (frame.message != BinaryUsb::Message::StorageCommand || !frame.body.data ||
        frame.body.size < kQuery || frame.body.size > kQuery + 245 + kBind)
        return BinaryUsb::Result::Ignored;
    const auto* p = frame.body.data;
    const auto operation = Operation(p[16]);
    if (p[21] > 3 || frame.body.size != kQuery + p[22] + Extra(operation)) return BinaryUsb::Result::Ignored;
    Query query{operation, Read(p + 17), bool(p[21] & 1), bool(p[21] & 2),
                {reinterpret_cast<const char*>(p + kQuery), p[22]}};
    p += kQuery + p[22];
    if (Extra(operation)) std::memcpy(query.named.operation.data(), p, kOutcome);
    if (operation == Operation::BindTune) {
        if (p[28] > 1) return BinaryUsb::Result::Ignored;
        auto& f = query.named;
        f.id = frame.request;
        f.length = Read(p + 16); f.raw = Read(p + 20); f.btt = Read(p + 24); f.present = p[28];
        f.base_length = Read(p + 29); f.base_raw = Read(p + 33); f.base_btt = Read(p + 37);
    }
    if (!ValidQuery(query)) return BinaryUsb::Result::Ignored;
    const auto result = device.AdmitStorage(frame);
    if (result == BinaryUsb::Result::Accepted) out = query;
    return result;
}

bool WritePage(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
               Operation operation, const Page& page, unsigned index, bool first, bool last) noexcept {
    if (operation > Operation::WaitReady || page.status > Status::Timeout ||
        page.scanned > 64 || page.fallback > 2 || index > kPatternListPageSize ||
        page.next % 32 || (first && index) ||
        (!page.directory.empty() && (!first || operation != Operation::SampleBrowse ||
                                     !ValidWavDirectory(page.directory))))
        return false;
    packet.Init(BinaryUsb::Message::StorageReply, id, kPage + page.directory.size(), device.Boot());
    packet.frame.epoch = epoch;
    auto* p = packet.data;
    p[16] = uint8_t(operation);
    p[17] = uint8_t(page.status);
    Write(p + 18, page.next);
    p[22] = page.scanned;
    p[23] = page.fallback;
    p[24] = unsigned(first) | (unsigned(last) << 1) | (unsigned(page.done) << 2);
    p[25] = uint8_t(index);
    p[26] = uint8_t(page.directory.size());
    if (!page.directory.empty()) std::memcpy(p + kPage, page.directory.data(), page.directory.size());
    return device.StampStorage(packet.frame);
}

bool Append(Packet& packet, const Entry& entry) noexcept {
    if (packet.frame.message != BinaryUsb::Message::StorageReply ||
        packet.frame.body.size < kPage || packet.frame.body.data != packet.data ||
        packet.data[17] != uint8_t(Status::Ok) ||
        !WavEntryName(entry.name) || (entry.directory && entry.facts.known) ||
        (entry.facts.known && entry.facts.status > WavBufferStatus::ChunkLimit))
        return false;
    const auto size = packet.frame.body.size + 2 + entry.name.size() + (entry.facts.known ? 11 : 0);
    if (size > Bulk::kPayload) return false;
    auto* p = packet.data + packet.frame.body.size;
    *p++ = entry.directory ? 1 : entry.facts.known ? 2 : 0;
    *p++ = uint8_t(entry.name.size());
    std::memcpy(p, entry.name.data(), entry.name.size());
    if (entry.facts.known) {
        p += entry.name.size();
        p[0] = uint8_t(entry.facts.status);
        Write(p + 1, entry.facts.sample_rate);
        Write(p + 5, entry.facts.format, 2);
        Write(p + 7, entry.facts.channels, 2);
        Write(p + 9, entry.facts.bits, 2);
    }
    packet.frame.body.size = uint16_t(size);
    return true;
}

SendResult PageCursor::Step(BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
                            Operation operation, Page page, const PatternDirectoryPage* list,
                            const WavBrowsePage* browse, SendFrame send, void* context) noexcept {
    if (complete) return SendResult::Complete;
    if (!send || (list && browse) || (list && operation == Operation::SampleBrowse) ||
        (browse && operation != Operation::SampleBrowse)) return SendResult::Invalid;
    const unsigned count = list ? list->count : browse ? browse->count : 0;
    if (count > kPatternListPageSize || index > count || (count && page.status != Status::Ok))
        return SendResult::Invalid;
    if (list) {
        page.next = list->next;
        page.done = list->done;
    }
    if (browse) {
        page.next = browse->next;
        page.done = browse->done;
        page.scanned = uint8_t(browse->scanned);
        page.fallback = uint8_t(browse->fallback);
        if (!started) page.directory = browse->directory;
    }
    if (!WritePage(device, packet, id, epoch, operation, page, index, !started, false))
        return SendResult::Invalid;
    unsigned next = index;
    for (; next < count; ++next) {
        const Entry entry = list ? Entry{list->names[next]} :
            Entry{browse->entries[next].name, browse->entries[next].kind == WavEntryKind::Directory,
                  browse->entries[next].facts};
        if (!Append(packet, entry)) break;
    }
    const bool last = next == count;
    if (!last && next == index && (started || page.directory.empty())) return SendResult::Invalid;
    if (last) packet.data[24] |= 2;
    if (!send(context, packet.frame)) return SendResult::Pending;
    started = true;
    index = uint8_t(next);
    if (!last) return SendResult::Pending;
    complete = device.FinishStorage(epoch, id);
    return complete ? SendResult::Complete : SendResult::Invalid;
}

bool PageReader::Open(const BinaryUsb::Host& host, const Frame& frame, RequestId id,
                      Operation operation) noexcept {
    records_ = {};
    if (operation > Operation::WaitReady || frame.request != id || !host.MatchStorage(frame))
        return false;
    const auto* p = frame.body.data;
    if (p[16] != uint8_t(operation) || p[17] > uint8_t(Status::Timeout) ||
        p[22] > 64 || p[23] > 2 || p[24] > 7 || p[25] > kPatternListPageSize ||
        frame.body.size < kPage + p[26])
        return false;
    const std::string_view directory{reinterpret_cast<const char*>(p + kPage), p[26]};
    const bool is_first = p[24] & 1;
    if (Read(p + 18) % 32 || (is_first && p[25])) return false;
    if (!directory.empty() && (!is_first || operation != Operation::SampleBrowse ||
                              !ValidWavDirectory(directory)))
        return false;
    const auto start = kPage + p[26];
    Bulk::Bytes records{p + start, uint16_t(frame.body.size - start)};
    auto remaining = records;
    if (operation >= Operation::SdStatus &&
        (records.size || Read(p + 18) || p[22] || p[23] || p[24] != 3 || p[25] || p[26]))
        return false;
    unsigned count = p[25];
    Entry entry;
    if (p[17] != uint8_t(Status::Ok) && records.size) return false;
    while (remaining.size) {
        if (++count > kPatternListPageSize || !ReadEntry(remaining, entry) ||
            (operation != Operation::SampleBrowse && (entry.directory || entry.facts.known)))
            return false;
    }
    page = {Status(p[17]), Read(p + 18), p[22], p[23], bool(p[24] & 4), directory};
    first = is_first;
    last = p[24] & 2;
    index = p[25];
    records_ = records;
    return true;
}

bool PageReader::Next(Entry& entry) noexcept { return ReadEntry(records_, entry); }

bool WriteInspection(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
                     const BttTargetFacts& facts) noexcept {
    if (facts.id != id || facts.status < BttTargetStatus::Absent || facts.status > BttTargetStatus::Rejected)
        return false;
    auto* p = packet.Init(BinaryUsb::Message::StorageReply, id, 30, device.Boot());
    packet.frame.epoch = epoch;
    p[0] = uint8_t(Operation::InspectTune);
    p[1] = uint8_t(facts.status);
    const bool valid = facts.status == BttTargetStatus::Valid;
    Write(p + 2, valid ? facts.length : 0);
    Write(p + 6, valid ? facts.raw_crc : 0);
    Write(p + 10, valid ? facts.btt_crc : 0);
    return device.StampStorage(packet.frame);
}

bool ReadInspection(const BinaryUsb::Host& host, const Frame& frame, RequestId id, BttTargetFacts& facts) noexcept {
    if (frame.request != id || frame.body.size != 30 || !host.MatchStorage(frame)) return false;
    const auto* p = frame.body.data;
    const auto status = BttTargetStatus(p[17]);
    if (p[16] != uint8_t(Operation::InspectTune) || status < BttTargetStatus::Absent ||
        status > BttTargetStatus::Rejected) return false;
    const auto length = Read(p + 18), raw = Read(p + 22), btt = Read(p + 26);
    if (status == BttTargetStatus::Valid ? length < 32 || length > 1048576 : length || raw || btt)
        return false;
    facts = {id, status, length, raw, btt};
    return true;
}

bool WriteNamedReply(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
                     Operation operation, const BttCommitFacts& facts) noexcept {
    if (operation != Operation::BindTune && operation != Operation::TuneOutcome) return false;
    auto* p = packet.Init(BinaryUsb::Message::StorageReply, id, kNamedReply, device.Boot());
    packet.frame.epoch = epoch;
    p[0] = uint8_t(operation);
    p[1] = uint8_t(facts.state);
    std::memcpy(p + 2, facts.operation.data(), kOutcome);
    Write(p + 18, facts.id); Write(p + 22, facts.length); Write(p + 26, facts.raw);
    Write(p + 30, facts.btt); Write(p + 34, facts.outcome); Write(p + 38, facts.artifacts);
    return device.StampStorage(packet.frame);
}

bool ReadNamedReply(const BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation operation,
                    const Bulk::Id& key, BttCommitFacts& facts) noexcept {
    if ((operation != Operation::BindTune && operation != Operation::TuneOutcome) ||
        frame.request != id || frame.body.size != kNamedReply || !host.MatchStorage(frame))
        return false;
    const auto* p = frame.body.data + 16;
    const auto state = BttCommitState(p[1]);
    if (p[0] != uint8_t(operation) || state < BttCommitState::Bound || state > BttCommitState::Unconfirmed ||
        std::memcmp(p + 2, key.data(), kOutcome) || Read(p + 34) > 10 || Read(p + 38) > 31)
        return false;
    BttCommitFacts value;
    value.state = state;
    value.operation = key;
    value.id = Read(p + 18);
    value.length = Read(p + 22);
    value.raw = Read(p + 26);
    value.btt = Read(p + 30);
    value.outcome = Read(p + 34);
    value.artifacts = Read(p + 38);
    if (state == BttCommitState::Unconfirmed) {
        if (operation != Operation::TuneOutcome || value.id || value.length || value.raw || value.btt ||
            value.outcome || value.artifacts) return false;
    } else if (!value.id || value.length < 32 || value.length > 1048576 ||
               (operation == Operation::BindTune && value.id != id)) return false;
    facts = value;
    return true;
}

bool WriteLoadReply(const BinaryUsb::Device& device, Packet& packet, RequestId id, uint32_t epoch,
                    Operation operation, LoadStatus status, RequestId target,
                    uint32_t generation, uint32_t pattern) noexcept {
    if ((operation != Operation::LoadTune && operation != Operation::CancelLoad && operation != Operation::CancelPatternRead) ||
        !target || status > LoadStatus::OutcomeUnknown) return false;
    auto* p = packet.Init(BinaryUsb::Message::StorageReply, id, 30, device.Boot());
    packet.frame.epoch = epoch;
    p[0] = uint8_t(operation);
    p[1] = uint8_t(status);
    Write(p + 2, target);
    Write(p + 6, generation);
    Write(p + 10, pattern);
    return device.StampStorage(packet.frame);
}

bool ReadLoadReply(const BinaryUsb::Host& host, const Frame& frame, RequestId id, Operation operation,
                   LoadStatus& status, RequestId& target, uint32_t& generation, uint32_t& pattern) noexcept {
    if ((operation != Operation::LoadTune && operation != Operation::CancelLoad && operation != Operation::CancelPatternRead) ||
        frame.request != id || frame.body.size != 30 || !host.MatchStorage(frame)) return false;
    const auto* p = frame.body.data + 16;
    const auto state = LoadStatus(p[1]);
    const auto resolved = Read(p + 2), revision = Read(p + 6), selected = Read(p + 10);
    if (p[0] != uint8_t(operation) || state > LoadStatus::OutcomeUnknown || !resolved) return false;
    if (operation == Operation::LoadTune && state == LoadStatus::Complete) {
        if (resolved != id || !revision || !selected) return false;
    } else if (revision || selected || (operation == Operation::LoadTune && resolved != id)) return false;
    status = state;
    target = resolved;
    generation = revision;
    pattern = selected;
    return true;
}

LoadStatus CancelPatternRead(BinaryUsb::Device& device, const Query& query, uint32_t read_epoch,
                             BinaryPattern::Readback& readback) noexcept {
    if (query.operation != Operation::CancelPatternRead || !read_epoch || device.ReadyEpoch() != read_epoch ||
        !readback.Active() || readback.request() != query.offset ||
        !device.FinishStorage(read_epoch, query.offset)) return LoadStatus::OutcomeUnknown;
    readback.Cancel();
    return LoadStatus::Complete;
}

bool WritePatternFileFailure(const BinaryUsb::Device& device, Packet& packet, RequestId id,
                             uint32_t epoch, PatternFileResult result) noexcept {
    if (result <= PatternFileResult::Ok || result > PatternFileResult::ResourceCapacity) return false;
    auto* p = packet.Init(BinaryUsb::Message::StorageReply, id, 27, device.Boot());
    packet.frame.epoch = epoch;
    p[0] = uint8_t(Operation::ReadPatternFile);
    p[1] = uint8_t(result);
    std::memset(p + 2, 0, 9);
    return device.StampStorage(packet.frame);
}

bool ReadPatternFileFailure(const BinaryUsb::Host& host, const Frame& frame, RequestId id,
                            PatternFileResult& result) noexcept {
    if (frame.request != id || frame.body.size != 27 || !host.MatchStorage(frame)) return false;
    const auto* p = frame.body.data + 16;
    const auto value = PatternFileResult(p[1]);
    if (p[0] != uint8_t(Operation::ReadPatternFile) || value <= PatternFileResult::Ok ||
        value > PatternFileResult::ResourceCapacity || Read(p + 2) || Read(p + 6) || p[10])
        return false;
    result = value;
    return true;
}

bool Readiness::Begin(Operation operation, RequestId id, uint32_t epoch, uint32_t now) noexcept {
    if (id_ || !id || !epoch || (operation != Operation::SdStatus && operation != Operation::WaitReady))
        return false;
    id_ = id;
    epoch_ = epoch;
    operation_ = operation;
    waiting_ = operation == Operation::WaitReady && wait_.Begin(now);
    decided_ = operation == Operation::WaitReady && !waiting_;
    status_ = Status::Busy;
    return true;
}

SendResult Readiness::Step(BinaryUsb::Device& device, Packet& packet, uint32_t now, bool available,
                           bool ready, SendFrame send, void* context) noexcept {
    if (!id_) return SendResult::Invalid;
    if (device.ReadyEpoch() != epoch_) {
        if (waiting_) wait_.Cancel();
        id_ = 0;
        return SendResult::Invalid;
    }
    if (!decided_) {
        if (waiting_) {
            const auto result = wait_.Poll(now, available && ready);
            if (result == StorageReadyWait::Result::Waiting) return SendResult::Pending;
            status_ = result == StorageReadyWait::Result::Ready ? Status::Ok :
                available ? Status::Timeout : Status::Unavailable;
        } else {
            status_ = available ? ready ? Status::Ok : Status::Busy : Status::Unavailable;
        }
        decided_ = true;
    }
    PageCursor cursor;
    const auto result = cursor.Step(device, packet, id_, epoch_, operation_, {status_},
                                    nullptr, nullptr, send, context);
    if (result != SendResult::Pending) {
        if (waiting_) wait_.Cancel();
        id_ = 0;
    }
    return result;
}

ReceiveResult BrowseReceiver::Receive(BinaryUsb::Host& host, const Frame& frame,
                                      WavBrowsePage& staging, Status& status) noexcept {
    if (!request_ || !epoch_ || frame.epoch != epoch_ || frame.request != request_ || !host.MatchStorage(frame))
        return ReceiveResult::Ignored;
    const auto finish = [&](ReceiveResult result) {
        host.FinishStorage(request_);
        request_ = 0;
        return result;
    };
    PageReader reader;
    if (!reader.Open(host, frame, request_, Operation::SampleBrowse) ||
        reader.first == started_ || reader.index != (started_ ? staging.count : 0))
        return finish(ReceiveResult::Failed);
    const auto& page = reader.page;
    if (page.status != Status::Ok) {
        status = page.status;
        return finish(reader.first && reader.last ? ReceiveResult::Complete : ReceiveResult::Failed);
    }
    if (reader.first) {
        if (page.directory.empty()) return finish(ReceiveResult::Failed);
        staging = {};
        std::memcpy(staging.directory, page.directory.data(), page.directory.size());
        staging.next = page.next;
        staging.scanned = page.scanned;
        staging.fallback = page.fallback;
        staging.done = page.done;
        started_ = true;
    } else if (page.next != staging.next || page.scanned != staging.scanned ||
               page.fallback != staging.fallback || page.done != staging.done) {
        return finish(ReceiveResult::Failed);
    }
    Entry entry;
    while (reader.Next(entry)) {
        auto& dst = staging.entries[staging.count++];
        std::memcpy(dst.name, entry.name.data(), entry.name.size());
        dst.kind = entry.directory ? WavEntryKind::Directory : WavEntryKind::File;
        dst.facts = entry.facts;
    }
    if (!reader.last) return ReceiveResult::Pending;
    status = Status::Ok;
    return finish(ReceiveResult::Complete);
}

ReceiveResult ListReceiver::Receive(BinaryUsb::Host& host, const Frame& frame,
                                    PatternDirectoryPage& staging, Status& status) noexcept {
    if (!request_ || !epoch_ || frame.epoch != epoch_ || frame.request != request_ || !host.MatchStorage(frame))
        return ReceiveResult::Ignored;
    const auto finish = [&](ReceiveResult result) {
        host.FinishStorage(request_);
        request_ = 0;
        return result;
    };
    PageReader reader;
    if (operation_ > Operation::SampleList || !reader.Open(host, frame, request_, operation_) ||
        reader.first == started_ || reader.index != (started_ ? staging.count : 0) ||
        reader.page.scanned || reader.page.fallback)
        return finish(ReceiveResult::Failed);
    const auto& page = reader.page;
    if (page.status != Status::Ok) {
        status = page.status;
        return finish(reader.first && reader.last ? ReceiveResult::Complete : ReceiveResult::Failed);
    }
    if (reader.first) {
        staging = {};
        staging.next = page.next;
        staging.done = page.done;
        started_ = true;
    } else if (page.next != staging.next || page.done != staging.done) {
        return finish(ReceiveResult::Failed);
    }
    Entry entry;
    while (reader.Next(entry)) {
        const bool valid=operation_ == Operation::SampleList ? CompatibleWavName(entry.name) :
            CompatiblePatternName(entry.name) || (operation_ == Operation::TuneList && BttFilename(entry.name));
        if (!valid || entry.name.size() >= sizeof(staging.names[0])) return finish(ReceiveResult::Failed);
        std::memcpy(staging.names[staging.count++],entry.name.data(),entry.name.size());
    }
    if (!reader.last) return ReceiveResult::Pending;
    status = Status::Ok;
    return finish(ReceiveResult::Complete);
}

}
