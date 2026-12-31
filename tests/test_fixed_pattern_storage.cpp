#include "test_framework.h"
#include "btt_pattern_layout.h"
#include "bringup/working_session.h"
#include "bringup/session_ownership.h"
#include "tools/btt/foundation.h"
#include "tools/btt/stopped_load.h"

using namespace BroTracker;

namespace BroTracker {
StreamInterruptGuard::StreamInterruptGuard() noexcept
{
    mask_ = FakeStreamPlatform::primask;
    FakeStreamPlatform::primask = 1;
}
StreamInterruptGuard::~StreamInterruptGuard() noexcept { FakeStreamPlatform::primask = mask_; }
}

namespace {
std::vector<uint8_t> SerializedPattern(const char* magic, unsigned rows)
{
    std::vector<uint8_t> bytes(24 + rows * 8 * 3);
    std::memcpy(bytes.data(), magic, 4);
    bytes[4] = 1;
    bytes[6] = 24;
    bytes[8] = rows;
    bytes[9] = 8;
    PatternFilePut32(bytes.data() + 12, 12500);
    PatternFilePut32(bytes.data() + 16, rows * 8 * 3);
    for (std::size_t offset = 24; offset < bytes.size(); offset += 3) {
        bytes[offset] = NOTE_EMPTY;
        bytes[offset + 1] = kNoInstrumentUpdate;
    }
    bytes[bytes.size() - 3] = 60;
    PatternFilePut32(bytes.data() + 20, PatternFileCrc(bytes.data(), bytes.size()));
    return bytes;
}

class FixtureReader final : public btt::Reader {
public:
    explicit FixtureReader(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {}
    uint32_t size() const override { return bytes_.size(); }
    const void* identity() const override { return this; }
    unsigned read(uint32_t offset, void* dest, unsigned amount) const override {
        if (offset > bytes_.size() || amount > bytes_.size() - offset) return 0;
        std::memcpy(dest, bytes_.data() + offset, amount);
        return amount;
    }
private:
    std::vector<uint8_t> bytes_;
};

std::vector<uint8_t> TuneFixture(unsigned rows, bool native, uint8_t note = 60)
{
    namespace fixture = btt_layout;
    std::vector<uint8_t> tune, order, ids, cells;
    fixture::Tlv(tune, 1, 4, std::vector<uint8_t>(16, 1));
    fixture::Tlv(tune, 2, 5, {'T'});
    fixture::Scalar(tune, 3, 4, 12500);
    fixture::Scalar(tune, 4, 1, 8);
    fixture::Scalar(tune, 5, 4, 1);
    fixture::Scalar(tune, 6, 4, 2);
    fixture::Put(ids, 1, 4);
    fixture::Tlv(order, 1, 6, ids);
    fixture::Pattern pattern;
    pattern.Clear(rows);
    fixture::Cell cell;
    cell.note = note;
    if (note == NOTE_EMPTY) cell.timing = 1;
    pattern.Put(rows * 8 - 1, cell);
    CHECK(fixture::Encode(pattern, 4, cells));
    if (native) cells.erase(cells.begin(), cells.begin() + 10);
    auto bytes = fixture::Envelope({{"TUNE", 0, tune}, {"ORDR", 0, order}, {"PATT", 1, cells}});
    if (native) {
        fixture::Patch(bytes, 4, btt::kNativeVersion, 2);
        auto crc = fixture::CrcStep(0xffffffffu, bytes.data(), 20);
        crc = fixture::CrcStep(crc, bytes.data() + 24, bytes.size() - 24);
        fixture::Patch(bytes, 20, crc ^ 0xffffffffu, 4);
    }
    return bytes;
}
}

TEST_CASE(FixedStorageDecodesLastCellAndRejectsLegacyGeometryWithoutMutation)
{
    static_assert(kRealtimePatternRowCapacity == 32);
    static_assert(sizeof(RealtimePattern) == 2 + 3 * 32 * 8);
    static_assert(kPatternFileCapacity == 792);
    RealtimePattern pattern;
    uint32_t tempo = 0;
    const auto good = SerializedPattern("BTDP", 32);
    CHECK_EQ(DecodePatternFile(PatternFileKind::Development, good.data(), good.size(), pattern, tempo), PatternFileResult::Ok);
    CHECK_EQ(pattern.cells[31][7].note, 60u);
    pattern.cells[31][7].note = 61;
    tempo = 14000;
    for (auto rows : {16u, 64u}) {
        const auto legacy = SerializedPattern("BTDP", rows);
        CHECK_EQ(DecodePatternFile(PatternFileKind::Development, legacy.data(), legacy.size(), pattern, tempo),
                 PatternFileResult::Unsupported);
        CHECK_EQ(pattern.active_rows, 32u);
        CHECK_EQ(pattern.cells[31][7].note, 61u);
        CHECK_EQ(tempo, 14000u);
    }
}

TEST_CASE(FixedStoragePreservesUnsupportedLegacyWorkingSession)
{
    WorkingSession session;
    session.working.cells[31][7].note = 61;
    for (auto rows : {16u, 32u, 64u}) {
        const auto record = SerializedPattern("BTSS", rows);
        std::vector<uint8_t> bytes(24);
        std::memcpy(bytes.data(), "BTM1", 4);
        bytes[4] = 3;
        bytes[6] = 24;
        PatternFilePut32(bytes.data() + 8, record.size());
        bytes.insert(bytes.end(), record.begin(), record.end());
        bytes.resize(bytes.size() + 8);
        PatternFilePut32(bytes.data() + 20, PatternFileCrc(bytes.data(), bytes.size()));
        CHECK_EQ(DecodeWorkingSession(bytes.data(), bytes.size(), session),
                 rows == 32 ? PatternFileResult::Ok : PatternFileResult::Unsupported);
        CHECK_EQ(session.working.cells[31][7].note, rows == 16 ? 61u : 60u);
    }
}

TEST_CASE(FixedStorageValidatesLegacyBttWithoutMaterializingItIntoReducedCells)
{
    static_assert(btt::Pattern::kCellCapacity == 256);
    btt::Document document;
    btt::Workspace scratch;
    btt::Pattern output;
    const auto legacy = std::make_shared<FixtureReader>(TuneFixture(64, false));
    CHECK_EQ(btt::Validate(legacy, document, scratch), btt::Result::Ok);
    CHECK_EQ(btt::Materialize(document, 1, output, scratch), btt::Result::Capacity);
    CHECK(!output.ready);
    const auto native = std::make_shared<FixtureReader>(TuneFixture(32, true));
    CHECK_EQ(btt::Validate(native, document, scratch), btt::Result::Ok);
    CHECK_EQ(btt::Materialize(document, 1, output, scratch), btt::Result::Ok);
    CHECK_EQ(output.At(255).note, 60u);
}

TEST_CASE(FixedStorageRestoresCanonicalSessionAndProtectsLegacySessionFromAutomaticReplacement)
{
    static_assert(kRealtimePatternRowCapacity == 32 && btt::Pattern::kCellCapacity == 256);
    static SdSampleStreaming::Storage pcm;
    for (bool native : {true, false}) {
        DeviceSd::files.clear();
        const auto tune = TuneFixture(native ? 32 : 64, native, NOTE_EMPTY);
        CompleteSessionInfo info;
        info.pattern = 1;
        info.bytes = tune.size();
        info.crc = PatternFileU32(tune.data() + 20);
        info.view = {31, 7, 0, 0};
        std::strcpy(info.lineage, "00112233445566778899aabbccddeeff");
        std::vector<uint8_t> saved(kBttSessionHeader);
        CHECK(EncodeCompleteSession(info, saved.data()));
        saved.insert(saved.end(), tune.begin(), tune.end());
        DeviceSd::files[kSessionPath].bytes = saved;

        SdSampleStreaming producer;
        DevelopmentWavInspection inspection;
        producer.Prepare(true, pcm, inspection);
        btt::production::StoppedLoad loader(producer);
        WorkingSession session;
        CHECK_EQ(SelectWorkingSession([&](const char* path) {
            return loader.RestoreSession(path, session);
        }, [&](const char* path) { return SD.sdfs.exists(path); }), PatternFileResult::Ok);
        CHECK(loader.SessionRecognized());
        CHECK(loader.RetainsTune());
        CHECK_EQ(loader.PlaybackBlocked(), !native);
        CHECK_EQ(loader.AcceptedPattern(), 1u);
        CHECK_EQ(std::string_view(session.lineage), std::string_view(info.lineage));
        CHECK_EQ(session.view.row, 31u);
        CHECK_EQ(session.view.channel, 7u);
        if (native) {
            CHECK_EQ(loader.projection().active_rows, 32u);
            CHECK_EQ(loader.projection().active_channels, 8u);
            CHECK_EQ(loader.projection().cells[31][7].note, NOTE_EMPTY);
            CHECK_EQ(loader.projection().note_off_timing[31][7], NoteOffTiming::EndOfPosition);
        } else {
            CHECK_EQ(std::string_view(loader.reason()), "session-btt-version-migration-required");
            CHECK(!loader.LegacyCheckpointAllowed());
            CHECK(!loader.AutomaticCheckpointAllowed());
            SessionSaveSchedule schedule;
            schedule.Changed();
            CHECK_EQ(loader.AutomaticCheckpoint(session, schedule, true), PatternFileResult::Busy);
            CHECK(schedule.Pending());

            const auto replacement = TuneFixture(32, true, NOTE_EMPTY);
            info.bytes = replacement.size();
            info.crc = PatternFileU32(replacement.data() + 20);
            std::array<uint8_t, 5 + kBttSessionHeader> path{};
            CHECK(EncodeSessionCheckpoint(info, loader.MusicalGeneration(), 0, false, path.data()));
            Bulk::Descriptor checkpoint;
            checkpoint.object = 3;
            checkpoint.revision = 1;
            checkpoint.total = info.bytes;
            checkpoint.btt_crc = info.crc;
            checkpoint.raw_crc = Bulk::Crc(0xffffffffu, replacement.data(), info.bytes) ^ 0xffffffffu;
            checkpoint.path = {path.data(), path.size()};
            CHECK(!loader.BeginDirect(checkpoint, true));
            CHECK(!loader.UploadOwned());
        }
        CHECK_EQ(DeviceSd::files[kSessionPath].bytes, saved);
        CHECK(!SD.sdfs.exists(kSessionPreviousPath));
        CHECK(!SD.sdfs.exists(kSessionCandidatePath));
    }
}
