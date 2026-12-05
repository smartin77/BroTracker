#pragma once
// Complete accepted-BTT payload in the existing SD current-session transaction.
// Foreground stopped/boot only. No heap allocation or whole-file buffer.
#include "fs_backend.h"
#include "bringup/working_session.h"
namespace btt::production {
struct BttSessionInfo {
    BroTracker::SessionView view{};
    uint8_t mute=0;
    char lineage[BroTracker::kSessionLineageSize+1]{};
    char destination[256]{};
    uint32_t pattern=0,bytes=0,crc=0;
};
class SdBttSession final:private Reader,private ReaderControl {
    FsFile file_;
    uint32_t bytes_=0,refs_=0;
    bool readable_=false,uncertain_=false,recognized_=false;
    uint8_t recovery_=0;
    void retain() noexcept override {++refs_;}
    void release() noexcept override {--refs_;}
    const Reader* reader() const noexcept override {return readable_?this:nullptr;}
    uint32_t count() const noexcept override {return refs_;}
    uint32_t size() const override {return bytes_;}
    const void* identity() const override {return this;}
    BTT_FLASHMEM("session_read") unsigned read(uint32_t,void*,unsigned) const override;
    BTT_FLASHMEM("session_close_file") bool Close() noexcept;
public:
    static constexpr unsigned kHeader=320;
    // Caller releases Document pins before FinishRead. A close failure is latched:
    // never retry close/delete/rename behind the caller's uncertainty report.
    BTT_FLASHMEM("session_open") BroTracker::PatternFileResult Open(const char*,BttSessionInfo&,Document&,Workspace&) noexcept;
    BTT_FLASHMEM("session_close") bool FinishRead() noexcept {return Close();}
    bool recognized() const noexcept {return recognized_;}
    bool uncertain() const noexcept {return uncertain_;}
    void RecoverSelected(bool previous,bool invalid=false,bool missing=false) noexcept {recovery_=previous?(invalid?5:missing?6:255):1;}
    bool RecoveryPending()const noexcept{return recovery_!=0 || uncertain_;}
    bool RecoveryBlocked()const noexcept{return recovery_==255 || uncertain_;}
    BTT_FLASHMEM("session_recovery_step") prototype::Code RecoveryStep() noexcept;
    BTT_FLASHMEM("session_checkpoint") BroTracker::PatternFileResult Checkpoint(const Document&,const BttSessionInfo&,Document&,Workspace&) noexcept;
};
}
