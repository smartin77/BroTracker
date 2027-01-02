#pragma once
// Production foreground transaction. SD/media exclusivity is a caller contract;
// arbitrary input files are copied into sealed, registry-owned private backing.
#include "fs_backend.h"
#include "bringup/btt_runtime_digest.h"
#include "fs_save.h"
#include "export.h"
#include "sd_session.h"
#ifdef BTT_RAM_SESSION
#include "direct_storage.h"
#endif
#include "sd_source_service.h"
#include "bringup/btt_target_protocol.h"
#include "bringup/btt_commit_protocol.h"
#include "bringup/btt_handoff_protocol.h"
#include "bringup/btt_pattern_export_protocol.h"
#include "bringup/session_save_schedule.h"
#include "bringup/instrument_commit.h"
#include "bringup/pattern_file_store.h"
#include "bringup/pattern_player_selection.h"

namespace btt::production {
using namespace BroTracker;
using namespace prototype;
class LoadWriteScope {
    bool held_=SdAccess::AcquireWrite();
public:
    ~LoadWriteScope(){if(held_)SdAccess::ReleaseWrite();}
    explicit operator bool() const noexcept {return held_;}
};
enum class LoadPhase { Empty, Open, Copy, Seal, Validate, Scan, Prepare, Project, Ready, Submitted, Cleanup, Complete, Failed };
enum class SaveStatus { Saved, BackupRetained, Rejected, Failed, RecoveryRequired };
struct SaveReport {
    uint32_t id=0;
    SaveStatus status=SaveStatus::Rejected;
    SaveOutcome outcome=SaveOutcome::Idle,cause=SaveOutcome::Idle;
    Result detail=Result::Ok;
    bool committed=false;
    const char* reason="none";
};
enum class RecoveryStatus { Cleaned, Rejected, Required };
struct RecoveryReport {uint32_t id=0,target=0;RecoveryStatus status=RecoveryStatus::Rejected;const char* reason="none";};
struct ExpectedArtifact {uint32_t length=0,raw_crc=0,btt_crc=0;};
class StoppedLoad : private Reader,private ReaderControl {
    BttCommitFacts named_;
    uint32_t named_last_=0;
    bool named_reply_=false;
    BttTargetFacts target_facts_;
    uint8_t target_phase_=0,target_refs_=0;
    bool target_reply_=false;
    void retain() noexcept override {++target_refs_;}
    void release() noexcept override {--target_refs_;}
    const Reader* reader() const noexcept override {return target_phase_?this:nullptr;}
    uint32_t count() const noexcept override {return target_refs_;}
    uint32_t size() const override {return bytes_;}
    const void* identity() const override {return this;}
    BTT_FLASHMEM("target_read") unsigned read(uint32_t,void*,unsigned) const override;
    BTT_FLASHMEM("target_step") void StepTarget(bool ready) noexcept;
#ifdef BTT_RAM_SESSION
    DirectFile direct_files_[2];
    DirectStorage direct_storage_;
    bool direct_sources_session_[2]{};
    uint8_t direct_path_[329]{};
    Bulk::Descriptor direct_descriptor_{};
    bool direct_receipt_=false;
    char direct_saved_path_[256]{};
    bool direct_saved_session_=false;
    // Virtual empty Tune: only its parameters are retained, never payload RAM.
    class EmptySource final:public Reader,public ReaderControl {
        uint8_t identity_[16]{};uint32_t rows_=0,bpm_=0,length_=0,refs_=0;
    public:
        bool Reset(unsigned rows,const uint8_t (&identity)[16],uint32_t bpm,Workspace& work) {
            if(refs_)return false;
            struct Measure final:Writer {
                uint32_t length=0;
                const void* identity()const override{return this;}
                bool resize(uint32_t n)override{length=n;return n<=512;}
                unsigned write(uint32_t,const void*,unsigned n)override{return n;}
            } measure;
            if(WriteEmptyTune(measure,work,rows,identity,bpm)!=Result::Ok)return false;
            rows_=rows;bpm_=bpm;length_=measure.length;std::memcpy(identity_,identity,16);return true;
        }
        uint32_t size()const override{return length_;}
        const void* identity()const override{return this;}
        void retain()noexcept override{++refs_;}void release()noexcept override{--refs_;}
        uint32_t count()const noexcept override{return refs_;}
        const Reader* reader()const noexcept override{return length_?this:nullptr;}
        unsigned read(uint32_t at,void* p,unsigned n)const override {
            if(n>512 || at>length_ || n>length_-at)return 0;
            struct Slice final:Writer {
                uint32_t at;void* output;unsigned count;
                Slice(uint32_t a,void* p,unsigned n):at(a),output(p),count(n){}
                const void* identity()const override{return this;}
                bool resize(uint32_t n)override{return at<=n && count<=n-at;}
                unsigned write(uint32_t,const void* bytes,unsigned n)override {
                    std::memcpy(output,static_cast<const uint8_t*>(bytes)+at,count);return n;
                }
            } slice(at,p,n);
            Workspace scratch; // Existing bounded codec workspace; no Tune-sized allocation.
            return WriteEmptyTune(slice,scratch,rows_,identity_,bpm_)==Result::Ok?n:0;
        }
    } empty_sources_[2];
    BTT_FLASHMEM("direct_source_prepare") bool PrepareDirectSource() noexcept;
    BTT_FLASHMEM("direct_source_resume") bool ResumeDirectSource(bool completed) noexcept;
public:
    BTT_FLASHMEM("direct_upload_begin") bool BeginDirect(const Bulk::Descriptor&,bool ready) noexcept;
    const Bulk::Descriptor& DirectDescriptor()const noexcept{return direct_descriptor_;}
    bool DirectCommitReady()const noexcept{return direct_storage_.Verified();}
    BTT_FLASHMEM("direct_upload_commit") Bulk::Outcome CommitDirect(WorkingSession* metadata=nullptr) noexcept;
private:
#endif
    FsBackend backend_{true};
    FsBackings backings_{backend_};
    FsBackings::Output output_;
    FsBackings::Token upload_token_{};
    uint16_t upload_attempts_=0;
    bool upload_owned_=false,upload_release_=false,upload_writer_=false,upload_cleanup_blocked_=false;
    uint8_t upload_cleanup_phase_=0;
    Code upload_code_=Code::Ok;
    BTT_FLASHMEM("upload_cleanup") void ServiceUploadCleanup(bool ready) noexcept;
    FsBackings::Token tokens_[2]{};
    bool token_live_[2]{};
    // Candidates release source leases during destruction; service outlives them.
    SdSourceService sources_;
    Candidate owners_[2];
    int active_=-1;
    unsigned staging_=0;
    FsFile input_;
    ReaderOwner sealed_,recovered_;
    ReaderOwner edited_;
    FsBackings::Token edited_token_{},edit_candidate_{};
    bool edit_candidate_live_=false,edit_dirty_=false;
    RealtimePattern edit_pattern_;
    uint32_t edit_tempo_=0,edited_crc_=0;
    SdBttSession session_;
    bool playback_blocked_=false,session_recognized_=false;
    Document document_;
    Workspace work_;
    bool import_scratch_=false;
    // Only one is live: load decoding or synchronous Save comparison. Neither
    // is an active playback buffer. All comparison pins are released by Run.
    union ScratchBuffers {
        Pattern pattern;
        Document comparison;
        ScratchBuffers():pattern(){}
        ~ScratchBuffers(){}
    } buffers_;
    bool comparing_=false;
    FsSave save_;
    Export export_;
    uint32_t accepted_generation_=0,accepted_pattern_=0;
    uint32_t session_generation_=0,btt_generation_=0;
    SaveReport last_save_,transaction_;
    RecoveryReport last_recovery_;
    AdmissionScratch scratch_;
    RealtimePattern projection_;
    InstrumentDefinitions definitions_{false};
    VariableRateSampleBindings bindings_;
    struct RuntimeMap {uint32_t ids[99]{};unsigned count=0;uint32_t whole_crc=0;} maps_[2];
    uint32_t bytes_=0,offset_=0,pattern_id_=0,tempo_=0,publication_=0;
    // A tagged request owns this receipt until another LOAD starts or runtime changes.
    BttLoadIdentity digest_request_{};
    uint32_t digest_generation_=0, runtime_digest_=0;
    BTT_FLASHMEM("runtime_digest") uint32_t ComputeRuntimeDigest(const RealtimePattern&,uint32_t bpm,
        const InstrumentDefinitions&,const VariableRateSampleBindings&,const RuntimeMap&) const noexcept;
    unsigned omitted_=0;
    uint16_t fresh_attempts_=0;
    char path_[kSamplePathMaximum+1]{};
    char active_path_[kSamplePathMaximum+1]{};
    ExpectedArtifact expected_;
    bool expected_artifact_=false;
#ifdef BTT_RAM_SESSION
    bool canonical_recovery_=false;
    uint32_t canonical_stamp_=0;
    SessionView canonical_view_{};
    uint8_t canonical_mute_=0;
    char canonical_lineage_[kSessionLineageSize+1]{};
#endif
    BttHandoff handoff_;
    uint32_t named_context_=0;
    uint32_t upload_context_=0;
    uint32_t handoff_generation_=0,handoff_publication_=0;
    uint8_t handoff_phase_=0; // 1 waiting for upload retirement, 2 Load, 3 ACK/checkpoint, 4 receipt.
    uint8_t handoff_result_=0; // 1 rejected before apply, 2 applied/checkpoint failed, 3 applied/persisted.
    bool pattern_adoption_=false;
    uint8_t handoff_checkpoint_=unsigned(PatternFileResult::Busy);
    LoadPhase phase_=LoadPhase::Empty;
    bool new_tune_=false,new_session_pending_=false;unsigned new_rows_=32;uint8_t new_identity_[16]{};
    const char* reason_="none";
    bool committed_cleanup_=false, boot_projection_=false;
    bool private_pending_=false,private_scanning_=false,private_restart_=false;
    bool canonical_invalid_=false,canonical_missing_=false;
    Code private_code_=Code::Ok;
    uint8_t relocation_owners_=0;
    uint32_t relocation_crc_=0,relocation_raw_=0;
    Code relocation_code_=Code::Ok;
    bool RebindRelocated(const ReaderOwner&) noexcept;
#ifdef BTT_WORKING_FILES
    uint8_t pair_check_=0,pair_present_=0;
#endif
    BTT_FLASHMEM("private_retirement") void ServicePrivate(bool ready) noexcept;
    void ReleaseDocument() noexcept {
        document_.backing.reset();document_.accepted=false;document_.count=0;
    }
    void Fail(const char* reason) noexcept {reason_=reason;phase_=LoadPhase::Cleanup;}
    BTT_FLASHMEM("load_close") bool CloseInput() noexcept;
    BTT_FLASHMEM("load_cleanup") void Cleanup() noexcept;
    BTT_FLASHMEM("load_project") bool Project() noexcept;
    void UsePattern() noexcept;
    void UseComparison() noexcept;
    BTT_FLASHMEM("edit_snapshot") bool SnapshotEdits() noexcept;
public:
    // Private import holds its own stopped admission reservation. Busy also
    // guards native callers during the shorter readback/validation lifetime.
    bool BorrowImportScratch() noexcept {
        if(Busy() || UploadOwned() || ExportActive() || SaveRecoveryPending() ||
           PrivateCleanupPending() || document_.backing)return false;
        import_scratch_=true;
        return true;
    }
    Workspace& ImportWork() noexcept {return work_;}
    Document& ImportCandidate() noexcept {return document_;}
    void ReleaseImportScratch() noexcept {
        ReleaseDocument();
        import_scratch_=false;
    }
    // Backend coordinator operation only: no wire command or new production
    // naming. Destination remains an exact generated private backing name in
    // this slice. Begin gates acquisition before detaching its completed owners.
    BTT_FLASHMEM("load_move_begin") Code BeginBackingRelocation(const char*,bool ready) noexcept;
    BTT_FLASHMEM("load_move_step") Code StepBackingRelocation(bool ready) noexcept;
    BTT_FLASHMEM("load_move_cancel") Code CancelBackingRelocation(bool ready) noexcept;
    BTT_FLASHMEM("load_move_retry") Code RetryBackingRelocation(bool ready) noexcept;
    bool BackingRelocationActive()const noexcept{return backings_.RelocationActive();}
    Code BackingRelocationCode()const noexcept{return relocation_code_;}
    FsBackings::RelocationFailure BackingRelocationFailure()const noexcept{return backings_.RelocationError();}
    using PatternWriter=PatternFileResult(*)(void*,const char*,const RealtimePattern&,uint32_t);
    BTT_FLASHMEM("pattern_export") bool PatternExportCommand(std::string_view,const Bulk::Id&,const Bulk::Descriptor&,
        bool verified,bool ready,RealtimePattern&,void*,PatternWriter,char*,unsigned) noexcept;
    BTT_FLASHMEM("handoff_begin") bool HandoffCommand(std::string_view,bool ready,char*,unsigned) noexcept;
    BTT_FLASHMEM("pattern_adopt") bool PatternAdoptCommand(std::string_view,const Bulk::Descriptor&,bool verified,bool ready,char*,unsigned) noexcept;
    BTT_FLASHMEM("handoff_service") unsigned ServiceHandoff(WorkingSession&,bool ready,char*,unsigned,SessionSaveSchedule* schedule=nullptr) noexcept;
    bool HandoffActive()const noexcept{return handoff_phase_>0 && handoff_phase_<4;}
    bool SameDocumentHandoff()const noexcept{return handoff_phase_==2 || handoff_phase_==3;}
    BTT_FLASHMEM("automatic_allowed") bool AutomaticCheckpointAllowed()const noexcept{return RetainsTune() && !Busy() && !UploadOwned() &&
        !HandoffActive() && !ExportActive() && !PrivateCleanupPending() && !PrivateCleanupActive() && !PlaybackBlocked();}
    BTT_FLASHMEM("automatic_checkpoint") PatternFileResult AutomaticCheckpoint(WorkingSession& metadata,SessionSaveSchedule& schedule,bool ready) noexcept {
        if(!schedule.Ready(ready && AutomaticCheckpointAllowed()))return PatternFileResult::Busy;
        const auto result=Checkpoint(metadata,ready);schedule.Completed(result);return result;
    }
    BTT_FLASHMEM("named_bind") bool BindNamed(std::string_view,const Bulk::Id&,const Bulk::Descriptor&,bool verified,bool ready,char*,unsigned) noexcept;
    BTT_FLASHMEM("named_bind_checked") BttCommitFacts BindNamed(const BttCommitFacts&,const char*,
        const Bulk::Id&,const Bulk::Descriptor&,bool verified,bool ready) noexcept;
    bool NamedBound()const noexcept{return named_.state==BttCommitState::Bound;}
    BTT_FLASHMEM("named_commit") Bulk::Outcome CommitNamed(bool ready) noexcept;
    BTT_FLASHMEM("named_step") void StepNamed(bool ready) noexcept;
    BTT_FLASHMEM("named_reply") unsigned NamedReply(char*,unsigned) noexcept;
    const BttCommitFacts& NamedFacts()const noexcept{return named_;}
    BTT_FLASHMEM("target_begin") BttTargetStatus InspectTarget(uint32_t,const char*,bool ready) noexcept;
    bool TargetActive()const noexcept{return target_phase_!=0;}
    BttTargetFacts TargetFacts()const noexcept{return target_facts_;}
    bool TargetReplyReady()const noexcept{return target_reply_;}
    void ConsumeTargetReply() noexcept {target_reply_=false;if(target_phase_==6)target_phase_=0;}
    BTT_FLASHMEM("target_reply") unsigned TargetReply(char* out,unsigned capacity) noexcept;
    BTT_FLASHMEM("target_command") bool TargetCommand(std::string_view,bool ready,char*,unsigned) noexcept;
    explicit StoppedLoad(SdSampleStreaming& producer) noexcept:sources_(producer){}
    ~StoppedLoad() {if(comparing_)buffers_.comparison.~Document();else buffers_.pattern.~Pattern();}
    StoppedLoad(const StoppedLoad&)=delete;
    StoppedLoad& operator=(const StoppedLoad&)=delete;
    // Backend-only candidate lease: reuses output_/sealed_/document_/work_. No current-model mutation.
    BTT_FLASHMEM("upload_begin") bool BeginUpload(bool ready) noexcept;
    BTT_FLASHMEM("upload_write") int WriteUpload(uint32_t,const uint8_t*,unsigned) noexcept;
    BTT_FLASHMEM("upload_seal") bool SealUpload() noexcept;
    BTT_FLASHMEM("upload_crc") bool RawUploadStep(uint32_t,unsigned,uint32_t&) noexcept;
    BTT_FLASHMEM("upload_validate") bool ValidateUpload(uint32_t,uint32_t) noexcept;
    void ReleaseUpload() noexcept {if(upload_owned_)upload_release_=true;}
    bool UploadOwned()const noexcept{return upload_owned_;}
    bool LegacyCheckpointAllowed()const noexcept{return !Busy() && !RetainsTune() && !UploadOwned();}
    bool UploadCleanupPending()const noexcept{return upload_owned_ && upload_release_;}
    Code UploadCode()const noexcept{return upload_code_;}
    // ready must come from control.StorageReady() under interrupt exclusion,
    // plus platform storage/audition/legacy-operation exclusion.
    // Internal-only expected facts are copied at admission and checked against the
    // sealed private copy before runtime preparation/Submit; no wire API change.
    BTT_FLASHMEM("load_begin") bool Begin(const char* path,uint32_t initial_pattern,bool ready,BttLoadIdentity request={},const ExpectedArtifact* expected=nullptr) noexcept;
    BTT_FLASHMEM("new_begin") bool BeginNew(unsigned rows,const char* identity,bool ready) noexcept;
    BTT_FLASHMEM("new_begin_typed") bool BeginNew(const Bulk::Id& identity,bool ready) noexcept;
    bool NewSessionPending()const noexcept{return new_session_pending_;}
    BTT_FLASHMEM("new_checkpoint") PatternFileResult CheckpointNew(WorkingSession&) noexcept;
    bool RuntimeDigest(BttLoadIdentity request,uint32_t generation,uint32_t pattern,
                       const PatternBringUpStatus& status,uint32_t& digest) const noexcept {
        if(!request || !(request==digest_request_) || Busy() || PlaybackBlocked() ||
           generation!=digest_generation_ || generation!=accepted_generation_ ||
           pattern!=accepted_pattern_ || status.transport!=PatternTransportState::Stopped ||
           status.published_id!=publication_ || status.working_id || status.pending_preview_id ||
           status.tempo!=tempo_)return false;
        digest=runtime_digest_;return true;
    }
    BTT_FLASHMEM("load_step") void Step(bool ready) noexcept;
    BTT_FLASHMEM("load_cancel") bool Cancel() noexcept;
    enum class BootProof : uint32_t { Unavailable, Diverged, Matched };
    BTT_FLASHMEM("boot_proof") BootProof BootContextDigest(uint32_t generation,uint32_t pattern,
        const RealtimePattern& published,const RealtimePattern& working,uint32_t published_tempo,
        const PatternBringUpStatus& status,uint32_t& digest) const noexcept;
    BTT_FLASHMEM("current_proof") BootProof CurrentContextDigest(uint32_t generation,uint32_t pattern,
        const RealtimePattern& published,const RealtimePattern& working,uint32_t published_tempo,
        const PatternBringUpStatus&,const InstrumentDefinitions&,const VariableRateSampleBindings&,
        uint32_t& digest, bool verify_working = false) const noexcept;
    bool Busy() const noexcept {return import_scratch_ || BackingRelocationActive() || TargetActive() ||
#ifdef BTT_WORKING_FILES
        private_scanning_ ||
#endif
        (phase_>=LoadPhase::Open && phase_<=LoadPhase::Cleanup);}
    bool ExportActive() const noexcept {return export_.Active();}
    bool PrivateCleanupPending()const noexcept{return UploadCleanupPending() || private_pending_ || SaveRecoveryPending() || session_.RecoveryPending() || backings_.RetirementPending();}
    bool PrivateCleanupActive()const noexcept{return private_scanning_;}
    bool BootAudioSetupPending()const noexcept {
        return boot_projection_ && phase_==LoadPhase::Complete && private_scanning_ &&
            !BackingRelocationActive() && !TargetActive() && !HandoffActive() &&
            !upload_owned_ && !ExportActive() && !SaveRecoveryPending();
    }
    Code PrivateCleanupCode()const noexcept{return private_code_;}
    unsigned PrivateRetainedCount()const noexcept{return backings_.SweepKept();}
    BTT_FLASHMEM("private_retry") bool RetryPrivateCleanup(bool ready) noexcept {
        if(named_.state==BttCommitState::Recovery) {
            if(!save_.RetryExact(ready))return false;
            named_.state=save_.ExactActive()?BttCommitState::Pending:BttCommitState::Failed;
            named_.artifacts=save_.Artifacts();named_reply_=!save_.ExactActive();return true;
        }
        if(target_phase_==5){if(!ready || !CloseInput())return false;target_phase_=0;return true;}
        if(!ready || Busy() || ExportActive())return false;
        if(upload_owned_){if(!upload_release_)return false;upload_cleanup_blocked_=false;return true;}
        private_pending_=true;private_restart_=true;private_code_=Code::Busy;return true;
    }
    bool BinaryExportActive()const noexcept{return export_.BinaryActive();}
    Export& ExportLease()noexcept{return export_;}
#ifdef BTT_RAM_SESSION
    BTT_FLASHMEM("load_session_export") bool AcquireCheckpointExport(uint32_t crc) noexcept {
        return CheckpointBacking(crc) && !upload_owned_ && !Busy() && !ExportActive() &&
            !SaveRecoveryPending() && export_.AcquireBinary(recovered_,accepted_generation_,crc);
    }
    bool CheckpointBacking(uint32_t crc) const noexcept {
        return active_>=0 && !edited_ && !edit_dirty_ && recovered_ && direct_sources_session_[active_] &&
            BttPathEqual(direct_files_[active_].Path(),kSessionPath) && AcceptedCrc()==crc &&
            recovered_->identity()==direct_files_[active_].identity() && !PlaybackBlocked();
    }
#endif
    BTT_FLASHMEM("load_binary_export") bool AcquireBinaryExport(bool ready) noexcept {
        if(upload_owned_ || !ready || Busy() || private_scanning_ || private_code_==Code::Io || ExportActive() || SaveRecoveryPending() || !RetainsTune() || !SnapshotEdits())return false;
        return export_.AcquireBinary(AcceptedBacking(),accepted_generation_,AcceptedCrc());
    }
    void ExportDisconnect() noexcept {
        export_.NewConnection();
        // Request counters are connection scoped. Keep the actual transaction,
        // artifact/recovery ownership and operation identity; never replay it.
        named_last_=0;
        if(handoff_phase_>=4)handoff_phase_=0;
        if(TargetActive()){target_facts_.id=0;target_reply_=false;if(target_phase_!=5)target_phase_=4;}
    }
    BTT_FLASHMEM("load_export") const char* ExportCommand(const BroTracker::BttExportRequest& r,const char* boot,bool ready,uint32_t now,char* reply) noexcept {
        if(upload_owned_ || private_scanning_ || private_code_==Code::Io)ready=false;
        if(r.verb==BttExportVerb::Begin && ready && !Busy() && !ExportActive() && !SaveRecoveryPending() && !SnapshotEdits())ready=false;
        return export_.Command(r,AcceptedBacking(),accepted_generation_,
            AcceptedCrc(),boot,ready && (!Busy() || (BackingRelocationActive() && r.verb!=BttExportVerb::Begin)) && !SaveRecoveryPending(),now,reply);
    }
    BTT_FLASHMEM("load_export_poll") bool ExportPoll(uint32_t now,bool ready,char* reply) noexcept {return export_.Poll(now,ready,reply);}
    bool RetainsTune() const noexcept {return active_>=0;}
    ReaderOwner AcceptedBacking() const noexcept {return BackingRelocationActive()?ReaderOwner{}:edited_?edited_:recovered_?recovered_:active_>=0?owners_[active_].backing():ReaderOwner{};}
    uint32_t AcceptedCrc() const noexcept {return BackingRelocationActive()?relocation_crc_:edited_?edited_crc_:active_>=0?maps_[active_].whole_crc:0;}
    // RAM only. Call only after the ordinary audio-owner acceptance, before
    // releasing frozen storage. A queued/submitted/rejected edit is not accepted.
    BTT_FLASHMEM("edit_check") bool CanEdit(const RealtimePattern& p) const noexcept;
    BTT_FLASHMEM("edit_accept") bool AcceptEdits(const RealtimePattern& p) noexcept;
    BTT_FLASHMEM("edit_tempo") void AcceptTempo(uint32_t bpm) noexcept;
    uint32_t MusicalGeneration()const noexcept{return accepted_generation_;}
    void AcceptInstrumentEdit() noexcept {
        digest_generation_=0;
        edit_dirty_=true;
        if(accepted_generation_!=UINT32_MAX)++accepted_generation_;
    }
    uint32_t AcceptedPattern()const noexcept{return accepted_pattern_;}
    uint32_t SessionGeneration()const noexcept{return session_generation_;}
    uint32_t BttGeneration()const noexcept{return btt_generation_;}
    bool PlaybackBlocked() const noexcept {return playback_blocked_;}
    bool SessionRecognized() const noexcept {return session_recognized_;}
    // Only boot, before any audio callbacks/live owners. Music recovery succeeds
    // independently of playback admission; reason/PlaybackBlocked expose that gap.
    BTT_FLASHMEM("session_restore") PatternFileResult RestoreSession(const char*,WorkingSession&) noexcept;
#ifdef BTT_RAM_SESSION
    BTT_FLASHMEM("checkpoint_inspect") bool InspectCanonical(CompleteSessionInfo&,uint32_t&,unsigned&) noexcept;
    BTT_FLASHMEM("checkpoint_begin") bool BeginCanonical(uint32_t,uint32_t,bool) noexcept;
    BTT_FLASHMEM("checkpoint_finish") bool FinishCanonical(WorkingSession&) noexcept;
#endif
    BTT_FLASHMEM("session_save") PatternFileResult Checkpoint(WorkingSession&,bool ready) noexcept;
    void BlockPlayback(const char* reason) noexcept {playback_blocked_=true;reason_=reason;}
    const char* active_path() const noexcept {return active_path_;}
    bool SaveRecoveryPending() const noexcept {return edit_candidate_live_ || !save_.CanDestroy();}
    // ready is sampled with the existing initialized IDLE/settled core+MIDI,
    // publication, audition and storage exclusion under interrupt protection.
    // Do not hold interrupt exclusion during these synchronous foreground calls.
    // IDs are strictly increasing per verb for this boot, never reset by HELLO
    // or LOAD. Only the latest request is replayable; older IDs reject without IO.
    BTT_FLASHMEM("stopped_save") SaveReport Save(uint32_t id,bool ready) noexcept;
    BTT_FLASHMEM("stopped_save_get") SaveReport SavedStatus(uint32_t id) const noexcept;
    BTT_FLASHMEM("stopped_recover") RecoveryReport Recover(uint32_t id,uint32_t target,bool ready) noexcept;
    LoadPhase phase() const noexcept {
#ifdef BTT_WORKING_FILES
        if(phase_==LoadPhase::Complete && (private_scanning_ || BackingRelocationActive()))return LoadPhase::Submitted;
#endif
        return phase_;
    }
    const char* reason() const noexcept {return reason_;}
    unsigned omitted() const noexcept {return omitted_;}
    uint32_t pattern_id() const noexcept {return pattern_id_;}
    uint32_t tempo() const noexcept {return tempo_;}
    const Candidate* active() const noexcept {return active_<0?nullptr:&owners_[active_];}
    uint32_t StableId(unsigned slot) const noexcept {return active_<0 || slot>=maps_[active_].count?0:maps_[active_].ids[slot];}
    const RealtimePattern& projection() const noexcept {return projection_;}
    const InstrumentDefinitions& definitions() const noexcept {return definitions_;}
    const VariableRateSampleBindings& bindings() const noexcept {return bindings_;}
    // Caller excludes audio. Uses the ordinary publication identity/frozen
    // pattern owner and FIFO; no separate publication-ID domain.
    BTT_FLASHMEM("load_submit") bool Submit(SelectedPatternBringUpControl& control,PatternPublication& publication,uint32_t now) noexcept;
    bool StageSubmission(PatternPublication& publication,uint32_t now) noexcept;
    bool EnqueueSubmission(SelectedPatternBringUpControl& control,PatternPublication& publication) noexcept;
    // Exactly this transaction's ACK, before ordinary readback synchronization.
    BTT_FLASHMEM("load_complete") bool Complete(const PatternAppliedRequest&,InstrumentDefinitions&,VariableRateSampleBindings&,
                  InstrumentAvailability*) noexcept;
};
static_assert(sizeof(StoppedLoad)<=65536,"Stopped-load simultaneous state exceeds RAM2 reservation");
}
