#pragma once
#include "named_save_record.h"
#include "fs_backend.h"

namespace btt::named_record {
enum class SlotStatus {Absent,Valid,Corrupt,Conflict,Io,Busy,Rejected};
struct SlotResult {
    SlotStatus status=SlotStatus::Io;
    // Bits: canonical=1, candidate=2, previous=4. Masks describe observations,
    // not ownership/deletion rights. Failure masks may be partial/unknown;
    // only Absent proves checked absence of all copies.
    uint8_t present=0,valid=0,corrupt=0;
};
struct SlotScratch {
    std::array<uint8_t,kBytes> next{},before{},io{};
    Record decoded;
    char path[256]{};
};
// Standalone metadata IO, not connected to COMMIT or startup. Caller excludes
// other pathname mutations for the whole call and supplies stopped/settled
// admission. No outer SD lease: checked helpers take the shared guards themselves.
// Namespace must already exist. Scratch/input/output must not alias each other.
// Read publishes output only for Valid. No history, repair, retirement or mkdir.
class FsSlot {
    prototype::FsBackend backend_{true};
    FsFile file_;
    char canonical_[246]{};
    bool configured_=false;
    void Path(unsigned copy,char* out)const noexcept;
    SlotStatus Directory(SlotScratch&) noexcept;
    SlotStatus ReadFile(const char*,SlotScratch&) noexcept;
    SlotResult Scan(SlotScratch&) noexcept;
public:
    explicit FsSlot(const char* canonical) noexcept;
    FsSlot(const FsSlot&)=delete;
    FsSlot& operator=(const FsSlot&)=delete;
    // No destructor retries. A failed close retains its wrapper; caller must
    // explicitly close it before destroying/reusing this owner.
    bool CanDestroy()const noexcept{return !file_.isOpen();}
    BTT_FLASHMEM("record_slot_close") bool CloseHandle(bool ready) noexcept;
    BTT_FLASHMEM("record_slot_read") SlotResult Read(Record&,SlotScratch&,bool ready) noexcept;
    BTT_FLASHMEM("record_slot_update") SlotResult Update(const Record&,SlotScratch&,bool ready) noexcept;
};
}
