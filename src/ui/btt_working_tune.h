#pragma once

#include "../../tools/btt/foundation.h"
#include "bringup/pattern_file_store.h"
#include <optional>
#include <string>
#include <vector>

namespace BroTracker {

struct BttTuneSettings {
    std::array<uint8_t,16> identity{};
    std::string name;
    uint32_t bpm=0, next_instrument=0, next_pattern=0;
    unsigned channels=0;
    btt::Status status{}; // Adopted validation facts, not resource/playback admission.
};

// Complete immutable host-RAM bytes. Neither playback acceptance nor SD save.
class BttWorkingSnapshot {
    friend class BttWorkingTune;
    btt::Document document_;
    uint64_t revision_=0;
public:
    const btt::Document& Document() const noexcept {return document_;}
    uint64_t Revision() const noexcept {return revision_;}
    explicit operator bool() const noexcept {return document_.accepted;}
};

// Host-only, single-thread/foreground API. No transport or durable host storage.
// Copying the export candidate into RAM severs all candidate/client lifetimes.
class BttWorkingTune {
    struct State;
    std::unique_ptr<State> state_;
    uint64_t revision_=0, snapshot_revision_=0;
public:
    class PreparedSampleEdit {
        friend class BttWorkingTune;
        btt::ReaderOwner base_;
        btt::Document document_;
    public:
        const btt::Document& Document() const noexcept { return document_; }
    };
    BttWorkingTune();
    ~BttWorkingTune();
    BttWorkingTune(const BttWorkingTune&)=delete;
    BttWorkingTune& operator=(const BttWorkingTune&)=delete;

    // Pass BttCandidateReceiver::Candidate() or BringUpSerial::BttCandidate().
    // Copy complete bytes, validate, then replace. Every failure preserves state.
    btt::Result AdoptCandidate(const btt::ReaderOwner&, std::optional<uint32_t> expected_raw_crc = {});
    bool Ready() const noexcept {return bool(state_);}
    uint64_t Revision() const noexcept {return revision_;}
    uint64_t SnapshotRevision() const noexcept {return snapshot_revision_;}
    btt::Result Settings(BttTuneSettings&) const;
    uint32_t Bpm() const noexcept;
    bool SameTuneIdentity(const btt::Document&) const;
    std::vector<uint32_t> PatternIds() const;
    // Borrowed stable definition order for PAT navigation. Valid until Tune adoption.
    const std::vector<uint32_t>& PatternList() const noexcept;
    std::vector<uint32_t> InstrumentIds() const;
    std::vector<uint32_t> Order() const;
    btt::Result ReadPattern(uint32_t stable_id,btt::Pattern&) const;
    uint64_t PatternRevision(uint32_t stable_id) const noexcept;
    bool TransitionPattern(uint32_t stable_id,const uint32_t* slots,unsigned count,RealtimePattern&) const;
    btt::Result ReadInstrument(uint32_t stable_id,btt::SavedInstrument&) const;
    const btt::Document* InstrumentDocument() const noexcept;
    // Validate and allocate before requesting device application. Commit is
    // allocation-free and refuses a candidate from another instrument baseline.
    btt::Result PrepareSampleEdit(uint32_t stable_id,std::string_view path,PreparedSampleEdit&,
                                 const PreparedSampleEdit* staged = nullptr) const;
    btt::Result CommitSampleEdit(PreparedSampleEdit&&) noexcept;
    // Original validated section bytes, including opaque TLVs/resource paths.
    // TUNE/PATT bytes describe the adopted source; use Settings/ReadPattern for
    // local edits, or Snapshot for a complete composed document.
    btt::Result OriginalSection(const char* type,uint32_t stable_id,std::vector<uint8_t>&) const;

    // Changes only note, assignment and OFF timing; all three FX lanes survive.
    // New assignments must be 0 or an existing stable instrument ID. An existing
    // unresolved assignment can be retained while editing note/timing.
    btt::Result EditCell(uint32_t pattern_id,unsigned row,unsigned channel,
                         uint8_t note,uint32_t instrument_id,uint8_t timing);
    btt::Result EditBpm(uint32_t bpm); // hundredths, 3200..30000; no playback IO.
    // Atomically replace one definition through acknowledged current-slot IDs.
    // Standalone tempo is intentionally ignored; the destination Tune owns BPM.
    btt::Result ImportPattern(uint32_t id,const RealtimePattern&,const uint32_t* slots,unsigned count);

    // Output and last successful snapshot revision change only after validation.
    // max_bytes bounds each temporary result, also allowing caller budget refusal.
    // Sequential lossless rewrites compose every edited pattern; no codec fork.
    btt::Result Snapshot(BttWorkingSnapshot& output,uint32_t max_bytes=1048576);

    struct MemoryUsage {
        size_t source_bytes=0, source_capacity=0, edit_count=0, edit_capacity_bytes=0;
        size_t metadata_capacity_bytes=0, object_bytes=0;
    };
    // Vector payload capacities and object sizes, excluding allocator overhead,
    // caller readbacks/snapshots and temporary generation/adoption workspace.
    MemoryUsage Memory() const noexcept;
};
}
