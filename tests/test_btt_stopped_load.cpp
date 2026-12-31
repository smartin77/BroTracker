#include "test_framework.h"
#include "bringup/binary_storage.h"
#include "bringup/binary_instrument.h"
#include "ui/binary_storage_host.h"
#include "bringup/pattern_import_protocol.h"
#include "ui/document_title.h"
#include "stopped_load.h"
#include "bulk_download.h"
#include "bulk_upload.h"
#include "bringup/production_bulk_link.h"
#include "btt_pattern_layout.h"
#include "ui/btt_working_tune.h"
#include "ui/bringup_controls.h"
#ifdef BROTRACKER_TEST_HOST_INPUT_ROUTING
#include "ui/arkos/input.h"
#include "ui/sdl/file_browser_input.h"
#include "ui/windows/input.h"
#endif
#include "firmware/teensy/BroTracker/sd_wav_audition.h"
#include "firmware/teensy/BroTracker/sd_pattern_storage.h"
#include "bringup/midi_output.h"
#include "bringup/live_instrument_visit.h"
#ifdef BTT_RAM_SESSION
#include "bringup/binary_session.h"
#include "bulk/binary_btt.h"
#include <stdexcept>
#endif
#include <memory>
#include <string>
#include <cstdlib>
#include <fstream>
#include <new>
#include <chrono>
#include <thread>
#include <limits>
static bool count_save_allocations=false;
static size_t save_allocations=0,fake_save_allocations=0,save_calls=0;
static size_t fail_btx_allocation_size=0;
static bool btx_allocation_failed=false;
void* operator new(size_t n) {
    if(n==fail_btx_allocation_size && !DeviceSd::allocation_scope){fail_btx_allocation_size=0;btx_allocation_failed=true;throw std::bad_alloc();}
    if(auto* p=std::malloc(n?n:1)) {
        if(count_save_allocations){if(DeviceSd::allocation_scope)++fake_save_allocations;else ++save_allocations;}
        return p;
    }
    throw std::bad_alloc();
}
void* operator new[](size_t n){return ::operator new(n);}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete[](void* p) noexcept {std::free(p);}
void operator delete(void* p,size_t) noexcept {std::free(p);}
void operator delete[](void* p,size_t) noexcept {std::free(p);}
namespace BroTracker {
StreamInterruptGuard::StreamInterruptGuard() noexcept {mask_=FakeStreamPlatform::primask;FakeStreamPlatform::primask=1;}
StreamInterruptGuard::~StreamInterruptGuard() noexcept {FakeStreamPlatform::primask=mask_;}
}
namespace {
using namespace BroTracker;
using namespace btt::production;
namespace f=btt_layout;
void Put(std::vector<uint8_t>& b,unsigned at,uint32_t value,unsigned width){for(unsigned i=0;i<width;++i)b[at+i]=uint8_t(value>>(8*i));}
std::vector<uint8_t> Wav(){
    std::vector<uint8_t> b(44+7000*2);std::memcpy(b.data(),"RIFF",4);Put(b,4,b.size()-8,4);
    std::memcpy(b.data()+8,"WAVEfmt ",8);Put(b,16,16,4);Put(b,20,1,2);Put(b,22,1,2);
    Put(b,24,44100,4);Put(b,28,88200,4);Put(b,32,2,2);Put(b,34,16,2);
    std::memcpy(b.data()+36,"data",4);Put(b,40,14000,4);return b;
}
std::vector<uint8_t> Tune(bool fx=false,bool missing=false,uint32_t bpm=14500,bool pattern_opaque=true,unsigned rows_a=0,unsigned rows_b=0,bool v2=false) {
#ifdef BTT_RAM_SESSION
    const bool native_default=!rows_a && !rows_b;
    if(native_default){rows_a=rows_b=32;v2=true;}
#else
    const bool native_default=false;
#endif
    std::vector<uint8_t> tune,order,p1,p2;
    f::Tlv(tune,1,4,std::vector<uint8_t>(16,1));f::Tlv(tune,2,5,{'T','u','n','e'});
    f::Scalar(tune,3,4,bpm);f::Scalar(tune,4,1,8);f::Scalar(tune,5,4,100);f::Scalar(tune,6,4,1000);
    f::Tlv(tune,777,99,{0,255,42},false);
    std::vector<uint8_t> ids;for(auto id:{101,303,101})f::Put(ids,id,4);f::Tlv(order,1,6,ids);
    std::vector<f::Section> sections{{"TUNE",0,tune},{"ORDR",0,order}};
    for(unsigned id:{22,11,33}) {
        std::vector<uint8_t> inst;f::Scalar(inst,1,2,1);
        const char* path=missing?"Samples/missing.wav":"Samples/a.wav";std::vector<uint8_t> resource{0};
        while(*path)resource.push_back(*path++);f::Tlv(inst,2,6,resource,false);
        if(id!=11)f::Scalar(inst,3,2,id==33?0:72,false);
        if(id!=22)f::Scalar(inst,4,2,id==33?199:12,false);
        f::Tlv(inst,777,99,{0,254,42},false);sections.push_back({"INST",id,inst});
    }
    f::Pattern pattern;pattern.Clear(rows_a?rows_a:2);f::Cell cell;cell.note=48;cell.instrument=22;pattern.Put(0,cell);
    // All three FX are retained on an unselected pattern, even a zero value.
    if(!rows_a || native_default){cell.fx={601,602,603};cell.values={0,42,255};pattern.Put(8,cell);}CHECK(f::Encode(pattern,3,p1));
    pattern.Clear(rows_b?rows_b:3);cell={};cell.note=60;cell.instrument=11;
    if(fx){cell.fx={601,602,603};cell.values={0,42,255};}pattern.Put(0,cell);
    cell={};cell.note=72;cell.instrument=22;pattern.Put(1,cell);CHECK(f::Encode(pattern,3,p2));
    if(v2) {
        CHECK_EQ(rows_a,32u);CHECK_EQ(rows_b,32u);
        p1.erase(p1.begin(),p1.begin()+10);p2.erase(p2.begin(),p2.begin()+10); // v2 omits the row TLV.
    }
    f::Tlv(p1,888,99,{0,251,41},false);if(pattern_opaque)f::Tlv(p2,889,99,{0,250,40},false);
    sections.push_back({"PATT",101,p1});sections.push_back({"PATT",303,p2});
    sections.push_back({"XTRA",77,{0,1,255,7},false});
    auto bytes=f::Envelope(sections);
    if(v2) {
        f::Patch(bytes,4,2,2);
        auto crc=f::CrcStep(0xffffffffu,bytes.data(),20);
        crc=f::CrcStep(crc,bytes.data()+24,unsigned(bytes.size())-24);
        f::Patch(bytes,20,crc^0xffffffffu,4);
    }
    return bytes;
}
static SdSampleStreaming::Storage pcm;
struct Fixture {
    SdSampleStreaming producer;
    SelectedPatternBringUpControl control;
    PatternPublication publication;
    InstrumentDefinitions definitions{false};
    VariableRateSampleBindings bindings;
    InstrumentAvailability availability[99]{};
    std::unique_ptr<StoppedLoad> load;
    RealtimePattern old,readback;
    Fixture() {
        DeviceSd::files.clear();DeviceSd::writes.clear();DeviceSd::fail_write=false;DeviceSd::fail_close_path.clear();DeviceSd::fail_write_path.clear();
        DeviceSd::fail_read_path.clear();DeviceSd::fail_sync_path.clear();DeviceSd::fail_remove_path.clear();
        DeviceSd::close_failure_closes_inner=false;DeviceSd::fat_type=32;
        DeviceSd::fail_open_path.clear();DeviceSd::short_read=DeviceSd::short_write=DeviceSd::short_read=0;DeviceSd::max_file_bytes=SIZE_MAX;
        DeviceSd::fail_exists_path.clear();DeviceSd::card_error=0;
        DeviceSd::rename_calls=DeviceSd::fail_rename=DeviceSd::fail_rename_second=0;DeviceSd::rename_failure_moves=false;DeviceSd::read_open_hook={};
        DevelopmentWavInspection inspection;producer.Prepare(true,pcm,inspection);
        DeviceSd::files["/Samples/a.wav"].bytes=Wav();DeviceSd::files["/Tunes/test.btt"].bytes=Tune();
        old.active_rows=7;old.active_channels=8;
        CHECK_EQ(control.InitializeAudio(12500,44100,old,bindings),PatternPlayerStatus::Success);
        readback=old;load=std::make_unique<StoppedLoad>(producer);
    }
    ~Fixture() {
        DeviceSd::fail_write=false;DeviceSd::fail_close_path.clear();
        DeviceSd::fail_read_path.clear();DeviceSd::fail_sync_path.clear();DeviceSd::fail_remove_path.clear();
        DeviceSd::fail_rename=DeviceSd::fail_rename_second=0;
        if(load->NamedFacts().state==BttCommitState::Recovery) {
            CHECK(load->RetryPrivateCleanup(true));
            for(unsigned n=0;n<10000 && load->NamedFacts().state==BttCommitState::Pending;++n)load->Step(true);
            CHECK(!load->SaveRecoveryPending());
        }else if(load->SaveRecoveryPending())CHECK_EQ(load->Recover(999,load->SavedStatus(1).id,true).status,RecoveryStatus::Cleaned);
        load->ReleaseUpload();if(load->UploadCleanupPending())(void)load->RetryPrivateCleanup(true);
        for(unsigned i=0;i<8 && load->UploadOwned();++i)load->Step(true);
        CHECK(!load->UploadOwned());
        load->Cancel();for(unsigned i=0;i<200 && load->Busy();++i)load->Step(true);
        CHECK(!load->Busy());
        CHECK_EQ(control.OutputPlayer().Configure(12500,44100,old,VariableRateSampleBindings{}),PatternPlayerStatus::Success);
        producer.Publish(control.OutputPlayer().MidiPlayer());definitions.Reset(false);bindings={};load.reset();
        CHECK(producer.Reset());CHECK_EQ(ResourcePaths().UniqueCount(),0u);
        for(const auto& file:DeviceSd::files)CHECK_EQ(file.second.opens,0u);
    }
    bool Begin(uint32_t pattern=303){return load->Begin("Tunes/test.btt",pattern,control.StorageReady());}
    SaveReport Save(uint32_t id,bool platform=true){
        count_save_allocations=true;++save_calls;
        const auto result=load->Save(id,platform && control.StorageReady() && !publication.Busy());
        count_save_allocations=false;CHECK_EQ(save_allocations,0u);return result;
    }
    void Turn(){producer.Service();load->Step(control.StorageReady());}
    void Ready(){for(unsigned i=0;i<400 && load->phase()!=LoadPhase::Ready && load->phase()!=LoadPhase::Failed;++i)Turn();CHECK_EQ(load->phase(),LoadPhase::Ready);}
    void Commit() {
        const auto before=control.Snapshot().tempo;
        const auto before_definitions=definitions.Count();
        CHECK(load->Submit(control,publication,100));CHECK_EQ(control.Snapshot().tempo,before);
        std::int16_t out[1];control.AudioBlock(out,1,true);producer.Publish(control.OutputPlayer().MidiPlayer());
        CHECK_EQ(definitions.Count(),before_definitions); // Foreground tables update only at ACK consumption.
        PatternAppliedRequest ack;CHECK(control.TakeApplied(ack));
        CHECK(load->Complete(ack,definitions,bindings,availability));
        CHECK(publication.Complete(ack.publication_id,ack.result==PatternPlayerStatus::Success,readback));
#ifdef BTT_WORKING_FILES
        for(unsigned n=0;n<64 && (load->Busy() || load->PrivateCleanupPending());++n)Turn();
#endif
    }
};
}
TEST_CASE(BttStopped_supported_load_coherent_and_full_saved_ownership) {
    Fixture f;const auto original=DeviceSd::files["/Tunes/test.btt"].bytes;
    CHECK(f.Begin());f.Ready();CHECK_EQ(f.load->omitted(),1u);
    CHECK_EQ(f.load->projection().active_rows,3);CHECK_EQ(f.load->projection().cells[0][0].instrument,1);
    CHECK_EQ(f.load->projection().cells[0][1].instrument,0);
    f.Commit();CHECK_EQ(f.control.Snapshot().tempo,14500u);CHECK_EQ(f.control.Snapshot().active_rows,3u);
    CHECK_EQ(f.control.Snapshot().transport,PatternTransportState::Stopped);CHECK(f.control.StorageReady());
    CHECK_EQ(f.definitions.Count(),2u);CHECK_EQ(f.definitions.At(0)->tuning.root,72u);CHECK_EQ(f.definitions.At(0)->tuning.cents,0u);
    CHECK_EQ(f.load->StableId(0),22u);CHECK_EQ(f.load->StableId(1),11u);CHECK_EQ(f.load->StableId(2),0u);
    CHECK_EQ(f.definitions.At(1)->tuning.root,60u);CHECK_EQ(f.definitions.At(1)->tuning.cents,12u);
    CHECK_EQ(f.load->active()->Find(33)->saved.root,0);CHECK_EQ(f.load->active()->Find(33)->saved.fine,199);
    btt::Document doc;btt::Workspace work;btt::Pattern other;
    CHECK_EQ(btt::Validate(f.load->active()->backing(),doc,work),btt::Result::Ok);
    CHECK_EQ(btt::Materialize(doc,101,other,work),btt::Result::Ok);CHECK_EQ(other.At(8).fx[2],603);
    CHECK_EQ(other.At(8).values[0],0);CHECK(btt::Find(doc,"XTRA",77));CHECK(btt::Find(doc,"ORDR",0));
    std::vector<uint8_t> retained(original.size());
    for(unsigned at=0;at<retained.size();at+=512){const auto n=std::min<unsigned>(512,retained.size()-at);CHECK_EQ(doc.backing->read(at,retained.data()+at,n),n);}
    CHECK(retained==original);CHECK(DeviceSd::files["/Tunes/test.btt"].bytes==original);
}
TEST_CASE(BttStopped_playing_paused_pending_and_unconfirmed_reject_without_io) {
    Fixture f;const auto opens=DeviceSd::open_calls;
    CHECK(!f.load->Begin("BroTracker/.btt-load/owned.btt",303,true));
    CHECK(!f.load->Begin("BROTRACKER/.BTT-LOAD/owned.btt",303,true));
    CHECK_EQ(DeviceSd::open_calls,opens);
    CHECK_EQ(f.control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    const auto creates=DeviceSd::created;CHECK(!f.Begin());
    std::int16_t out[1];f.control.AudioBlock(out,1,true);PatternAppliedRequest ack;CHECK(f.control.TakeApplied(ack));CHECK(!f.Begin());
    CHECK_EQ(f.control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);f.control.AudioBlock(out,1,true);CHECK(f.control.TakeApplied(ack));
    CHECK(!f.Begin());CHECK(!f.load->Begin("Tunes/test.btt",303,false));CHECK_EQ(DeviceSd::created,creates);
    CHECK_EQ(f.control.Snapshot().transport,PatternTransportState::Paused);
}
TEST_CASE(BttStopped_precise_fx_missing_and_selection_failures_preserve_old) {
    for(unsigned which=0;which<4;++which) {
        Fixture f;if(which<2)DeviceSd::files["/Tunes/test.btt"].bytes=Tune(which==0,which==1);
        CHECK(f.Begin(which==2?999:which==3?101:303));
        for(unsigned i=0;i<400 && f.load->phase()!=LoadPhase::Failed;++i)f.Turn();
        CHECK_EQ(f.load->phase(),LoadPhase::Failed);
        CHECK_EQ(f.control.Snapshot().tempo,12500u);CHECK_EQ(f.control.Snapshot().active_rows,7u);CHECK(!f.load->active());
        if(which==0 || which==3)CHECK_EQ(std::string(f.load->reason()),"initial-pattern-fx-unsupported");
        if(which==1)CHECK_EQ(std::string(f.load->reason()),"sample-missing");
    }
}
TEST_CASE(BttStopped_cancellation_at_every_staging_boundary_and_repeat) {
    Fixture f;
    for(unsigned turn=0;turn<80;++turn) {
        CHECK(f.Begin());for(unsigned i=0;i<turn && f.load->phase()!=LoadPhase::Ready;++i)f.Turn();
        CHECK(f.load->Cancel());for(unsigned i=0;i<300 && f.load->Busy();++i)f.Turn();
        CHECK(!f.load->Busy());CHECK(!f.load->active());CHECK_EQ(f.control.Snapshot().tempo,12500u);
        while(f.producer.ReclaimOne(f.bindings)){}CHECK_EQ(f.producer.SourceCount(),3u);
        CHECK_EQ(ResourcePaths().UniqueCount(),3u);
    }
}
TEST_CASE(BttStopped_foreign_legacy_completion_is_never_stolen) {
    Fixture f;CHECK(f.producer.BeginPrepareAsync("Samples/a.wav"));
    CHECK(f.Begin());for(unsigned i=0;i<100;++i)f.Turn();
    CHECK_EQ(f.load->phase(),LoadPhase::Prepare);CHECK(!f.producer.PreparationDone());
    for(unsigned i=0;i<100 && !f.producer.PreparationDone();++i)f.producer.PreparationStep();
    // Existing prepared identity may be shared without consuming the foreign result.
    f.Ready();CHECK(f.producer.PreparationDone());CHECK(f.producer.AcknowledgePreparation());
}
TEST_CASE(BttStopped_io_failure_and_input_close_quarantine_keep_old) {
    Fixture f;CHECK(f.Begin());f.Turn();f.Turn();DeviceSd::fail_write=true;
    for(unsigned i=0;i<5;++i)f.Turn();CHECK_EQ(f.load->phase(),LoadPhase::Failed);
    DeviceSd::fail_write=false;CHECK(f.Begin());f.Turn();DeviceSd::fail_close_path="/Tunes/test.btt";
    for(unsigned i=0;i<100;++i)f.Turn();CHECK_EQ(f.load->phase(),LoadPhase::Cleanup);
    CHECK(!f.Begin());CHECK_EQ(f.control.Snapshot().tempo,12500u);
    DeviceSd::fail_close_path.clear();f.Turn();CHECK_EQ(f.load->phase(),LoadPhase::Failed);
}
TEST_CASE(BttStopped_repeated_publication_releases_previous_snapshot) {
    Fixture f;
    for(unsigned i=0;i<12;++i) {
        CHECK(f.Begin());f.Ready();
        CHECK(f.load->Submit(f.control,f.publication,100+i));CHECK(!f.load->Cancel());
        std::int16_t out[1];f.control.AudioBlock(out,1,true);f.producer.Publish(f.control.OutputPlayer().MidiPlayer());
        PatternAppliedRequest ack;CHECK(f.control.TakeApplied(ack));
        CHECK(f.load->Complete(ack,f.definitions,f.bindings,f.availability));
        CHECK(f.publication.Complete(ack.publication_id,true,f.readback));
        CHECK_EQ(f.load->phase(),LoadPhase::Complete);CHECK(f.control.StorageReady());
        unsigned snapshots=0;for(const auto& file:DeviceSd::files)if(file.first.find(".btt-load/")!=std::string::npos)++snapshots;
        CHECK_EQ(snapshots,1u);
    }
}
TEST_CASE(BttStopped_existing_namespace_load_and_rejection_preserve_other_files) {
    Fixture f;
    DeviceSd::files[BTT_BACKING_DIRECTORY].directory=true;
    const std::string historical=std::string(BTT_BACKING_DIRECTORY)+"/historical.btt";
    DeviceSd::files[historical].bytes={1,2,3,4};
    CHECK(!SD.sdfs.mkdir(BTT_BACKING_DIRECTORY,true)); // Installed SdFat behavior.
    CHECK(f.Begin());f.Ready();f.Commit();
    DeviceSd::files["/Tunes/test.btt"].bytes=Tune(true);
    CHECK(f.Begin());
    for(unsigned i=0;i<400 && f.load->Busy();++i)f.Turn();
    CHECK_EQ(f.load->phase(),LoadPhase::Failed);
    CHECK_EQ(std::string(f.load->reason()),"initial-pattern-fx-unsupported");
    CHECK(f.load->active());CHECK_EQ(f.control.Snapshot().tempo,14500u);
    CHECK_EQ(f.control.Snapshot().active_rows,3u);
    CHECK(DeviceSd::files[historical].bytes==std::vector<uint8_t>({1,2,3,4}));
}
TEST_CASE(BttStopped_retained_next_snapshot_name_is_skipped) {
    for(unsigned count:{1u,5u,256u}) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();
    auto pin=f.load->AcceptedBacking();const auto identity=pin->identity();
    std::string first;
    for(const auto& file:DeviceSd::files)
        if(file.first.find(".btt-load/")!=std::string::npos && !file.second.directory)first=file.first;
    CHECK(!first.empty());if(first.empty())return;
    const auto slash=first.rfind('/');
    const auto prefix=first.substr(0,slash+1)+first.substr(slash+1,8)+"-1-";
    for(unsigned n=2;n<count+2;++n) {
        char suffix[16];std::snprintf(suffix,sizeof(suffix),"%08x.btt",n);
        DeviceSd::files[prefix+suffix].bytes={9,8,7};
    }
    CHECK(f.Begin());
    if(count==256) {
        for(unsigned n=0;n<300 && f.load->Busy();++n)f.Turn();
        CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK_EQ(std::string(f.load->reason()),"snapshot-namespace-exhausted");
        CHECK_EQ(std::string(f.load->active_path()),"Tunes/test.btt");
    }else f.Ready();
    for(unsigned n=2;n<count+2;++n) {
        char suffix[16];std::snprintf(suffix,sizeof(suffix),"%08x.btt",n);
        CHECK(DeviceSd::files[prefix+suffix].bytes==std::vector<uint8_t>({9,8,7}));
    }
    CHECK_EQ(pin->identity(),identity);uint8_t header[4];CHECK_EQ(pin->read(0,header,4),4u);CHECK(!std::memcmp(header,"BTT1",4));
    CHECK_EQ(f.control.Snapshot().tempo,14500u);CHECK(f.load->active());
    }
}
TEST_CASE(BttStopped_initial_collisions_yield_cancel_and_exhaust_without_touching_files) {
    for(unsigned count:{1u,5u,256u}) {
        // Discover the next process domain without production hooks or a scan.
        btt::prototype::FsBackend backend(true);btt::prototype::FsBackings probe(backend);
        btt::prototype::FsBackings::Output writer;btt::prototype::FsBackings::Token token;
        CHECK_EQ(probe.Create(writer,token),btt::prototype::Code::Ok);
        CHECK_EQ(writer.Cancel(),btt::prototype::Code::Ok);CHECK_EQ(probe.Discard(token),btt::prototype::Code::Ok);
        Fixture f;
        for(unsigned n=1;n<=count;++n) {
            char path[96];std::snprintf(path,sizeof(path),BTT_BACKING_DIRECTORY "/%08x-0-%08x.btt",token.domain+1,n);
            DeviceSd::files[path].bytes={9,8,7};
        }
        CHECK(f.Begin());f.Turn();const auto creates=DeviceSd::created,removes=DeviceSd::removed;
        for(unsigned n=0;n<count;++n) {
            const auto probes=DeviceSd::exists_calls;f.Turn();
            CHECK_EQ(f.load->phase(),LoadPhase::Copy);CHECK_EQ(DeviceSd::exists_calls,probes+1);
            CHECK_EQ(DeviceSd::created,creates);CHECK_EQ(DeviceSd::removed,removes);
        }
        if(count==256) {
            for(unsigned n=0;n<3 && f.load->Busy();++n)f.Turn();
            CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK_EQ(std::string(f.load->reason()),"snapshot-namespace-exhausted");
        } else if(count==1) {
            CHECK(f.load->Cancel());f.Turn();CHECK_EQ(f.load->phase(),LoadPhase::Failed);
        } else {f.Ready();f.Commit();}
        for(const auto& file:DeviceSd::files)
            if(file.second.bytes.size()==3)CHECK(file.second.bytes==std::vector<uint8_t>({9,8,7}));
    }
}
TEST_CASE(BttStopped_acquisition_io_preserves_accepted_bytes_destination_and_pin) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();
    auto pin=f.load->AcceptedBacking();const auto identity=pin->identity();const auto length=pin->size();
    const auto expected=DeviceSd::files["/Tunes/test.btt"].bytes;
    std::string first;for(const auto& file:DeviceSd::files)
        if(file.first.find(".btt-load/")!=std::string::npos && !file.second.directory)first=file.first;
    const auto slash=first.rfind('/');const auto failed=first.substr(0,slash+1)+first.substr(slash+1,8)+"-1-00000002.btt";
    DeviceSd::fail_open_path=failed;
    DeviceSd::files["/Tunes/other.btt"].bytes=Tune(false,false,16000);
    CHECK(f.load->Begin("Tunes/other.btt",303,true));for(unsigned n=0;n<10 && f.load->Busy();++n)f.Turn();
    CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK_EQ(std::string(f.load->reason()),"snapshot-create-io");
    CHECK_EQ(std::string(f.load->active_path()),"Tunes/test.btt");CHECK_EQ(f.control.Snapshot().tempo,14500u);
    CHECK_EQ(pin->identity(),identity);CHECK_EQ(pin->size(),length);
    uint8_t bytes[512];for(unsigned at=0;at<expected.size();at+=512) {
        const auto n=std::min<unsigned>(512,expected.size()-at);CHECK_EQ(pin->read(at,bytes,n),n);
        CHECK(!std::memcmp(bytes,expected.data()+at,n));
    }
    DeviceSd::fail_open_path.clear();CHECK(f.load->AcquireBinaryExport(true));
    CHECK(!f.Begin());f.load->ExportLease().ReleaseBinary();
}
TEST_CASE(BttStopped_namespace_file_and_close_quarantine_never_stage_input) {
    {
        Fixture f;DeviceSd::files[BTT_BACKING_DIRECTORY].bytes={9,8,7};
        const auto creates=DeviceSd::created,removes=DeviceSd::removed;
        CHECK(f.Begin());for(unsigned i=0;i<10 && f.load->Busy();++i)f.Turn();
        CHECK_EQ(f.load->phase(),LoadPhase::Failed);
        CHECK(DeviceSd::files[BTT_BACKING_DIRECTORY].bytes==std::vector<uint8_t>({9,8,7}));
        CHECK_EQ(DeviceSd::created,creates);CHECK_EQ(DeviceSd::removed,removes);
        CHECK_EQ(DeviceSd::files["/Tunes/test.btt"].opens,0u);
    }
    {
        Fixture f;DeviceSd::files[BTT_BACKING_DIRECTORY].directory=true;
        DeviceSd::fail_close_path=BTT_BACKING_DIRECTORY;
        CHECK(f.Begin());f.Turn();
        CHECK_EQ(f.load->phase(),LoadPhase::Cleanup);
        CHECK_EQ(std::string(f.load->reason()),"namespace-close-quarantine");
        CHECK_EQ(DeviceSd::files[BTT_BACKING_DIRECTORY].opens,1u);
        CHECK_EQ(DeviceSd::files["/Tunes/test.btt"].opens,0u);
        CHECK(!f.Begin());f.Turn();CHECK(f.load->Busy());
        DeviceSd::fail_close_path.clear();f.Turn();
        CHECK_EQ(f.load->phase(),LoadPhase::Failed);
        CHECK_EQ(DeviceSd::files[BTT_BACKING_DIRECTORY].opens,0u);
        CHECK_EQ(f.control.Snapshot().tempo,12500u);
    }
}
TEST_CASE(BttStopped_audition_acknowledges_consumed_and_cancelled_legacy_jobs) {
    Fixture f;SdWavAudition audition(f.producer);
    CHECK(audition.Request(1,"Samples/a.wav"));
    for(unsigned i=0;i<100 && audition.Busy();++i)audition.Service(f.bindings);
    CHECK(!audition.Busy());uint32_t ticket=0;CHECK(f.producer.BeginOwnedPreparation("Samples/a.wav",ticket));
    SdSampleStreaming::CandidatePin pin;CHECK(f.producer.TakeOwnedPreparation(ticket,pin));CHECK(f.producer.ReleaseCandidatePin(pin));
    audition.Cancel();CHECK(audition.Request(2,"Samples/a.wav"));audition.Service(f.bindings);audition.Cancel();
    for(unsigned i=0;i<100 && audition.Busy();++i)audition.Service(f.bindings);
    ticket=0;pin={};CHECK(f.producer.BeginOwnedPreparation("Samples/a.wav",ticket));
    for(unsigned i=0;i<100 && f.producer.OwnedPreparationStatus(ticket)==SdSampleStreaming::PreparationStatus::Pending;++i)f.producer.StepOwnedPreparation(ticket);
    CHECK(f.producer.TakeOwnedPreparation(ticket,pin));CHECK(f.producer.ReleaseCandidatePin(pin));
}
TEST_CASE(SessionRam_audition_cancel_and_timeout_keep_preparation_owned_until_close) {
    Fixture f;SdWavAudition audition(f.producer);
    CHECK(audition.Request(1,"Samples/a.wav",UINT32_MAX-100));
    audition.Service(f.bindings);
    audition.Service(f.bindings);
    CHECK_EQ(DeviceSd::files["/Samples/a.wav"].opens,1u);
    audition.CheckDeadline(UINT32_MAX-100+kWavAuditionTimeoutMs-1);
    unsigned result=0;
    CHECK_EQ(audition.TakeResult(result),0u);
    audition.CheckDeadline(UINT32_MAX-100+kWavAuditionTimeoutMs);
    CHECK_EQ(audition.TakeResult(result),1u);CHECK_EQ(result,10u);
    CHECK(audition.Busy());CHECK(!audition.Snapshot().sample);
    std::uint32_t ticket=0;
    CHECK(!f.producer.BeginOwnedPreparation("Samples/a.wav",ticket));
    audition.Service(f.bindings);
    CHECK(!audition.Busy());CHECK_EQ(DeviceSd::files["/Samples/a.wav"].opens,0u);
    CHECK_EQ(audition.TakeResult(result),0u);
    CHECK(f.producer.BeginOwnedPreparation("Samples/a.wav",ticket));
    f.producer.CancelOwnedPreparation(ticket);
    f.producer.StepOwnedPreparation(ticket);
    SdSampleStreaming::CandidatePin pin;
    CHECK(f.producer.TakeOwnedPreparation(ticket,pin));
}
TEST_CASE(BttStopped_source_and_path_capacity_preserve_working_state) {
    {
        Fixture f;SdSampleStreaming::CandidatePin pins[13];
        for(unsigned i=0;i<13;++i) {
            const auto path="Samples/filled"+std::to_string(i)+".wav";DeviceSd::files["/"+path].bytes=Wav();
            Pcm16MixedSampleView view;CHECK_EQ(f.producer.PreparePath(path.c_str(),view),InstrumentAvailability::Ready);
            CHECK_EQ(f.producer.AcquireCandidatePin(f.producer.PreparedGeneration(path.c_str()),pins[i]),SdSampleStreaming::PinResult::Ready);
        }
        CHECK(f.Begin());for(unsigned i=0;i<150 && f.load->phase()!=LoadPhase::Failed;++i)f.Turn();
        CHECK_EQ(std::string(f.load->reason()),"sample-capacity");CHECK_EQ(f.control.Snapshot().tempo,12500u);
        for(auto pin:pins)CHECK(f.producer.ReleaseCandidatePin(pin));
    }
    {
        Fixture f;std::vector<ResourcePathRef> held;
        for(unsigned i=0;i<256;++i) {
            auto path="Samples/"+std::to_string(i)+std::string(180,'x')+".wav";ResourcePathRef ref;
            if(!ref.Assign(path.c_str()))break;held.push_back(std::move(ref));
        }
        for(unsigned i=0;i<256;++i){ResourcePathRef ref;const auto path="p"+std::to_string(i);if(!ref.Assign(path.c_str()))break;held.push_back(ref);}
        CHECK(f.Begin());for(unsigned i=0;i<150 && f.load->phase()!=LoadPhase::Failed;++i)f.Turn();
        CHECK_EQ(std::string(f.load->reason()),"path-capacity");CHECK_EQ(f.definitions.Count(),0u);
    }
}
TEST_CASE(BttStopped_owned_sample_close_quarantine_drains_without_replacing_active) {
    Fixture f;CHECK(f.Begin());
    for(unsigned i=0;i<150 && !DeviceSd::files["/Samples/a.wav"].opens;++i)f.Turn();
    CHECK(DeviceSd::files["/Samples/a.wav"].opens>0);
    DeviceSd::fail_close_path="/Samples/a.wav";CHECK(f.load->Cancel());
    for(unsigned i=0;i<10;++i)f.Turn();CHECK_EQ(f.load->phase(),LoadPhase::Cleanup);
    CHECK_EQ(f.control.Snapshot().tempo,12500u);CHECK(!f.Begin());
    DeviceSd::fail_close_path.clear();for(unsigned i=0;i<100 && f.load->Busy();++i)f.Turn();
    CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK(!f.load->active());
}
TEST_CASE(BttStopped_cancel_and_failure_keep_previous_full_tune) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();const auto* old=f.load->active();
    CHECK_EQ(f.control.SubmitMute(8,1),PatternRequestStatus::Accepted);
    std::int16_t audio[1];f.control.AudioBlock(audio,1,true);
    const auto old_identity=old->backing()->identity();
    DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,true,16000);
    CHECK(f.Begin());for(unsigned i=0;i<150 && f.load->phase()!=LoadPhase::Failed;++i)f.Turn();
    CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK_EQ(f.load->active()->backing()->identity(),old_identity);
    CHECK_EQ(f.control.Snapshot().tempo,14500u);CHECK_EQ(f.definitions.Count(),2u);
    CHECK_EQ(f.load->StableId(0),22u);CHECK_EQ(f.load->StableId(1),11u);
    CHECK(f.Begin());f.Turn();CHECK(f.load->Cancel());for(unsigned i=0;i<100 && f.load->Busy();++i)f.Turn();
    CHECK_EQ(f.load->active()->backing()->identity(),old_identity);CHECK_EQ(f.control.Snapshot().active_rows,3u);
    // Cancellation after complete preflight still must not clear the old mute.
    DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,16000);
    CHECK(f.Begin());f.Ready();CHECK(f.load->Cancel());for(unsigned i=0;i<100 && f.load->Busy();++i)f.Turn();
    CHECK_EQ(f.load->active()->backing()->identity(),old_identity);
    CHECK_EQ(f.control.Snapshot().mute_mask,8u);CHECK_EQ(f.control.OutputPlayer().MidiPlayer().MuteMask(),8u);
}
TEST_CASE(BttStopped_rechecks_idle_before_submit_and_rejects_invalid_configuration_atomically) {
    Fixture f;CHECK(f.Begin());f.Ready();CHECK_EQ(f.control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);
    CHECK(!f.load->Submit(f.control,f.publication,0));CHECK(!f.publication.Busy());CHECK_EQ(f.control.Snapshot().tempo,12500u);
    CHECK(f.load->Cancel());for(unsigned i=0;i<100 && f.load->Busy();++i)f.Turn();
    // Separate real FIFO rejection: Configure must leave the old tempo/pattern
    // and playable configuration intact when a frozen binding is invalid.
    std::int16_t out[1];f.control.AudioBlock(out,1,true);PatternAppliedRequest ack;CHECK(f.control.TakeApplied(ack));
    CHECK_EQ(f.control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);f.control.AudioBlock(out,1,true);CHECK(f.control.TakeApplied(ack));
    RealtimePattern next;next.active_rows=3;VariableRateSampleBindings invalid;invalid.count=1;
    invalid.bindings[0].instrument=0;invalid.bindings[0].reference_note=60;
    CHECK_EQ(f.control.SubmitMute(8,1),PatternRequestStatus::Accepted);f.control.AudioBlock(out,1,true);
    CHECK_EQ(f.control.SubmitStoppedTune(next,invalid,77,16000,true),PatternRequestStatus::Accepted);
    CHECK_EQ(f.control.Snapshot().mute_mask,8u); // Submission alone cannot clear mute.
    f.control.AudioBlock(out,1,true);CHECK(f.control.TakeApplied(ack));CHECK(ack.result!=PatternPlayerStatus::Success);
    CHECK_EQ(f.control.Snapshot().mute_mask,8u);CHECK_EQ(f.control.OutputPlayer().MidiPlayer().MuteMask(),8u);
    CHECK_EQ(f.control.Snapshot().tempo,12500u);CHECK_EQ(f.control.Snapshot().active_rows,7u);
    CHECK_EQ(f.control.Snapshot().transport,PatternTransportState::Stopped);
}
TEST_CASE(BttStopped_read_seal_scan_and_projection_faults_preserve_active_tune) {
    for(const auto boundary:{LoadPhase::Copy,LoadPhase::Seal,LoadPhase::Validate,LoadPhase::Scan,LoadPhase::Project}) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();const auto* identity=f.load->active()->backing()->identity();
        CHECK(f.Begin());for(unsigned i=0;i<200 && f.load->phase()!=boundary;++i)f.Turn();
        CHECK_EQ(f.load->phase(),boundary);
        std::string snapshot;
        for(const auto& file:DeviceSd::files)if(file.first.find(".btt-load/")!=std::string::npos && !file.second.bytes.empty())snapshot=file.first;
        // Select the new snapshot by its open exclusive writer (the accepted
        // old snapshot also remains open); Copy still starts before create.
        if(boundary==LoadPhase::Copy)DeviceSd::fail_read_path="/Tunes/test.btt";
        else {
            for(const auto& file:DeviceSd::files)if(file.first.find(".btt-load/")!=std::string::npos && file.first!=snapshot) {
                // Registry slot 1 is the candidate after first publication.
                if(file.first.find("-1-")!=std::string::npos)snapshot=file.first;
            }
            if(boundary==LoadPhase::Seal)DeviceSd::fail_sync_path=snapshot;
            else DeviceSd::fail_read_path=snapshot;
        }
        for(unsigned i=0;i<200 && f.load->phase()!=LoadPhase::Failed;++i)f.Turn();
        CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK_EQ(f.load->active()->backing()->identity(),identity);
        CHECK_EQ(f.control.Snapshot().tempo,14500u);CHECK_EQ(f.definitions.Count(),2u);
    }
}
namespace {
struct SavedBytes final:btt::Reader {
    std::vector<uint8_t> bytes;
    explicit SavedBytes(std::vector<uint8_t> b):bytes(std::move(b)){}
    uint32_t size() const override{return bytes.size();}
    const void* identity() const override{return this;}
    unsigned read(uint32_t at,void* p,unsigned n)const override {
        if(n>512 || at>bytes.size() || n>bytes.size()-at)return 0;
        std::memcpy(p,bytes.data()+at,n);return n;
    }
};
void CheckSaved(const std::vector<uint8_t>& original,const std::vector<uint8_t>& saved) {
    btt::Document old,now;btt::Workspace work;
    CHECK_EQ(btt::Validate(std::make_shared<SavedBytes>(original),old,work),btt::Result::Ok);
    CHECK_EQ(btt::Validate(std::make_shared<SavedBytes>(saved),now,work),btt::Result::Ok);
    CHECK_EQ(old.count,now.count);CHECK_EQ(old.bpm,now.bpm);CHECK_EQ(saved.size(),original.size()+20);
    for(unsigned i=0;i<old.count;++i) {
        const auto& a=old.entries[i];const auto& b=now.entries[i];
        CHECK(!std::memcmp(a.type,b.type,4));CHECK_EQ(a.id,b.id);CHECK_EQ(a.flags,b.flags);
        if(std::memcmp(a.type,"INST",4) || a.id==33) {
            CHECK_EQ(a.length,b.length);CHECK(!std::memcmp(original.data()+a.offset,saved.data()+b.offset,a.length));
        } else {
            // Original complete TLVs are unchanged; only the absent default is appended.
            CHECK_EQ(a.length+10,b.length);CHECK(!std::memcmp(original.data()+a.offset,saved.data()+b.offset,a.length));
        }
    }
    btt::SavedInstrument inst;
    CHECK_EQ(btt::InspectInstrument(now,11,inst,work),btt::Result::Ok);CHECK_EQ(inst.root,60u);CHECK_EQ(inst.fine,12u);
    CHECK_EQ(btt::InspectInstrument(now,22,inst,work),btt::Result::Ok);CHECK_EQ(inst.root,72u);CHECK_EQ(inst.fine,0u);
    CHECK_EQ(btt::InspectInstrument(now,33,inst,work),btt::Result::Ok);CHECK_EQ(inst.root,0u);CHECK_EQ(inst.fine,199u);
}
}
TEST_CASE(BttStoppedSave_full_document_repeats_duplicates_and_original_destination) {
    Fixture f;const auto original=DeviceSd::files["/Tunes/test.btt"].bytes;
    const std::vector<uint8_t> legacy{4,8,3,42};
    DeviceSd::files["/BroTracker/current.btsession"].bytes=legacy;
    DeviceSd::files["/BroTracker/current.btsession.previous"].bytes=legacy;
    CHECK(f.Begin());f.Ready();f.Commit();const auto* owner=f.load->active();const auto* identity=owner->backing()->identity();
    const auto refs=owner->backing().use_count();const auto paths=ResourcePaths().UniqueCount();
    const auto bindings=f.bindings;const auto notes=f.readback;
    for(uint32_t id=1;id<=8;++id) {
        CHECK_EQ(f.Save(id).status,SaveStatus::Saved);
        CheckSaved(original,DeviceSd::files["/Tunes/test.btt"].bytes);
        const auto writes=DeviceSd::write_calls,opens=DeviceSd::open_calls,renames=DeviceSd::rename_calls;
        CHECK_EQ(f.Save(id,false).status,SaveStatus::Saved); // Replay even if transport is no longer settled.
        CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::open_calls,opens);CHECK_EQ(DeviceSd::rename_calls,renames);
        CHECK_EQ(f.load->active(),owner);CHECK_EQ(owner->backing()->identity(),identity);CHECK_EQ(owner->backing().use_count(),refs);
        CHECK_EQ(ResourcePaths().UniqueCount(),paths);CHECK(!std::memcmp(&f.bindings,&bindings,sizeof(bindings)));
        CHECK(!std::memcmp(&f.readback,&notes,sizeof(notes)));CHECK_EQ(f.control.Snapshot().tempo,14500u);
        CHECK_EQ(f.control.Snapshot().transport,PatternTransportState::Stopped);
        uint8_t block[512];for(unsigned at=0;at<original.size();at+=512){const auto n=std::min<size_t>(512,original.size()-at);
            CHECK_EQ(owner->backing()->read(at,block,n),n);CHECK(!std::memcmp(block,original.data()+at,n));}
    }
    const auto writes=DeviceSd::write_calls;CHECK_EQ(f.Save(1).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::write_calls,writes);
    DeviceSd::files["/Tunes/failed.btt"].bytes=Tune(true);
    CHECK(f.load->Begin("Tunes/failed.btt",303,true));for(unsigned i=0;i<300 && f.load->Busy();++i)f.Turn();
    CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK_EQ(std::string(f.load->active_path()),"Tunes/test.btt");
    const auto bad=DeviceSd::files["/Tunes/failed.btt"].bytes;CHECK_EQ(f.Save(9).status,SaveStatus::Saved);
    CHECK(DeviceSd::files["/Tunes/failed.btt"].bytes==bad);CheckSaved(original,DeviceSd::files["/Tunes/test.btt"].bytes);
    CHECK(f.load->Begin("Tunes/failed.btt",303,true));CHECK(f.load->Cancel());for(unsigned i=0;i<50 && f.load->Busy();++i)f.Turn();
    CHECK_EQ(f.Save(10).status,SaveStatus::Saved);CHECK_EQ(std::string(f.load->active_path()),"Tunes/test.btt");
    // Switching the scratch union back to Pattern and then comparison is repeatable.
    DeviceSd::files["/Tunes/new.btt"].bytes=Tune(false,false,16000);
    CHECK(f.load->Begin("Tunes/new.btt",303,true));f.Ready();f.Commit();
    CHECK_EQ(std::string(f.load->active_path()),"Tunes/new.btt");CHECK_EQ(f.Save(11).status,SaveStatus::Saved);
    CHECK_EQ(f.control.Snapshot().tempo,16000u);
    CHECK(DeviceSd::files["/BroTracker/current.btsession"].bytes==legacy);
    CHECK(DeviceSd::files["/BroTracker/current.btsession.previous"].bytes==legacy);
    CHECK(!SD.sdfs.exists("/BroTracker/current.btsession.candidate"));CHECK(!SD.sdfs.exists("/BroTracker/tune.btdraft"));
}
TEST_CASE(BttStoppedSave_guards_reject_before_io_and_cache_rejections) {
    Fixture f;CHECK_EQ(f.Save(1).status,SaveStatus::Rejected);
    CHECK_EQ(std::string(f.load->SavedStatus(1).reason),"no-retained-tune");
    CHECK(f.Begin());const auto opens=DeviceSd::open_calls;
    CHECK_EQ(f.Save(2).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,opens);
    f.Ready();f.Commit();CHECK_EQ(f.Save(1).status,SaveStatus::Rejected);
    uint32_t id=3;
    for(auto transport:{PatternRequest::Start,PatternRequest::Pause,PatternRequest::Stop}) {
        CHECK_EQ(f.control.Submit(transport),PatternRequestStatus::Accepted);
        const auto before=DeviceSd::open_calls;CHECK_EQ(f.Save(id++).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,before);
        std::int16_t out[1];f.control.AudioBlock(out,1,true);f.producer.Publish(f.control.OutputPlayer().MidiPlayer());
        CHECK_EQ(f.Save(id++).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,before); // ACK still pending.
        PatternAppliedRequest ack;CHECK(f.control.TakeApplied(ack));
        if(transport!=PatternRequest::Stop){CHECK_EQ(f.Save(id++).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,before);}
    }
    const auto before=DeviceSd::open_calls;const auto rejected=id++;
    CHECK_EQ(f.Save(rejected,false).status,SaveStatus::Rejected);CHECK_EQ(f.Save(rejected).status,SaveStatus::Rejected);
    CHECK_EQ(DeviceSd::open_calls,before); // Rejected ID cannot become an implicit deferred Save.
    CHECK_EQ(f.Save(id).status,SaveStatus::Saved);CHECK_EQ(f.Save(0).status,SaveStatus::Rejected);
}
TEST_CASE(BttStoppedSave_real_publication_audition_and_midi_readiness_reject_before_io) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();uint32_t id=1;
    CHECK(StageStoredPattern(f.publication,f.readback,14500,0));
    auto before=DeviceSd::open_calls;CHECK_EQ(f.Save(id++).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,before);
    f.publication.Finish();
    SdWavAudition audition(f.producer);CHECK(audition.Request(1,"Samples/a.wav"));CHECK(audition.Busy());
    before=DeviceSd::open_calls;
    CHECK_EQ(f.Save(id++,!audition.Busy() && !audition.Snapshot().sample).status,SaveStatus::Rejected);
    CHECK_EQ(DeviceSd::open_calls,before);audition.Cancel();
    MidiOutput midi;CHECK(!midi.StorageReady(false));
    CHECK_EQ(f.Save(id++,midi.StorageReady(false)).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,before);
    midi.Reset();CHECK(!midi.StorageReady(true));
    CHECK_EQ(f.Save(id++,midi.StorageReady(true)).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,before);
    CHECK_EQ(f.control.SubmitMute(1,1),PatternRequestStatus::Accepted);
    CHECK_EQ(f.Save(id++).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,before);
    std::int16_t out[1];f.control.AudioBlock(out,1,true);CHECK_EQ(f.control.Snapshot().applied_mute_id,1u);
    CHECK_EQ(f.Save(id++).status,SaveStatus::Saved);
    CHECK_EQ(f.Save(UINT32_MAX).status,SaveStatus::Saved);
    before=DeviceSd::open_calls;CHECK_EQ(f.Save(1).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,before);
    CHECK_EQ(f.Save(UINT32_MAX).status,SaveStatus::Saved);CHECK_EQ(DeviceSd::open_calls,before);
}
TEST_CASE(BttStoppedSave_fault_recovery_keeps_failure_commit_and_active_ownership) {
    constexpr auto candidate="/Tunes/test.btt.candidate",previous="/Tunes/test.btt.previous";
    for(unsigned fault=0;fault<7;++fault) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();const auto old=DeviceSd::files["/Tunes/test.btt"].bytes;
        const auto* identity=f.load->active()->backing()->identity();const auto paths=ResourcePaths().UniqueCount();
        if(fault==0)DeviceSd::fail_write_path=candidate;
        if(fault==1)DeviceSd::fail_close_path=candidate;
        if(fault==2 || fault==3 || fault==5)DeviceSd::fail_rename=2;
        if(fault==3)DeviceSd::fail_rename_second=3;
        if(fault==4)DeviceSd::fail_remove_path=previous;
        if(fault==5)DeviceSd::fail_remove_path=candidate;
        if(fault==6)DeviceSd::files[candidate].bytes={9,8,7};
        const auto result=f.Save(1);CHECK_EQ(result.committed,fault==4);
        if(fault==0 || fault==2)CHECK_EQ(result.status,SaveStatus::Failed);
        else CHECK_EQ(result.status,fault==4?SaveStatus::BackupRetained:SaveStatus::RecoveryRequired);
        if(fault==3){CHECK(!SD.sdfs.exists("/Tunes/test.btt"));CHECK(DeviceSd::files[previous].bytes==old);CheckSaved(old,DeviceSd::files[candidate].bytes);}
        else if(fault==4){CheckSaved(old,DeviceSd::files["/Tunes/test.btt"].bytes);CHECK(DeviceSd::files[previous].bytes==old);}
        else CHECK(DeviceSd::files["/Tunes/test.btt"].bytes==old);
        if(fault==5)CHECK_EQ(result.cause,SaveOutcome::PromotionFailed);
        CHECK_EQ(f.load->active()->backing()->identity(),identity);CHECK_EQ(ResourcePaths().UniqueCount(),paths);
        CHECK_EQ(f.control.Snapshot().tempo,14500u);CHECK_EQ(f.definitions.Count(),2u);
        const auto opens=DeviceSd::open_calls;CHECK_EQ(f.Save(1).status,result.status);CHECK_EQ(DeviceSd::open_calls,opens);
        const bool pending=fault==1 || fault==3 || fault==4 || fault==5;
        CHECK_EQ(f.load->SaveRecoveryPending(),pending);
        if(pending) {
            CHECK(!f.Begin());CHECK_EQ(f.Save(2).status,SaveStatus::Rejected);
            CHECK_EQ(f.load->SavedStatus(1).status,result.status);CHECK_EQ(f.load->SavedStatus(1).committed,result.committed);
            CHECK_EQ(f.load->Recover(1,1,false).status,RecoveryStatus::Rejected);
            CHECK_EQ(f.load->Recover(1,1,true).status,RecoveryStatus::Rejected); // Replay, no automatic cleanup retry.
        }
        DeviceSd::fail_write_path.clear();DeviceSd::fail_close_path.clear();DeviceSd::fail_remove_path.clear();
        DeviceSd::fail_rename=DeviceSd::fail_rename_second=0;
        if(fault==6) {
            CHECK_EQ(f.load->Recover(2,1,true).status,RecoveryStatus::Rejected);
            CHECK(DeviceSd::files[candidate].bytes==std::vector<uint8_t>({9,8,7}));DeviceSd::files.erase(candidate);
        } else {
            CHECK_EQ(f.load->Recover(2,1,true).status,RecoveryStatus::Cleaned);CHECK(!f.load->SaveRecoveryPending());
            const auto calls=DeviceSd::rename_calls;CHECK_EQ(f.load->Recover(2,1,true).status,RecoveryStatus::Cleaned);CHECK_EQ(DeviceSd::rename_calls,calls);
            CHECK_EQ(f.load->Recover(2,999,true).status,RecoveryStatus::Rejected);
        }
        CHECK_EQ(f.load->SavedStatus(1).outcome,result.outcome);CHECK_EQ(f.load->SavedStatus(1).cause,result.cause);
        CHECK_EQ(f.Save(3).status,SaveStatus::Saved);CheckSaved(old,DeviceSd::files["/Tunes/test.btt"].bytes);
    }
}
TEST_CASE(BttStoppedSave_source_read_failure_releases_only_disposable_index) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();const auto* owner=f.load->active();
    const auto refs=owner->backing().use_count();const auto* identity=owner->backing()->identity();
    for(const auto& file:DeviceSd::files)if(file.first.find(".btt-load/")!=std::string::npos && file.second.opens)
        DeviceSd::fail_read_path=file.first;
    const auto created=DeviceSd::created,opens=DeviceSd::open_calls;
    const auto failed=f.Save(1);CHECK_EQ(failed.status,SaveStatus::Failed);CHECK_EQ(failed.detail,btt::Result::Io);
    CHECK_EQ(std::string(failed.reason),"source-validation");CHECK_EQ(DeviceSd::created,created);CHECK_EQ(DeviceSd::open_calls,opens);
    CHECK_EQ(owner->backing().use_count(),refs);CHECK_EQ(owner->backing()->identity(),identity);
    CHECK_EQ(f.control.Snapshot().tempo,14500u);CHECK(!f.load->SaveRecoveryPending());
    DeviceSd::fail_read_path.clear();CHECK_EQ(f.Save(1).status,SaveStatus::Failed);CHECK_EQ(DeviceSd::open_calls,opens);
    CHECK_EQ(f.Save(2).status,SaveStatus::Saved);
}
TEST_CASE(BttStoppedSave_retirement_cleanup_blocks_save_without_changing_confirmed_destination) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();
    for(const auto& file:DeviceSd::files)if(file.first.find(".btt-load/")!=std::string::npos && file.second.opens)
        DeviceSd::fail_close_path=file.first;
    DeviceSd::files["/Tunes/new.btt"].bytes=Tune(false,false,16000);
    CHECK(f.load->Begin("Tunes/new.btt",303,true));f.Ready();f.Commit();
    CHECK_EQ(f.load->phase(),LoadPhase::Cleanup);CHECK_EQ(std::string(f.load->active_path()),"Tunes/new.btt");
    const auto opens=DeviceSd::open_calls;CHECK_EQ(f.Save(1).status,SaveStatus::Rejected);CHECK_EQ(DeviceSd::open_calls,opens);
    CHECK_EQ(f.control.Snapshot().tempo,16000u);
    DeviceSd::fail_close_path.clear();for(unsigned i=0;i<100 && f.load->Busy();++i)f.Turn();
    CHECK_EQ(f.load->phase(),LoadPhase::Complete);CHECK_EQ(f.Save(2).status,SaveStatus::Saved);
}
TEST_CASE(BttStoppedSave_rejects_even_valid_substitution_of_accepted_snapshot) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();std::string path;
    for(const auto& file:DeviceSd::files)if(file.first.find(".btt-load/")!=std::string::npos && file.second.opens)path=file.first;
    CHECK(!path.empty());const auto original=DeviceSd::files[path].bytes;
    const auto* identity=f.load->active()->backing()->identity();
    const auto replacement=Tune(false,false,14600);CHECK_EQ(replacement.size(),original.size());
    DeviceSd::files[path].bytes=replacement; // Deliberate registry-contract violation, with valid recomputed CRCs.
    const auto created=DeviceSd::created;const auto result=f.Save(1);
    CHECK_EQ(result.status,SaveStatus::Failed);CHECK_EQ(result.detail,btt::Result::Backing);
    CHECK_EQ(DeviceSd::created,created);CHECK_EQ(f.control.Snapshot().tempo,14500u);
    CHECK_EQ(f.load->active()->backing()->identity(),identity);
    DeviceSd::files[path].bytes=original;CHECK_EQ(f.Save(2).status,SaveStatus::Saved);
    std::cout<<"production-save allocation audit: calls="<<save_calls<<" adapter="<<save_allocations
        <<" fake-STL="<<fake_save_allocations<<"\n";
}


#include "ui/bringup_serial.h"
#include "bringup/pattern_target_usb.h"
#include "bringup/btt_serial_policy.h"
#include "temporary_directory.h"
#include "bringup/pattern_preview.h"
#include "bringup/pattern_tempo.h"
namespace {
constexpr char export_boot[]="1234567890abcdef1234567890abcdef";
BttExportRequest TestExportRequest(BttExportVerb v,uint32_t id,uint32_t g,uint32_t o) {
    BttExportRequest r{v,id,g,o};std::strcpy(r.nonce,export_boot);return r;
}
struct ExportPeer final:SerialTransport {
    Fixture& fixture;std::string rx,partial;bool healthy=true,hold=false,advertise=true,boot_available=true;
    unsigned write_limit=7,read_limit=5,now=0,export_lines=0,backpressure=0;
    std::string fault;bool disconnect_end=false,disconnect_last=false;std::vector<std::string> commands;
    bool editing=false,delay_ack=false,reject_edit=false,lose_preview_ack=false;
    PatternPublication preview;
    PatternPreviewReadback metadata;
    UsbPatternTargetState* contextual=nullptr;
    RealtimePattern target_storage;
    std::string commit_notice;
    void TargetReply(const char* phase,const UsbPatternTarget& target,uint32_t replacement=0) {
        rx+="BTTARGET1 "+std::string(phase)+" 1 "+std::to_string(target.request)+" "+
            std::to_string(target.context)+" "+std::to_string(target.pattern);
        if(replacement) rx+=" "+std::to_string(replacement);
        rx+='\n';
    }
    void WrapPreview(std::size_t offset,unsigned context) {
        for(auto end=rx.find('\n',offset);end!=rx.npos;end=rx.find('\n',offset)) {
            const bool frame=rx.compare(offset+11,6,"BEGIN ")==0 || rx.compare(offset+11,5,"CELL ")==0 ||
                rx.compare(offset+11,4,"END ")==0;
            if(rx.compare(offset,11,"BTPREVIEW1 ")==0 && !frame) {
                const auto prefix="BTPREVIEW2 "+std::to_string(context)+" ";
                rx.replace(offset,11,prefix);end+=prefix.size()-11;
            }
            offset=end+1;
        }
    }
    explicit ExportPeer(Fixture& f):fixture(f){}
    void EnableEditing() {editing=true;metadata.working=fixture.readback;metadata.published_id=fixture.control.Snapshot().published_id;}
    void Advance(unsigned frames=0) {
        int16_t out[128]{};fixture.control.AudioBlock(out,frames,true);fixture.producer.Publish(fixture.control.OutputPlayer().MidiPlayer());
        if(delay_ack)return;
        PatternAppliedRequest ack;
        while(fixture.control.TakeApplied(ack)) {
            const auto id=std::to_string(ack.publication_id);
            if(contextual && (ack.request==PatternRequest::Target || ack.request==PatternRequest::TargetCanceled ||
               ack.request==PatternRequest::TransitionCommitted || ack.request==PatternRequest::PreviewOutgoing)) {
                auto& usb=*contextual;
                const auto outgoing_pattern=usb.active_pattern;
                CHECK(usb.Complete(ack,fixture.publication,target_storage,metadata));
                if(ack.request==PatternRequest::PreviewOutgoing)
                    TargetReply("OUTGOING",{ack.publication_id,ack.context,outgoing_pattern});
                else if(ack.request==PatternRequest::TransitionCommitted) {
                    const auto from=rx.size();
                    TargetReply("COMMITTED",usb.committed.target);
                    rx.pop_back();
                    rx+=" "+std::to_string(usb.committed_context)+" "+std::to_string(ack.transition.entry_row)+" "+
                        std::to_string(ack.transition.absolute_tick)+" "+std::to_string(ack.transition.sample_position)+" "+
                        std::to_string(usb.committed_outgoing_edit)+"\n";
                    commit_notice=rx.substr(from);
                } else TargetReply(usb.latest.WirePhase(),usb.latest.target,usb.latest.replacement_id);
            } else if(ack.request==PatternRequest::Preview) {
                const bool ok=ack.result==PatternPlayerStatus::Success;
                if(ok && (!contextual || !contextual->contextual_only))CHECK(fixture.load->AcceptEdits(*preview.Frozen()));
                CHECK(metadata.Accepted(preview,ack.publication_id,ok));
                if(!lose_preview_ack)rx+=std::string("BTPREVIEW1 ")+(ok?"ACCEPTED":"REJECTED")+" 1 "+id+(ok?"\n":" unsupported-pitch\n");
            } else if(ack.request==PatternRequest::PreviewApplied) {CHECK(metadata.Applied(ack.publication_id));if(!lose_preview_ack)rx+="BTPREVIEW1 APPLIED 1 "+id+"\n";}
            else if(ack.request==PatternRequest::PreviewSuperseded) {metadata.Superseded(ack.publication_id);rx+="BTPREVIEW1 SUPERSEDED 1 "+id+"\n";}
            else if(ack.request==PatternRequest::Tempo)rx+="BTTEMPO1 APPLIED 1 "+id+"\n";
            else if(ack.request==PatternRequest::Replace) {
                CHECK(fixture.publication.Complete(ack.publication_id,ack.result==PatternPlayerStatus::Success,fixture.readback));
                if(ack.result==PatternPlayerStatus::Success){CHECK(fixture.load->AcceptEdits(fixture.readback));metadata.Published(fixture.readback,ack.publication_id);rx+="BTPUBLISH1 APPLIED 1 "+id+"\n";}
                else rx+="BTPUBLISH1 REJECTED 1 "+id+" playing-or-paused\n";
            } else rx+="BTTEST1 "+std::string(ack.request==PatternRequest::Start?"STARTED":ack.request==PatternRequest::Stop?"STOPPED":ack.request==PatternRequest::Pause?"PAUSED":"CONTINUED")+"\n";
        }
        fixture.load->AcceptTempo(fixture.control.Snapshot().tempo);
    }
    void Snapshot(const RealtimePattern& p,unsigned id,bool working,unsigned version=2) {
        const auto status=fixture.control.Snapshot();
        PatternSnapshotSender sender(p,working?status.tempo:status.published_tempo);CHECK(sender.SetWorkingNamespace(working));CHECK(sender.Begin(id,now,version));
        while(sender.HasData()){size_t n;const auto* b=sender.Data(n);rx.append(b,n);sender.Consume(n);}
    }
    bool EditCommand(const std::string& line) {
        if(!editing)return false;
        if(BttSerialPolicy(line,fixture.load->Busy(),true,fixture.load->SaveRecoveryPending(),fixture.control.StorageReady(),fixture.load->ExportActive())==BttSerialDisposition::Reject){rx+="BTBTT1 ERROR retained-tune-or-load-busy\n";return true;}
        uint32_t fields[2]{};unsigned version=0,id=0;
        if(ParseSnapshotRequest(line.data(),line.size(),id,version)){Snapshot(fixture.readback,id,false,version);return true;}
        if(SnapshotFields(line.data(),line.size(),"BTPREVIEW1 GET 1 ",fields,2)) {
            rx+="BTPREVIEW1 READ 1 "+std::to_string(fields[0])+" "+std::to_string(fields[1])+" "+std::to_string(metadata.published_id)+" "+std::to_string(fields[1]?metadata.pending_id:metadata.working_id)+"\n";
            Snapshot(fields[1]?metadata.pending:metadata.working,fields[0],true);return true;
        }
        if(line=="BTTEMPO1 GET 1") {
            const auto s=fixture.control.Snapshot();char reply[128];CHECK(FormatTempoState({s.settled_tempo_id,s.applied_tempo_id,s.next_tempo_id,s.pending_tempo_id,s.tempo,s.published_tempo},reply,sizeof(reply)));rx+=reply;return true;
        }
        if(SnapshotFields(line.data(),line.size(),"BTTEMPO1 SET 1 ",fields,2)) {
            CHECK_EQ(fixture.control.SubmitTempo(fields[1],fields[0]),PatternRequestStatus::Accepted);
            rx+="BTTEMPO1 SUBMITTED 1 "+std::to_string(fields[0])+"\n";Advance();return true;
        }
        if(line=="BTTEST1 START" || line=="BTTEST1 STOP" || line=="BTTEST1 PAUSE" || line=="BTTEST1 CONTINUE") {
            CHECK_EQ(fixture.control.Submit(line=="BTTEST1 START"?PatternRequest::Start:line=="BTTEST1 STOP"?PatternRequest::Stop:
                line=="BTTEST1 PAUSE"?PatternRequest::Pause:PatternRequest::Continue),PatternRequestStatus::Accepted);Advance();return true;
        }
        SparsePreviewMessage sparse;PublicationMessage message;
        const bool delta=ParseSparsePreview(line.data(),line.size(),sparse);
        const bool is_preview=line.find("BTPREVIEW1")==0;
        if(!delta && !ParsePublication(line.data(),line.size(),message,is_preview))return false;
        auto& transfer=is_preview?preview:fixture.publication;
        const auto result=delta?transfer.AcceptSparse(sparse,now,metadata.pending_id?metadata.pending:metadata.working,metadata.pending_id?metadata.pending_id:metadata.working_id,fixture.publication.Busy()):
            transfer.Accept(message,now,(is_preview?fixture.publication:preview).Busy());
        const auto request=delta?sparse.fields[0]:message.fields[0];const auto kind=delta?sparse.kind:message.kind;
        const auto prefix=is_preview?"BTPREVIEW1":"BTPUBLISH1";
        if(result==PublicationStatus::Ready) {
            CHECK(transfer.Freeze());
            if(reject_edit || ((!contextual || !contextual->contextual_only) && !fixture.load->CanEdit(*transfer.Frozen()))){transfer.Finish();rx+=std::string(prefix)+" SUBMITTED 1 "+std::to_string(request)+"\n"+prefix+" REJECTED 1 "+std::to_string(request)+" unsupported-pitch\n";return true;}
            rx+=std::string(prefix)+" SUBMITTED 1 "+std::to_string(request)+"\n";
            if(contextual && is_preview) {
                const auto source=fixture.control.CapturePreparation();
                const auto plan=VariableRatePatternPlayer::Prepare(source.playback,
                    VariableRatePatternPlayer::PreparationKind::Working,*transfer.Frozen(),fixture.load->bindings(),
                    &metadata.working,metadata.pending_id?&metadata.pending:nullptr,
                    contextual->accepted.request?&target_storage:nullptr);
                CHECK_EQ(fixture.control.SubmitPrepared(plan,transfer.Identity()),PatternRequestStatus::Accepted);
                Advance();
            } else {
                CHECK_EQ(is_preview?fixture.control.SubmitPreview(*transfer.Frozen(),transfer.Identity()):
                    fixture.control.SubmitPattern(*transfer.Frozen(),transfer.Identity(),transfer.Tempo()),PatternRequestStatus::Accepted);
                Advance();
            }
        } else if(result==PublicationStatus::Receiving && is_preview && kind==PublicationKind::Begin)rx+="BTPREVIEW1 RECEIVING 1 "+std::to_string(request)+"\n";
        else if(result!=PublicationStatus::Receiving)rx+=std::string(prefix)+" ERROR 1 "+std::to_string(request)+" "+std::to_string(unsigned(result))+"\n";
        return true;
    }
    bool Open(FILE*,const char*)override{return healthy;}
    void Close()override{fixture.load->ExportDisconnect();rx.clear();partial.clear();}
    bool Healthy()override{return healthy;}
    const char* Error()const override{return "export test disconnect";}
    int Read(char* out,unsigned capacity)override {
        if(hold)return 0;
        const auto n=std::min<unsigned>({capacity,read_limit,unsigned(rx.size())});
        std::memcpy(out,rx.data(),n);rx.erase(0,n);return n;
    }
    int Write(const char* in,unsigned count)override {
        if(++backpressure%4==0)return 0;
        const auto n=std::min(count,write_limit);partial.append(in,n);
        if(partial.find('\n')!=partial.npos){const auto line=partial.substr(0,partial.find('\n'));partial.erase(0,line.size()+1);Dispatch(line);}
        return n;
    }
    void Dispatch(const std::string& line) {
        commands.push_back(line);char reply[kBttExportLine];BttExportRequest request;
        if(EditCommand(line))return;
        if(ParseBttExportRequest(line,request)) {
            ++export_lines;
            if(request.verb==BttExportVerb::Next && fault=="substitute")
                for(auto& pair:DeviceSd::files)if(pair.first.find(".btt-load/")!=std::string::npos)pair.second.bytes=Tune(false,false,14501);
            if(request.verb==BttExportVerb::Next && fault=="source-read")
                for(const auto& pair:DeviceSd::files)if(pair.first.find(".btt-load/")!=std::string::npos)DeviceSd::fail_read_path=pair.first;
            const auto* result=fixture.load->ExportCommand(request,boot_available?export_boot:"",fixture.control.StorageReady(),now,reply);
            DeviceSd::fail_read_path.clear();
            std::string response=result;
            if((disconnect_end && request.verb==BttExportVerb::End) ||
               (disconnect_last && request.verb==BttExportVerb::Next && request.offset+64>=fixture.load->active()->backing()->size())){healthy=false;return;}
            if(request.verb==BttExportVerb::Begin && fault=="boot")response.replace(response.find(export_boot),32,"abcdef1234567890abcdef1234567890");
            if((request.verb==BttExportVerb::Next && (fault=="offset" || fault=="generation")) ||
               (request.verb==BttExportVerb::Begin && fault=="capacity")) {
                std::array<std::string_view,10> words{};const auto count=BttExportWords(std::string_view(response).substr(0,response.size()-1),words);
                const unsigned field=fault=="generation"?4:5;std::string changed;
                for(unsigned i=0;i<count;++i){if(i)changed+=' ';changed+=i==field?(fault=="capacity"?"1048577":"999"):std::string(words[i]);}
                response=changed+'\n';
            }
            if(request.verb==BttExportVerb::Next && !fault.empty()) {
                if(fault=="challenge")response[response.size()-2]=response[response.size()-2]=='0'?'1':'0';
                if(fault=="hex")response[response.find_last_of(' ')-1]='z';
                if(fault=="crc")response[response.find_last_of(' ')-1]=response[response.find_last_of(' ')-1]=='0'?'1':'0';
                if(fault=="duplicate")response+=response;
                if(fault=="identity")response.replace(response.find(" 1 ")+3,1,"9");
                if(fault=="truncated")response="BTBTT1 EXPORTDATA 1 1\n";
            }
            rx+=response;return;
        }
        if(line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS") {
            rx+="BTAUDIO1 CAP 1\nBTTEST1 STATE IDLE\nBTPATTERN1 SNAPCAP 2\nBTPATTERN1 POS 2 0 0 0 0 0 "+std::to_string(fixture.load->projection().active_rows)+" "+std::to_string(fixture.load->projection().active_channels)+"\n";
            rx+=std::string("BTDEVICE1 CAP 1\nBTDEVICE1 FACTS 1 17681760 ")+(boot_available?export_boot:"unavailable")+" initialized bridge\n";
            if(advertise)rx+="BTBTT1 EXPORTCAP 1 64\n";
            if(editing) {
                rx+="BTPUBLISH1 CAP 1\nBTPUBLISH1 TEMPOCAP 2\nBTPUBLISH1 NEXT 1 "+std::to_string(fixture.publication.NextIdentity())+"\nBTPREVIEW1 CAP 1\nBTPREVIEW1 DELTACAP 1\nBTPREVIEW1 NEXT 1 "+std::to_string(preview.NextIdentity())+"\nBTPREVIEW1 STATE 1 "+std::to_string(metadata.published_id)+" "+std::to_string(metadata.working_id)+" "+std::to_string(metadata.pending_id)+"\nBTTEMPO1 CAP 1\n";
                EditCommand("BTTEMPO1 GET 1");
            }
        }else if(line=="BTAUDIO1 SET 1 default")rx+="BTAUDIO1 SELECTED 1 bridge\n";
        else if(line=="BTTEST1 STOP")rx+="BTTEST1 STOPPED\n";
        else {uint32_t id=0;unsigned version=0;if(ParseSnapshotRequest(line.data(),line.size(),id,version)) {
            PatternSnapshotSender sender(fixture.load->projection(),fixture.load->tempo());CHECK(sender.Begin(id,now,version));
            while(sender.HasData()){size_t n;const auto* p=sender.Data(n);rx.append(p,n);sender.Consume(n);}
        }}
    }
};
struct ClientFixture {
    TemporaryTestDirectory directory;Fixture device;ExportPeer* wire;
    std::unique_ptr<BringUpSerial> client;LocalPatternEditor editor;unsigned now=1;
    ClientFixture(bool boot=true,bool capability=true,std::shared_ptr<BttCandidateIo> io={},FILE* log=nullptr,bool editing=false) {
        CHECK(device.Begin());device.Ready();device.Commit();
        auto peer=std::make_unique<ExportPeer>(device);wire=peer.get();wire->boot_available=boot;wire->advertise=capability;client=std::make_unique<BringUpSerial>(log,std::move(peer),std::move(io));
        if(editing)wire->EnableEditing();
        Pump(400);CHECK(!client->UserActionsBlocked());CHECK(client->BttExportSupported()==capability);
    }
    void Pump(unsigned turns) {for(unsigned i=0;i<turns;++i){wire->now=now;client->Tick(now);client->SyncEditor(editor,now);now+=2;std::this_thread::yield();}}
    void Export() {
        CHECK(client->RequestBttExport(now,directory.Path()));
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(client->BttExportActive() && std::chrono::steady_clock::now()<deadline) {
            const auto frozen=now;Pump(1);now=frozen; // Real worker completion must not race simulated timeout.
        }
        CHECK(!client->BttExportActive());
    }
};
std::vector<uint8_t> CandidateBytes(const btt::ReaderOwner& owner) {
    CHECK(owner);if(!owner)return {};std::vector<uint8_t> data(owner->size());
    for(unsigned at=0;at<data.size();at+=512){const unsigned n=std::min<unsigned>(512,data.size()-at);CHECK_EQ(owner->read(at,data.data()+at,n),n);}return data;
}
}
TEST_CASE(BttExport_actual_client_complete_exact_independent_candidate_and_repeated) {
    ClientFixture f;const auto expected=DeviceSd::files["/Tunes/test.btt"].bytes;
    const auto created=DeviceSd::created;f.Export();CHECK(f.client->BttCandidate());
    CHECK(CandidateBytes(f.client->BttCandidate())==expected);CHECK_EQ(DeviceSd::created,created);
    btt::Document doc;btt::Workspace work;CHECK_EQ(btt::Validate(f.client->BttCandidate(),doc,work),btt::Result::Ok);
    // Changing the original pathname cannot substitute for the immutable source.
    DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,14600);
    // A failed new LOAD changes attempt metadata, not the accepted export identity.
    CHECK(f.device.load->Begin("Tunes/absent.btt",999,true));for(unsigned i=0;i<50 && f.device.load->Busy();++i)f.device.Turn();
    f.Export();CHECK(CandidateBytes(f.client->BttCandidate())==expected);
    const auto independent=f.client->BttCandidate();f.wire->healthy=false;f.Pump(1);
    CHECK(CandidateBytes(independent)==expected);CHECK(!f.device.load->ExportActive());
}
TEST_CASE(BttWorkingTune_explicit_actual_client_adoption_outlives_disconnect_and_client) {
    BroTracker::BttWorkingTune model;std::vector<uint8_t> expected;
    {
        ClientFixture f;f.Export();
        CHECK_EQ(model.AdoptCandidate(f.client->BttCandidate()),btt::Result::Ok);
        CHECK_EQ(model.SnapshotRevision(),0u);
        BroTracker::BttWorkingSnapshot baseline;
        CHECK_EQ(model.Snapshot(baseline),btt::Result::Ok);
        // This legacy fixture omits Sample defaults that Rewrite inserts.
        expected=CandidateBytes(baseline.Document().backing);
        f.wire->healthy=false;f.Pump(1);f.client.reset();
    }
    CHECK(model.Ready());CHECK_EQ(model.SnapshotRevision(),model.Revision());
    BroTracker::BttWorkingSnapshot snapshot;
    CHECK_EQ(model.Snapshot(snapshot),btt::Result::Ok);
    CHECK_EQ(CandidateBytes(snapshot.Document().backing),expected);
    CHECK_EQ(model.EditBpm(14600),btt::Result::Ok);
    CHECK_EQ(model.SnapshotRevision(),snapshot.Revision());
    CHECK_EQ(model.Snapshot(snapshot),btt::Result::Ok);CHECK_EQ(snapshot.Document().bpm,14600u);
}
TEST_CASE(BttExport_actual_client_rejects_malformed_corrupt_duplicate_stale_boot_and_preserves_prior) {
    for(const auto* fault:{"hex","crc","duplicate","identity","truncated","boot","substitute","source-read","offset","generation","capacity","challenge"}) {
        ClientFixture f;f.Export();const auto old=f.client->BttCandidate();f.wire->fault=fault;
        f.Export();CHECK(f.client->BttCandidate().get()==old.get());CHECK(!f.device.load->ExportActive());
        CHECK(CandidateBytes(old)==DeviceSd::files["/Tunes/test.btt"].bytes);
    }
}
TEST_CASE(BttExport_guards_pin_cancel_timeout_read_failure_and_source_substitution) {
    Fixture f;char reply[kBttExportLine];auto command=[&](BttExportRequest r,bool ready=true,unsigned now=1){std::strcpy(r.nonce,export_boot);return std::string(f.load->ExportCommand(r,export_boot,ready,now,reply));};
    CHECK(command({BttExportVerb::Begin,1,0,0}).find("no-source")!=std::string::npos);
    CHECK(f.Begin());f.Ready();f.Commit();const auto pins=f.load->active()->backing().use_count();
    CHECK(command({BttExportVerb::Begin,2,0,0},false).find("not-settled")!=std::string::npos);
    CHECK(command({BttExportVerb::Begin,3,0,0}).find("EXPORTBEGIN 1 3 1 ")!=std::string::npos);
    CHECK_EQ(f.load->active()->backing().use_count(),pins+1);
    CHECK(!f.load->Begin("Tunes/test.btt",303,true));CHECK_EQ(f.load->Save(1,true).status,SaveStatus::Rejected);
    CHECK(BttSerialPolicy("BTTEST1 STOP",false,true,false,true,true)==BttSerialDisposition::Dispatch);
    for(const auto* line:{"BTTEST1 START","BTTEST1 HELLO","BTBTT1 SAVE 1 2","BTBTT1 LOAD 303 Tunes/test.btt","BTPATTERN1 GET 2 17"})
        CHECK(BttSerialPolicy(line,false,true,false,true,true)==BttSerialDisposition::Reject);
    CHECK(command({BttExportVerb::Cancel,3,0,0}).find("EXPORTCANCELLED")!=std::string::npos);CHECK_EQ(f.load->active()->backing().use_count(),pins);
    CHECK(command({BttExportVerb::Begin,4,0,0}).find("EXPORTBEGIN")!=std::string::npos);
    CHECK(f.load->ExportPoll(kBttExportTimeout+2,true,reply));CHECK(std::string(reply).find("timeout")!=std::string::npos);
    CHECK_EQ(f.load->active()->backing().use_count(),pins);
    CHECK(command({BttExportVerb::Begin,5,0,0}).find("EXPORTBEGIN")!=std::string::npos);
    for(auto& pair:DeviceSd::files)if(pair.first.find(".btt-load/")!=std::string::npos)DeviceSd::fail_read_path=pair.first;
    CHECK(command({BttExportVerb::Next,5,1,0}).find(" read")!=std::string::npos);DeviceSd::fail_read_path.clear();
    CHECK(!f.load->ExportActive());CHECK_EQ(f.load->active()->backing().use_count(),pins);
    CHECK(command({BttExportVerb::Begin,6,0,0}).find("EXPORTBEGIN")!=std::string::npos);
    CHECK(command({BttExportVerb::Next,6,1,64}).find("offset")!=std::string::npos);CHECK(!f.load->ExportActive());
}
TEST_CASE(BttExport_actual_client_cancel_disconnect_and_host_storage_failure_keep_previous) {
    for(unsigned boundary:{0u,1u,2u,4u,8u,16u}) {
        ClientFixture f;f.Export();const auto old=f.client->BttCandidate();
        CHECK(f.client->RequestBttExport(f.now,f.directory.Path()));f.Pump(boundary);f.client->CancelBttExport();
        for(unsigned i=0;i<5000 && f.client->BttExportActive();++i)f.Pump(1);
        CHECK(!f.client->BttExportActive());CHECK(f.client->BttCandidate().get()==old.get());
        CHECK(!f.device.load->ExportActive());
        CHECK(f.client->RequestBttExport(f.now,f.directory.Path()));f.Pump(boundary);f.wire->healthy=false;f.Pump(1);
        CHECK(!f.client->BttExportActive());CHECK(f.client->BttCandidate().get()==old.get());CHECK(!f.device.load->ExportActive());
    }
    ClientFixture f;f.Export();const auto old=f.client->BttCandidate();
    const auto path=f.directory.Path()/"not-a-directory";FILE* file=std::fopen(path.string().c_str(),"wb");CHECK(file);CHECK_EQ(std::fclose(file),0);
    CHECK(!f.client->RequestBttExport(f.now,path));CHECK(f.client->BttCandidate().get()==old.get());
}
TEST_CASE(BttExport_actual_client_timeout_preserves_previous_without_restart) {
    ClientFixture f;f.Export();const auto old=f.client->BttCandidate();
    CHECK(f.client->RequestBttExport(f.now,f.directory.Path()));f.wire->hold=true;f.Pump(100);
    f.now+=kBttExportTimeout;f.Pump(1);f.wire->hold=false;f.Pump(500);
    CHECK(f.client->BttCandidate().get()==old.get());CHECK(!f.client->BttExportActive());CHECK(!f.device.load->ExportActive());
}

TEST_CASE(BttExport_completion_boundaries_and_unsupported_firmware_do_not_replace_prior) {
    for(bool final_ack:{false,true}) {
        ClientFixture f;f.Export();const auto old=f.client->BttCandidate();
        f.wire->disconnect_end=final_ack;f.wire->disconnect_last=!final_ack;
        CHECK(f.client->RequestBttExport(f.now,f.directory.Path()));
        for(unsigned i=0;i<5000 && f.client->BttExportActive();++i)f.Pump(1);
        CHECK(!f.client->BttExportActive());CHECK(f.client->BttCandidate().get()==old.get());CHECK(!f.device.load->ExportActive());
    }
    ClientFixture f(true,false);CHECK(!f.client->RequestBttExport(f.now,f.directory.Path()));
    // An unchanged legacy host connection never schedules export spontaneously.
    CHECK(std::none_of(f.wire->commands.begin(),f.wire->commands.end(),[](const auto& line){return line.find("BTBTT1 EXPORT")==0;}));
}
TEST_CASE(BttExport_capacity_stale_identity_and_unsettled_poll_are_bounded) {
    struct Huge final:btt::Reader {
        uint32_t size()const override{return kBttExportMax+1;}const void* identity()const override{return this;}
        unsigned read(uint32_t,void*,unsigned)const override{CHECK(false);return 0;}
    };
    btt::Export sender;char line[kBttExportLine];auto source=std::make_shared<Huge>();
    CHECK(std::string(sender.Command(TestExportRequest(BttExportVerb::Begin,1,0,0),source,1,1,export_boot,true,1,line)).find("no-source")!=std::string::npos);
    CHECK(!sender.Active());
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();
    CHECK(std::string(f.load->ExportCommand(TestExportRequest(BttExportVerb::Begin,1,0,0),export_boot,true,1,line)).find("EXPORTBEGIN")!=std::string::npos);
    CHECK(f.load->ExportPoll(2,false,line));CHECK(!f.load->ExportActive());
    CHECK(std::string(f.load->ExportCommand(TestExportRequest(BttExportVerb::Begin,1,0,0),export_boot,true,3,line)).find("stale-request")!=std::string::npos);
}

TEST_CASE(BttExport_unknown_boot_uses_fresh_transfer_challenge_without_claiming_boot_identity) {
    ClientFixture f(false);f.Export();CHECK(f.client->BttCandidate());
    CHECK(CandidateBytes(f.client->BttCandidate())==DeviceSd::files["/Tunes/test.btt"].bytes);
    const auto old=f.client->BttCandidate();
    // A complete stale transfer frame with the same R/G must still fail a new
    // challenge. Explicit new connection starts R at one on the device too.
    f.device.load->ExportDisconnect();
    char reply[kBttExportLine];auto r=TestExportRequest(BttExportVerb::Begin,1,0,0);
    CHECK(std::string(f.device.load->ExportCommand(r,"",true,f.now,reply)).find("unavailable")!=std::string::npos);
    r.verb=BttExportVerb::Next;r.nonce[0]='f';
    CHECK(std::string(f.device.load->ExportCommand(r,"",true,f.now,reply)).find("identity")!=std::string::npos);
    CHECK(f.device.load->ExportActive());f.device.load->ExportDisconnect();
    CHECK(f.client->BttCandidate().get()==old.get());
}

TEST_CASE(BttExport_fresh_poll_samples_and_natural_millis_rollover_keep_timeout_correct) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();char reply[kBttExportLine];
    const uint32_t before_wrap=UINT32_MAX-7;
    auto begin=TestExportRequest(BttExportVerb::Begin,1,0,0);
    CHECK(std::string(f.load->ExportCommand(begin,export_boot,true,before_wrap,reply)).find("EXPORTBEGIN")!=std::string::npos);
    // The real dispatcher now polls with millis() after Command, not its older
    // serial-loop sample. Several credits can cross millisecond boundaries.
    for(unsigned i=0;i<3;++i){auto next=TestExportRequest(BttExportVerb::Next,1,1,i*64);
        const uint32_t command_now=before_wrap+1+i*5;
        CHECK(std::string(f.load->ExportCommand(next,export_boot,true,command_now,reply)).find("EXPORTDATA")!=std::string::npos);
        CHECK(!f.load->ExportPoll(command_now+1,true,reply));CHECK(f.load->ExportActive());}
    CHECK(f.load->ExportPoll(before_wrap+11+kBttExportTimeout,true,reply));CHECK(!f.load->ExportActive());
}


#include "btt_candidate_io_faults.h"
#include <fstream>
#include <thread>
namespace {
using Fault=CandidateIoFaults::Fault;
template<class Predicate> void PumpUntil(ClientFixture& f,Predicate predicate) {
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(!predicate() && std::chrono::steady_clock::now()<deadline) {
        // Worker scheduling, not an artificial protocol timeout, determines this
        // wait. Freeze simulated time and yield; the worker gate provides order.
        const auto now=f.now;f.Pump(1);f.now=now;std::this_thread::yield();
    }
    CHECK(predicate());if(!predicate())throw std::runtime_error("Host IO regression wait timed out");
}
std::set<std::filesystem::path> CandidateDirectories(const ClientFixture& f) {
    std::set<std::filesystem::path> result;
    for(const auto& entry:std::filesystem::directory_iterator(f.directory.Path()))if(entry.is_directory())result.insert(entry.path());
    return result;
}
std::filesystem::path StartIoAttempt(ClientFixture& f) {
    const auto before=CandidateDirectories(f);CHECK(f.client->RequestBttExport(f.now,f.directory.Path()));
    auto after=CandidateDirectories(f);for(const auto& path:before)after.erase(path);
    CHECK_EQ(after.size(),1u);if(after.size()!=1)throw std::runtime_error("Missing exclusive candidate directory");return *after.begin();
}
unsigned ExportEnds(const ClientFixture& f) {return std::count_if(f.wire->commands.begin(),f.wire->commands.end(),[](const auto& line){return line.find("BTBTT1 EXPORTEND ")==0;});}
void CheckPrior(ClientFixture& f,const btt::ReaderOwner& old,const std::vector<uint8_t>& bytes) {
    CHECK(f.client->BttCandidate().get()==old.get());CHECK(CandidateBytes(old)==bytes);
}
std::string LogContents(FILE* file) {
    CHECK_EQ(std::fflush(file),0);CHECK_EQ(std::fseek(file,0,SEEK_SET),0);
    std::string result;char block[512];while(const auto n=std::fread(block,1,sizeof(block),file))result.append(block,n);return result;
}
}
TEST_CASE(BttHostIoFailures_preserve_prior_candidate_and_report_cleanup) {
    for(auto fault:{Fault::ShortWrite,Fault::FlushFailure,Fault::SyncFailure,Fault::CloseFailure,Fault::ReopenFailure}) {
        auto io=std::make_shared<CandidateIoFaults>();ClientFixture f(true,true,io);f.Export();
        const auto old=f.client->BttCandidate();const auto bytes=CandidateBytes(old);const auto ends=ExportEnds(f);
        const auto sentinel=f.directory.Path()/"current-session-sentinel";
        {std::ofstream file(sentinel);file<<"recoverable-current-session";}
        io->Arm(fault);const auto dir=StartIoAttempt(f);
        PumpUntil(f,[&]{return !f.client->BttExportActive();});
        CHECK_EQ(io->Hits(fault),1u);CheckPrior(f,old,bytes);CHECK_EQ(ExportEnds(f),ends);CHECK_EQ(io->Handles(),1u);
        std::ifstream file(sentinel);std::string text;std::getline(file,text);CHECK(text=="recoverable-current-session");
        const auto& status=f.client->BttExportStatus();
        if(fault==Fault::ShortWrite || fault==Fault::ReopenFailure) {
            CHECK(!std::filesystem::exists(dir));CHECK(status.find("temporary artifact cleaned")!=std::string::npos);
            CHECK(status.find("artifact retained at "+dir.string())==std::string::npos);
        } else {
            CHECK(std::filesystem::exists(dir/"candidate.btt"));CHECK(status.find("artifact retained at "+dir.string())!=std::string::npos);
            CHECK_EQ(io->Removes(),0u);
        }
        const char* reason=fault==Fault::ShortWrite?"write failed":fault==Fault::FlushFailure?"flush uncertain":fault==Fault::SyncFailure?"sync uncertain":fault==Fault::CloseFailure?"close uncertain":"reopen failed";
        CHECK(status.find(reason)!=std::string::npos);
    }
}
TEST_CASE(BttHostCleanupFailures_retain_artifacts_without_destructor_retry) {
    for(auto secondary:{Fault::CloseFailure,Fault::RemoveFileFailure,Fault::RemoveDirectoryFailure}) {
        auto io=std::make_shared<CandidateIoFaults>();ClientFixture f(true,true,io);f.Export();
        const auto old=f.client->BttCandidate();const auto bytes=CandidateBytes(old);
        const auto primary=secondary==Fault::CloseFailure?Fault::ShortWrite:Fault::ReopenFailure;
        io->Arm({primary,secondary});const auto dir=StartIoAttempt(f);
        PumpUntil(f,[&]{return !f.client->BttExportActive();});
        CHECK_EQ(io->Hits(primary),1u);CHECK_EQ(io->Hits(secondary),1u);CheckPrior(f,old,bytes);
        CHECK(std::filesystem::exists(dir));CHECK(std::filesystem::exists(dir/"candidate.btt")==bool(secondary!=Fault::RemoveDirectoryFailure));
        CHECK(f.client->BttExportStatus().find("artifact retained at "+dir.string())!=std::string::npos);
        const auto removals=io->Removes();f.Pump(10);CHECK_EQ(io->Removes(),removals);
        f.client.reset();CHECK_EQ(io->Removes(),removals);CHECK(std::filesystem::exists(dir));CHECK(CandidateBytes(old)==bytes);
    }
}
TEST_CASE(BttHostLateValidation_after_cancel_or_disconnect_never_promotes_and_keeps_diagnostics) {
    for(unsigned action:{0u,1u,2u})for(auto fault:{Fault::None,Fault::FlushFailure,Fault::SyncFailure,Fault::CloseFailure,
        Fault::ReopenFailure,Fault::ReaderCloseFailure,Fault::RemoveFileFailure,Fault::RemoveDirectoryFailure}) {
        std::unique_ptr<FILE,decltype(&std::fclose)> log(std::tmpfile(),std::fclose);CHECK(log);
        auto io=std::make_shared<CandidateIoFaults>();ClientFixture f(true,true,io,log.get());f.Export();
        const auto old=f.client->BttCandidate();const auto bytes=CandidateBytes(old);const auto ends=ExportEnds(f);
        io->Arm(fault,true);CandidateGateRelease release{io};const auto dir=StartIoAttempt(f);
        PumpUntil(f,[&]{return io->Written()==bytes.size();});CHECK(io->AwaitFlush());
        // Worker owns the file and is blocked before reporting Finish's outcome.
        if(action==2){f.wire->healthy=false;f.Pump(1);CHECK(!f.client->BttExportActive());}
        else {f.client->CancelBttExport();if(action==0)f.wire->hold=true;
            else PumpUntil(f,[&]{return !f.client->BttExportActive();});}
        io->Release();
        const bool retained=fault!=Fault::None && fault!=Fault::ReopenFailure;
        PumpUntil(f,[&]{const auto& status=f.client->BttExportStatus();return retained?
            status.find("artifact retained at "+dir.string())!=std::string::npos:
            status.find(fault==Fault::None?"late validation discarded":"Candidate reopen failed")!=std::string::npos;});
        CheckPrior(f,old,bytes);CHECK_EQ(ExportEnds(f),ends);CHECK_EQ(io->Handles(),1u);
        CHECK(std::filesystem::exists(dir)==retained);
        if(retained){CHECK(io->Reported(dir.string()));CHECK(LogContents(log.get()).find(dir.string())!=std::string::npos);}
        else CHECK(f.client->BttExportStatus().find("temporary artifact cleaned")!=std::string::npos);
        if(fault!=Fault::None)CHECK_EQ(io->Hits(fault),1u);
        if(fault==Fault::RemoveDirectoryFailure)CHECK(!std::filesystem::exists(dir/"candidate.btt"));
        if(action==0) {
            CHECK(f.client->BttExportActive());
            PumpUntil(f,[&]{return std::any_of(f.wire->commands.begin(),f.wire->commands.end(),[](const auto& line){return line.find("BTBTT1 EXPORTCANCEL ")==0;});});
            if(fault==Fault::CloseFailure) {
                // A subsequent cancellation error must not overwrite the late
                // worker's retained-artifact notice and absolute path.
                BttExportRequest request;CHECK(ParseBttExportRequest(f.wire->commands.back(),request));
                f.wire->rx="BTBTT1 EXPORTERROR 1 "+std::to_string(request.id)+" cancelled-late "+request.nonce+"\n";
            }
            f.wire->hold=false;PumpUntil(f,[&]{return !f.client->BttExportActive();});
            if(retained)CHECK(f.client->BttExportStatus().find("artifact retained at "+dir.string())!=std::string::npos);
        }
        const auto removals=io->Removes();f.Pump(3);CHECK_EQ(io->Removes(),removals);CheckPrior(f,old,bytes);
    }
}
TEST_CASE(BttHostValidation_destructor_drains_late_uncertainty_without_replacing_prior) {
    auto io=std::make_shared<CandidateIoFaults>();ClientFixture f(true,true,io);f.Export();
    auto old=f.client->BttCandidate();const auto bytes=CandidateBytes(old);
    io->Arm(Fault::CloseFailure,true);CandidateGateRelease release{io};const auto dir=StartIoAttempt(f);
    PumpUntil(f,[&]{return io->Written()==bytes.size();});CHECK(io->AwaitFlush());
    f.wire->healthy=false;f.Pump(1);io->Release();f.client.reset();
    CHECK(io->Reported("artifact retained at "+dir.string()));CHECK(std::filesystem::exists(dir/"candidate.btt"));
    CHECK(CandidateBytes(old)==bytes);CHECK_EQ(io->Handles(),1u);old.reset();CHECK_EQ(io->Handles(),0u);
}

namespace {
std::vector<uint8_t> SessionTune() {
    const auto raw=Tune();std::vector<f::Section> sections;
    const unsigned count=f::Get(raw.data()+12,2);
    for(unsigned i=0;i<count;++i) {
        const auto* e=raw.data()+32+24*i;const auto at=f::Get(e+8,4),n=f::Get(e+12,4);
        const char* type=!std::memcmp(e,"TUNE",4)?"TUNE":!std::memcmp(e,"ORDR",4)?"ORDR":!std::memcmp(e,"INST",4)?"INST":!std::memcmp(e,"PATT",4)?"PATT":"XTRA";
        sections.push_back({type,f::Get(e+4,4),std::vector<uint8_t>(raw.begin()+at,raw.begin()+at+n),f::Get(e+20,4)});
    }
    std::vector<uint8_t> unknown;f::Scalar(unknown,1,2,999);f::Tlv(unknown,888,99,{0,255,42},false);sections.push_back({"INST",77,unknown});
    std::vector<uint8_t> unused;f::Scalar(unused,1,2,1);std::vector<uint8_t> path{0};const char* name="Samples/missing-unused.wav";while(*name)path.push_back(*name++);
    f::Tlv(unused,2,6,path,false);sections.push_back({"INST",88,unused});
    auto bytes=f::Envelope(sections);
#ifdef BTT_RAM_SESSION
    f::Patch(bytes,4,2,2);
    auto crc=f::CrcStep(0xffffffffu,bytes.data(),20);
    crc=f::CrcStep(crc,bytes.data()+24,unsigned(bytes.size())-24);
    f::Patch(bytes,20,crc^0xffffffffu,4);
#endif
    return bytes;
}
WorkingSession SessionMetadata() {
    WorkingSession s;s.view={2,7,1,0};s.mute_mask=165;s.EstablishLineage(export_boot);return s;
}
void RestartSessionDevice(Fixture& f) {
    CHECK_EQ(f.control.OutputPlayer().Configure(12500,44100,f.old,VariableRateSampleBindings{}),PatternPlayerStatus::Success);
    f.producer.Publish(f.control.OutputPlayer().MidiPlayer());f.definitions.Reset(false);f.bindings={};f.load.reset();
    CHECK(f.producer.Reset());DevelopmentWavInspection inspection;f.producer.Prepare(true,pcm,inspection);
    f.load=std::make_unique<StoppedLoad>(f.producer);
}
struct LegacySessionBackend {
    bool Acquire(bool w){return w?SdAccess::AcquireWrite():SdAccess::AcquireRead();}
    void Release(bool w){if(w)SdAccess::ReleaseWrite();else SdAccess::ReleaseRead();}
    bool Exists(const char* p){return SD.sdfs.exists(p);}
    PatternFileResult Read(const char* p,uint8_t* b,size_t cap,size_t& n) {
        FsFile file;if(!file.open(p,O_RDONLY))return PatternFileResult::Io;
        const auto size=file.size();bool ok=size<=cap && file.read(b,size)==int(size);const bool closed=file.close();
        if(!ok || !closed)return PatternFileResult::Invalid;n=size;return PatternFileResult::Ok;
    }
};
PatternFileResult RestoreEither(Fixture& f,WorkingSession& s) {
    LegacySessionBackend backend;WorkingSessionStore<LegacySessionBackend> old;
    return SelectWorkingSession([&](const char* path){auto r=f.load->RestoreSession(path,s);
        if(r==PatternFileResult::Unsupported && !f.load->SessionRecognized())r=old.ReadFile(backend,path,s);return r;
    },[&](const char* path){return SD.sdfs.exists(path);});
}
std::vector<uint8_t> ExportRestored(Fixture& f) {
    TemporaryTestDirectory temp;auto peer=std::make_unique<ExportPeer>(f);auto* wire=peer.get();
    BringUpSerial client(nullptr,std::move(peer));LocalPatternEditor editor;unsigned now=0;
    const auto pump=[&](){wire->now=now;client.Tick(now);client.SyncEditor(editor,now);now+=2;};
    for(unsigned i=0;i<400;++i)pump();CHECK(client.RequestBttExport(now,temp.Path()));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(client.BttExportActive() && std::chrono::steady_clock::now()<deadline) {const auto frozen=now;pump();now=frozen;std::this_thread::yield();}
    CHECK(!client.BttExportActive());
    CHECK(client.BttCandidate());const auto bytes=CandidateBytes(client.BttCandidate());
    for(const auto& command:wire->commands)CHECK(command!="BTTEST1 STOP" && command!="BTTEST1 START" && command!="BTTEST1 CONTINUE" && command.find("BTSTORE1 SAVE")!=0);
    return bytes;
}
}
TEST_CASE(BttSession_checkpoint_fresh_boot_exact_export_metadata_and_original_Save_destination) {
    Fixture f;DeviceSd::files["/Tunes/test.btt"].bytes=SessionTune();CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
    const auto expected=DeviceSd::files["/Tunes/test.btt"].bytes;
    // Failed new LOAD must not change the accepted pattern/destination checkpoint.
    CHECK(f.load->Begin("Tunes/absent.btt",999,true));for(unsigned i=0;i<30 && f.load->Busy();++i)f.Turn();
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);CHECK(metadata.lineage_persisted);
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes.size(),SdBttSession::kHeader+expected.size());
    CHECK(std::equal(expected.begin(),expected.end(),DeviceSd::files[kSessionPath].bytes.begin()+SdBttSession::kHeader));
    RestartSessionDevice(f);DeviceSd::files.erase("/Tunes/test.btt"); // No previous terminal or input file.
    WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Ok);
    CHECK(f.load->RetainsTune());CHECK(!f.load->PlaybackBlocked());CHECK_EQ(f.load->pattern_id(),303u);
    CHECK_EQ(std::string(f.load->active_path()),std::string("Tunes/test.btt"));
    CHECK_EQ(restored.view.row,2);CHECK_EQ(restored.view.channel,7);CHECK_EQ(restored.view.field,1);CHECK_EQ(restored.view.header,0);
    CHECK_EQ(restored.mute_mask,165);CHECK_EQ(std::string(restored.lineage),std::string(export_boot));CHECK(restored.lineage_persisted);
    CHECK(CandidateBytes(f.load->AcceptedBacking())==expected);CHECK(ExportRestored(f)==expected);
    CHECK_EQ(f.control.Snapshot().transport,PatternTransportState::Stopped);
    // Uses source identity, not current.btsession or private immutable backing.
    const auto saved=f.Save(1);CHECK_EQ(saved.status,SaveStatus::Saved);CHECK(DeviceSd::files.count("/Tunes/test.btt"));
    CHECK(std::memcmp(DeviceSd::files["/Tunes/test.btt"].bytes.data(),"BTT",3)==0);
    CHECK(CandidateBytes(f.load->AcceptedBacking())==expected);
}
namespace {void DrainPrivate(Fixture&);}
TEST_CASE(BttSession_boot_retains_complete_document_with_missing_resources_or_selected_FX) {
    for(bool fx:{false,true}) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
        const auto expected=DeviceSd::files["/Tunes/test.btt"].bytes;
        if(fx) {auto& bytes=DeviceSd::files[kSessionPath].bytes;PatternFilePut32(bytes.data()+16,101);PatternFilePut32(bytes.data()+20,PatternFileCrc(bytes.data(),SdBttSession::kHeader));}
        RestartSessionDevice(f);DeviceSd::files.erase("/Tunes/test.btt");if(!fx)DeviceSd::files.erase("/Samples/a.wav");
        WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Ok);CHECK(f.load->PlaybackBlocked());CHECK(f.load->RetainsTune());
        CHECK(CandidateBytes(f.load->AcceptedBacking())==expected);CHECK(ExportRestored(f)==expected);
        CHECK_EQ(f.control.Snapshot().transport,PatternTransportState::Stopped);
        CHECK_EQ(BttSerialPolicy("BTTEST1 START",false,true,false,true,false,f.load->PlaybackBlocked()),BttSerialDisposition::Reject);
        CHECK_EQ(BttSerialPolicy("BTTEST1 CONTINUE",false,true,false,true,false,f.load->PlaybackBlocked()),BttSerialDisposition::Reject);
        CHECK_EQ(f.load->Checkpoint(restored,true),PatternFileResult::Busy);DrainPrivate(f);
        CHECK_EQ(f.load->Checkpoint(restored,true),PatternFileResult::Ok); // No lossy projection on a second checkpoint.
    }
}
TEST_CASE(BttSession_faults_preserve_committed_session_and_report_uncertainty) {
    for(unsigned fault=0;fault<14;++fault) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
        const auto previous=DeviceSd::files[kSessionPath].bytes;metadata.view.row=1;
        const std::string candidate=kSessionCandidatePath;
        if(fault==0)DeviceSd::short_write=100;
        if(fault==1)DeviceSd::fail_sync_path=candidate;
        if(fault==2)DeviceSd::fail_close_path=candidate;
        if(fault==3)DeviceSd::read_open_hook=[&](const std::string& p){if(p==candidate)DeviceSd::fail_open_path=p;};
        if(fault==4)DeviceSd::read_open_hook=[&](const std::string& p){if(p==candidate)DeviceSd::files[p].bytes.back()^=1;};
        if(fault==5)DeviceSd::max_file_bytes=SdBttSession::kHeader+10;
        const auto rename=DeviceSd::rename_calls;
        if(fault==6)DeviceSd::fail_rename=rename+1;
        if(fault==7)DeviceSd::fail_rename=rename+2;
        if(fault==8){DeviceSd::fail_rename=rename+2;DeviceSd::fail_rename_second=rename+3;}
        if(fault==9)DeviceSd::fail_remove_path=kSessionPreviousPath;
        if(fault==10)DeviceSd::read_open_hook=[&](const std::string& p){if(p==candidate)DeviceSd::fail_close_path=p;};
        if(fault==11)DeviceSd::read_open_hook=[&](const std::string& p){if(p==candidate){auto& b=DeviceSd::files[p].bytes;const auto other=Tune(false,false,14600);
            b.resize(SdBttSession::kHeader+other.size());std::copy(other.begin(),other.end(),b.begin()+SdBttSession::kHeader);
            PatternFilePut32(b.data()+8,other.size());PatternFilePut32(b.data()+12,PatternFileU32(other.data()+20));PatternFilePut32(b.data()+20,PatternFileCrc(b.data(),SdBttSession::kHeader));}};
        if(fault==13)DeviceSd::read_open_hook=[&](const std::string& p){if(p==candidate){auto& b=DeviceSd::files[p].bytes;b[28]^=1;PatternFilePut32(b.data()+20,PatternFileCrc(b.data(),SdBttSession::kHeader));}};
        if(fault==12)DeviceSd::read_open_hook=[&](const std::string& p){if(p==candidate)DeviceSd::short_read=100;};
        const auto result=f.load->Checkpoint(metadata,true);CHECK(result!=PatternFileResult::Ok);
        if(fault==9)CHECK_EQ(result,PatternFileResult::BackupRetained);
        else if(DeviceSd::files.count(kSessionPath))CHECK(DeviceSd::files[kSessionPath].bytes==previous);
        else CHECK(DeviceSd::files[kSessionPreviousPath].bytes==previous);
        DeviceSd::short_write=DeviceSd::short_read=0;DeviceSd::max_file_bytes=SIZE_MAX;DeviceSd::fail_sync_path.clear();DeviceSd::fail_close_path.clear();DeviceSd::fail_open_path.clear();
        DeviceSd::read_open_hook={};DeviceSd::fail_rename=DeviceSd::fail_rename_second=0;DeviceSd::fail_remove_path.clear();
        // Current object cannot guess away a close uncertainty or recovery siblings.
        const auto retry=f.load->Checkpoint(metadata,true);
        std::cout<<"session fault="<<fault<<" result="<<PatternFileResultName(result)<<" after-clear="<<PatternFileResultName(retry)<<"\n";
        if(result!=PatternFileResult::Io)CHECK(retry!=PatternFileResult::Ok);
        RestartSessionDevice(f);WorkingSession restored;const auto recovered=RestoreEither(f,restored);
        CHECK(recovered==PatternFileResult::Ok || recovered==PatternFileResult::BackupRetained);
        CHECK(f.load->RetainsTune());CHECK_EQ(restored.view.row,(fault==9 || retry==PatternFileResult::Ok)?1:2);
    }
}
TEST_CASE(BttSession_legacy_BTM_BTWS_BTSS_selection_and_corrupt_complete_preservation) {
    for(unsigned kind=0;kind<3;++kind) {
        Fixture f;std::vector<uint8_t> pattern(kPatternFileCapacity);size_t n=0;
        CHECK_EQ(EncodePatternFile(PatternFileKind::Session,f.old,13700,pattern.data(),pattern.size(),n),PatternFileResult::Ok);pattern.resize(n);
        auto bytes=pattern;
        if(kind==1) {bytes.assign(24+2*n+8,0);std::memcpy(bytes.data(),"BTWS",4);bytes[4]=2;bytes[6]=24;PatternFilePut32(bytes.data()+8,n);PatternFilePut32(bytes.data()+12,n);
            std::memcpy(bytes.data()+24,pattern.data(),n);std::memcpy(bytes.data()+24+n,pattern.data(),n);bytes[24+2*n]=2;bytes[24+2*n+4]=165;PatternFilePut32(bytes.data()+20,PatternFileCrc(bytes.data(),bytes.size()));}
        if(kind==2) {bytes.assign(24+n+8,0);std::memcpy(bytes.data(),"BTM1",4);bytes[4]=3;bytes[6]=24;PatternFilePut32(bytes.data()+8,n);std::memcpy(bytes.data()+24,pattern.data(),n);
            bytes[24+n]=2;bytes[24+n+4]=165;PatternFilePut32(bytes.data()+20,PatternFileCrc(bytes.data(),bytes.size()));}
        DeviceSd::files[kSessionPath].bytes=bytes;WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Ok);
        CHECK(!f.load->RetainsTune());CHECK_EQ(restored.working_tempo,13700u);CHECK_EQ(restored.view.row,kind?2:0);CHECK_EQ(restored.mute_mask,kind?165:0);
        CHECK(DeviceSd::files[kSessionPath].bytes==bytes);
    }
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    auto& bytes=DeviceSd::files[kSessionPath].bytes;bytes.back()^=1;const auto invalid=bytes;
    RestartSessionDevice(f);WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Invalid);
    CHECK(!f.load->RetainsTune());CHECK(DeviceSd::files[kSessionPath].bytes==invalid);
}

TEST_CASE(BttSession_bounded_boot_backing_exhaustion_never_deletes_committed_music) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    const auto committed=DeviceSd::files[kSessionPath].bytes;unsigned domain=0;
    for(const auto& file:DeviceSd::files)if(file.first.find(".btt-load/")!=std::string::npos) {
        const auto pos=file.first.find_last_of('/');unsigned found=0;if(std::sscanf(file.first.c_str()+pos+1,"%x-",&found)==1)domain=std::max(domain,found);
    }
    // The fresh process-local registry domain follows this Fixture's old pool.
    for(unsigned g=1;g<=256;++g){char name[96];std::snprintf(name,sizeof(name),"/BroTracker/.btt-load/%08x-0-%08x.btt",domain+1,g);DeviceSd::files[name].bytes={7};}
    RestartSessionDevice(f);WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::ResourceCapacity);
    CHECK(!f.load->RetainsTune());CHECK(DeviceSd::files[kSessionPath].bytes==committed);
}

TEST_CASE(BttEdits_actual_client_preview_tempo_checkpoint_boot_export_and_explicit_save) {
    ClientFixture f(true,true,{},nullptr,true);
    CHECK_EQ(f.device.load->SessionGeneration(),0u);CHECK_EQ(f.device.load->BttGeneration(),0u);
    CHECK(f.editor.Ready());CHECK(f.client->LivePatternEditingAvailable());
    auto invalid=f.device.readback;++invalid.active_rows;CHECK(!f.device.load->CanEdit(invalid));
    invalid=f.device.readback;invalid.cells[0][0].instrument=98;CHECK(!f.device.load->CanEdit(invalid));
    const auto original=DeviceSd::files["/Tunes/test.btt"].bytes;
    const auto creates=DeviceSd::created;
    CHECK(f.editor.Apply(EditorAction::SetValue,67));f.Pump(600);
    CHECK_EQ(f.wire->metadata.working.cells[0][0].note,67);
    CHECK_EQ(f.device.readback.cells[0][0].note,60); // Accepted preview is not publication.
    CHECK(f.editor.AssignInstrumentAt({0,0,EditField::Note,false},0));f.Pump(600);
    f.editor.RestoreCursor({1,2,EditField::Note,false});CHECK(f.editor.Apply(EditorAction::NoteOff));f.Pump(600);
    f.editor.RestoreCursor({1,2,EditField::Instrument,false});CHECK(f.editor.Apply(EditorAction::Increment));f.Pump(600);
    CHECK(f.client->StepTempo(100));f.Pump(600);
    CHECK_EQ(f.device.control.Snapshot().tempo,14600u);
    CHECK_EQ(DeviceSd::created,creates);CHECK(DeviceSd::files["/Tunes/test.btt"].bytes==original);
    CHECK(f.client->Publish(f.editor,f.now));f.Pump(600);
    CHECK_EQ(f.device.readback.cells[0][0].note,67);CHECK(!f.editor.Dirty());
    auto metadata=SessionMetadata();CHECK_EQ(f.device.load->Checkpoint(metadata,f.device.control.StorageReady()),PatternFileResult::Ok);
    CHECK_EQ(f.device.load->SessionGeneration(),f.device.load->MusicalGeneration());
    CHECK(f.device.load->BttGeneration()!=f.device.load->MusicalGeneration());
    f.Export();const auto expected=CandidateBytes(f.client->BttCandidate());CHECK(expected!=original);
    btt::Document doc;btt::Workspace work;btt::Pattern selected,other;
    CHECK_EQ(btt::Validate(f.client->BttCandidate(),doc,work),btt::Result::Ok);CHECK_EQ(doc.bpm,14600u);
    CHECK_EQ(btt::Materialize(doc,303,selected,work),btt::Result::Ok);
    CHECK_EQ(selected.At(0).note,67);CHECK_EQ(selected.At(0).instrument,22u);
    CHECK_EQ(selected.At(10).note,NOTE_OFF);CHECK_EQ(selected.At(10).timing,1);
    CHECK_EQ(btt::Materialize(doc,101,other,work),btt::Result::Ok);
    CHECK_EQ(other.At(8).fx[0],601);CHECK_EQ(other.At(8).fx[1],602);CHECK_EQ(other.At(8).fx[2],603);
    CHECK_EQ(other.At(8).values[0],0);CHECK_EQ(other.At(8).values[1],42);CHECK_EQ(other.At(8).values[2],255);
    // Opaque sections/order and all original definition fields are unchanged.
    const auto before=std::make_shared<SavedBytes>(original);
    btt::Document baseline;CHECK_EQ(btt::Validate(before,baseline,work),btt::Result::Ok);
    for(const auto& entry:baseline.entries) {
        if(!entry.length || !std::memcmp(entry.type,"TUNE",4) || !std::memcmp(entry.type,"PATT",4) && entry.id==303)continue;
        const auto* after=btt::Find(doc,entry.type,entry.id);CHECK(after);CHECK(after->length>=entry.length);
        std::vector<uint8_t> a(entry.length),b(entry.length);
        for(unsigned at=0;at<a.size();at+=512){const auto n=std::min<unsigned>(512,a.size()-at);CHECK_EQ(before->read(entry.offset+at,a.data()+at,n),n);CHECK_EQ(doc.backing->read(after->offset+at,b.data()+at,n),n);}CHECK(a==b);
    }
    doc.backing.reset();baseline.backing.reset();
    f.client.reset();RestartSessionDevice(f.device);WorkingSession restored;CHECK_EQ(RestoreEither(f.device,restored),PatternFileResult::Ok);
    CHECK_EQ(f.device.load->tempo(),14600u);CHECK_EQ(f.device.load->projection().cells[0][0].note,67);
    CHECK_EQ(f.device.load->projection().cells[0][0].instrument,0);
    CHECK(ExportRestored(f.device)==expected);
    CHECK_EQ(f.device.Save(1).status,SaveStatus::Saved);
    CHECK_EQ(f.device.load->BttGeneration(),f.device.load->MusicalGeneration());
    CHECK(DeviceSd::files["/Tunes/test.btt"].bytes==expected);
}

TEST_CASE(BttEdits_actual_client_delayed_rejected_and_playing_edits_keep_prior_recoverable_music) {
    ClientFixture f(true,true,{},nullptr,true);auto metadata=SessionMetadata();
    CHECK_EQ(f.device.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto checkpoint=DeviceSd::files[kSessionPath].bytes;
    const auto creates=DeviceSd::created;
    f.wire->delay_ack=true;CHECK(f.editor.Apply(EditorAction::SetValue,66));f.Pump(200);
    CHECK(f.wire->preview.Submitted());CHECK_EQ(f.wire->metadata.working.cells[0][0].note,60);
    CHECK_EQ(f.device.load->Checkpoint(metadata,f.device.control.StorageReady() && !f.wire->preview.Busy()),PatternFileResult::Busy);
    CHECK(DeviceSd::files[kSessionPath].bytes==checkpoint);
    f.wire->delay_ack=false;f.wire->Advance();f.Pump(600);CHECK_EQ(f.wire->metadata.working.cells[0][0].note,66);
    CHECK(f.client->Start());f.Pump(300);CHECK_EQ(f.device.control.Snapshot().transport,PatternTransportState::Playing);
    CHECK(f.editor.Apply(EditorAction::SetValue,68));f.Pump(600);
    CHECK_EQ(f.wire->metadata.pending.cells[0][0].note,68);CHECK(f.wire->metadata.pending_id);
    CHECK_EQ(f.device.load->Checkpoint(metadata,f.device.control.StorageReady()),PatternFileResult::Busy);
    CHECK_EQ(DeviceSd::created,creates);CHECK(DeviceSd::files[kSessionPath].bytes==checkpoint);
    CHECK(f.client->Stop());f.Pump(600);CHECK_EQ(f.wire->metadata.working.cells[0][0].note,68);
    CHECK_EQ(f.device.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto accepted=DeviceSd::files[kSessionPath].bytes;
    f.wire->reject_edit=true;CHECK(f.editor.Apply(EditorAction::SetValue,70));f.Pump(600);
    CHECK_EQ(f.wire->metadata.working.cells[0][0].note,68);
    CHECK_EQ(f.device.load->Checkpoint(metadata,true),PatternFileResult::Ok);CHECK(DeviceSd::files[kSessionPath].bytes==accepted);
    // A disconnected terminal's unaccepted draft cannot replace live authority.
    f.wire->healthy=false;f.Pump(1);CHECK(f.editor.Locked());CHECK(DeviceSd::files[kSessionPath].bytes==accepted);
}

TEST_CASE(BttEdits_snapshot_and_checkpoint_failures_keep_RAM_and_previous_checkpoint) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto old=DeviceSd::files[kSessionPath].bytes;
    auto edited=f.readback;edited.cells[0][0].note=69;CHECK(f.load->AcceptEdits(edited));f.load->AcceptTempo(15100);
    DeviceSd::fail_write=true;CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Io);CHECK(DeviceSd::files[kSessionPath].bytes==old);
    DeviceSd::fail_write=false;DeviceSd::fail_sync_path=std::string(kSessionPath)+".candidate";
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::RecoveryRequired);CHECK(DeviceSd::files[kSessionPath].bytes==old);
    CHECK(!metadata.lineage_persisted);
    DeviceSd::fail_sync_path.clear();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::RecoveryRequired);
    btt::Document pending;btt::Workspace work;btt::Pattern p;
    CHECK_EQ(btt::Validate(f.load->AcceptedBacking(),pending,work),btt::Result::Ok);CHECK_EQ(pending.bpm,15100u);
    CHECK_EQ(btt::Materialize(pending,303,p,work),btt::Result::Ok);CHECK_EQ(p.At(0).note,69);pending.backing.reset();
    RestartSessionDevice(f);WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::BackupRetained);
    CHECK_EQ(f.load->tempo(),14500u);CHECK_EQ(f.load->projection().cells[0][0].note,60);
}

TEST_CASE(BttEdits_actual_client_lost_ack_reconnect_reads_accepted_authority_without_replaying) {
    ClientFixture f(true,true,{},nullptr,true);f.wire->lose_preview_ack=true;
    CHECK(f.editor.Apply(EditorAction::SetValue,74));f.Pump(400);
    CHECK_EQ(f.wire->metadata.working.cells[0][0].note,74);const auto generation=f.device.load->MusicalGeneration();
    const auto committed=f.wire->preview.NextIdentity();
    f.wire->healthy=false;f.Pump(1);CHECK(f.editor.Locked());f.wire->healthy=true;f.wire->lose_preview_ack=false;f.Pump(1200);
    CHECK(f.client->Connected());CHECK_EQ(f.wire->metadata.working.cells[0][0].note,74);
    CHECK_EQ(f.wire->preview.NextIdentity(),committed);CHECK_EQ(f.device.load->MusicalGeneration(),generation);
    auto metadata=SessionMetadata();CHECK_EQ(f.device.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    f.client.reset();RestartSessionDevice(f.device);WorkingSession restored;CHECK_EQ(RestoreEither(f.device,restored),PatternFileResult::Ok);
    CHECK_EQ(f.device.load->projection().cells[0][0].note,74);
}

TEST_CASE(BttEdits_quarantined_snapshot_requires_explicit_recovery_without_losing_RAM) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    const auto previous=DeviceSd::files[kSessionPath].bytes;const auto durable=f.load->SessionGeneration();
    auto next=f.readback;next.cells[0][0].note=71;CHECK(f.load->AcceptEdits(next));
    DeviceSd::read_open_hook=[&](const std::string& path) {
        if(path.find(".btt-load/")!=std::string::npos && path.find("00000002.btt")!=std::string::npos)DeviceSd::fail_close_path=path;
    };
    // The fresh snapshot normally uses registry generation 2, slot 1.
    // Force a close failure before seal, without touching the accepted original.
    for(const auto& item:DeviceSd::files)if(item.first.find(".btt-load/")!=std::string::npos) {
        auto path=item.first;const auto slash=path.find_last_of('/');const auto domain=path.substr(slash+1,8);
        DeviceSd::fail_close_path=std::string(BTT_BACKING_DIRECTORY)+"/"+domain+"-1-00000002.btt";break;
    }
    CHECK_EQ(f.Save(1).status,SaveStatus::RecoveryRequired);CHECK(f.load->SaveRecoveryPending());
    CHECK_EQ(f.load->SessionGeneration(),durable);CHECK(DeviceSd::files[kSessionPath].bytes==previous);
    const auto opens=DeviceSd::open_calls;CHECK_EQ(f.Save(1).status,SaveStatus::RecoveryRequired);CHECK_EQ(DeviceSd::open_calls,opens);
    DeviceSd::read_open_hook={};DeviceSd::fail_close_path.clear();
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Busy);
    CHECK_EQ(f.load->Recover(1,1,true).status,RecoveryStatus::Cleaned);CHECK(!f.load->SaveRecoveryPending());
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    RestartSessionDevice(f);WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Ok);CHECK_EQ(f.load->projection().cells[0][0].note,71);
}

TEST_CASE(BttEdits_rewrite_preserves_selected_three_FX_lanes_and_optional_pattern_TLV) {
    auto source=std::make_shared<SavedBytes>(Tune());btt::Document original;btt::Workspace work;btt::Pattern p;
    CHECK_EQ(btt::Validate(source,original,work),btt::Result::Ok);CHECK_EQ(btt::Materialize(original,101,p,work),btt::Result::Ok);
    p.notes[8]=NOTE_OFF;p.timing[8]=1;p.instruments[8]=11;
    struct Output final:btt::Writer {
        std::vector<uint8_t> bytes;
        const void* identity()const override{return this;}
        bool resize(uint32_t n)override{bytes.resize(n);return true;}
        unsigned write(uint32_t at,const void* data,unsigned n)override{if(bytes.size()<at+n)bytes.resize(at+n);std::memcpy(bytes.data()+at,data,n);return n;}
    } output;
    CHECK_EQ(btt::Rewrite(original,output,work,15000,101,&p),btt::Result::Ok);
    auto result=std::make_shared<SavedBytes>(output.bytes);btt::Document changed;btt::Pattern checked;
    CHECK_EQ(btt::Validate(result,changed,work),btt::Result::Ok);CHECK_EQ(btt::Materialize(changed,101,checked,work),btt::Result::Ok);
    CHECK_EQ(checked.At(8).note,NOTE_OFF);CHECK_EQ(checked.At(8).timing,1);CHECK_EQ(checked.At(8).instrument,11u);
    CHECK(checked.At(8).fx==p.At(8).fx);CHECK(checked.At(8).values==p.At(8).values);
    const auto* entry=btt::Find(changed,"PATT",101);CHECK(entry);uint8_t tail[11];
    CHECK_EQ(result->read(entry->offset+entry->length-11,tail,11),11u);
    CHECK_EQ(f::Get(tail,2),888u);CHECK_EQ(tail[8],0);CHECK_EQ(tail[9],251);CHECK_EQ(tail[10],41);
}

TEST_CASE(BttEdits_blocked_boot_runtime_fallback_tempo_never_overwrites_saved_intent) {
    Fixture f;const auto bytes=Tune(false,false,31000);auto source=std::make_shared<SavedBytes>(bytes);
    btt::Document document,comparison;btt::Workspace work;
    CHECK_EQ(btt::Validate(source,document,work),btt::Result::Ok);
    BttSessionInfo info;info.pattern=303;std::strcpy(info.destination,"Tunes/test.btt");std::strcpy(info.lineage,export_boot);
    SdBttSession writer;CHECK_EQ(writer.Checkpoint(document,info,comparison,work),PatternFileResult::Ok);
    WorkingSession restored;CHECK_EQ(f.load->RestoreSession(kSessionPath,restored),PatternFileResult::Ok);CHECK(f.load->PlaybackBlocked());
    const auto generation=f.load->MusicalGeneration();f.load->AcceptTempo(12500);CHECK_EQ(f.load->MusicalGeneration(),generation);
    CHECK_EQ(f.load->Checkpoint(restored,true),PatternFileResult::Busy);DrainPrivate(f);
    CHECK_EQ(f.load->Checkpoint(restored,true),PatternFileResult::Ok);CHECK(CandidateBytes(f.load->AcceptedBacking())==bytes);
}

namespace {
namespace bulk=BroTracker::Bulk;
struct DownloadClock:bulk::Clock{uint32_t us=0;uint32_t Micros()override{return us;}};
struct DownloadWire:bulk::Transport {
 std::vector<uint8_t> in,out;unsigned limit=37;bool zero=false;
 int Read(uint8_t* p,unsigned)override{if(in.empty())return 0;*p=in.front();in.erase(in.begin());return 1;}
 int Write(const uint8_t* p,unsigned n)override{if(zero)return 0;n=std::min(n,limit);out.insert(out.end(),p,p+n);return int(n);}
};
struct DownloadProvider:btt::CurrentBttDownload::Provider {
 StoppedLoad& load;bool ready=true;uint32_t ticks=0,acquisitions=0;DownloadClock* clock=nullptr;uint32_t delay=0;
 bool download_verified=false;
 explicit DownloadProvider(StoppedLoad& p):load(p){}
 bool Acquire()override{++acquisitions;return load.AcquireBinaryExport(ready);}
 btt::Export& Lease()override{return load.ExportLease();}
 uint32_t Micros()override{return clock?(clock->us+=delay):ticks++;}
 void DownloadFinished(bool ok)override{download_verified=ok;}
};
struct DownloadRoute:ProductionBulkLink::Routing {
 unsigned stops=0;std::vector<std::string> replies;
 bool CommandRoom()const override{return true;}
 void Command(bulk::Bytes)override{}
 void Stop()override{++stops;}
 void CancelAudition(uint32_t)override{}
 void Reply(const char* s)override{replies.emplace_back(s);}
};
struct DownloadPeer {
 Fixture fixture;DownloadProvider provider{*fixture.load};btt::CurrentBttDownload endpoint{provider};
 bulk::Buffers buffers;bulk::TextStorage text;DownloadRoute route;
 ProductionBulkLink owner{buffers,text,route,&endpoint};DownloadWire wire;DownloadClock clock;
 bulk::Id link{},id{};uint32_t now=1;bulk::Decoder decoder;uint8_t decoded[576]{};
 struct Record{bulk::Header h;std::vector<uint8_t> body;};std::vector<Record> records;
 DownloadPeer(){CHECK(fixture.Begin());fixture.Ready();fixture.Commit();link.fill(0x11);id.fill(0x22);owner.Observe(true,1);
  CHECK(owner.Entry("BTBULK1 ENTER 1 11111111111111111111111111111111","0123456789abcdef0123456789abcdef",true,true,now));
  for(unsigned i=0;i<20;++i)owner.Service(wire,clock,now++);wire.out.clear();Feed(bulk::Kind::LinkAck,{},{});Step(20);CHECK(owner.Framed());records.clear();}
 void Feed(bulk::Kind kind,bulk::Bytes body={},bulk::Id op={},uint32_t offset=0,uint32_t value=0,uint16_t flags=0,bulk::Id* nonce=nullptr){
  bulk::Header h;h.kind=kind;h.link=nonce?*nonce:link;h.operation=op;h.offset=offset;h.value=value;h.flags=flags;
  uint8_t encoded[568];auto n=bulk::Encode(h,bulk::Payload::Span(body),encoded,sizeof(encoded));wire.in.insert(wire.in.end(),encoded,encoded+n);
 }
 void Step(unsigned n=1){while(n--){const auto before=endpoint.ReadSteps();owner.Service(wire,clock,now++);CHECK(endpoint.ReadSteps()<=before+1);
  for(auto b:wire.out)if(decoder.Feed(b,decoded)==bulk::Decoder::Event::Frame){auto h=bulk::ReadHeader(decoded);records.push_back({h,{decoded+48,decoded+48+h.length}});}wire.out.clear();}}
 void Open(bulk::Id operation={},unsigned direction=0,const char* selector="current"){
  if(operation==bulk::Id{})operation=id;bulk::Descriptor d;d.total=direction?4096:0;d.path={reinterpret_cast<const uint8_t*>(selector),uint16_t(std::strlen(selector))};
  auto payload=bulk::DescribePayload(d);uint8_t bytes[512];for(unsigned i=0;i<payload.size;++i)bytes[i]=payload.byte(payload.context,i);
  Feed(bulk::Kind::Open,{bytes,payload.size},operation,0,0,uint16_t(direction));Step(40);
 }
 void Window(uint32_t offset,uint32_t grant){uint8_t stage[4];for(unsigned i=0;i<4;++i)stage[i]=uint8_t(offset>>(8*i));Feed(bulk::Kind::Window,{stage,4},id,offset,grant);}
};
}
TEST_CASE(BttBinary_actual_endpoint_download_lease_credit_integrity_and_conflicts) {
 DownloadPeer p;const auto expected=DeviceSd::files["/Tunes/test.btt"].bytes;const auto generation=p.fixture.load->MusicalGeneration();
 const auto session=p.fixture.load->SessionGeneration();const auto saved=p.fixture.load->BttGeneration();const auto path=std::string(p.fixture.load->active_path());
 const auto created=DeviceSd::created;const auto pins=p.fixture.load->AcceptedBacking().use_count();p.Open();CHECK(p.endpoint.Active());
 CHECK_EQ(DeviceSd::created,created);CHECK_EQ(p.fixture.load->AcceptedBacking().use_count(),pins+1);
 CHECK_EQ(p.endpoint.Describe().revision,generation);CHECK_EQ(p.endpoint.Describe().total,expected.size());
 auto edit=p.fixture.readback;CHECK(!p.fixture.load->AcceptEdits(edit));p.fixture.load->AcceptTempo(17000);CHECK_EQ(p.fixture.load->MusicalGeneration(),generation);
 CHECK(!p.fixture.load->Begin("Tunes/test.btt",303,true));CHECK_EQ(p.fixture.Save(1).status,SaveStatus::Rejected);
 const auto acquisitions=p.provider.acquisitions;p.Step(60);CHECK_EQ(p.endpoint.ReadSteps(),0u); // No initial WINDOW, no SD reads.
 auto other=p.id;other[0]++;p.Open(other,1);p.Open(other,0);CHECK_EQ(p.provider.acquisitions,acquisitions);CHECK(p.endpoint.Active());
 unsigned busy=0;for(auto& r:p.records)if(r.h.kind==bulk::Kind::Status && r.h.operation==other && r.h.value==9)++busy;CHECK_EQ(busy,2u);
 p.Feed(bulk::Kind::Stop);p.Step(20);CHECK_EQ(p.route.stops,1u);CHECK(p.endpoint.Active());
 // Real source may overrun 100us: preserve the filled slot for the next turn.
 p.provider.clock=&p.clock;p.provider.delay=150;
 std::vector<uint8_t> received;unsigned cursor=0;uint32_t endcrc=0;bool ended=false;
 for(unsigned turns=0;turns<10000 && !ended;++turns){
  if(turns%40==0)p.Window(received.size(),std::min<uint32_t>(expected.size(),received.size()+2048));p.Step();
  while(cursor<p.records.size()){auto& r=p.records[cursor++];if(r.h.kind==bulk::Kind::Data){CHECK_EQ(r.h.offset,received.size());received.insert(received.end(),r.body.begin(),r.body.end());}
   if(r.h.kind==bulk::Kind::End){CHECK_EQ(r.body.size(),8u);for(unsigned i=0;i<4;++i)endcrc|=uint32_t(r.body[4+i])<<(8*i);ended=true;}}
 }
 CHECK(ended);CHECK_EQ(received,expected);CHECK_EQ(endcrc,bulk::Crc(0xffffffffu,expected.data(),expected.size())^0xffffffffu);
 CHECK(p.endpoint.Active());uint8_t done[8];for(unsigned i=0;i<4;++i){done[i]=uint8_t(received.size()>>(8*i));done[4+i]=uint8_t(endcrc>>(8*i));}
 auto stale=p.id;stale[1]++;p.Feed(bulk::Kind::Verified,{done,8},stale);p.Step(20);CHECK(p.endpoint.Active());
 CHECK(!p.provider.download_verified);
 p.Feed(bulk::Kind::Verified,{done,8},p.id);p.Step(20);CHECK(!p.endpoint.Active());CHECK(!p.owner.State().Active());
 CHECK(p.provider.download_verified);
 CHECK_EQ(p.fixture.load->AcceptedBacking().use_count(),pins);CHECK_EQ(p.fixture.load->MusicalGeneration(),generation);
 CHECK_EQ(p.fixture.load->SessionGeneration(),session);CHECK_EQ(p.fixture.load->BttGeneration(),saved);CHECK_EQ(std::string(p.fixture.load->active_path()),path);
 CHECK_EQ(DeviceSd::files["/Tunes/test.btt"].bytes,expected);
}
TEST_CASE(BttBinary_actual_endpoint_failure_cancel_disconnect_and_stale_identity) {
 for(unsigned scenario=0;scenario<4;++scenario){DownloadPeer p;p.Open();CHECK(p.endpoint.Active());const auto acquisitions=p.provider.acquisitions;
  auto stale=p.link;stale[0]++;p.Feed(bulk::Kind::Cancel,{},p.id,0,0,0,&stale);p.Step(20);CHECK(p.endpoint.Active());
  if(scenario==0){DeviceSd::short_read=1;p.Window(0,2048);p.Step(60);CHECK(p.owner.State().OperationPhase()==bulk::Phase::Retained);CHECK(p.endpoint.Active());DeviceSd::short_read=0;}
  if(scenario==1){for(const auto& f:DeviceSd::files)if(f.first.find(".btt-load/")!=std::string::npos && f.second.opens)DeviceSd::fail_read_path=f.first;p.Window(0,2048);p.Step(60);CHECK(p.owner.State().OperationPhase()==bulk::Phase::Retained);CHECK(p.endpoint.Active());DeviceSd::fail_read_path.clear();}
  if(scenario<2){p.Feed(bulk::Kind::Cancel,{},p.id);p.Step(40);CHECK(!p.endpoint.Active());bool cancelled=false;for(auto& r:p.records)cancelled|=r.h.kind==bulk::Kind::Cancelled && r.h.operation==p.id;CHECK(cancelled);}
  else {if(scenario==3){p.Window(0,2048);p.wire.zero=true;p.Step(50);CHECK(p.endpoint.ReadSteps()<=1u);}p.owner.Observe(false,1);CHECK(!p.endpoint.Active());CHECK(!p.owner.State().Active());}
  CHECK(!p.provider.download_verified);CHECK_EQ(p.provider.acquisitions,acquisitions);CHECK(p.fixture.load->RetainsTune());
 }
}
TEST_CASE(BttBinary_reuses_snapshot_edits_and_rejects_noncurrent_or_unsettled_admission) {
 DownloadPeer p;p.provider.ready=false;p.Open();CHECK(!p.endpoint.Active());p.provider.ready=true;
 p.Open({},0,"Tunes/test.btt");CHECK(!p.endpoint.Active());p.Open({},1);CHECK(!p.endpoint.Active());
 CHECK(p.fixture.load->AcceptEdits(p.fixture.readback));const auto generation=p.fixture.load->MusicalGeneration();
 count_save_allocations=true;CHECK(p.fixture.load->AcquireBinaryExport(true));count_save_allocations=false;CHECK_EQ(save_allocations,0u);
 CHECK(p.endpoint.Active());CHECK_EQ(p.endpoint.Describe().revision,generation);CHECK(p.fixture.load->SaveRecoveryPending()==false);
 char line[kBttExportLine];CHECK(!p.fixture.load->ExportPoll(UINT32_MAX,false,line));CHECK(p.endpoint.Active());
 BttExportRequest request;request.id=100;std::strcpy(request.nonce,"0123456789abcdef0123456789abcdef");
 CHECK(std::string(p.fixture.load->ExportCommand(request,"",true,0,line)).find("busy")!=std::string::npos);CHECK(p.endpoint.Active());
 p.endpoint.Abandoned();CHECK(!p.endpoint.Active());CHECK(p.fixture.load->RetainsTune());
}

TEST_CASE(BttBinary_endpoint_pin_lifetime_short_reads_and_last_release_quarantine) {
 struct ShortReader final:btt::Reader {
  std::vector<uint8_t> bytes=Tune();mutable bool fail=false;
  uint32_t size()const override{return bytes.size();}
  const void* identity()const override{return this;}
  unsigned read(uint32_t at,void* out,unsigned n)const override{if(fail)return 0;n=std::min(n,13u);if(at>bytes.size() || n>bytes.size()-at)return 0;std::memcpy(out,bytes.data()+at,n);return n;}
 };
 struct Provider final:btt::CurrentBttDownload::Provider {
  btt::Export lease;btt::ReaderOwner source;
  bool Acquire()override{return lease.AcquireBinary(source,17,123);}
  btt::Export& Lease()override{return lease;}
  uint32_t Micros()override{return 0;}
 } provider;
 auto source=std::make_shared<ShortReader>();auto weak=std::weak_ptr<ShortReader>(source);const auto expected=source->bytes;
 provider.source=source;btt::CurrentBttDownload endpoint(provider);bulk::Descriptor d;d.path={reinterpret_cast<const uint8_t*>("current"),7};
 CHECK(endpoint.Open(d,true));source.reset();provider.source.reset();CHECK(!weak.expired());
 std::vector<uint8_t> bytes;uint8_t block[512];
 while(bytes.size()<expected.size()){const auto n=endpoint.Source(bytes.size(),block,std::min<unsigned>(512,expected.size()-bytes.size()));CHECK(n>0 && n<=13);bytes.insert(bytes.end(),block,block+n);}
 CHECK_EQ(bytes,expected);CHECK_EQ(endpoint.Source(0,block,512),-1);CHECK(endpoint.Active());
 endpoint.Finished(bulk::Outcome::Ok);CHECK(weak.expired());CHECK(!endpoint.Active());
 // Actual fixed registry quarantine remains observable and is not silently retried.
 DeviceSd::files.clear();DeviceSd::fail_close_path.clear();btt::prototype::FsBackend backend(true);btt::prototype::FsBackings pool(backend);
 btt::prototype::FsBackings::Output output;btt::prototype::FsBackings::Token token;btt::ReaderOwner pin;
 CHECK_EQ(pool.Create(output,token),btt::prototype::Code::Ok);CHECK_EQ(output.write(0,expected.data(),32),32u);CHECK_EQ(output.Finish(pin),btt::prototype::Code::Ok);
 CHECK(provider.lease.AcquireBinary(pin,18,0));pin.reset();
 for(const auto& f:DeviceSd::files)if(f.second.opens)DeviceSd::fail_close_path=f.first;
 endpoint.Abandoned();btt::prototype::FsBackings::Resources state;CHECK(pool.InspectResources(token,state));CHECK(state.quarantined);CHECK_EQ(state.refs,0u);
 endpoint.Abandoned();CHECK(pool.InspectResources(token,state));CHECK(state.quarantined);DeviceSd::fail_close_path.clear();CHECK_EQ(pool.Discard(token),btt::prototype::Code::Ok);
}

namespace {
unsigned PrivateFiles() {
    unsigned n=0;for(const auto& file:DeviceSd::files) {
        const auto slash=file.first.rfind('/');
        if(file.first.substr(0,slash)==BTT_BACKING_DIRECTORY && !file.second.directory &&
           btt::prototype::FsBackings::PrivateName(file.first.c_str()+slash+1))++n;
    }return n;
}
void DrainPrivate(Fixture& f) {
    for(unsigned n=0;n<4096 && (f.load->PrivateCleanupPending() || f.load->Busy());++n) {
        if(f.load->PrivateCleanupCode()==btt::prototype::Code::Io)break;
        const auto removed=DeviceSd::removed;f.Turn();CHECK(DeviceSd::removed<=removed+1);
    }
    CHECK(!f.load->PrivateCleanupPending());CHECK_EQ(f.load->PrivateCleanupCode(),btt::prototype::Code::Ok);
    CHECK_EQ(f.load->PrivateRetainedCount(),PrivateFiles());
}
std::string Historical(unsigned generation=1) {
    char name[96];std::snprintf(name,sizeof(name),BTT_BACKING_DIRECTORY "/abcdef12-0-%08x.btt",generation);return name;
}
}
TEST_CASE(BttPrivate_retirement_removes_previous_boots_preserves_namespace_and_current_session) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    const auto session=DeviceSd::files[kSessionPath].bytes,original=DeviceSd::files["/Tunes/test.btt"].bytes;
    for(unsigned n=1;n<40;++n)DeviceSd::files[Historical(n)].bytes=original;
    const std::string unrelated=std::string(BTT_BACKING_DIRECTORY)+"/user.btt";
    DeviceSd::files[unrelated].bytes=original;
    const auto long_name=std::string(BTT_BACKING_DIRECTORY)+"/"+std::string(200,'x')+".btt";
    DeviceSd::files[long_name].bytes=original;
    DeviceSd::files[Historical(99)].directory=true;
    DeviceSd::files[Historical(100)+".candidate"].bytes=original;
    const auto removes=DeviceSd::removed,opens=DeviceSd::open_calls;
    for(unsigned n=0;n<20;++n)f.load->Step(false);
    CHECK_EQ(DeviceSd::removed,removes);CHECK_EQ(DeviceSd::open_calls,opens);
    DrainPrivate(f);CHECK_EQ(PrivateFiles(),1u);
    for(unsigned n=1;n<40;++n)CHECK(!DeviceSd::files.count(Historical(n)));
    CHECK(DeviceSd::files[unrelated].bytes==original);CHECK(DeviceSd::files[Historical(99)].directory);
    CHECK(DeviceSd::files[long_name].bytes==original);
    CHECK(DeviceSd::files[Historical(100)+".candidate"].bytes==original);
    CHECK(DeviceSd::files[kSessionPath].bytes==session);CHECK(DeviceSd::files["/Tunes/test.btt"].bytes==original);
    CHECK(CandidateBytes(f.load->AcceptedBacking())==original);
}
#ifdef BTT_WORKING_FILES
namespace {
void FinishPair(Fixture& f) {
    for(unsigned n=0;n<128 && (f.load->PrivateCleanupPending() || f.load->Busy());++n) {
        if(f.load->PrivateCleanupCode()==btt::prototype::Code::Io || f.load->BackingRelocationCode()==btt::prototype::Code::Io)break;
        f.Turn();
    }
    CHECK(!f.load->Busy());CHECK(!f.load->PrivateCleanupPending());
}
}
TEST_CASE(BttFixed_current_previous_and_unrelated_legacy_files) {
    Fixture f;const auto first=DeviceSd::files["/Tunes/test.btt"].bytes;
    DeviceSd::files["/BroTracker/.btt-load"].directory=true;
    DeviceSd::files["/BroTracker/.btt-load/00000001-1-00000003.btt"].bytes={1,2,3};
    DeviceSd::files["/BroTracker/abcdef12-0-00000001.btt"].bytes={4,5,6};
    DeviceSd::files["/BroTracker/user.btt"].bytes=first;
    CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
    CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,first);CHECK(!DeviceSd::files.count(kBttPreviousWork));
    for(unsigned bpm:{14600u,14700u}) {
        const auto previous=DeviceSd::files[kBttCurrentWork].bytes;DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,bpm);
        CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
        CHECK_EQ(DeviceSd::files[kBttPreviousWork].bytes,previous);
        CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,DeviceSd::files["/Tunes/test.btt"].bytes);
        CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),DeviceSd::files[kBttCurrentWork].bytes);
    }
    CHECK_EQ(DeviceSd::files["/BroTracker/.btt-load/00000001-1-00000003.btt"].bytes,std::vector<uint8_t>({1,2,3}));
    CHECK_EQ(DeviceSd::files["/BroTracker/abcdef12-0-00000001.btt"].bytes,std::vector<uint8_t>({4,5,6}));
    CHECK_EQ(DeviceSd::files["/BroTracker/user.btt"].bytes,first);
    for(unsigned i=0;i<3;++i)CHECK(!DeviceSd::files.count("/BroTracker/candidate"+std::to_string(i)+".bttwork"));
}
TEST_CASE(BttFixed_new_tune_uses_pair_before_durable_checkpoint) {
    Fixture f;CHECK(f.load->BeginNew(32,"0123456789abcdef0123456789abcdef",true));f.Ready();f.Commit();FinishPair(f);
    CHECK(f.load->NewSessionPending());WorkingSession metadata;
    CHECK_EQ(f.load->CheckpointNew(metadata),PatternFileResult::Ok);CHECK(!f.load->NewSessionPending());
    const auto bytes=CandidateBytes(f.load->AcceptedBacking());CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,bytes);
    RestartSessionDevice(f);CHECK_EQ(RestoreEither(f,metadata),PatternFileResult::Ok);FinishPair(f);
    CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),bytes);
}
TEST_CASE(BttFixed_restored_boot_can_activate_audio_before_work_pair_is_idle) {
    Fixture f;DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,15500);
    CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
    auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    const auto session=DeviceSd::files[kSessionPath].bytes;
    RestartSessionDevice(f);CHECK_EQ(f.load->RestoreSession(kSessionPath,metadata),PatternFileResult::Ok);
    const auto policy=[&](const char* line,bool audio_ready) {
        return BttSerialPolicy(line,f.load->Busy(),f.load->RetainsTune(),f.load->SaveRecoveryPending(),
            audio_ready,false,f.load->PlaybackBlocked(),false,f.load->PrivateCleanupActive(),
            !audio_ready && f.load->BootAudioSetupPending());
    };
    for(unsigned i=0;i<10;++i)f.load->Step(false);
    CHECK(f.load->Busy());CHECK(f.load->BootAudioSetupPending());
    for(const char* line:{"BTTEST1 HELLO","BTAUDIO1 SET 2 bridge 0"}) {
        CHECK_EQ(policy(line,false),BttSerialDisposition::Dispatch);
        CHECK_EQ(policy(line,true),BttSerialDisposition::Reject);
    }
    for(const char* line:{"BTTEST1 START","BTTEMPO1 SET 1 1 13000","BTSTORE1 SAVE 1","BTTEST1 HELLO extra"})
        CHECK_EQ(policy(line,false),BttSerialDisposition::Reject);
    FinishPair(f);CHECK(!f.load->BootAudioSetupPending());CHECK(!f.load->Busy());
    CHECK_EQ(f.load->tempo(),15500u);CHECK_EQ(DeviceSd::files[kSessionPath].bytes,session);
    CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,Tune(false,false,15500));
}
TEST_CASE(BttFixed_session_restore_skips_occupied_candidates_without_touching_evidence) {
    for(unsigned occupied=1;occupied<=3;++occupied) {
        Fixture f;DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,15500);
        CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
        auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
        const auto music=CandidateBytes(f.load->AcceptedBacking());
        DeviceSd::files[kBttPreviousWork].bytes=Tune(false,false,15400);
        DeviceSd::files[kSessionCandidatePath].bytes={9,8,7};
        DeviceSd::files[kSessionPreviousPath].bytes=DeviceSd::files[kSessionPath].bytes;
        DeviceSd::files["/BroTracker/Mod/Joes04/Joes04.btt"].bytes={6,5,4};
        for(unsigned i=0;i<occupied;++i)DeviceSd::files["/BroTracker/candidate"+std::to_string(i)+".bttwork"].bytes={uint8_t(i),2,3};
        RestartSessionDevice(f);const auto before=DeviceSd::files;
        const auto created=DeviceSd::created,removed=DeviceSd::removed,renamed=DeviceSd::rename_calls;
        const auto result=f.load->RestoreSession(kSessionPath,metadata);
        if(occupied<3) {
            CHECK_EQ(result,PatternFileResult::Ok);CHECK(f.load->RetainsTune());
            CHECK_EQ(f.load->tempo(),15500u);CHECK(!f.load->PlaybackBlocked());
            CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),music);
            CHECK_EQ(DeviceSd::files["/BroTracker/candidate"+std::to_string(occupied)+".bttwork"].bytes,music);
            CHECK_EQ(DeviceSd::created,created+1);
        }else {
            CHECK_EQ(result,PatternFileResult::ResourceCapacity);CHECK_EQ(DeviceSd::created,created);
            // Opening the host browser after this boot failure grants no
            // namespace ownership. An explicit Load still fails without writes.
            CHECK(!f.load->RetainsTune());const auto writes=DeviceSd::write_calls;
            CHECK(f.Begin());
            for(unsigned n=0;n<100 && f.load->phase()!=LoadPhase::Failed;++n)f.Turn();
            CHECK_EQ(f.load->phase(),LoadPhase::Failed);
            CHECK_EQ(std::string(f.load->reason()),"snapshot-namespace-exhausted");
            CHECK(!f.load->RetainsTune());CHECK_EQ(DeviceSd::write_calls,writes);
            CHECK_EQ(DeviceSd::created,created);
        }
        for(const auto& item:before) {
            CHECK_EQ(DeviceSd::files[item.first].bytes,item.second.bytes);
            CHECK_EQ(DeviceSd::files[item.first].directory,item.second.directory);
        }
        CHECK_EQ(DeviceSd::removed,removed);CHECK_EQ(DeviceSd::rename_calls,renamed);
        // Model another reset, without servicing deferred retirement/checkpoint.
        RestartSessionDevice(f);
    }
}
TEST_CASE(BttFixed_session_candidate_probe_or_create_failure_never_retries_or_overwrites) {
    for(bool probe_failure:{false,true}) {
        Fixture f;DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,15500);
        CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
        auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
        DeviceSd::files["/BroTracker/candidate0.bttwork"].bytes={1,2,3};
        RestartSessionDevice(f);const auto before=DeviceSd::files;
        if(probe_failure)DeviceSd::fail_exists_path="/BroTracker/candidate1.bttwork";
        else DeviceSd::fail_open_path="/BroTracker/candidate1.bttwork";
        CHECK_EQ(f.load->RestoreSession(kSessionPath,metadata),PatternFileResult::RecoveryRequired);
        for(const auto& item:before)CHECK_EQ(DeviceSd::files[item.first].bytes,item.second.bytes);
        CHECK(!DeviceSd::files.count("/BroTracker/candidate1.bttwork"));
        CHECK(!DeviceSd::files.count("/BroTracker/candidate2.bttwork"));
        DeviceSd::fail_exists_path.clear();DeviceSd::fail_open_path.clear();DeviceSd::card_error=0;
        RestartSessionDevice(f);
    }
}
TEST_CASE(BttFixed_one_offline_candidate_rename_leaves_capacity_for_load_checkpoint_and_restart) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
    auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    const auto old_music=CandidateBytes(f.load->AcceptedBacking());
    const auto old_session=DeviceSd::files[kSessionPath].bytes;
    RestartSessionDevice(f);
    // Reproduce the inspected card: three identical candidates, no work pair.
    DeviceSd::files.erase(kBttCurrentWork);DeviceSd::files.erase(kBttPreviousWork);
    for(unsigned i=0;i<3;++i)DeviceSd::files["/BroTracker/candidate"+std::to_string(i)+".bttwork"].bytes=old_music;
    CHECK_EQ(f.load->RestoreSession(kSessionPath,metadata),PatternFileResult::ResourceCapacity);
    RestartSessionDevice(f);
    // Model ONLY the proposed owner-approved offline rename, not firmware cleanup.
    CHECK(SD.sdfs.rename("/BroTracker/candidate0.bttwork",kBttCurrentWork));
    CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,old_music);
    CHECK_EQ(f.load->RestoreSession(kSessionPath,metadata),PatternFileResult::Ok);FinishPair(f);
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,old_session);
    const auto selected=Tune(false,false,17700);DeviceSd::files["/Tunes/test.btt"].bytes=selected;
    CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
    CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),selected);
    CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,selected);
    CHECK_EQ(DeviceSd::files[kBttPreviousWork].bytes,old_music);
    metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
    const auto saved_session=DeviceSd::files[kSessionPath].bytes;
    RestartSessionDevice(f);WorkingSession restored;
    CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Ok);FinishPair(f);
    CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),selected);
    CHECK_EQ(f.load->tempo(),17700u);CHECK_EQ(std::string(f.load->active_path()),"Tunes/test.btt");
    CHECK_EQ(restored.mute_mask,metadata.mute_mask);CHECK_EQ(std::string(restored.lineage),std::string(metadata.lineage));
    CHECK_EQ(restored.view.row,metadata.view.row);CHECK_EQ(restored.view.channel,metadata.view.channel);
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,saved_session);
    CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,selected);
    for(unsigned i=1;i<3;++i)CHECK_EQ(DeviceSd::files["/BroTracker/candidate"+std::to_string(i)+".bttwork"].bytes,old_music);
}
TEST_CASE(BttFixed_live_reader_delays_pair_without_invalidating_bytes) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
    auto old=f.load->AcceptedBacking();const auto bytes=CandidateBytes(old);const auto identity=old->identity();
    DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,14900);
    const auto renames=DeviceSd::rename_calls;
    CHECK(f.Begin());f.Ready();f.Commit();CHECK(f.load->Busy());CHECK_EQ(CandidateBytes(old),bytes);CHECK_EQ(old->identity(),identity);
    CHECK_EQ(DeviceSd::rename_calls,renames);CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,bytes);
    old.reset();FinishPair(f);CHECK_EQ(DeviceSd::files[kBttPreviousWork].bytes,bytes);
}
TEST_CASE(BttFixed_edited_snapshot_keeps_runtime_and_session_restore) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);auto metadata=SessionMetadata();
    const auto old=DeviceSd::files[kBttCurrentWork].bytes;const auto binding=f.bindings;
    f.load->AcceptTempo(15000);CHECK(f.load->AcquireBinaryExport(true));const auto edited=CandidateBytes(f.load->AcceptedBacking());
    f.Turn();CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,old); // Export is an independent owner.
    f.load->ExportLease().ReleaseBinary();FinishPair(f);
    CHECK_EQ(DeviceSd::files[kBttCurrentWork].bytes,edited);CHECK_EQ(DeviceSd::files[kBttPreviousWork].bytes,old);
    CHECK(!std::memcmp(&binding,&f.bindings,sizeof(binding)));
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto session=DeviceSd::files[kSessionPath].bytes;
    RestartSessionDevice(f);CHECK_EQ(RestoreEither(f,metadata),PatternFileResult::Ok);FinishPair(f);
    CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),edited);CHECK_EQ(DeviceSd::files[kSessionPath].bytes,session);
}
TEST_CASE(BttFixed_explicit_work_load_and_ordinary_root_save) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();FinishPair(f);
    for(const char* path:{"BroTracker/current.bttwork","BroTracker/previous.bttwork"}) {
        if(!SD.sdfs.exists(path))continue;
        const auto bytes=DeviceSd::files[DeviceSd::Path(path)].bytes;
        CHECK(f.load->Begin(path,303,true));f.Ready();f.Commit();FinishPair(f);
        CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),bytes);CHECK(!f.load->active_path()[0]);
    }
    DeviceSd::files["/BroTracker/user.btt"].bytes=Tune();
    CHECK(f.load->Begin("BroTracker/user.btt",303,true));f.Ready();f.Commit();FinishPair(f);
    CHECK_EQ(f.Save(1).status,SaveStatus::Saved);auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
}
TEST_CASE(BttFixed_reserved_paths_filters_and_native_load_dispatch) {
    for(const char* path:{"BroTracker/current.bttwork","BROTRACKER/PREVIOUS.BTTWORK","BroTracker/candidate0.bttwork",
        "BroTracker/current.bttwork.candidate","BroTracker/current.btsession.previous"})CHECK(!ValidBttSaveDestination(path,BTT_BACKING_DIRECTORY));
    CHECK(ValidBttTarget("BroTracker/user.btt",BTT_BACKING_DIRECTORY));CHECK(BttWorkLoadPath("BROTRACKER/CURRENT.BTTWORK"));
    FileBrowser browser;browser.Reset(FileBrowser::Content::Files);browser.ConfigureFilter(FileBrowser::Filter::Tune);browser.Begin("/BroTracker",9);
    WavBrowsePage page;std::strcpy(page.directory,"/BroTracker");page.count=3;page.scanned=3;page.done=true;
    std::strcpy(page.entries[0].name,"current.bttwork");std::strcpy(page.entries[1].name,"previous.bttwork");std::strcpy(page.entries[2].name,"user.btt");
    CHECK(browser.Accept(page));CHECK_EQ(browser.View().names,std::vector<std::string>({"..","user.btt"}));
    browser.ConfigureFilter(FileBrowser::Filter::Tune,true);CHECK_EQ(browser.View().names.size(),4u);
}
TEST_CASE(BttFixed_conflicts_and_failed_rotation_preserve_recoverable_files) {
    for(unsigned fault=0;fault<5;++fault) {
        Fixture f;
        if(fault==0)DeviceSd::files[kBttCurrentWork].bytes={1,2,3};
        if(fault==4)DeviceSd::files[kBttPreviousWork].bytes={1,2,3};
        CHECK(f.Begin());f.Ready();f.Commit();
        if(fault==0 || fault==4){CHECK(f.load->Busy());CHECK_EQ(DeviceSd::files[fault==0?kBttCurrentWork:kBttPreviousWork].bytes,std::vector<uint8_t>({1,2,3}));RestartSessionDevice(f);continue;}
        FinishPair(f);const auto old=DeviceSd::files[kBttCurrentWork].bytes;DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,15100);
        if(fault==1 || fault==3){DeviceSd::fail_rename=DeviceSd::rename_calls+1;DeviceSd::rename_failure_moves=fault==3;}
        else DeviceSd::fail_open_path=kBttCurrentWork;
        CHECK(f.Begin());f.Ready();f.Commit();CHECK(f.load->Busy());
        if(fault==1 || fault==3){CHECK_EQ(DeviceSd::files[fault==1?kBttCurrentWork:kBttPreviousWork].bytes,old);DeviceSd::fail_rename=0;RestartSessionDevice(f);}
        else {DeviceSd::fail_open_path.clear();CHECK_EQ(f.load->RetryBackingRelocation(true),btt::prototype::Code::Busy);FinishPair(f);CHECK_EQ(DeviceSd::files[kBttPreviousWork].bytes,old);}
    }
}
#endif
TEST_CASE(BttPrivate_repeated_LOAD_edits_exports_and_cancellation_converge_without_stale_owners) {
    Fixture f;
    for(unsigned cycle=0;cycle<6;++cycle) {
        CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);CHECK_EQ(PrivateFiles(),1u);
        for(unsigned edit=0;edit<4;++edit) {
            f.load->AcceptTempo(15000+edit*100);CHECK(f.load->AcquireBinaryExport(true));
            const auto bytes=CandidateBytes(f.load->AcceptedBacking());CHECK_EQ(f::Get(bytes.data()+20,4),f.load->AcceptedCrc());
            f.load->ExportLease().ReleaseBinary();DrainPrivate(f);CHECK_EQ(PrivateFiles(),2u);
        }
        CHECK(f.Begin());f.Turn();f.Turn();CHECK(f.load->Cancel());
        for(unsigned n=0;n<50 && f.load->Busy();++n)f.Turn();DrainPrivate(f);CHECK_EQ(PrivateFiles(),2u);
    }
}
TEST_CASE(BttPrivate_superseded_pin_retires_as_soon_as_reader_releases) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    f.load->AcceptTempo(15000);CHECK(f.load->AcquireBinaryExport(true));
    auto old=f.load->AcceptedBacking();const auto bytes=CandidateBytes(old);
    CHECK(!f.Begin());f.load->ExportLease().ReleaseBinary();
    f.load->AcceptTempo(15100);CHECK(!f.load->AcquireBinaryExport(true));
    CHECK(f.load->PrivateCleanupPending());CHECK_EQ(PrivateFiles(),3u);
    for(unsigned n=0;n<20;++n)f.Turn();CHECK(CandidateBytes(old)==bytes);CHECK_EQ(PrivateFiles(),3u);
    old.reset();DrainPrivate(f);CHECK_EQ(PrivateFiles(),2u);
    CHECK(f.load->AcquireBinaryExport(true));f.load->ExportLease().ReleaseBinary();
}
TEST_CASE(BttPrivate_checked_scan_close_remove_and_read_failures_require_explicit_retry) {
    for(unsigned fault=0;fault<4;++fault) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();const auto original=DeviceSd::files["/Tunes/test.btt"].bytes;
        const auto path=Historical();DeviceSd::files[path].bytes=original;
        if(fault==0)DeviceSd::fail_close_path=path;
        if(fault==1)DeviceSd::fail_remove_path=path;
        if(fault==2)DeviceSd::fail_read_path=BTT_BACKING_DIRECTORY;
        if(fault==3)DeviceSd::fail_open_path=path;
        for(unsigned n=0;n<100 && f.load->PrivateCleanupCode()!=btt::prototype::Code::Io;++n)f.Turn();
        CHECK_EQ(f.load->PrivateCleanupCode(),btt::prototype::Code::Io);CHECK(f.load->PrivateCleanupPending());
        CHECK(DeviceSd::files[path].bytes==original);CHECK(CandidateBytes(f.load->AcceptedBacking())==original);
        const auto removes=DeviceSd::removed,opens=DeviceSd::open_calls;
        for(unsigned n=0;n<10;++n)f.Turn();CHECK_EQ(DeviceSd::removed,removes);CHECK_EQ(DeviceSd::open_calls,opens);
        CHECK(!f.load->RetryPrivateCleanup(false));
        DeviceSd::fail_close_path.clear();DeviceSd::fail_remove_path.clear();DeviceSd::fail_read_path.clear();DeviceSd::fail_open_path.clear();
        CHECK(f.load->RetryPrivateCleanup(true));DrainPrivate(f);CHECK(!DeviceSd::files.count(path));CHECK_EQ(PrivateFiles(),1u);
    }
}
TEST_CASE(BttPrivate_restart_selects_valid_session_before_deleting_siblings_or_private_history) {
    for(unsigned previous=0;previous<3;++previous) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
        CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto session=DeviceSd::files[kSessionPath].bytes;
        DeviceSd::files[kSessionPreviousPath].bytes=session;DeviceSd::files[kSessionCandidatePath].bytes={1,2,3};
        if(previous==1)DeviceSd::files[kSessionPath].bytes.back()^=1;
        if(previous==2)DeviceSd::files.erase(kSessionPath);
        DeviceSd::files[Historical()].bytes=Tune();RestartSessionDevice(f);WorkingSession restored;
        CHECK_EQ(RestoreEither(f,restored),PatternFileResult::BackupRetained);DrainPrivate(f);
        CHECK(DeviceSd::files[kSessionPath].bytes==session);CHECK(!DeviceSd::files.count(kSessionPreviousPath));
        CHECK(!DeviceSd::files.count(kSessionCandidatePath));CHECK(!DeviceSd::files.count(Historical()));CHECK_EQ(PrivateFiles(),1u);
    }
}
TEST_CASE(BttPrivate_session_recovery_failures_preserve_authority_and_block_sweeping) {
    for(unsigned fault=0;fault<4;++fault) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
        CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto session=DeviceSd::files[kSessionPath].bytes;
        DeviceSd::files[kSessionCandidatePath].bytes=session;DeviceSd::files[Historical()].bytes=Tune();
        RestartSessionDevice(f);WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::BackupRetained);
        if(fault==0)DeviceSd::fail_remove_path=kSessionCandidatePath;
        if(fault==1)DeviceSd::fail_close_path=kSessionCandidatePath;
        if(fault==2)DeviceSd::fail_exists_path=kSessionCandidatePath;
        if(fault==3)DeviceSd::fail_open_path=kSessionCandidatePath;
        for(unsigned n=0;n<10 && f.load->PrivateCleanupCode()!=btt::prototype::Code::Io;++n)f.Turn();
        CHECK_EQ(f.load->PrivateCleanupCode(),btt::prototype::Code::Io);
        CHECK(DeviceSd::files[kSessionPath].bytes==session);CHECK(DeviceSd::files.count(Historical()));
        CHECK(DeviceSd::files[kSessionCandidatePath].bytes==session);
        DeviceSd::fail_remove_path.clear();DeviceSd::fail_close_path.clear();DeviceSd::fail_exists_path.clear();DeviceSd::fail_open_path.clear();
        if(fault!=1){CHECK(f.load->RetryPrivateCleanup(true));DrainPrivate(f);CHECK_EQ(PrivateFiles(),1u);}
        else { // Existing session close uncertainty remains latched until restart.
            CHECK(f.load->RetryPrivateCleanup(true));f.Turn();CHECK_EQ(f.load->PrivateCleanupCode(),btt::prototype::Code::Io);
            RestartSessionDevice(f);CHECK_EQ(RestoreEither(f,restored),PatternFileResult::BackupRetained);DrainPrivate(f);
        }
    }
}
TEST_CASE(BttPrivate_recovery_rename_failure_and_exfat_primary_records) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto session=DeviceSd::files[kSessionPath].bytes;
    DeviceSd::files[kSessionPreviousPath].bytes=session;DeviceSd::files.erase(kSessionPath);
    DeviceSd::files[Historical()].bytes=Tune();RestartSessionDevice(f);WorkingSession restored;
    CHECK_EQ(RestoreEither(f,restored),PatternFileResult::BackupRetained);
    DeviceSd::fail_rename=DeviceSd::rename_calls+1;f.Turn();
    CHECK_EQ(f.load->PrivateCleanupCode(),btt::prototype::Code::Io);
    CHECK(!DeviceSd::files.count(kSessionPath));CHECK(DeviceSd::files[kSessionPreviousPath].bytes==session);
    CHECK(DeviceSd::files.count(Historical()));DeviceSd::fail_rename=0;
    CHECK(f.load->RetryPrivateCleanup(true));DeviceSd::fat_type=64;DrainPrivate(f);
    CHECK(DeviceSd::files[kSessionPath].bytes==session);CHECK_EQ(PrivateFiles(),1u);
    DeviceSd::fat_type=32;
}
TEST_CASE(BttPrivate_ambiguous_canonical_read_never_authorizes_recovery_deletion) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto session=DeviceSd::files[kSessionPath].bytes;
    DeviceSd::files[kSessionPreviousPath].bytes=session;DeviceSd::files[Historical()].bytes=Tune();
    RestartSessionDevice(f);DeviceSd::fail_read_path=kSessionPath;WorkingSession restored;
    CHECK_EQ(RestoreEither(f,restored),PatternFileResult::BackupRetained);f.Turn();
    CHECK_EQ(f.load->PrivateCleanupCode(),btt::prototype::Code::Io);
    CHECK(DeviceSd::files[kSessionPath].bytes==session);CHECK(DeviceSd::files[kSessionPreviousPath].bytes==session);
    CHECK(DeviceSd::files.count(Historical()));DeviceSd::fail_read_path.clear();
    CHECK(f.load->RetryPrivateCleanup(true));f.Turn();CHECK_EQ(f.load->PrivateCleanupCode(),btt::prototype::Code::Io);
    RestartSessionDevice(f);CHECK_EQ(RestoreEither(f,restored),PatternFileResult::BackupRetained);DrainPrivate(f);
}
TEST_CASE(BttPrivate_checkpoint_before_recovery_drain_preserves_selected_authority) {
    for(bool previous:{false,true}) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
        CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);
        const auto session=DeviceSd::files[kSessionPath].bytes;
        DeviceSd::files[kSessionPreviousPath].bytes=session;DeviceSd::files[kSessionCandidatePath].bytes={1,2,3};
        if(previous)DeviceSd::files[kSessionPath].bytes.back()^=1;
        RestartSessionDevice(f);WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::BackupRetained);
        f.load->AcceptTempo(14900); // Would invalidate lineage and snapshot before the old sibling check.
        restored.lineage[0]=0;restored.lineage_persisted=true;const auto before=restored;
        const auto files=DeviceSd::files;const auto creates=DeviceSd::created,opens=DeviceSd::open_calls,removes=DeviceSd::removed,renames=DeviceSd::rename_calls;
        const auto generation=f.load->SessionGeneration();const auto accepted=f.load->AcceptedBacking()->identity();
        CHECK_EQ(f.load->Checkpoint(restored,true),PatternFileResult::Busy);
        CHECK_EQ(DeviceSd::created,creates);CHECK_EQ(DeviceSd::open_calls,opens);CHECK_EQ(DeviceSd::removed,removes);CHECK_EQ(DeviceSd::rename_calls,renames);
        CHECK_EQ(DeviceSd::files.size(),files.size());for(const auto& item:files)CHECK(DeviceSd::files[item.first].bytes==item.second.bytes);
        CHECK_EQ(restored.lineage_persisted,before.lineage_persisted);CHECK_EQ(std::string(restored.lineage),std::string(before.lineage));
        CHECK_EQ(restored.view.row,before.view.row);CHECK_EQ(restored.view.channel,before.view.channel);CHECK_EQ(restored.view.field,before.view.field);CHECK_EQ(restored.view.header,before.view.header);CHECK_EQ(restored.mute_mask,before.mute_mask);
        CHECK_EQ(f.load->SessionGeneration(),generation);CHECK_EQ(f.load->AcceptedBacking()->identity(),accepted);
        DrainPrivate(f);CHECK(DeviceSd::files[kSessionPath].bytes==session);
        CHECK_EQ(f.load->Checkpoint(restored,true),PatternFileResult::Ok);CHECK(restored.lineage_persisted);
        CHECK_EQ(f.load->SessionGeneration(),f.load->MusicalGeneration());DrainPrivate(f);
    }
}
TEST_CASE(BttPrivate_direct_session_checkpoint_defers_selected_recovery_without_masking_uncertainty) {
    for(bool previous:{false,true}) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
        CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);const auto bytes=DeviceSd::files[kSessionPath].bytes;
        DeviceSd::files[kSessionPreviousPath].bytes=bytes;DeviceSd::files[kSessionCandidatePath].bytes={1,2,3};
        if(previous)DeviceSd::files[kSessionPath].bytes.back()^=1;
        SdBttSession session;BttSessionInfo info;btt::Document source,comparison;btt::Workspace work;
        CHECK_EQ(session.Open(previous?kSessionPreviousPath:kSessionPath,info,source,work),PatternFileResult::Ok);
        source.backing.reset();CHECK(session.FinishRead());session.RecoverSelected(previous,previous);
        CHECK_EQ(btt::Validate(f.load->AcceptedBacking(),source,work),btt::Result::Ok);
        const auto files=DeviceSd::files;const auto creates=DeviceSd::created,opens=DeviceSd::open_calls,removes=DeviceSd::removed,renames=DeviceSd::rename_calls;
        CHECK_EQ(session.Checkpoint(source,info,comparison,work),PatternFileResult::Busy);CHECK(session.RecoveryPending());
        CHECK_EQ(DeviceSd::created,creates);CHECK_EQ(DeviceSd::open_calls,opens);CHECK_EQ(DeviceSd::removed,removes);CHECK_EQ(DeviceSd::rename_calls,renames);
        for(const auto& item:files)CHECK(DeviceSd::files[item.first].bytes==item.second.bytes);
        for(unsigned n=0;n<8 && session.RecoveryPending();++n)CHECK(session.RecoveryStep()!=btt::prototype::Code::Io);
        CHECK(!session.RecoveryPending());CHECK(DeviceSd::files[kSessionPath].bytes==bytes);
        CHECK_EQ(session.Checkpoint(source,info,comparison,work),PatternFileResult::Ok);
        DeviceSd::fail_close_path=kSessionCandidatePath;
        CHECK_EQ(session.Checkpoint(source,info,comparison,work),PatternFileResult::RecoveryRequired);CHECK(session.uncertain());
        DeviceSd::fail_close_path.clear();const auto uncertain_opens=DeviceSd::open_calls;
        CHECK_EQ(session.Checkpoint(source,info,comparison,work),PatternFileResult::RecoveryRequired);CHECK(session.uncertain());CHECK_EQ(DeviceSd::open_calls,uncertain_opens);
    }
}

namespace {
// Actual application serial owner + actual device bulk endpoint, sharing the
// existing restart/SD/editor fixture. No alternate host transfer implementation.
struct BtxLoadPeer final:SerialTransport,ProductionBulkLink::Routing,bulk::Transport,bulk::Clock,btt::CurrentBttDownload::Provider {
    RealtimePattern import_source;PatternSnapshotSender import_sender{import_source,12500};bool hold_pattern_read=false;
    RealtimePattern pattern_export_scratch;SdPatternFiles pattern_backend;PatternFileStore<SdPatternFiles> pattern_store;
    WorkingSession handoff_metadata=SessionMetadata();
    SessionSaveSchedule handoff_schedule;unsigned handoff_private_waits=0;
    bool hold_commit_report=false;std::string held_commit_report,committed_context;
    std::vector<std::string> browser_files;bool hold_browser_pages=false;std::string held_browser_page;
    unsigned map_busy=0,context_busy=0;
    unsigned host_wire_bytes=0, device_wire_bytes=0, dispatched_commands=0;
    Fixture& f;ExportPeer ascii;
    UsbPatternTargetState contextual_targets;
    bool contextual_cap=false, reject_target=false, drop_context_commit=false;
    void TargetState() {
        const auto& usb=contextual_targets;
        const auto& p=ascii.metadata;
        const auto& pending=usb.accepted;
        ascii.rx+="BTTARGET1 STATE 1 "+std::to_string(usb.active_context)+" "+std::to_string(usb.active_pattern)+" "+
            std::to_string(p.published_id)+" "+std::to_string(p.working_id)+" "+std::to_string(p.pending_id)+" "+
            std::to_string(pending.request)+" "+std::to_string(pending.pattern)+" "+std::to_string(pending.entry)+" "+
            std::to_string(f.publication.NextIdentity())+" "+std::to_string(unsigned(usb.contextual_only))+"\n";
    }
    bool ContextCommand(const std::string& line) {
        if(!contextual_cap) return false;
        if(line=="BTTARGET1 OPEN 1 "+reported_boot) {TargetState();return true;}
        if(line=="BTTARGET1 GET 1") {TargetState();ascii.rx+=ascii.commit_notice;return true;}
        uint32_t query=0;
        if(SnapshotFields(line.data(),line.size(),"BTTARGET1 GET 1 ",&query,1)) {
            UsbPatternTargetState::Receipt receipt;
            const auto outcome=contextual_targets.QueryReceipt(query,receipt);
            if(outcome==UsbPatternTargetState::Query::Committed) ascii.rx+=ascii.commit_notice;
            else if(outcome==UsbPatternTargetState::Query::ReceiptOnly)
                ascii.TargetReply(receipt.WirePhase(),receipt.target,receipt.replacement_id);
            else ascii.TargetReply("UNKNOWN",{query});
            return true;
        }
        UsbTargetMessage target;
        if(ParseUsbTarget(line.data(),line.size(),target)) {
            ascii.commands.push_back(line);
            auto& usb=contextual_targets;
            const auto part=target.publication.kind;
            if(part==PublicationKind::Begin) usb.incoming=target.target;
            const auto result=f.publication.Accept(target.publication,now);
            if(part==PublicationKind::Begin && result==PublicationStatus::Receiving)
                ascii.TargetReply("RECEIVING",usb.incoming);
            if(result==PublicationStatus::Ready) {
                CHECK(f.publication.Freeze());
                const auto source=f.control.CapturePreparation();
                auto plan=VariableRatePatternPlayer::Prepare(source.playback,VariableRatePatternPlayer::PreparationKind::Target,
                    *f.publication.Frozen(),f.load->bindings(),&ascii.metadata.working,nullptr,
                    usb.accepted.request?&ascii.target_storage:nullptr,usb.incoming.entry);
                ascii.TargetReply("SUBMITTED",usb.incoming);
                if(reject_target) {
                    const PatternAppliedRequest rejected{PatternRequest::Target,PatternPlayerStatus::InvalidTransportState,
                        usb.incoming.request};
                    CHECK(usb.Complete(rejected,f.publication,ascii.target_storage,ascii.metadata));
                    ascii.TargetReply(usb.latest.WirePhase(),usb.latest.target);
                } else {
                    CHECK_EQ(f.control.SubmitPrepared(plan,usb.incoming.request),PatternRequestStatus::Accepted);
                    ascii.Advance();
                }
            }
            return true;
        }
        if(line.rfind("BTPREVIEW2 ",0)==0) {
            ascii.commands.push_back(line);
            auto plain=line;auto length=plain.size();uint32_t context=0;
            CHECK(UnwrapContextualPreview(plain.data(),length,context));
            plain.resize(length);
            CHECK_EQ(context,contextual_targets.active_context);
            if(drop_context_commit && plain.rfind("BTPREVIEW1 COMMIT ",0)==0) return true;
            const auto offset=ascii.rx.size();
            CHECK(ascii.EditCommand(plain));
            ascii.WrapPreview(offset,context);
            return true;
        }
        return false;
    }
    void AdvanceContext(unsigned frames=0) {
        const auto from=ascii.rx.size();const auto context=contextual_targets.active_context;
        ascii.Advance(frames);ascii.WrapPreview(from,context);
    }
    void OfferContextPosition() {
        const auto snapshot=f.control.Snapshot();
        const auto& p=snapshot.position;
        PatternTelemetrySender sender;
        sender.Offer({snapshot.running,p.valid,p.absolute_tick,p.pattern_row,p.loop_index,
            snapshot.active_rows,snapshot.active_channels,
            snapshot.transport==PatternTransportState::Paused,2,contextual_targets.contextual_only});
        std::size_t size=0;
        const auto* bytes=sender.Data(size);
        if(size) ascii.rx.append(bytes,size);
        CHECK(size!=0u);
    }
    bulk::Buffers buffers;bulk::TextStorage text;btt::CurrentBttDownload endpoint{*this};
    struct UploadStorage final:btt::VerifiedBttUpload::Storage {
        BtxLoadPeer& p;
        explicit UploadStorage(BtxLoadPeer& peer):p(peer){}
        bool Ready()override{
#ifdef BTT_RAM_SESSION
            if(Owned() && p.f.load->DirectDescriptor().path.data[0]=='C')
                return ContextReady(p.f.load->DirectDescriptor());
            if(p.contextual_targets.contextual_only)return false;
#endif
            return Stopped();
        }
        bool Stopped()const{return !p.force_playing && !p.force_paused && p.f.control.StorageReady();}
#ifdef BTT_RAM_SESSION
        bool ContextReady(const bulk::Descriptor& d)const {
            const auto* path=d.path.data;
            const auto status=p.f.control.Snapshot();
            return Stopped() && d.path.size==329 && status.mute_mask==path[33] &&
                p.contextual_targets.MatchesCheckpoint(status,PatternFileU32(path+1),PatternFileU32(path+21),PatternFileU32(path+325));
        }
#endif
        bool Begin()override{return p.f.load->BeginUpload(Ready());}
#ifdef BTT_RAM_SESSION
        bool Begin(const bulk::Descriptor& d)override{return p.f.load->BeginDirect(d,d.path.data[0]=='C'?ContextReady(d):Ready());}
#endif
        int Write(uint32_t at,const uint8_t* b,unsigned n)override{return p.f.load->WriteUpload(at,b,n);}
        bool Seal()override{return p.f.load->SealUpload();}
        bool RawStep(uint32_t at,unsigned n,uint32_t& crc)override{return p.f.load->RawUploadStep(at,n,crc);}
        bool Validate(uint32_t n,uint32_t crc)override{return p.f.load->ValidateUpload(n,crc);}
        void Release()override{p.f.load->ReleaseUpload();}
        bool Owned()const override{return p.f.load->UploadOwned();}
        uint32_t Micros()override{return 0;}
        bool CanCommit()const override{
#ifdef BTT_RAM_SESSION
            return p.f.load->DirectCommitReady();
#else
            return p.f.load->NamedBound();
#endif
        }
        bulk::Outcome Commit()override{
#ifdef BTT_RAM_SESSION
            const auto result=Ready()?p.f.load->CommitDirect(&p.handoff_metadata):bulk::Outcome::Failed;
            if(result==bulk::Outcome::Ok)p.committed_context=p.f.load->active_path();
            return result;
#else
            return p.f.load->CommitNamed(Ready());
#endif
        }
    } upload_storage{*this};
    btt::VerifiedBttUpload upload{upload_storage};
    ProductionBulkLink owner{buffers,text,*this,&endpoint,&upload};
    std::vector<uint8_t> in,out,fault_frame;bulk::Decoder fault_decoder;std::string partial;uint32_t now=1,generation=1;
    bool upload_cap=true,upload_corrupt=false,upload_truncate=false,upload_faulted=false,write_stall=false,output_stall=false;
    bool target_cap=true,commit_cap=true;
    std::function<void()> save_service_hook;
    unsigned device_write_limit=UINT32_MAX;
    bool async_completion=false;unsigned async_pending=0;
    std::vector<uint8_t> upload_frame;
    bulk::Decoder upload_decoder;std::array<uint8_t,576> upload_decoded{};
    bool loading=false,advertise=true,corrupt=false,corrupted=false,corrupt_document=false,drop=false,stall=false,fail_allocation=false,stall_after_data=false,reject_tempo=false;
    bool context_cap=false,change_once=false,change_always=false,force_playing=false,force_paused=false;
    bool missing_private=false,state_only_private=false,reject_private=false,late_state=false,missing_context=false;unsigned private_queries=0,busy_private=0,rejected_reads=0;
    unsigned context_queries=0,acquires=0;std::vector<std::string> discovery_replies;
    unsigned gap_reads=0,missing_ends=0;std::vector<unsigned> audit_read_ids;
    bool boot_cap=false,current_cap=false,startup_gaps=false;
    enum class CurrentFault { None, Race, Drop, Replay, WrongIds };
    CurrentFault current_fault=CurrentFault::None;
    unsigned current_queries=0;
    std::string first_current_receipt;
    enum class BootFault { None, Stale, Missing, ExplicitReceipt, StaleRecheck, BadDigest };
    BootFault boot_fault=BootFault::None;
    unsigned boot_queries=0,framed_baseline_reads=0;
    bool digest_cap=false,wrong_digest=false,wrong_identity=false,change_digest_tempo=false;
    unsigned digest_queries=0,lost_digest_receipts=0;bool drop_apply_notice=false;
    std::string list_name="ordinary.btt";
    bool reject_mute=false,reject_visit=false,hold_visit=false;unsigned live_visit=0;
    std::string reported_boot=export_boot;
#ifdef BTT_RAM_SESSION
    bool retained_sample_cap=false,reject_sample=false;
    LiveInstrumentVisit retained_visit;
    LiveInstrumentVisit::ProcessIdentity retained_process{};
#endif
    explicit BtxLoadPeer(Fixture& fixture):f(fixture),ascii(fixture){ascii.EnableEditing();}
    bool Open(FILE*,const char*)override{if(!ascii.healthy)return false;owner.Observe(true,generation);return true;}
    void Close()override{owner.Observe(false,generation);++generation;in.clear();out.clear();fault_frame.clear();fault_decoder.Reset();partial.clear();ascii.Close();}
    bool Healthy()override{return ascii.healthy;}
    const char* Error()const override{return "application test disconnect";}
    uint32_t Micros()override{return 0;}
    bool Acquire()override{++acquires;if(drop){ascii.healthy=false;return false;}const auto result=f.load->AcquireBinaryExport(true);if(result && fail_allocation)fail_btx_allocation_size=f.load->AcceptedBacking()->size();return result;}
    btt::Export& Lease()override{return f.load->ExportLease();}
    bool CommandRoom()const override{return true;}
    void Reply(const char* s)override{ascii.rx+=s;}
    void Stop()override{force_playing=force_paused=false;ascii.Dispatch("BTTEST1 STOP");}
    void CancelAudition(uint32_t)override{}
    void Command(bulk::Bytes b)override{Dispatch(std::string(reinterpret_cast<const char*>(b.data),b.size));}
    int Read(uint8_t* p,unsigned n)override {n=std::min(n,unsigned(in.size()));if(n)std::memcpy(p,in.data(),n);in.erase(in.begin(),in.begin()+n);return int(n);}
    int Write(const uint8_t* p,unsigned n)override {
        if(output_stall)return 0;
        n=std::min(n,device_write_limit);
        if(!owner.Framed() || (!(corrupt && !corrupted) && !stall_after_data && fault_frame.empty())){
            out.insert(out.end(),p,p+n);return int(n);
        }
        // Native writes may split a frame anywhere. Hold only this test wire's
        // frame until its delimiter so corruption always targets DATA CRC,
        // never a subsequent TEXT frame or a discarded partial decoder.
        uint8_t decoded[576];
        for(unsigned i=0;i<n;++i){
            fault_frame.push_back(p[i]);const auto event=fault_decoder.Feed(p[i],decoded);
            if(event==bulk::Decoder::Event::Frame){
                if(bulk::ReadHeader(decoded).kind==bulk::Kind::Data){
                    if(stall_after_data){stall=true;stall_after_data=false;}
                    else if(corrupt && !corrupted){
                        if(corrupt_document){
                            const auto header=bulk::ReadHeader(decoded);CHECK(header.length>0);decoded[48]^=1;
                            uint8_t encoded[576];const auto size=bulk::Encode(header,bulk::Payload::Span({decoded+48,header.length}),encoded,sizeof(encoded));
                            CHECK(size);fault_frame.assign(encoded,encoded+size);
                        }else {CHECK(fault_frame.size()>1);auto& byte=fault_frame[fault_frame.size()-2];byte=byte==1?2:1;}
                        corrupted=true;
                    }
                }
                out.insert(out.end(),fault_frame.begin(),fault_frame.end());fault_frame.clear();
            }
        }
        return int(n);
    }
    void Status(bool include_private=true){char line[192];std::snprintf(line,sizeof(line),"BTBTT1 STATE 1 %u %s %u %u %u %u\nBTBTT1 PRIVATE 1 %u %u %u\n",
        unsigned(f.load->phase()),f.load->reason(),f.load->pattern_id(),f.load->tempo(),f.load->omitted(),unsigned(f.load->RetainsTune()),unsigned(f.load->PrivateCleanupCode()),unsigned(f.load->PrivateCleanupPending()),f.load->PrivateRetainedCount());
        if(!include_private){auto* end=std::strchr(line,'\n');CHECK(end);if(end)end[1]=0;}
        ascii.rx+=line;}
    void Discovery(bool hello){
#ifndef BTT_RAM_SESSION
        if(hello && upload_cap)ascii.rx+="BTBULK1 UPLOADCAP 1 1 candidate verified\n";
#endif
        // Supported subset of production QueueStatus: CAP before associated data;
        // BTT STATE and saved VIEW only on HELLO; PRIVATE never on this route.
        const auto start=ascii.rx.size();
        if(hello)ascii.rx+="BTAUDIO1 CAP 1\n";
        ascii.rx+=std::string("BTTEST1 STATE ")+(force_playing?"PLAYING":force_paused?"PAUSED":"IDLE")+"\n";
        if(hello)ascii.rx+="BTDEVICE1 CAP 1\nBTBULK1 CAP 1 512 4\nBTBULK1 DOWNLOADCAP 1 1 current\nBTBTT1 CONTEXTCAP 1\nBTBTT1 LOADCAP 1\nBTBTT1 NEWCAP 1\n";
        ascii.rx+="BTDEVICE1 FACTS 1 17681760 "+reported_boot+" initialized bridge\n";
#ifdef BTT_RAM_SESSION
        if(hello && upload_cap)Reply("BTBULK1 DIRECTCAP 1\nBTBTT1 PIMPORTCAP 1\n");
        if(hello && upload_cap && contextual_cap)Reply("BTBULK1 CONTEXTSESSION 1\n");
        if(hello && retained_sample_cap)Reply("BTINS1 RETAINEDCAP 1\nBTINS1 COLLECTIONCAP 1\n");
#endif
        if(hello && target_cap)Reply("BTBTT1 TARGETCAP 1\n");
        if(hello && commit_cap) {
            Reply("BTBTT1 PEXPORTCAP 1\n");
#ifndef BTT_RAM_SESSION
            Reply("BTBTT1 HANDOFFCAP 1\nBTBTT1 COMMITCAP 1 scoped\n");
#endif
        }
        if(hello)ascii.rx+="BTMUTE1 CAP 1\nBTINS1 LIVEEDITCAP 1\n";
        if(hello && contextual_cap)Reply("BTTARGET1 CAP 1\n");
        if(hello && digest_cap)Reply("BTBTT1 DIGESTCAP 1\n");
        if(hello && boot_cap)Reply("BTBTT1 BOOTCAP 1\n");
        if(hello && current_cap)Reply("BTBTT1 CURRENTCAP 1\n");
#ifdef BTT_RAM_SESSION
        if(hello) {
            ascii.rx+="BTSESSION1 LINEAGE 1 "+std::to_string(unsigned(handoff_metadata.lineage_persisted))+" "+(handoff_metadata.lineage[0]?handoff_metadata.lineage:"-")+"\n";
        }
#endif
        MuteState();
        ascii.rx+="BTPATTERN1 POS 2 "+std::to_string(force_playing?1:force_paused?2:0)+" 0 0 0 0 "+std::to_string(f.control.Snapshot().active_rows)+" "+std::to_string(f.control.Snapshot().active_channels)+"\n";
        if(hello){
            ascii.rx+="BTPATTERN1 SNAPCAP 2\nBTPATTERN1 TRANSPORTCAP 1\nBTPUBLISH1 CAP 1\nBTPREVIEW1 CAP 1\nBTPREVIEW1 DELTACAP 1\nBTSTORE1 CAP 1\nBTSTORE1 SESSIONCAP 2\nBTSESSION1 CAP 1\nBTSESSION1 VIEW 1 1 1 0 0\nBTSTORE1 READYCAP 1\nBTSTORE1 LISTCAP 1\nBTSTORE1 BROWSECAP 1\nBTSTORE1 PATTERNPATHCAP 1\nBTPATH1 CAP 1 255 8192\n";
            if(!late_state)Status(false);
            ascii.rx+="BTTEMPO1 CAP 1\nBTPUBLISH1 TEMPOCAP 2\n";
        }
        ascii.EditCommand("BTTEMPO1 GET 1");
        ascii.rx+="BTPREVIEW1 NEXT 1 "+std::to_string(ascii.preview.NextIdentity())+"\nBTPREVIEW1 STATE 1 "+std::to_string(ascii.metadata.published_id)+" "+std::to_string(ascii.metadata.working_id)+" "+std::to_string(ascii.metadata.pending_id)+"\nBTPUBLISH1 NEXT 1 "+std::to_string(f.publication.NextIdentity())+"\n";
        discovery_replies.push_back(ascii.rx.substr(start));
    }
    void MuteState(){const auto state=f.control.Snapshot();ascii.rx+="BTMUTE1 STATE 1 "+std::to_string(state.applied_mute_id)+" "+std::to_string(state.next_mute_id)+" "+std::to_string(state.mute_mask)+"\n";}
    void Dispatch(const std::string& line){
        ++dispatched_commands;
        if(ContextCommand(line))return;
        if(contextual_cap && (line=="BTTEST1 START" || line=="BTTEST1 CONTINUE" || line=="BTTEST1 PAUSE" || line=="BTTEST1 STOP")) {
            force_playing=line=="BTTEST1 START" || line=="BTTEST1 CONTINUE";
            force_paused=line=="BTTEST1 PAUSE";
            ascii.Dispatch(line);
            return;
        }
        {uint32_t id;if(SnapshotFields(line.data(),line.size(),"BTBTT1 PREADCANCEL 1 ",&id,1)) {
            ascii.commands.push_back(line);import_sender.CancelWindow(id);return;
        }}
        {uint32_t f[2];if(SnapshotFields(line.data(),line.size(),"BTBTT1 PREADNEXT 1 ",f,2)) {
            ascii.commands.push_back(line);CHECK(import_sender.Continue(f[0],f[1],now));return;
        }}
        {uint32_t id;char path[256];if(ParsePatternRead(line,id,path,sizeof(path))) {
            ascii.commands.push_back(line);if(hold_pattern_read)return;
            Reply("BTPATTERN1 POS 2 0 0 0 0 0 32 8\nBTPATTERN1 BEGIN 2 99999 32 8 12500 256\n");
            pattern_backend.ready=true;uint32_t bpm;
            auto result=pattern_store.LoadRelative(pattern_backend,path,import_source,bpm);
            if(result==PatternFileResult::Ok){import_sender.SetTempo(bpm);CHECK(import_sender.Begin(id,now,2,false,16));}
            else Reply(("BTBTT1 PREADERROR 1 "+std::to_string(id)+" "+PatternFileResultName(result)+"\n").c_str());
            return;
        }}
        {char reply[kPathProtocolCapacity];if(f.load->PatternAdoptCommand(line,upload.Describe(),upload.Verified(),
            !force_playing && !force_paused && f.control.StorageReady(),reply,sizeof(reply))) {
            ascii.commands.push_back(line);if(reply[0])Reply(reply);return;
        }}
        if(context_busy && line=="BTBTT1 CONTEXT 1") {
            --context_busy;ascii.commands.push_back(line);Reply("BTTEST1 ERROR command-busy\n");return;
        }
        if(map_busy && line.rfind("BTBTT1 MAP 1 ",0)==0) {
            --map_busy;ascii.commands.push_back(line);Reply("BTTEST1 ERROR command-busy\n");return;
        }
        {char reply[kPathProtocolCapacity];pattern_backend.ready=true;
            if(f.load->PatternExportCommand(line,owner.State().Operation(),upload.Describe(),upload.Verified(),
                !force_playing && !force_paused && f.control.StorageReady(),pattern_export_scratch,this,
                [](void* ptr,const char* path,const RealtimePattern& p,uint32_t bpm){auto& peer=*static_cast<BtxLoadPeer*>(ptr);return peer.pattern_store.SaveRelative(peer.pattern_backend,path,p,bpm);},
                reply,sizeof(reply))){ascii.commands.push_back(line);Reply(reply);return;}
        }
        {char reply[kPathProtocolCapacity];if(f.load->HandoffCommand(line,!force_playing && !force_paused && f.control.StorageReady(),reply,sizeof(reply))) {
            ascii.commands.push_back(line);if(reply[0])Reply(reply);return;
        }}
        {char reply[kPathProtocolCapacity];if(f.load->BindNamed(line,owner.State().Operation(),upload.Describe(),upload.Verified(),
            !force_playing && !force_paused && f.control.StorageReady(),reply,sizeof(reply))){Reply(reply);return;}}
        {char reply[kPathProtocolCapacity];if(f.load->TargetCommand(line,!force_playing && !force_paused && f.control.StorageReady(),reply,sizeof(reply))){
            ascii.commands.push_back(line);if(reply[0])Reply(reply);return;
        }}
        if(context_cap && (line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS")){
            ascii.commands.push_back(line);Discovery(line=="BTTEST1 HELLO");return;
        }
        unsigned snapshot_id=0,version=0;
        if(context_cap && late_state && ParseSnapshotRequest(line.data(),line.size(),snapshot_id,version)){
            ascii.commands.push_back(line);late_state=false;++rejected_reads;Status(false);
            Reply("BTBTT1 ERROR retained-tune-or-load-busy\n");return;
        }
        if(line=="BTBTT1 CONTEXT 1"){
            ascii.commands.push_back(line);++context_queries;if(missing_context)return;
            if(context_queries>=2 && (change_always || (change_once && context_queries==2))) {
                auto edited=f.readback;edited.cells[0][0].note=60+context_queries;
                CHECK(f.load->AcceptEdits(edited));f.readback=edited;ascii.metadata.working=edited;
            }
            char token[kPathProtocolCapacity];CHECK(EncodePathToken(f.load->active_path(),token,sizeof(token)));
            ascii.rx+="BTBTT1 CONTEXT 1 "+std::to_string(f.load->MusicalGeneration())+" "+std::to_string(f.load->AcceptedPattern())+" "+token+"\n";
            return;
        }
        if(line=="BTMUTE1 GET 1"){MuteState();return;}
#ifdef BTT_RAM_SESSION
        if(retained_sample_cap) {
            std::uint32_t fields[6]{};
            const bool begin=SnapshotFields(line.data(),line.size(),"BTINS1 VISIT BEGIN ",fields,6);
            const bool end=!begin && SnapshotFields(line.data(),line.size(),"BTINS1 VISIT END ",fields,6);
            if((begin || end) && fields[0]==2) {
                ascii.commands.push_back(line);
                const LiveInstrumentVisit::ProcessIdentity process{fields[2],fields[3],fields[4],fields[5]};
                bool ok=false;
                if(begin) {
                    ok=retained_visit.Begin(fields[1],f.definitions,f.bindings,process);
                    if(ok)retained_process=process;
                }else {
                    const bool changed=retained_visit.Edited(0);
                    ok=retained_visit.End(fields[1],process);
                    if(ok && changed)f.load->AcceptInstrumentEdit();
                }
                ascii.rx+="BTINS1 VISIT "+std::string(ok?(begin?"READY":"ENDED"):"BUSY")+" 1 "+std::to_string(fields[1])+"\n";
                return;
            }
            if(line=="BTINS1 COLLECTION GET 1") {
                ascii.rx+="BTINS1 COLLECTION STATE 1 "+std::to_string(f.definitions.Count())+"\n";return;
            }
            auto& player=f.control.OutputPlayer().MidiPlayer();
            auto install=[&](const VariableRateSampleBinding& binding){return player.ReplaceLiveInstrumentBinding(binding);};
            InstrumentDefineRequest request;
            if(ParseInstrumentEdit(line.data(),line.size(),request)) {
                ascii.commands.push_back(line);
                unsigned result=4;
                VariableRateSampleBinding prepared;
                prepared.type=InstrumentType::Sample;
                if(!reject_sample && retained_visit.OwnedBy(retained_process) &&
                   f.producer.PreparePath(request.resource,prepared.sample)==InstrumentAvailability::Ready) {
                    result=ReplaceInstrumentDefinition(f.definitions,f.bindings,request,prepared,true,install);
                    if(!result)retained_visit.MarkEdited(request.expected);
                    f.producer.Publish(player);
                }
                char reply[128];FormatLiveInstrumentReply(reply,request.request,result,f.definitions,request.expected);
                Reply(reply);return;
            }
            if(SnapshotFields(line.data(),line.size(),"BTINS1 RESTORE ",fields,3) && fields[0]==1) {
                ascii.commands.push_back(line);
                const auto result=retained_visit.Restore(fields[2],f.definitions,f.bindings,
                    [&](unsigned slot,const VariableRateSampleBinding* binding){
                        return binding?install(*binding):player.RemoveLiveInstrumentBinding(slot);
                    });
                f.producer.Publish(player);
                char reply[128];FormatLiveInstrumentReply(reply,fields[1],result,f.definitions,fields[2]);
                Reply(reply);return;
            }
        }
#endif
        const auto control_command=ClassifyBttSerialCommand(line);
        if(control_command==BttSerialCommand::Mute || control_command==BttSerialCommand::Visit) {
            ascii.commands.push_back(line);char rejection[96];
            if(BttSerialPolicy(line,f.load->Busy() || (control_command==BttSerialCommand::Mute?reject_mute:reject_visit),true)==BttSerialDisposition::Reject) {
                FormatBttSerialRejection(line,rejection,sizeof(rejection));ascii.rx+=rejection;return;
            }
            uint32_t fields[2]{};
            if(control_command==BttSerialCommand::Mute) {
                CHECK(SnapshotFields(line.data(),line.size(),"BTMUTE1 SET 1 ",fields,2));
                CHECK_EQ(f.control.SubmitMute(fields[1],fields[0]),PatternRequestStatus::Accepted);
                ascii.rx+="BTMUTE1 SUBMITTED 1 "+std::to_string(fields[0])+"\n";
                ascii.Advance();ascii.rx+="BTMUTE1 APPLIED 1 "+std::to_string(fields[0])+"\n";MuteState();
            } else if(line.rfind("BTINS1 VISIT BEGIN ",0)==0) {
                CHECK(SnapshotFields(line.data(),line.size(),"BTINS1 VISIT BEGIN ",fields,2));live_visit=fields[1];
                if(!hold_visit)ascii.rx+="BTINS1 VISIT READY 1 "+std::to_string(fields[1])+"\n";
            } else {
                CHECK(SnapshotFields(line.data(),line.size(),"BTINS1 VISIT END ",fields,2));live_visit=0;
                ascii.rx+="BTINS1 VISIT ENDED 1 "+std::to_string(fields[1])+"\n";
            }
            return;
        }
        if(owner.Entry(line.c_str(),contextual_cap?reported_boot.c_str():export_boot,true,true,now))return;
        uint32_t tempo_fields[2];if(reject_tempo && SnapshotFields(line.data(),line.size(),"BTTEMPO1 SET 1 ",tempo_fields,2)){ascii.rx+="BTTEMPO1 REJECTED 1 "+std::to_string(tempo_fields[0])+"\n";return;}
        if(line=="BTBTT1 STATUS"){
            ++private_queries;ascii.commands.push_back(line);
            if(missing_private)return;
            if(state_only_private){Status(false);return;}
            if(reject_private){Reply("BTBTT1 ERROR retained-tune-or-load-busy\n");return;}
            if(busy_private){--busy_private;Status(false);Reply("BTBTT1 PRIVATE 1 0 1 1\n");}
            else Status();return;
        }
        BttLoadIdentity digest_id;std::string_view digest_path;
        if(ParseBttDigestLoad(line,digest_id,digest_path)){
            CHECK(owner.Framed());ascii.commands.push_back(line);
            loading=f.load->Begin(digest_path.data(),0,true,digest_id);
            if(!loading)Reply("BTBTT1 ERROR digest-load-not-settled\n");
            return;
        }
        uint32_t query[5]{};
        if(SnapshotFields(line.data(),line.size(),kBttCurrentQueryPrefix,query,5)){
            CHECK(owner.Framed());ascii.commands.push_back(line);++current_queries;
            if(current_queries==2){
                if(current_fault==CurrentFault::Drop)return;
                if(current_fault==CurrentFault::Replay){ascii.rx+=first_current_receipt;return;}
                if(current_fault==CurrentFault::Race){
                    auto edited=ascii.metadata.working;edited.cells[0][0].note=63;
                    CHECK(f.load->AcceptEdits(edited));ascii.metadata.working=edited;
                }
            }
            uint32_t digest=0;
            const auto status=f.control.Snapshot();
            const auto proof=f.load->CurrentContextDigest(query[3],query[4],f.readback,
                ascii.metadata.working,status.published_tempo,status,f.definitions,f.bindings,digest);
            const auto receipt="BTBTT1 CURRENTCHECKED 1 "+std::string(export_boot)+
                " "+std::to_string(query[1])+" "+std::to_string(query[2])+
                " "+std::to_string(query[3])+" "+std::to_string(query[4])+
                " "+std::to_string(uint32_t(proof))+" "+std::to_string(digest)+
                " "+std::to_string(status.published_id)+" "+std::to_string(status.working_id+
                    unsigned(current_queries==2 && current_fault==CurrentFault::WrongIds))+
                " "+std::to_string(status.published_tempo)+" "+std::to_string(status.tempo)+"\n";
            if(current_queries==1)first_current_receipt=receipt;
            ascii.rx+=receipt;
            return;
        }
        if(SnapshotFields(line.data(),line.size(),kBttBootQueryPrefix,query,5)){
            CHECK(owner.Framed());ascii.commands.push_back(line);++boot_queries;
            if(boot_fault==BootFault::Missing)return;
            uint32_t digest=0;
            const auto status=f.control.Snapshot();
            const auto proof=f.load->BootContextDigest(query[3],query[4],f.readback,
                ascii.metadata.working,status.published_tempo,status,digest);
            const bool stale=boot_fault==BootFault::Stale ||
                (boot_fault==BootFault::StaleRecheck && boot_queries==2);
            const auto fields=std::string(export_boot)+" "+std::to_string(query[1])+
                " "+std::to_string(query[2]-unsigned(stale))+" "+std::to_string(query[3])+" "+std::to_string(query[4]);
            if(boot_fault==BootFault::ExplicitReceipt)
                ascii.rx+="BTBTT1 DIGESTED 1 "+fields+" "+std::to_string(digest)+"\n";
            else ascii.rx+="BTBTT1 BOOTCHECKED 1 "+fields+" "+std::to_string(uint32_t(proof))+
                " "+std::to_string(digest^unsigned(boot_fault==BootFault::BadDigest))+"\n";
            return;
        }
        if(SnapshotFields(line.data(),line.size(),"BTBTT1 DIGEST ",query,5)){
            CHECK(owner.Framed());ascii.commands.push_back(line);++digest_queries;
            if(change_digest_tempo)f.load->AcceptTempo(15600);
            uint32_t digest=0;
            if(!f.load->RuntimeDigest({query[1],query[2]},query[3],query[4],f.control.Snapshot(),digest)){
                Reply("BTBTT1 ERROR digest-not-current\n");return;
            }
            if(lost_digest_receipts){--lost_digest_receipts;return;}
            ascii.rx+=std::string("BTBTT1 DIGESTED 1 ")+export_boot+
                " "+std::to_string(query[1])+" "+std::to_string(query[2]+unsigned(wrong_identity))+
                " "+std::to_string(query[3])+" "+std::to_string(query[4])+
                " "+std::to_string(digest^unsigned(wrong_digest))+"\n";
            return;
        }
        if(line.rfind("BTBTT1 LOAD 0 ",0)==0){ascii.commands.push_back(line);loading=f.load->Begin(line.c_str()+14,0,true);if(!loading)Reply("BTBTT1 ERROR idle-required-or-busy-or-invalid\n");return;}
        if(line.rfind("BTBTT1 MAP 1 ",0)==0){ascii.commands.push_back(line);const unsigned offset=std::strtoul(line.c_str()+12,nullptr,10);ascii.rx+="BTBTT1 MAP 1 "+std::to_string(f.load->MusicalGeneration())+" "+std::to_string(f.load->AcceptedPattern())+" "+std::to_string(offset);
            for(unsigned i=offset;i<std::min(99u,offset+8);++i)ascii.rx+=" "+std::to_string(f.load->StableId(i));ascii.rx+='\n';return;}
        NewTuneRequest fresh;
        if(ParseNewTune(line,fresh)) {
            ascii.commands.push_back(line);auto metadata=SessionMetadata();
            if(f.load->Checkpoint(metadata,true)!=PatternFileResult::Ok){Reply("BTBTT1 ERROR new-tune-prior-checkpoint\n");return;}
            loading=f.load->BeginNew(fresh.rows,fresh.identity,true);if(!loading)Reply("BTBTT1 ERROR new-tune-admission\n");return;
        }
        if(line.rfind("BTSTORE1 WAVOPEN ",0)==0) {
            if(BttSerialPolicy(line,f.load->Busy(),f.load->RetainsTune())==BttSerialDisposition::Reject) {
                char rejected[128];FormatBttSerialRejection(line,rejected,sizeof(rejected));ascii.rx+=rejected;return;
            }
            WavOpenRequest request;CHECK(ParseWavOpen(line.data(),line.size(),request));CHECK_EQ(request.version,9u);
            const auto id=std::to_string(request.request),version=std::to_string(request.version);
            const std::string directory=request.directory;
            if(directory=="/BoTracker" || directory=="/Samples") {ascii.rx+="BTSTORE1 WAVERROR 9 "+id+" 1\n";return;}
            char token[kPathProtocolCapacity];CHECK(EncodePathToken(directory.c_str(),token,sizeof(token)));
            if(!browser_files.empty()) {
                const unsigned begin=request.offset/32*8,end=std::min(unsigned(browser_files.size()),begin+8);
                std::string reply="BTSTORE1 WAVDIR 9 "+id+" "+token+"\nBTSTORE1 WAVINFO 9 "+id+" 0\n";
                for(unsigned i=begin;i<end;++i)reply+="BTSTORE1 WAVITEM 9 "+id+" F "+browser_files[i]+"\n";
                reply+="BTSTORE1 WAVEND 9 "+id+" "+std::to_string(request.offset+32)+" "+
                    std::to_string(end==browser_files.size())+" 32\n";
                if(hold_browser_pages && request.offset)held_browser_page=reply;else ascii.rx+=reply;
                return;
            }
            ascii.rx+="BTSTORE1 WAVDIR 9 "+id+" "+token+"\nBTSTORE1 WAVINFO 9 "+id+" 0\nBTSTORE1 WAVITEM 9 "+id+
                (directory=="/BroTracker"?" D development\n":" F "+list_name+"\n")+"BTSTORE1 WAVEND 9 "+id+" 32 1 1\n";return;
        }
        if(line.rfind("BTSTORE1 LIST 2 ",0)==0){unsigned id,offset;CHECK(std::sscanf(line.c_str(),"BTSTORE1 LIST 2 %u %u",&id,&offset)==2);ascii.rx+="BTSTORE1 FILE 2 "+std::to_string(id)+" "+list_name+"\nBTSTORE1 LISTEND 2 "+std::to_string(id)+" 32 1\n";return;}
        if(line=="BTSTORE1 READY 1"){Reply("BTSTORE1 READY 1\n");return;}
        if(line.rfind("BTSTORE1 SAVE ",0)==0){ascii.commands.push_back(line);auto metadata=SessionMetadata();const auto result=f.load->Checkpoint(metadata,true);ascii.rx+=std::string("BTSTORE1 RESULT 1 save ")+PatternFileResultName(result)+" 1\n";return;}
        const auto reply_start=ascii.rx.size();
        ascii.Dispatch(line);
        if(ParseSnapshotRequest(line.data(),line.size(),snapshot_id,version) && f.load->RetainsTune() && f.load->projection().active_rows==32){
            audit_read_ids.push_back(snapshot_id);
            auto reply=ascii.rx.substr(reply_start);ascii.rx.resize(reply_start);
            if(owner.Framed())++framed_baseline_reads;
            const bool startup_gap=startup_gaps && owner.Framed();
            const unsigned last_gap=startup_gap && framed_baseline_reads==1?252:246;
            if(gap_reads || missing_ends || startup_gap){
                std::istringstream lines(reply);std::string row;reply.clear();
                while(std::getline(lines,row)){
                    unsigned v,id,index;
                    if((gap_reads || startup_gap) && std::sscanf(row.c_str(),"BTPATTERN1 CELL %u %u %u",&v,&id,&index)==3 && index>=233 && index<=last_gap)continue;
                    if(missing_ends && row.rfind("BTPATTERN1 END ",0)==0)continue;
                    reply+=row+'\n';
                }
                if(gap_reads)--gap_reads;if(missing_ends)--missing_ends;
            }
            // Delayed tail of the rejected transfer must not poison its retry.
            if(audit_read_ids.size()>1)ascii.rx+="BTPATTERN1 END 2 "+std::to_string(audit_read_ids[audit_read_ids.size()-2])+" 256 2092755408\n";
            ascii.rx+=reply;
        }
        if(startup_gaps && owner.Framed() && line.rfind("BTPREVIEW1 GET 1 ",0)==0){
            std::istringstream reply(ascii.rx.substr(reply_start));ascii.rx.resize(reply_start);
            std::string row;
            while(std::getline(reply,row)){
                unsigned version,id,index;
                if(std::sscanf(row.c_str(),"BTPREVIEW1 CELL %u %u %u",&version,&id,&index)==3 &&
                   index>=233 && index<=246)continue;
                ascii.rx+=row+'\n';
            }
        }
        if(line=="BTTEST1 STOP")force_playing=false;
        if(force_playing && (line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS"))ascii.rx+="BTTEST1 STATE PLAYING\n";
        if(line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS"){ascii.rx+="BTMUTE1 CAP 1\nBTINS1 LIVEEDITCAP 1\n";MuteState();}
        if(advertise && upload_cap && (line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS"))ascii.rx+="BTBULK1 UPLOADCAP 1 1 candidate verified\n";
        if(advertise && target_cap && (line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS"))ascii.rx+="BTBTT1 TARGETCAP 1\n";
        if(advertise && commit_cap && (line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS"))ascii.rx+="BTBTT1 PIMPORTCAP 1\nBTBTT1 PEXPORTCAP 1\nBTBTT1 HANDOFFCAP 1\nBTBTT1 COMMITCAP 1 scoped\n";
        if(advertise && (line=="BTTEST1 HELLO" || line=="BTTEST1 STATUS"))ascii.rx+="BTBTT1 LOADCAP 1\nBTBTT1 NEWCAP 1\nBTBULK1 CAP 1 512 4\nBTBULK1 DOWNLOADCAP 1 1 current\nBTSTORE1 CAP 1\nBTSTORE1 SESSIONCAP 2\nBTSESSION1 CAP 1\nBTSTORE1 READYCAP 1\nBTSTORE1 LISTCAP 1\nBTSTORE1 BROWSECAP 1\nBTSTORE1 PATTERNPATHCAP 1\nBTPATH1 CAP 1 255 8192\n";

    }
    int Write(const char* p,unsigned n)override{
        if(write_stall)return 0;
        if(async_pending){const auto completed=async_pending;async_pending=0;return int(completed);}
        n=std::min(n,31u);
        host_wire_bytes+=n;
        if(!owner.Legacy() && (upload_corrupt || upload_truncate)) {
            for(unsigned i=0;i<n;++i) {
                upload_frame.push_back(uint8_t(p[i]));
                const auto event=upload_decoder.Feed(uint8_t(p[i]),upload_decoded.data());
                if(p[i])continue;
                const bool data=event==bulk::Decoder::Event::Frame && bulk::ReadHeader(upload_decoded.data()).kind==bulk::Kind::Data;
                if(data && !upload_faulted) {
                    upload_faulted=true;
                    if(upload_corrupt)upload_frame[upload_frame.size()/2]^=1;
                    else upload_frame.resize(upload_frame.size()/2);
                    in.insert(in.end(),upload_frame.begin(),upload_frame.end());
                } else if(!data || !upload_truncate)in.insert(in.end(),upload_frame.begin(),upload_frame.end());
                upload_frame.clear();
            }
            return int(n);
        }
        if(owner.Legacy()){for(unsigned i=0;i<n;++i){if(p[i]=='\n'){Dispatch(partial);partial.clear();}else partial+=p[i];}}
        else in.insert(in.end(),reinterpret_cast<const uint8_t*>(p),reinterpret_cast<const uint8_t*>(p)+n);
        if(async_completion && !owner.Legacy()) {
            // The device consumes the OS-owned bytes and queues its reply
            // before the host worker reports this write complete.
            for(unsigned turn=0;turn<64;++turn){f.Turn();owner.Service(*this,*this,now);}
            async_pending=n;return 0;
        }
        return int(n);
    }
    int Read(char* p,unsigned n)override{
        if(save_service_hook)save_service_hook();
        if(import_sender.HasData()){size_t count;const auto* data=import_sender.Data(count);ascii.rx.append(data,count);import_sender.Consume(count);}
        if(stall)return 0;
        {char reply[kPathProtocolCapacity];if(f.load->NamedReply(reply,sizeof(reply))){if(hold_commit_report)held_commit_report=reply;else Reply(reply);}}
        {char reply[kPathProtocolCapacity];if(f.load->TargetReply(reply,sizeof(reply)))Reply(reply);}
        f.Turn();
        // Match production ServiceBttLoad: storage/private step precedes handoff.
        if(f.load->SameDocumentHandoff() && f.load->PrivateCleanupActive())++handoff_private_waits;
        {char reply[192];if(f.load->ServiceHandoff(handoff_metadata,!force_playing && !force_paused && f.control.StorageReady(),reply,sizeof(reply),&handoff_schedule))Reply(reply);}
        if(f.load->SameDocumentHandoff() && f.load->Busy())loading=true;
        if(loading){if(f.load->phase()==LoadPhase::Ready){f.Commit();MuteState();handoff_schedule.Changed();if(f.load->NewSessionPending()){auto metadata=SessionMetadata();CHECK_EQ(f.load->CheckpointNew(metadata),PatternFileResult::Ok);}ascii.EnableEditing();loading=false;if(!drop_apply_notice)Status();drop_apply_notice=false;}else if(f.load->phase()==LoadPhase::Failed){loading=false;Status();}}
        owner.Service(*this,*this,now);
        if(!ascii.rx.empty()){const auto count=owner.Output(*this,reinterpret_cast<const uint8_t*>(ascii.rx.data()),std::min<unsigned>(512,ascii.rx.size()));ascii.rx.erase(0,count);}
        n=std::min<unsigned>({n,37,unsigned(out.size())});if(n)std::memcpy(p,out.data(),n);out.erase(out.begin(),out.begin()+n);device_wire_bytes+=n;return int(n);
    }
};
struct BtxApplication {
    Fixture device;BtxLoadPeer* peer;std::unique_ptr<BringUpSerial> serial;
    LocalPatternEditor editor;std::unique_ptr<BringUpControls> controls;uint32_t now=1;
    explicit BtxApplication(bool production_context=false,bool digest=false,bool retained_sample=false,
                            unsigned rows_a=0,unsigned rows_b=0,bool v2=false){
        if(rows_a && rows_b) DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,14500,false,rows_a,rows_b,v2);
        CHECK(device.Begin());device.Ready();device.Commit();DrainPrivate(device);
        DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes=Tune(false,false,15000);
        auto p=std::make_unique<BtxLoadPeer>(device);peer=p.get();peer->context_cap=production_context || digest;peer->digest_cap=digest;
        if(rows_a && rows_b) {
            peer->contextual_cap=true;
            peer->contextual_targets.Baseline(device.control.Snapshot().pattern_context);
            peer->ascii.contextual=&peer->contextual_targets;
        }
#ifdef BTT_RAM_SESSION
        peer->retained_sample_cap=retained_sample;
#else
        (void)retained_sample;
#endif
        serial=std::make_unique<BringUpSerial>(nullptr,std::move(p));controls=std::make_unique<BringUpControls>(*serial,nullptr);controls->ObserveEditor(editor);Pump(production_context?3000:150);CHECK(editor.Ready());}
    void Pump(unsigned n) {
        while(n--) {
            peer->now=now;
            serial->Tick(now);
            serial->SyncEditor(editor,now);
            controls->ObserveEditor(editor);
            controls->Tick(now);
            now+=2;
        }
    }
    bool Load(){controls->Request(BringUpAction::ScreenLeft,"test native entry",now);Pump(150);CHECK(controls->LoadSaveScreen());
        controls->Request(BringUpAction::BrowserConfirm,"Load menu",now);Pump(60);
        if(controls->WavDirectory()=="/BroTracker") {
            controls->Request(BringUpAction::BrowserDown,"development",now);controls->Request(BringUpAction::BrowserConfirm,"directory",now);Pump(100);
        }
        CHECK_EQ(controls->BrowserList().names.size(),2u);
        if(controls->BrowserList().selected==0)controls->Request(BringUpAction::BrowserDown,"file",now);
        controls->Request(BringUpAction::BrowserConfirm,"select",now);controls->Request(BringUpAction::BrowserConfirm,"confirm",now);
        for(unsigned n=0;n<10000 && serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Pending;++n)Pump(1);
        if(serial->PatternLoadResult()!=BringUpSerial::PatternLoadState::Succeeded)std::cerr<<"BTT app failed: "<<serial->PublicationStatus()<<" phase="<<unsigned(device.load->phase())<<" reason="<<device.load->reason()<<"\n";
        return serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Succeeded;}
};
}
TEST_CASE(SessionRam_FreshHostIdentifiesProtectedTuneWithoutTakingOwnership) {
    Fixture device;
    CHECK(device.Begin());device.Ready();device.Commit();
    auto peer=std::make_unique<BtxLoadPeer>(device);
    auto* wire=peer.get();
    wire->context_cap=wire->contextual_cap=true;
    wire->contextual_targets.Baseline(device.control.Snapshot().pattern_context);
    wire->contextual_targets.active_pattern=303;
    wire->contextual_targets.contextual_only=true;
    wire->ascii.contextual=&wire->contextual_targets;
    BringUpSerial serial(nullptr,std::move(peer));
    LocalPatternEditor editor;
    BringUpControls controls(serial,nullptr);
    using BroTracker::TuneTitleState;
    for(unsigned now=1;now<6000;now+=2) {
        wire->now=now;serial.Tick(now);serial.SyncEditor(editor,now);controls.Tick(now);
    }
    CHECK(serial.Connected());
    CHECK(serial.ProtectedTuneUnavailable());
    CHECK_EQ(serial.TuneTitleStatus(),TuneTitleState::Unavailable);
    CHECK(std::string_view(serial.Status()).find("Live Tune context unavailable")!=std::string_view::npos);
    CHECK(serial.UserActionsBlocked());
    CHECK(!serial.WorkingTune().Ready());
    controls.Request(BringUpAction::ScreenLeft,"unowned contextual Tune",6001);
    CHECK(!controls.LoadSaveScreen());
    CHECK(serial.StopAvailable());
    CHECK(!serial.RequestFile(BringUpSerial::FileAction::Session,6001));
}
TEST_CASE(BtxTuneContextHandoffKeepsPatternEditsAndRestoresRealtimeOwnership) {
    for(unsigned rows_a:{32u,64u}) for(unsigned rows_b:{32u,64u}) {
        BtxApplication app(true,false,false,rows_a,rows_b);
        auto& serial=*app.serial;
        auto& peer=*app.peer;
        auto& editor=app.editor;
        if(!serial.WorkingTune().Ready()) {CHECK(serial.WorkingTune().Ready());continue;}
        CHECK_EQ(serial.OwnedTunePattern(),303u);
        CHECK_EQ(editor.Draft()->active_rows,rows_b);
        CHECK(serial.Start());app.Pump(300);CHECK(serial.Playing());
        editor.RestoreCursor({0,0});
        CHECK(editor.Apply(EditorAction::SetValue,62));app.Pump(350);
        for(unsigned i=0;i<180;++i) peer.AdvanceContext(64);
        app.Pump(200);
        CHECK_EQ(peer.ascii.metadata.working.cells[0][0].note,62u);
        const auto expect_pattern=[&](uint32_t pattern,unsigned note) {
            btt::Pattern stored;
            CHECK_EQ(serial.WorkingTune().ReadPattern(pattern,stored),btt::Result::Ok);
            CHECK_EQ(stored.At(0).note,note);
        };
        const auto entry=rows_a==64?32u:0u;
        CHECK(serial.PrepareTunePatternTarget(101,entry,editor,app.now));
        CHECK(!serial.PrepareTunePatternTarget(303,0,editor,app.now));
        app.Pump(1200);
        CHECK_EQ(serial.PatternTarget().Request().phase,TargetPhase::Accepted);
        CHECK_EQ(serial.OwnedTunePattern(),303u);
        CHECK_EQ(editor.Draft()->active_rows,rows_b);
        CHECK(!editor.Locked());
        CHECK(serial.Pause());app.Pump(200);CHECK(serial.Paused());
        CHECK(peer.contextual_targets.accepted.request!=0u);
        // A rejected replacement must leave the accepted target and editor alone.
        peer.reject_target=true;
        CHECK(serial.PrepareTunePatternTarget(303,0,editor,app.now));
        app.Pump(1200);
        CHECK_EQ(serial.PatternTarget().Request().phase,TargetPhase::Rejected);
        CHECK_EQ(peer.contextual_targets.accepted.pattern,101u);
        CHECK_EQ(serial.OwnedTunePattern(),303u);
        peer.reject_target=false;
        const auto replaced=peer.contextual_targets.accepted.request;
        CHECK(serial.PrepareTunePatternTarget(101,entry,editor,app.now));app.Pump(1200);
        const auto* receipt=peer.contextual_targets.Find(replaced);
        CHECK(receipt && receipt->replacement_id==peer.contextual_targets.accepted.request);
        CHECK(serial.Continue());app.Pump(200);CHECK(serial.Playing());
        for(unsigned i=0;i<9000 && app.device.control.Snapshot().position.pattern_row+1<rows_b;++i)
            peer.AdvanceContext(64);
        CHECK_EQ(app.device.control.Snapshot().position.pattern_row+1,rows_b);
        CHECK(editor.Apply(EditorAction::SetValue,64));app.Pump(350);
        expect_pattern(303,64);
        const auto edit=peer.ascii.metadata.pending_id;
        CHECK(edit!=0u);
        const auto origin=peer.contextual_targets.active_context;
        for(unsigned i=0;i<9000 && peer.contextual_targets.active_context==origin;++i) peer.AdvanceContext(64);
        CHECK_EQ(peer.contextual_targets.active_pattern,101u);
        CHECK_EQ(peer.contextual_targets.committed_outgoing_edit,edit);
        // An unsent local change after the device commit still belongs to the outgoing editor.
        CHECK(editor.Apply(EditorAction::SetValue,65));
        serial.Tick(app.now); // RT result can arrive before host-side readback completes.
        CHECK(!serial.PrepareTunePatternTarget(303,0,editor,app.now));
        app.Pump(1200);
        CHECK_EQ(serial.OwnedTunePattern(),101u);
        CHECK_EQ(editor.Draft()->active_rows,rows_a);
        CHECK_EQ(serial.PatternTarget().Occurrence().entry,entry);
        CHECK(!editor.Locked());CHECK(serial.Playing());
        if(rows_a==rows_b) {
            // Same dimensions cannot prove this delayed position belongs to the new activation.
            peer.Reply(("BTPATTERN1 POS 2 1 1 0 0 0 "+std::to_string(rows_a)+" 8\n").c_str());
            app.Pump(50);
            const auto view=serial.PlaybackView(app.now);
            CHECK(view && !view->position.valid);
        }
        peer.OfferContextPosition();app.Pump(25);
        const auto live=serial.PlaybackView(app.now);
        CHECK(live && live->position.valid);
        CHECK_EQ(live->position.row,entry);
        CHECK_EQ(live->position.rows,rows_a);
        CHECK_EQ(serial.LastTuneOutgoingEdit().confirmed_edit,edit);
        CHECK_EQ(serial.LastTuneOutgoingEdit().pattern,303u);
        expect_pattern(303,65);expect_pattern(101,48);
        editor.RestoreCursor({0,0});
        const auto edited_row=editor.Cursor().row;
        CHECK(editor.Apply(EditorAction::SetValue,50));app.Pump(350);
        btt::Pattern edited;
        CHECK_EQ(serial.WorkingTune().ReadPattern(101,edited),btt::Result::Ok);
        CHECK_EQ(edited.At(edited_row*edited.channels).note,50u);
        for(unsigned i=0;i<180;++i) peer.AdvanceContext(64);
        app.Pump(300);
        CHECK_EQ(peer.ascii.metadata.working.cells[edited_row][0].note,50u);
        CHECK(serial.PrepareTunePatternTarget(303,0,editor,app.now));
        app.Pump(1200);
        CHECK_EQ(serial.PatternTarget().Request().phase,TargetPhase::Accepted);
        // Disconnect while accepted, then let Teensy commit without BTX.
        peer.ascii.healthy=false;app.Pump(1);
        const auto middle=peer.contextual_targets.active_context;
        for(unsigned i=0;i<9000 && peer.contextual_targets.active_context==middle;++i) peer.AdvanceContext(64);
        peer.ascii.healthy=true;
        app.Pump(2200);
        CHECK_EQ(serial.OwnedTunePattern(),303u);
        CHECK_EQ(editor.Draft()->active_rows,rows_b);
        CHECK_EQ(editor.Draft()->cells[0][0].note,65u);
        CHECK(!editor.Locked());CHECK(serial.Playing());
        CHECK(serial.PrepareTunePatternTarget(303,0,editor,app.now));app.Pump(1200);
        CHECK_EQ(serial.PatternTarget().Request().phase,TargetPhase::Accepted);
        const auto pending=peer.contextual_targets.accepted.request;
        const auto sent=peer.ascii.commands.size();
        peer.ascii.healthy=false;app.Pump(1);peer.ascii.healthy=true;app.Pump(2000);
        CHECK_EQ(serial.OwnedTunePattern(),303u);
        CHECK_EQ(serial.PatternTarget().State()->pending,pending);
        CHECK(!editor.Locked());
        for(auto it=peer.ascii.commands.begin()+sent;it!=peer.ascii.commands.end();++it)
            CHECK(it->find("BTTARGET1 BEGIN ")!=0 && *it!="BTTEST1 START" && *it!="BTTEST1 CONTINUE");
        CHECK(serial.Stop());app.Pump(700);
        CHECK(serial.Stopped());
        CHECK_EQ(serial.PatternTarget().Request().phase,TargetPhase::Canceled);
        CHECK_EQ(serial.OwnedTunePattern(),303u);
        expect_pattern(303,65);
        CHECK_EQ(serial.WorkingTune().ReadPattern(101,edited),btt::Result::Ok);
        CHECK_EQ(edited.At(edited_row*edited.channels).note,50u);
    }
}
TEST_CASE(BtxPATContinuousPagesUseActiveOwnerAndPrepareBoundaryEntry) {
    BtxApplication app(true,false,false,64,64);
    auto& serial=*app.serial;
    auto& controls=*app.controls;
    auto& editor=app.editor;
    auto& wire=*app.peer;
    if(!serial.TuneEditorOwnsActivation() || !editor.Ready()) { CHECK(false); return; }
    CHECK(serial.Start());app.Pump(300);
    editor.RestoreCursor({15,1,EditField::Instrument});
    CHECK(controls.NavigatePattern(PatternNavigation::NextPattern,app.now));
    CHECK_EQ(controls.DisplayedPatternPage().pattern,303u);
    CHECK_EQ(controls.DisplayedPatternPage().first_row,32u);
    CHECK_EQ(editor.Cursor().row,47u);
    CHECK_EQ(serial.PatternTarget().Request().request,0u);
    controls.BeginPatternNavigation(PatternNavigation::PreviousPattern,app.now);
    CHECK_EQ(editor.Cursor().row,15u);
    CHECK_EQ(serial.PatternTarget().Request().request,0u);
    app.Pump(174);
    CHECK_EQ(serial.PatternTarget().Request().request,0u);
    app.Pump(3);
    controls.EndPatternNavigation();
    CHECK_EQ(controls.DisplayedPatternPage().pattern,101u);
    CHECK_EQ(controls.DisplayedPatternPage().first_row,32u);
    CHECK_EQ(serial.OwnedTunePattern(),303u);
    CHECK(!controls.NavigatePattern(PatternNavigation::PreviousPattern,app.now));
    CHECK_EQ(controls.DisplayedPatternPage().first_row,32u);
    app.Pump(1200);
    CHECK_EQ(wire.contextual_targets.accepted.entry,32u);
    const auto accepted=wire.contextual_targets.accepted.request;
    controls.BeginPatternNavigation(PatternNavigation::PreviousPage,app.now);
    controls.EndPatternNavigation();
    app.Pump(1200);
    CHECK_EQ(wire.contextual_targets.accepted.entry,0u);
    CHECK(wire.contextual_targets.accepted.request!=accepted);
    CHECK_EQ(serial.OwnedTunePattern(),303u);
    const auto replacement=wire.contextual_targets.accepted.request;
    wire.reject_target=true;
    CHECK(controls.NavigatePattern(PatternNavigation::NextPage,app.now));app.Pump(1200);
    CHECK_EQ(wire.contextual_targets.accepted.request,replacement);
    CHECK_EQ(controls.DisplayedPatternPage().first_row,0u);
    CHECK_EQ(controls.DisplayedPatternPage().pattern,101u);
    CHECK(serial.Pause());app.Pump(300);
    CHECK_EQ(controls.DisplayedPatternPage().pattern,303u);
    CHECK_EQ(wire.contextual_targets.accepted.request,replacement);
    CHECK(serial.Continue());app.Pump(300);
    CHECK_EQ(controls.DisplayedPatternPage().pattern,303u);
    CHECK_EQ(wire.contextual_targets.accepted.request,replacement);
    CHECK(serial.Stop());app.Pump(700);
    CHECK(serial.Stopped());
    CHECK(!controls.BrowsedPattern());
    CHECK_EQ(controls.DisplayedPatternPage().pattern,303u);
}

#ifdef BROTRACKER_TEST_HOST_INPUT_ROUTING
TEST_CASE(BtxPATTemporaryPageReleaseRestoresPlaybackFollowing) {
    BtxApplication app(true,false,false,64,64);
    auto& serial=*app.serial;
    auto& controls=*app.controls;
    auto& editor=app.editor;
    CHECK(serial.Start());app.Pump(300);
    app.peer->AdvanceContext(64);
    app.peer->OfferContextPosition();app.Pump(20);
    editor.RestoreCursor({15,1,EditField::Instrument});

    SDL_Event key{};
    key.type=SDL_KEYDOWN;
    key.key.keysym.sym=SDLK_PAGEDOWN;
    key.key.keysym.mod=KMOD_LSHIFT;
    controls.BeginPatternNavigation(MapWindowsPatternNavigation(key.key.keysym.sym,KMOD_LSHIFT),app.now);
    CHECK_EQ(editor.PageStart(),32u);
    CHECK_EQ(editor.Cursor().row,47u);
    key.type=SDL_KEYUP;
    if(EndsWindowsPatternNavigation(key,SDLK_PAGEDOWN,KMOD_LSHIFT)) controls.EndPatternNavigation();
    app.Pump(10);
    CHECK_EQ(editor.PageStart(),0u);
    CHECK_EQ(editor.Cursor().row,15u);

    ArkOSEditorInput handheld;
    handheld.Select(1);
    handheld.SetPatternTrigger(true);
    SDL_Event direction{};
    direction.type=SDL_CONTROLLERBUTTONDOWN;
    direction.cbutton.which=1;
    direction.cbutton.button=SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
    const auto mapped=handheld.Handle(direction,app.now,true,editor);
    controls.BeginPatternNavigation(mapped.pattern,app.now);
    CHECK(handheld.PatternNavigationHeld());
    CHECK_EQ(editor.PageStart(),32u);
    direction.type=SDL_CONTROLLERBUTTONUP;
    handheld.Handle(direction,app.now,true,editor);
    if(!handheld.PatternNavigationHeld()) controls.EndPatternNavigation();
    app.Pump(10);
    CHECK_EQ(editor.PageStart(),0u);
    CHECK_EQ(editor.Cursor().row,15u);
    CHECK_EQ(editor.Cursor().channel,1u);
    CHECK_EQ(editor.Cursor().field,EditField::Instrument);

    controls.BeginPatternNavigation(PatternNavigation::NextPattern,app.now);
    controls.EndPatternNavigation();app.Pump(10);
    CHECK_EQ(editor.PageStart(),32u);
    CHECK_EQ(serial.PatternTarget().Request().request,0u);
}
#endif

TEST_CASE(BtxHeldPatternNavigationResumesOnlyAfterVerifiedHandoff) {
    for(bool release_during_handoff:{false,true}) {
        BtxApplication app(true,false,false,64,32);
        auto& serial=*app.serial;
        auto& controls=*app.controls;
        auto& peer=*app.peer;
        CHECK(serial.Start());app.Pump(300);
        peer.AdvanceContext(64);
        peer.OfferContextPosition();app.Pump(20);
        CHECK_EQ(serial.PlaybackView(app.now)->playing_tune_pattern,303u);
        CHECK_EQ(serial.PlaybackView(app.now+kLivePositionStaleMs)->playing_tune_pattern,0u);
        controls.BeginPatternNavigation(PatternNavigation::PreviousPattern,app.now);
        CHECK_EQ(controls.DisplayedPatternPage().pattern,101u);
        CHECK_EQ(controls.DisplayedPatternPage().first_row,32u);
        const auto request=serial.PatternTarget().Request().request;
        // Commit the first selected page before giving the held key enough
        // host ticks to replace the accepted target with the other page.
        for(unsigned i=0;i<1200 && serial.PatternTarget().Request().phase!=TargetPhase::Accepted;++i) {
            peer.now=app.now;
            serial.Tick(app.now);
            serial.SyncEditor(app.editor,app.now);
            app.now+=2;
        }
        CHECK_EQ(serial.PatternTarget().Request().phase,TargetPhase::Accepted);
        peer.OfferContextPosition();
        serial.Tick(app.now);app.now+=2;
        CHECK_EQ(serial.PlaybackView(app.now)->playing_tune_pattern,303u);
        CHECK_EQ(peer.contextual_targets.accepted.entry,32u);
        const auto before=peer.contextual_targets.active_context;
        for(unsigned i=0;i<9000 && peer.contextual_targets.active_context==before;++i)
            peer.AdvanceContext(64);
        CHECK_EQ(peer.contextual_targets.active_context,before+1);
        for(unsigned i=0;i<100 && !serial.TunePatternHandoffPending();++i) app.Pump(1);
        CHECK(serial.TunePatternHandoffPending());
        CHECK_EQ(serial.PlaybackView(app.now)->playing_tune_pattern,0u);
        CHECK_EQ(serial.PatternTarget().Request().request,request);
        if(release_during_handoff) controls.EndPatternNavigation();
        app.Pump(1200);
        CHECK_EQ(serial.OwnedTunePattern(),101u);
        peer.OfferContextPosition();app.Pump(20);
        CHECK_EQ(serial.PlaybackView(app.now)->playing_tune_pattern,101u);
        CHECK(!app.editor.Locked());
        CHECK_EQ(serial.PatternTarget().Request().request,request);
        if(release_during_handoff) {
            CHECK_EQ(controls.DisplayedPatternPage().first_row,32u);
        } else {
            CHECK_EQ(controls.DisplayedPatternPage().first_row,0u);
        }
    }
}

TEST_CASE(BtxTuneContextRepeatActivationReconcilesNewerHostRevisionOrHoldsUncertainty) {
    for(unsigned outcome=0;outcome<4;++outcome) {
        BtxApplication app(true,false,false,32,32);
        auto& serial=*app.serial;
        auto& peer=*app.peer;
        if(!serial.WorkingTune().Ready() || !app.editor.Ready()) {CHECK(false);return;}
        CHECK(serial.Start());app.Pump(300);
        const auto transition=[&](bool service_host=true) {
            const auto before=peer.contextual_targets.active_context;
            for(unsigned i=0;i<9000 && peer.contextual_targets.active_context==before;++i) peer.AdvanceContext(64);
            CHECK_EQ(peer.contextual_targets.active_context,before+1);
            if(service_host) app.Pump(1200);
        };
        CHECK(serial.PrepareTunePatternTarget(303,0,app.editor,app.now));app.Pump(1200);
        transition();
        CHECK_EQ(serial.OwnedTunePattern(),303u);
        CHECK(!app.editor.Locked());

        CHECK(serial.PrepareTunePatternTarget(303,0,app.editor,app.now));app.Pump(1200);
        const auto target_revision=serial.WorkingTune().PatternRevision(303);
        app.editor.RestoreCursor({0,0});
        peer.ascii.lose_preview_ack=true;
        CHECK(app.editor.Apply(EditorAction::SetValue,69));app.Pump(350);
        const auto edit=peer.ascii.metadata.pending_id;
        CHECK(edit!=0u);
        CHECK(serial.WorkingTune().PatternRevision(303)>target_revision);
        const auto pending_start=peer.ascii.commands.size();
        peer.drop_context_commit=outcome==2;
        if(outcome==3) {
            const auto old=peer.contextual_targets.active_context;
            for(unsigned i=0;i<9000 && peer.contextual_targets.active_context==old;++i) peer.AdvanceContext(64);
            peer.ascii.metadata.working_id=77;
            peer.ascii.metadata.working.cells[0][0].note=67;
            app.Pump(1200);
        } else if(outcome==1) {
            transition(false);
            CHECK(serial.Stop());
            app.Pump(1200);
            CHECK(serial.Stopped());
        } else transition();
        CHECK_EQ(serial.LastTuneOutgoingEdit().uncertain_edit,edit);
        if(outcome!=1) CHECK(app.editor.Locked());
        CHECK_EQ(serial.Playing(),outcome!=1);
        CHECK_EQ(app.editor.Draft()->cells[0][0].note,69u);
        btt::Pattern retained;
        CHECK_EQ(serial.WorkingTune().ReadPattern(303,retained),btt::Result::Ok);
        CHECK_EQ(retained.At(0).note,69u);
        CHECK_EQ(peer.ascii.metadata.working.cells[0][0].note,outcome==3?67u:outcome==1?69u:60u);
        if(outcome!=1) CHECK(!serial.PrepareTunePatternTarget(101,0,app.editor,app.now));
        auto count_edits=[&] {
            unsigned count=0;
            bool stop_seen=false;
            for(auto it=peer.ascii.commands.begin()+pending_start;it!=peer.ascii.commands.end();++it) {
                if(*it=="BTTEST1 STOP") stop_seen=true;
                unsigned context=0,request=0;
                if(std::sscanf(it->c_str(),"BTPREVIEW2 %u BEGIN 1 %u",&context,&request)==2) {
                    ++count;
                    CHECK_EQ(context,peer.contextual_targets.active_context);
                    CHECK(request>edit);
                    if(outcome==1) CHECK(stop_seen);
                }
            }
            return count;
        };
        CHECK_EQ(count_edits(),outcome==3?0u:1u);
        if(outcome==0) {
            for(unsigned i=0;i<180;++i) peer.AdvanceContext(64);
        } else if(outcome==2) {
            peer.ascii.healthy=false;app.Pump(1);peer.drop_context_commit=false;peer.ascii.healthy=true;
        } else if(outcome==3) {
            CHECK(serial.Stop());app.Pump(500);CHECK(serial.Stopped());
        }
        app.Pump(4200);
        CHECK_EQ(count_edits(),outcome==3?0u:1u);
        CHECK_EQ(app.editor.Locked(),outcome>=2);
        CHECK_EQ(peer.ascii.metadata.working.cells[0][0].note,outcome==3?67u:outcome==2?60u:69u);
        if(outcome==0) CHECK(serial.Playing());
    }
}

TEST_CASE(BtxTuneContextVerifiedSameBoardRebootRecoversRetainedSinglePatternDraft) {
    BtxApplication app(true,false,false,32,32);
    auto& serial=*app.serial;
    auto& peer=*app.peer;
    if(!serial.WorkingTune().Ready() || !app.editor.Ready()) {CHECK(false);return;}
    CHECK_EQ(serial.OwnedTunePattern(),303u);
    const auto baseline=*app.editor.Baseline();
    const auto adopted_revision=serial.WorkingTune().Revision();
    peer.write_stall=true;
    app.editor.RestoreCursor({0,0});
    CHECK(app.editor.Apply(EditorAction::SetValue,69)); app.Pump(1);
    CHECK(serial.WorkingTune().Revision()>adopted_revision);
    peer.ascii.healthy=false;app.Pump(1);
    const auto mark=peer.ascii.commands.size();
    peer.reported_boot="0234567890abcdef1234567890abcdef";
    peer.ascii.metadata.Published(baseline.pattern,0);
    peer.ascii.preview={};
    peer.contextual_targets={};
    peer.write_stall=false;peer.ascii.healthy=true;
    app.Pump(7000);
    CHECK_EQ(serial.OwnedTunePattern(),303u);
    CHECK(!serial.ReconnectRecoveryPending());
    CHECK(!app.editor.Locked());
    CHECK(app.editor.Dirty());
    CHECK(SamePattern(app.editor.Baseline()->pattern,baseline.pattern));
    CHECK_EQ(app.editor.Draft()->cells[0][0].note,69u);
    CHECK_EQ(peer.ascii.metadata.working.cells[0][0].note,69u);
    CHECK(serial.WorkingTune().Revision()>adopted_revision);
    CHECK(serial.BttModelDirty());
    unsigned edits=0;
    for(auto it=peer.ascii.commands.begin()+mark;it!=peer.ascii.commands.end();++it) {
        CHECK(it->find("BTPUBLISH1 BEGIN")!=0 && it->find("BTBTT1 LOAD ")!=0);
        CHECK(*it!="BTTEST1 START" && *it!="BTTEST1 CONTINUE");
        if(it->find("BTPREVIEW2 0 BEGIN 1 ")==0) ++edits;
    }
    CHECK_EQ(edits,1u);
}

#ifdef BTT_WORKING_FILES
TEST_CASE(BttFixed_real_host_native_work_load_clears_save_destination) {
    BtxApplication app;CHECK(app.Load());app.Pump(200);
    for(const char* path:{"BroTracker/current.bttwork","BroTracker/previous.bttwork","BROTRACKER/CURRENT.BTTWORK"}) {
        bool admitted=false;
        for(unsigned n=0;n<1000 && !admitted;++n){admitted=app.serial->RequestPatternLoad(path,app.now,BringUpSerial::LoadPath::SdRelative);if(!admitted)app.Pump(1);}
        CHECK(admitted);
        for(unsigned n=0;n<10000 && app.serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Pending;++n)app.Pump(1);
        CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
        CHECK(app.serial->WorkingTune().Ready());CHECK(app.serial->BttDestination().empty());CHECK(!app.serial->NamedSaveBaseline().known);
        app.Pump(200);
    }
}
#endif
TEST_CASE(BtxBtt_actual_LOAD_screen_binary_adoption_editor_stable_ids_and_complete_content) {
    BtxApplication app;CHECK(app.Load());if(!app.serial->WorkingTune().Ready())return;
    CHECK(app.serial->NamedSaveBaseline().known);CHECK(!app.serial->BttNamedSaveUnsaved());
    CHECK_EQ(app.serial->NamedSaveBaseline().revision,app.serial->WorkingTune().Revision());
    CHECK(!app.controls->LoadSaveScreen());CHECK_EQ(app.serial->BttPatternId(),303u);CHECK_EQ(app.editor.Draft()->active_rows,3u);
    CHECK_EQ(app.editor.Draft()->cells[0][0].note,60);CHECK_EQ(app.serial->BttDestination(),"BroTracker/development/ordinary.btt");
    CHECK_EQ(app.serial->WorkingTune().PatternIds().size(),2u);CHECK_EQ(app.serial->WorkingTune().Order(),std::vector<uint32_t>({101,303,101}));
    btt::Pattern unselected;CHECK_EQ(app.serial->WorkingTune().ReadPattern(101,unselected),btt::Result::Ok);CHECK_EQ(unselected.At(8).fx[2],603u);
    std::vector<uint8_t> opaque;CHECK_EQ(app.serial->WorkingTune().OriginalSection("XTRA",77,opaque),btt::Result::Ok);CHECK_EQ(opaque,std::vector<uint8_t>({0,1,255,7}));
    app.Pump(200);CHECK(app.editor.Apply(EditorAction::SetValue,69));app.Pump(300);
    btt::Pattern edited;CHECK_EQ(app.serial->WorkingTune().ReadPattern(303,edited),btt::Result::Ok);CHECK_EQ(edited.At(0).note,69u);CHECK_EQ(edited.At(0).instrument,11u);
    CHECK(app.serial->BttModelDirty());CHECK(!app.serial->PatternSaveAvailable());
    CHECK(app.serial->StepTempo(100));app.Pump(200);BttTuneSettings settings;CHECK_EQ(app.serial->WorkingTune().Settings(settings),btt::Result::Ok);CHECK_EQ(settings.bpm,15100u);
}
TEST_CASE(BtxBtt_explicit_busy_map_query_retries_read_only_without_replaying_Load) {
    BtxApplication app;app.peer->map_busy=1;CHECK(app.Load());
    CHECK_EQ(app.peer->map_busy,0u);CHECK(app.serial->WorkingTune().Ready());
    unsigned loads=0,maps=0;for(const auto& command:app.peer->ascii.commands) {
        if(command.rfind("BTBTT1 LOAD ",0)==0 || command.rfind("BTBTT1 LOAD2 ",0)==0)++loads;
        if(command.rfind("BTBTT1 MAP 1 ",0)==0)++maps;
    }
    CHECK_EQ(loads,1u);CHECK(maps>=2);
}
TEST_CASE(BtxBtt_failed_download_preserves_host_model_and_locks_old_draft_on_new_device) {
    BtxApplication app;CHECK(app.Load());app.Pump(150);const auto revision=app.serial->WorkingTune().Revision();const auto prior=*app.editor.Draft();
    const auto named=app.serial->NamedSaveBaseline();
    app.peer->corrupt=true;app.peer->corrupted=false;
    DeviceSd::files["/BroTracker/development/replacement.btt"].bytes=DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes;
    CHECK(app.serial->RequestPatternLoad("replacement.btt",app.now));
    CHECK_EQ(BroTracker::ResolveTuneTitle({},app.serial->BttDestination()),"ordinary.btt");
    for(unsigned n=0;n<10000 && app.serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Pending;++n)app.Pump(1);
    CHECK_EQ(BroTracker::ResolveTuneTitle({},app.serial->BttDestination()),"ordinary.btt");
    CHECK(app.peer->corrupted);CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Failed);CHECK(app.serial->BttMismatch());
    CHECK_EQ(app.serial->WorkingTune().Revision(),revision);CHECK(BroTracker::SamePattern(*app.editor.Draft(),prior));CHECK(app.editor.Locked());CHECK(!app.serial->Publish(app.editor,app.now));
    CHECK_EQ(app.serial->NamedSaveBaseline().target,named.target);CHECK_EQ(app.serial->NamedSaveBaseline().revision,named.revision);
    CHECK_EQ(app.serial->NamedSaveBaseline().raw_crc,named.raw_crc);CHECK(app.serial->NamedSaveBaseline().known);
    app.controls->Request(BringUpAction::ScreenLeft,"explicit mismatch reload",app.now);app.Pump(100);
    app.controls->Request(BringUpAction::BrowserConfirm,"Load menu",app.now);app.Pump(100);
    CHECK(app.controls->FileListNavigationAvailable());
}
TEST_CASE(BtxBtt_repeated_native_LOAD_after_framing_keeps_STOP_ack_and_checkpoint_entry) {
    BtxApplication app;CHECK(app.Load());app.Pump(150);CHECK(app.serial->Stop());app.Pump(150);
    CHECK(app.serial->Connected());CHECK(app.serial->MidiRecoveryStopped());
    CHECK(app.Load());CHECK(!app.serial->BttMismatch());CHECK_EQ(app.serial->BttPatternId(),303u);
}
TEST_CASE(BtxBtt_rejected_playback_edits_remain_unsaved_in_complete_host_model) {
    BtxApplication app;CHECK(app.Load());app.Pump(150);
    app.peer->ascii.reject_edit=true;CHECK(app.editor.Apply(EditorAction::SetValue,70));app.Pump(3000);
    btt::Pattern p;CHECK_EQ(app.serial->WorkingTune().ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,70u);
    CHECK(std::string(app.serial->PublicationStatus()).find("unsaved")!=std::string::npos);
    CHECK_EQ(app.peer->ascii.metadata.working.cells[0][0].note,60u);
    CHECK(std::string(app.serial->PublicationStatus()).find("not applied")!=std::string::npos || std::string(app.serial->PublicationStatus()).find("rejected")!=std::string::npos);
    app.peer->reject_tempo=true;CHECK(app.serial->StepTempo(100));app.Pump(300);
    CHECK_EQ(app.serial->WorkingTune().Bpm(),15100u);CHECK_EQ(app.serial->Tempo().State().tempo,15000u);
    CHECK(std::string(app.serial->PublicationStatus()).find("BPM differs")!=std::string::npos);
}
TEST_CASE(BtxBtt_disconnect_retains_dirty_host_authority_without_replay) {
    BtxApplication app;CHECK(app.Load());app.Pump(150);CHECK(app.editor.Apply(EditorAction::SetValue,70));app.Pump(100);
    const auto revision=app.serial->WorkingTune().Revision();const auto prior=*app.editor.Draft();app.peer->ascii.healthy=false;app.Pump(2);
    CHECK(app.serial->BttMismatch());CHECK_EQ(app.serial->WorkingTune().Revision(),revision);CHECK(BroTracker::SamePattern(*app.editor.Draft(),prior));CHECK(app.editor.Locked());
    CHECK_EQ(BroTracker::ResolveTuneTitle({},app.serial->BttDestination()),"ordinary.btt");
}
TEST_CASE(BtxBtt_host_allocation_failure_and_cancellation_release_endpoint_keep_previous_model) {
    for(bool allocation:{false,true}) {
        BtxApplication app;CHECK(app.Load());app.Pump(150);const auto revision=app.serial->WorkingTune().Revision();const auto prior=*app.editor.Draft();
        app.peer->fail_allocation=allocation;app.peer->stall_after_data=!allocation;btx_allocation_failed=false;
        DeviceSd::files["/BroTracker/development/cancelled.btt"].bytes=DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes;
        CHECK(app.serial->RequestPatternLoad("cancelled.btt",app.now));
        for(unsigned n=0;n<10000 && !app.peer->stall && app.serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Pending;++n)app.Pump(1);
        if(!allocation){CHECK(app.peer->stall);app.serial->CancelBttLoad();app.peer->stall=false;}
        app.Pump(200);fail_btx_allocation_size=0;
        CHECK_EQ(BroTracker::ResolveTuneTitle({},app.serial->BttDestination()),"ordinary.btt");
        if(allocation)CHECK(btx_allocation_failed);
        CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Failed);CHECK(app.serial->BttMismatch());
        CHECK_EQ(app.serial->WorkingTune().Revision(),revision);CHECK(BroTracker::SamePattern(*app.editor.Draft(),prior));CHECK(!app.peer->endpoint.Active());
    }
}
TEST_CASE(BtxBtt_RAM_transfer_is_independent_of_caller_working_directory_and_leaves_no_candidates) {
    const auto cwd=std::filesystem::current_path();const auto folder=cwd/"build/btx-btt-load/caller-cwd";
    std::filesystem::create_directories(folder);
    struct Restore{std::filesystem::path original;~Restore(){std::filesystem::current_path(original);}} restore{cwd};
    std::filesystem::current_path(folder);const auto before=std::distance(std::filesystem::directory_iterator(folder),std::filesystem::directory_iterator{});
    {BtxApplication app;CHECK(app.Load());}
    CHECK_EQ(std::distance(std::filesystem::directory_iterator(folder),std::filesystem::directory_iterator{}),before);
}

TEST_CASE(BtxBtt_adopted_document_mute_and_rejected_mute_settle_before_checkpoint) {
    for(bool rejected:{false,true}) {
        BtxApplication app;CHECK(app.Load());app.Pump(150);app.peer->reject_mute=rejected;
        CHECK(app.serial->ToggleChannelMute(0));app.Pump(600);
        CHECK_EQ(app.device.control.Snapshot().mute_mask,rejected?0u:1u);
        CHECK_EQ(app.serial->PlaybackView(app.now)->mute_mask,rejected?0u:1u);
        if(rejected)CHECK(std::strstr(app.serial->PlaybackView(app.now)->mute_status.c_str(),"rejected"));
        else {CHECK(app.serial->ToggleChannelMute(0));app.Pump(600);CHECK_EQ(app.device.control.Snapshot().mute_mask,0u);}
        app.controls->Request(BringUpAction::Exit,"checkpoint after mute",app.now);app.Pump(1800);
        CHECK(app.serial->SessionSaveSucceeded());CHECK(app.controls->Quit());
    }
}
TEST_CASE(BttFixed_explicit_tune_load_clears_actual_device_and_host_mute) {
    for(bool digest:{false,true}) {
        BtxApplication app(true,digest);
        CHECK(app.serial->ToggleChannelMute(3));
        CHECK(!app.serial->RequestPatternLoad("ordinary.btt",app.now)); // Settle the old gesture before changing documents.
        app.Pump(400);
        CHECK_EQ(app.device.control.Snapshot().mute_mask,8u);
        CHECK_EQ(app.device.control.OutputPlayer().MidiPlayer().MuteMask(),8u);
        CHECK_EQ(app.serial->PlaybackView(app.now)->mute_mask,8u);
        const auto old_destination=app.serial->BttDestination();
        CHECK(app.Load());
        CHECK(app.serial->BttDestination()!=old_destination);
        CHECK_EQ(app.device.control.Snapshot().mute_mask,0u);
        CHECK_EQ(app.device.control.OutputPlayer().MidiPlayer().MuteMask(),0u);
        CHECK_EQ(app.serial->PlaybackView(app.now)->mute_mask,0u);
        // Authoritative STATE must also settle the host goal, not replay the old mask.
        const auto commands=app.peer->ascii.commands.size();app.Pump(1000);
        CHECK_EQ(app.device.control.Snapshot().mute_mask,0u);
        for(unsigned n=commands;n<app.peer->ascii.commands.size();++n)
            CHECK(app.peer->ascii.commands[n].rfind("BTMUTE1 SET ",0)!=0);
    }
}
TEST_CASE(BttFixed_failed_or_queued_cancelled_tune_load_preserves_mute_and_document) {
    for(unsigned mode=0;mode<3;++mode) {
        BtxApplication app(true);CHECK(app.serial->ToggleChannelMute(3));app.Pump(400);
        const auto revision=app.serial->WorkingTune().Revision();
        const auto previous=CandidateBytes(app.device.load->AcceptedBacking());
        const auto destination=app.serial->BttDestination();
        if(mode==1)DeviceSd::files["/BroTracker/development/replacement.btt"].bytes={1,2,3};
        if(mode==2)DeviceSd::files["/BroTracker/development/replacement.btt"].bytes=Tune(false,false,16000);
        CHECK(app.serial->RequestPatternLoad("replacement.btt",app.now));
        if(mode==2)app.serial->CancelBttLoad(); // Cancel before any LOAD is transmitted.
        for(unsigned n=0;n<10000 && app.serial->BttLoadInProgress();++n)app.Pump(1);
        app.Pump(400);CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Failed);
        CHECK_EQ(app.serial->WorkingTune().Revision(),revision);CHECK_EQ(app.serial->BttDestination(),destination);
        CHECK_EQ(CandidateBytes(app.device.load->AcceptedBacking()),previous);
        CHECK_EQ(app.device.control.Snapshot().mute_mask,8u);
        CHECK_EQ(app.device.control.OutputPlayer().MidiPlayer().MuteMask(),8u);
        CHECK_EQ(app.serial->PlaybackView(app.now)->mute_mask,8u);
    }
}
TEST_CASE(BtxBtt_rejected_or_pending_visit_returns_without_begin_retry_and_checkpoint_survives) {
    for(bool pending:{false,true})for(auto cancel:{BringUpAction::InstrumentCancel,BringUpAction::BrowserBack}) {
        BtxApplication app;CHECK(app.Load());app.Pump(150);app.peer->reject_visit=!pending;app.peer->hold_visit=pending;
        app.controls->Request(BringUpAction::ScreenUp,"visit",app.now);app.Pump(150);
        CHECK(app.controls->InstrumentScreen());CHECK(!app.serial->InstrumentVisitReady());
        if(!pending)CHECK(!app.serial->InstrumentVisitActive());
        app.controls->Request(cancel,"safe return",app.now);app.Pump(1700);
        CHECK(!app.controls->InstrumentScreen());CHECK(!app.serial->InstrumentVisitActive());
        CHECK_EQ(app.peer->live_visit,0u);
        CHECK_EQ(std::count_if(app.peer->ascii.commands.begin(),app.peer->ascii.commands.end(),[](const auto& s){return s.rfind("BTINS1 VISIT BEGIN ",0)==0;}),1);
        app.controls->Request(BringUpAction::Exit,"checkpoint after visit",app.now);app.Pump(1800);
        CHECK(app.serial->SessionSaveSucceeded());CHECK(app.controls->Quit());
    }
}

TEST_CASE(BtxBtt_supported_visit_keep_cancel_and_busy_end_retain_ownership_until_ack) {
    for(auto action:{BringUpAction::ScreenDown,BringUpAction::InstrumentCancel}) {
        BtxApplication app;CHECK(app.Load());app.Pump(150);
        app.controls->Request(BringUpAction::ScreenUp,"supported visit",app.now);app.Pump(150);
        CHECK(app.serial->InstrumentVisitReady());CHECK(app.controls->InstrumentScreen());
        app.peer->reject_visit=true;
        app.controls->Request(action,"return",app.now);app.Pump(150);
        CHECK(app.serial->InstrumentVisitActive());CHECK(app.controls->InstrumentScreen());
        app.peer->reject_visit=false;app.Pump(1200);
        CHECK(!app.serial->InstrumentVisitActive());CHECK(!app.controls->InstrumentScreen());
        CHECK_EQ(app.peer->live_visit,0u);
    }
}

TEST_CASE(BtxBtt_lost_visit_READY_ends_once_without_replaying_entry) {
    BtxApplication app;CHECK(app.Load());app.Pump(150);app.peer->hold_visit=true;
    app.controls->Request(BringUpAction::ScreenUp,"lost READY",app.now);app.Pump(2000);
    CHECK(!app.serial->InstrumentVisitActive());CHECK_EQ(app.peer->live_visit,0u);
    CHECK(!app.serial->InstrumentVisitError().empty());
    CHECK_EQ(std::count_if(app.peer->ascii.commands.begin(),app.peer->ascii.commands.end(),[](const auto& s){return s.rfind("BTINS1 VISIT BEGIN ",0)==0;}),1);
    app.controls->Request(BringUpAction::InstrumentCancel,"return after reconciled END",app.now);app.Pump(150);
    CHECK(!app.controls->InstrumentScreen());
}

namespace {
struct FreshContext {
    BtxLoadPeer* peer;std::unique_ptr<BringUpSerial> serial;LocalPatternEditor editor;
    std::unique_ptr<BringUpControls> controls;unsigned now=1;
    FreshContext(Fixture& f,bool corrupt=false){auto p=std::make_unique<BtxLoadPeer>(f);peer=p.get();peer->context_cap=true;peer->corrupt=corrupt;peer->corrupt_document=corrupt;
        serial=std::make_unique<BringUpSerial>(nullptr,std::move(p));controls=std::make_unique<BringUpControls>(*serial,nullptr);controls->ObserveEditor(editor);}
    void Pump(unsigned n){while(n--){peer->now=now;serial->Tick(now);serial->SyncEditor(editor,now);controls->Tick(now);now+=2;}}
};
}
TEST_CASE(BttFixed_saved_session_boot_and_host_reconnect_retain_actual_mute) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    CHECK_EQ(f.control.SubmitMute(8,1),PatternRequestStatus::Accepted);
    std::int16_t audio[1];f.control.AudioBlock(audio,1,true);
    auto metadata=SessionMetadata();metadata.mute_mask=f.control.Snapshot().mute_mask;
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);DrainPrivate(f);
    const auto session=DeviceSd::files[kSessionPath].bytes;
    RestartSessionDevice(f);f.control=SelectedPatternBringUpControl{};
    WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Ok);
    CHECK_EQ(restored.mute_mask,8u);
    // Same initialization and existing mute request used by firmware boot activation.
    CHECK_EQ(f.control.InitializeAudio(f.load->tempo(),44100,f.load->projection(),f.load->bindings()),PatternPlayerStatus::Success);
    CHECK_EQ(f.control.SubmitMute(restored.mute_mask,1),PatternRequestStatus::Accepted);
    f.control.AudioBlock(audio,1,true);f.producer.Publish(f.control.OutputPlayer().MidiPlayer());
    f.readback=f.load->projection();f.definitions=f.load->definitions();f.bindings=f.load->bindings();DrainPrivate(f);
    CHECK_EQ(f.control.Snapshot().mute_mask,8u);CHECK_EQ(f.control.OutputPlayer().MidiPlayer().MuteMask(),8u);
    for(unsigned reconnect=0;reconnect<2;++reconnect) {
        FreshContext host(f);host.Pump(5000);CHECK(host.serial->WorkingTune().Ready());
        CHECK_EQ(host.serial->PlaybackView(host.now)->mute_mask,8u);
        CHECK_EQ(f.control.Snapshot().mute_mask,8u);CHECK_EQ(f.control.OutputPlayer().MidiPlayer().MuteMask(),8u);
        for(const auto& command:host.peer->ascii.commands) {
            CHECK(command.rfind("BTBTT1 LOAD",0)!=0);CHECK(command.rfind("BTMUTE1 SET",0)!=0);
        }
    }
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,session);
}
TEST_CASE(BtxBtt_fresh_context_restores_entire_current_checkpoint_not_named_file) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    auto edited=f.readback;edited.cells[0][0].note=71;CHECK(f.load->AcceptEdits(edited));
    // The device working metadata and actual playback baseline are separate.
    f.readback=edited;
    auto session=SessionMetadata();CHECK_EQ(f.load->Checkpoint(session,true),PatternFileResult::Ok);DrainPrivate(f);
    BttWorkingTune expected;CHECK_EQ(expected.AdoptCandidate(f.load->AcceptedBacking()),btt::Result::Ok);
    BttWorkingSnapshot expected_snapshot;CHECK_EQ(expected.Snapshot(expected_snapshot),btt::Result::Ok);
    DeviceSd::files["/Tunes/test.btt"].bytes=Tune(false,false,19900);
    CHECK_EQ(f.control.SubmitMute(2,1),PatternRequestStatus::Accepted);std::int16_t audio[1];f.control.AudioBlock(audio,1,true);
    FreshContext host(f);
    using BroTracker::TuneTitleState;
    bool saw_loading=false;
    for(unsigned n=0;n<5000 && !host.serial->WorkingTune().Ready();++n) {
        host.Pump(1);
        const auto status=host.serial->TuneTitleStatus();
        CHECK(status!=TuneTitleState::Unavailable);
        if(status==TuneTitleState::Loading) {
            saw_loading=true;
            CHECK_EQ(std::string_view(host.serial->Status()),"Loading...");
        }
    }
    CHECK(saw_loading);
    CHECK_EQ(host.serial->TuneTitleStatus(),TuneTitleState::Normal);
    host.Pump(500);
    if(!host.serial->WorkingTune().Ready())std::cerr<<"restore: "<<host.serial->PublicationStatus()<<" context queries="<<host.peer->context_queries<<"\n";
    CHECK(host.serial->WorkingTune().Ready());if(!host.serial->WorkingTune().Ready())return;
    CHECK(!host.serial->NamedSaveBaseline().known);CHECK(host.serial->BttNamedSaveUnsaved());
    CHECK(!host.serial->BttModelDirty()); // Session/adoption cleanliness is independent.
    BttWorkingSnapshot actual;CHECK_EQ(const_cast<BttWorkingTune&>(host.serial->WorkingTune()).Snapshot(actual),btt::Result::Ok);
    CHECK_EQ(CandidateBytes(actual.Document().backing),CandidateBytes(expected_snapshot.Document().backing));
    CHECK_EQ(host.serial->BttPatternId(),f.load->AcceptedPattern());CHECK_EQ(host.serial->BttDestination(),f.load->active_path());
    CHECK_EQ(ResolveTuneTitle({},host.serial->BttDestination()),"test.btt");
    CHECK_EQ(host.editor.Draft()->cells[0][0].note,71);CHECK_EQ(host.editor.Cursor().row,1u);CHECK_EQ(host.editor.Cursor().channel,1u);
    CHECK_EQ(host.serial->PlaybackView(host.now)->mute_mask,2u);
    CHECK_EQ(host.peer->context_queries,2u);
    for(const auto& command:host.peer->ascii.commands){CHECK(command.rfind("BTBTT1 LOAD ",0)!=0);CHECK(command!="BTTEST1 START");CHECK(command!="BTTEST1 STOP");CHECK(command.rfind("BTSTORE1 SAVE ",0)!=0);}
    CHECK(host.serial->ToggleChannelMute(0));host.Pump(300);CHECK_EQ(f.control.Snapshot().mute_mask,3u);
    host.controls->Request(BringUpAction::ScreenUp,"visit after restore",host.now);host.Pump(200);CHECK(host.serial->InstrumentVisitReady());
    host.controls->Request(BringUpAction::BrowserBack,"return",host.now);host.Pump(300);CHECK(!host.controls->InstrumentScreen());
    host.controls->Request(BringUpAction::Exit,"checkpoint restored context",host.now);host.Pump(1800);CHECK(host.serial->SessionSaveSucceeded());
    CHECK(!host.serial->NamedSaveBaseline().known);CHECK(host.serial->BttNamedSaveUnsaved());
}
TEST_CASE(BtxBtt_corrupt_context_transfer_never_adopts_or_checkpoints) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f,true);host.Pump(5000);CHECK(host.peer->corrupted);
    CHECK_EQ(host.serial->TuneTitleStatus(),BroTracker::TuneTitleState::Unavailable);
    CHECK(!host.serial->WorkingTune().Ready());CHECK(host.serial->UserActionsBlocked());CHECK(!host.serial->SessionSaveSucceeded());
}

TEST_CASE(BtxBtt_context_revision_race_retries_boundedly_without_mixing) {
    for(bool repeated:{false,true}) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);
        host.peer->change_once=!repeated;host.peer->change_always=repeated;host.Pump(8000);
        std::cerr<<"race repeated="<<repeated<<" queries="<<host.peer->context_queries<<" status="<<host.serial->PublicationStatus()<<" gen="<<f.load->MusicalGeneration()<<"\n";
        CHECK_EQ(host.peer->context_queries,repeated?4u:3u);
        CHECK_EQ(host.serial->WorkingTune().Ready(),!repeated);
        if(!repeated){CHECK_EQ(host.editor.Draft()->cells[0][0].note,62);btt::Pattern p;CHECK_EQ(host.serial->WorkingTune().ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,62u);}
        else CHECK(host.serial->UserActionsBlocked());
    }
}
TEST_CASE(BtxBtt_context_interruption_and_cancellation_never_checkpoint_or_publish) {
    for(bool cancel:{false,true}) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);
        if(!cancel)host.peer->drop=true;
        else host.peer->stall_after_data=true;
        host.Pump(1500);if(cancel){CHECK(host.serial->BttLoadInProgress());host.serial->CancelBttLoad();host.peer->stall=false;host.Pump(1000);}
        CHECK(!host.serial->WorkingTune().Ready());CHECK(!host.serial->SessionSaveSucceeded());
        for(const auto& command:host.peer->ascii.commands){CHECK(command.rfind("BTPUBLISH1 BEGIN ",0)!=0);CHECK(command.rfind("BTSTORE1 SAVE ",0)!=0);}
    }
}
TEST_CASE(BtxBtt_context_playing_defers_without_automatic_STOP_and_keeps_user_STOP) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);host.peer->force_playing=true;
    host.Pump(2000);CHECK_EQ(host.peer->acquires,0u);CHECK(!host.serial->WorkingTune().Ready());
    CHECK(std::strstr(host.serial->PublicationStatus(),"deferred until STOP"));
    CHECK(std::find(host.peer->ascii.commands.begin(),host.peer->ascii.commands.end(),"BTTEST1 STOP")==host.peer->ascii.commands.end());
    CHECK(host.serial->Stop());host.Pump(5000);std::cerr<<"defer status="<<host.serial->PublicationStatus()<<" queries="<<host.peer->context_queries<<" state="<<host.serial->Playing()<<"\n";CHECK(host.serial->WorkingTune().Ready());
}
TEST_CASE(BtxBtt_context_dirty_reconnect_preserves_surviving_host_draft) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);host.Pump(4000);
    CHECK(host.serial->WorkingTune().Ready());CHECK(host.editor.Apply(EditorAction::SetValue,73));host.Pump(1);
    const auto prior=*host.editor.Draft();const auto revision=host.serial->WorkingTune().Revision();const auto queries=host.peer->context_queries;
    host.peer->ascii.healthy=false;host.Pump(1);host.peer->ascii.healthy=true;host.Pump(5000);
    CHECK(SamePattern(*host.editor.Draft(),prior));CHECK_EQ(host.serial->WorkingTune().Revision(),revision);
    CHECK_EQ(host.peer->context_queries,queries);CHECK(host.serial->UserActionsBlocked());
}

TEST_CASE(BtxBtt_context_adopts_working_edits_separately_from_playback_baseline) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    const auto baseline=f.readback;auto working=baseline;working.cells[0][0].note=74;
    CHECK(f.load->AcceptEdits(working));FreshContext host(f);host.peer->ascii.metadata.working=working;host.Pump(5000);
    CHECK(host.serial->WorkingTune().Ready());CHECK(SamePattern(host.editor.Baseline()->pattern,baseline));
    CHECK(SamePattern(*host.editor.Draft(),working));CHECK(host.editor.Dirty());CHECK(!host.serial->BttModelDirty());
    btt::Pattern p;CHECK_EQ(host.serial->WorkingTune().ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,74u);
    for(const auto& command:host.peer->ascii.commands)CHECK(command.rfind("BTPUBLISH1 BEGIN ",0)!=0);
}
TEST_CASE(BtxBtt_clean_reconnect_recovers_current_context_without_named_file_LOAD) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);host.Pump(4000);
    CHECK(host.serial->WorkingTune().Ready());const auto queries=host.peer->context_queries;
    host.peer->ascii.healthy=false;host.Pump(1);host.peer->ascii.healthy=true;host.Pump(5000);
    CHECK(host.serial->WorkingTune().Ready());CHECK_EQ(host.peer->context_queries,queries+2);
    CHECK(!host.serial->UserActionsBlocked());CHECK_EQ(host.serial->BttDestination(),f.load->active_path());
}

TEST_CASE(BtxBtt_discovery_fixture_matches_production_routes_and_order) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);BtxLoadPeer peer(f);peer.context_cap=true;
    peer.Dispatch("BTTEST1 HELLO");const auto hello=peer.ascii.rx;
    CHECK(hello.find("BTBTT1 PRIVATE")==std::string::npos);
    CHECK(hello.find("BTAUDIO1 CAP")<hello.find("BTTEST1 STATE"));
    CHECK(hello.find("BTBTT1 CONTEXTCAP")<hello.find("BTBTT1 STATE"));
    CHECK(hello.find("BTPATTERN1 SNAPCAP")<hello.find("BTBTT1 STATE"));
    CHECK(hello.find("BTBTT1 STATE")<hello.find("BTTEMPO1 CAP"));
    peer.ascii.rx.clear();peer.Dispatch("BTTEST1 STATUS");const auto status=peer.ascii.rx;
    CHECK(status.find("BTTEST1 STATE")!=std::string::npos);
    CHECK(status.find("BTBTT1 PRIVATE")==std::string::npos);CHECK(status.find("BTBTT1 STATE")==std::string::npos);
    CHECK(status.find(" CAP ")==std::string::npos);CHECK(status.find("BTSESSION1 VIEW")==std::string::npos);
    peer.ascii.rx.clear();peer.Dispatch("BTBTT1 STATUS");
    CHECK(peer.ascii.rx.find("BTBTT1 STATE")<peer.ascii.rx.find("BTBTT1 PRIVATE"));
}
TEST_CASE(BtxBtt_explicit_readiness_busy_to_ready_then_complete_adoption_without_STOP) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);host.peer->busy_private=3;
    host.Pump(6000);CHECK(host.serial->WorkingTune().Ready());CHECK_EQ(host.peer->private_queries,4u);CHECK_EQ(host.peer->context_queries,2u);
    const auto& commands=host.peer->ascii.commands;
    CHECK(std::find(commands.begin(),commands.end(),"BTBTT1 STATUS")<std::find(commands.begin(),commands.end(),"BTBTT1 CONTEXT 1"));
    CHECK(std::find(commands.begin(),commands.end(),"BTTEST1 STOP")==commands.end());
    for(const auto& reply:host.peer->discovery_replies)CHECK(reply.find("BTBTT1 PRIVATE")==std::string::npos);
}
TEST_CASE(BtxBtt_initial_rejected_pattern_read_releases_startup_without_manual_STOP) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);host.peer->late_state=true;
    host.Pump(6000);CHECK_EQ(host.peer->rejected_reads,1u);CHECK(host.serial->WorkingTune().Ready());CHECK(host.editor.Ready());
    CHECK_EQ(host.peer->private_queries,1u);
    CHECK(std::find(host.peer->ascii.commands.begin(),host.peer->ascii.commands.end(),"BTTEST1 STOP")==host.peer->ascii.commands.end());
}
TEST_CASE(BtxBtt_missing_rejected_or_nonready_discovery_fails_within_stopped_deadline) {
    for(unsigned fault=0;fault<4;++fault){
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);
        host.peer->missing_private=fault==0;host.peer->reject_private=fault==1;host.peer->state_only_private=fault==2;host.peer->busy_private=fault==3?100000:0;
        for(unsigned second=0;second<80;++second){host.Pump(10);host.now+=1000;}
        CHECK(!host.serial->WorkingTune().Ready());CHECK(!host.serial->BttLoadInProgress());CHECK(host.serial->UserActionsBlocked());
        CHECK(std::strstr(host.serial->PublicationStatus(),fault==1?"rejected":"timed out"));
        CHECK(host.peer->private_queries>0 && host.peer->private_queries<=60);CHECK_EQ(host.peer->context_queries,0u);CHECK_EQ(host.peer->acquires,0u);
        CHECK(!host.serial->SessionSaveSucceeded());
        host.controls->Request(BringUpAction::Exit,"after discovery failure",host.now);host.Pump(100);
        CHECK(host.serial->ExitReady());CHECK(host.controls->Quit());CHECK(host.serial->ExitStatus().find("SAVE was not performed")!=std::string::npos);
        for(const auto& command:host.peer->ascii.commands)CHECK(command.rfind("BTSTORE1 SAVE ",0)!=0);
    }
}
TEST_CASE(BtxBtt_exit_during_stalled_preadmission_closes_without_unsafe_SAVE) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);const auto files=DeviceSd::files;
    FreshContext host(f);host.peer->missing_private=true;host.Pump(600);
    host.controls->Request(BringUpAction::Exit,"stalled discovery",host.now);host.Pump(9000);
    CHECK(host.serial->ExitReady());CHECK(host.controls->Quit());CHECK(!host.serial->SessionSaveSucceeded());
    CHECK(host.serial->ExitStatus().find("SAVE was not performed")!=std::string::npos);CHECK(!host.serial->BttLoadInProgress());
    CHECK_EQ(host.peer->acquires,0u);
    for(const auto& command:host.peer->ascii.commands)CHECK(command.rfind("BTSTORE1 SAVE ",0)!=0);
    for(const auto& file:files){CHECK(DeviceSd::files.count(file.first));CHECK_EQ(DeviceSd::files[file.first].bytes,file.second.bytes);}
}
TEST_CASE(BtxBtt_playing_and_paused_deferral_excludes_deadline_and_preserves_priority_STOP) {
    for(bool paused:{false,true}){
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);
        host.peer->force_playing=!paused;host.peer->force_paused=paused;
        for(unsigned second=0;second<80;++second){host.Pump(10);host.now+=1000;}
        CHECK(!host.serial->WorkingTune().Ready());CHECK(std::strstr(host.serial->PublicationStatus(),"deferred until STOP"));
        CHECK_EQ(host.peer->private_queries,0u);CHECK_EQ(host.peer->acquires,0u);
        const auto mark=host.peer->ascii.commands.size();CHECK(host.serial->Stop());host.Pump(1);
        CHECK(host.peer->ascii.commands.size()>mark);if(host.peer->ascii.commands.size()>mark)CHECK_EQ(host.peer->ascii.commands[mark],"BTTEST1 STOP");
        host.Pump(5000);CHECK(host.serial->WorkingTune().Ready());CHECK_EQ(host.peer->context_queries,2u);
    }
}
TEST_CASE(BtxBtt_exit_during_admitted_transfer_is_bounded_without_claiming_release_or_SAVE) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);host.peer->stall_after_data=true;
    host.Pump(1500);CHECK(host.serial->BttLoadInProgress());
    host.controls->Request(BringUpAction::Exit,"stalled admitted transfer",host.now);host.Pump(9000);
    CHECK(host.serial->ExitReady());CHECK(host.controls->Quit());CHECK(!host.serial->SessionSaveSucceeded());CHECK(!host.serial->BttLoadInProgress());
    const auto commands=host.peer->ascii.commands.size();
    host.peer->stall=false;host.Pump(1000);
    CHECK_EQ(host.peer->ascii.commands.size(),commands); // Close is finished; queued read cancellation is not confirmed.
    CHECK(host.serial->ExitStatus().find("outcome is uncertain")!=std::string::npos);
    for(const auto& command:host.peer->ascii.commands)CHECK(command.rfind("BTSTORE1 SAVE ",0)!=0);
}

TEST_CASE(BtxBtt_configured_startup_does_not_seed_fixture_before_current_context) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);
    host.serial->SetStartupPattern("patern4");host.serial->ConfigureStartupFallback();host.peer->late_state=true;
    host.Pump(5000);CHECK(host.serial->WorkingTune().Ready());CHECK(host.editor.Ready());
    CHECK_EQ(host.peer->rejected_reads,1u);CHECK_EQ(host.peer->private_queries,1u);
    for(const auto& command:host.peer->ascii.commands){CHECK(command.rfind("BTSTORE1 LOAD ",0)!=0);CHECK(command.rfind("BTSTORE1 NEW ",0)!=0);CHECK(command!="BTTEST1 STOP");}
}

TEST_CASE(BtxBtt_stopped_deadline_covers_discovery_and_transfer_as_one_attempt) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);FreshContext host(f);
    host.peer->busy_private=55;host.peer->missing_context=true;
    for(unsigned second=0;second<62;++second){host.Pump(10);host.now+=1000;}
    CHECK_EQ(host.peer->private_queries,56u);CHECK_EQ(host.peer->context_queries,1u);
    CHECK(!host.serial->BttLoadInProgress());CHECK(!host.serial->WorkingTune().Ready());
    CHECK(std::strstr(host.serial->PublicationStatus(),"timed out"));CHECK(!host.serial->SessionSaveSucceeded());
}

namespace {
std::vector<uint8_t> AuditGolden(){
    const auto path=std::filesystem::path(__FILE__).parent_path()/"fixtures/audit-current-session.btt";
    std::ifstream input(path,std::ios::binary);CHECK(input.good());
    return {std::istreambuf_iterator<char>(input),{}};
}
void AuditResources(){for(const auto* path:{"/Samples/test2.wav","/Samples/_new/bb1-160bpm.wav","/Samples/Wav-LQ/Acid/303-02_a.wav"})DeviceSd::files[path].bytes=Wav();}
void CompareAudit(const BringUpSerial& serial,Fixture& device,const std::vector<uint8_t>& bytes){
    const auto& model=serial.WorkingTune();CHECK(model.Ready());if(!model.Ready())return;
    CHECK_EQ(serial.BttPatternId(),1u);CHECK_EQ(serial.BttDestination(),"BroTracker/development/audit-current-session.btt");
    CHECK_EQ(ResolveTuneTitle({},serial.BttDestination()),"audit-current-session.btt");
    CHECK_EQ(model.PatternIds(),std::vector<uint32_t>({1}));CHECK_EQ(model.Order(),std::vector<uint32_t>({1}));
    CHECK_EQ(model.InstrumentIds().size(),6u);CHECK_EQ(model.Bpm(),15500u);
    btt::Document document;btt::Workspace work;
    CHECK_EQ(btt::Validate(device.load->AcceptedBacking(),document,work),btt::Result::Ok);
    CHECK_EQ(document.saved_bytes,4472u);CHECK_EQ(document.whole_crc,4223378512u);
    CHECK_EQ(CandidateBytes(document.backing),bytes); // Accepted device source is the exact file.
    btt::Pattern expected,actual;CHECK_EQ(btt::Materialize(document,1,expected,work),btt::Result::Ok);
    CHECK_EQ(model.ReadPattern(1,actual),btt::Result::Ok);CHECK_EQ(actual.rows,32u);CHECK_EQ(actual.channels,8u);
    for(unsigned i=0;i<256;++i){const auto a=actual.At(i),e=expected.At(i);CHECK_EQ(a.note,e.note);CHECK_EQ(a.instrument,e.instrument);CHECK_EQ(a.timing,e.timing);CHECK_EQ(a.fx,e.fx);CHECK_EQ(a.values,e.values);}
    for(unsigned i=0;i<document.count;++i){const auto& entry=document.entries[i];char type[5]{};std::memcpy(type,entry.type,4);
        std::vector<uint8_t> section,expected_bytes(entry.length);
        for(unsigned at=0;at<entry.length;at+=512){const auto n=std::min(512u,entry.length-at);CHECK_EQ(document.backing->read(entry.offset+at,expected_bytes.data()+at,n),n);}
        CHECK_EQ(model.OriginalSection(type,entry.id,section),btt::Result::Ok);CHECK_EQ(section,expected_bytes);
    }
    for(unsigned i=0;i<6;++i){CHECK_EQ(device.load->StableId(i),i+1);btt::SavedInstrument instrument;CHECK_EQ(model.ReadInstrument(i+1,instrument),btt::Result::Ok);
        if(i<2){CHECK_EQ(instrument.type,2u);CHECK_EQ(instrument.midi,12u);CHECK_EQ(device.definitions.At(i)->midi_channel,12u);}
        else if(i==2)CHECK_EQ(instrument.type,3u);
        else {CHECK_EQ(instrument.type,1u);CHECK_EQ(instrument.root,60u);CHECK_EQ(instrument.fine,i==5?72u:0u);
            CHECK_EQ(device.definitions.At(i)->tuning.root,60u);CHECK_EQ(device.definitions.At(i)->tuning.cents,i==5?72u:0u);
            const char* paths[]={"Samples/test2.wav","Samples/_new/bb1-160bpm.wav","Samples/Wav-LQ/Acid/303-02_a.wav"};
            CHECK_EQ(std::string(device.definitions.At(i)->resource),paths[i-3]);
        }
    }
}
}
TEST_CASE(BtxBtt_exact_audit_golden_explicit_GUI_path_adopts_complete_document_and_controls) {
    BtxApplication app(true);CHECK(app.serial->WorkingTune().Ready());CHECK(app.Load());app.Pump(200);
    const auto bytes=AuditGolden();CHECK_EQ(bytes.size(),4472u);AuditResources();
    DeviceSd::files["/BroTracker/development/audit-current-session.btt"].bytes=bytes;app.peer->list_name="audit-current-session.btt";
    CHECK(app.Load());if(!app.serial->WorkingTune().Ready() || app.serial->BttPatternId()!=1)return;app.Pump(300);
    CompareAudit(*app.serial,app.device,bytes);
    CHECK(app.editor.Ready());if(!app.editor.Ready())return;CHECK_EQ(app.editor.Draft()->active_rows,32u);CHECK_EQ(app.editor.Draft()->active_channels,8u);
    CHECK(app.serial->ToggleChannelMute(0));app.Pump(300);CHECK_EQ(app.device.control.Snapshot().mute_mask,1u);CHECK_EQ(app.serial->PlaybackView(app.now)->mute_mask,1u);
    CHECK(app.serial->ToggleChannelMute(0));app.Pump(300);CHECK_EQ(app.device.control.Snapshot().mute_mask,0u);
    for(auto action:{BringUpAction::InstrumentCancel,BringUpAction::BrowserBack}){
        app.controls->Request(BringUpAction::ScreenUp,"audit visit",app.now);app.Pump(100);CHECK(app.serial->InstrumentVisitReady());
        app.controls->Request(action,"audit return",app.now);app.Pump(150);CHECK(!app.controls->InstrumentScreen());CHECK(!app.serial->InstrumentVisitActive());
    }
    CHECK(app.editor.Apply(EditorAction::SetValue,62));app.Pump(300);btt::Pattern edited;CHECK_EQ(app.serial->WorkingTune().ReadPattern(1,edited),btt::Result::Ok);CHECK_EQ(edited.At(0).note,62u);
    app.controls->Request(BringUpAction::Exit,"audit checkpoint",app.now);app.Pump(1800);CHECK(app.serial->SessionSaveSucceeded());CHECK(app.controls->Quit());
    CHECK_EQ(DeviceSd::files["/BroTracker/development/audit-current-session.btt"].bytes,bytes);
}
TEST_CASE(BtxBtt_audit_invalid_or_source_IO_failure_preserves_prior_host_and_document) {
    for(bool io:{false,true}){
        BtxApplication app(true);CHECK(app.Load());app.Pump(200);const auto revision=app.serial->WorkingTune().Revision();const auto prior=CandidateBytes(app.device.load->AcceptedBacking());const auto destination=app.serial->BttDestination();
        auto bytes=AuditGolden();AuditResources();if(!io)bytes.back()^=1;
        DeviceSd::files["/BroTracker/development/invalid-audit.btt"].bytes=bytes;app.peer->list_name="invalid-audit.btt";
        if(io)DeviceSd::fail_read_path="/BroTracker/development/invalid-audit.btt";
        CHECK(!app.Load());DeviceSd::fail_read_path.clear();
        CHECK_EQ(app.device.load->phase(),LoadPhase::Failed);CHECK_EQ(app.serial->WorkingTune().Revision(),revision);CHECK_EQ(app.serial->BttDestination(),destination);
        CHECK_EQ(CandidateBytes(app.device.load->AcceptedBacking()),prior);
        CHECK_EQ(std::string(app.device.load->reason()),io?"snapshot-read-or-source-change":"btt-validation-or-io");
        // Entering Load/Save normally checkpoints the prior tune. A failed
        // replacement must leave that durable prior document, never the input.
        SdBttSession checkpoint;BttSessionInfo info;btt::Document saved;btt::Workspace work;
        CHECK_EQ(checkpoint.Open(kSessionPath,info,saved,work),PatternFileResult::Ok);
        CHECK_EQ(std::string(info.destination),destination);CHECK_EQ(CandidateBytes(saved.backing),prior);
        saved.backing.reset();CHECK(checkpoint.FinishRead());
    }
}

TEST_CASE(BtxBtt_audit_incomplete_readback_retries_read_only_with_fresh_identity) {
    for(bool missing_end:{false,true}){
        BtxApplication app(true);CHECK(app.Load());app.Pump(200);
        const auto bytes=AuditGolden();AuditResources();
        DeviceSd::files["/BroTracker/development/audit-current-session.btt"].bytes=bytes;app.peer->list_name="audit-current-session.btt";
        if(missing_end)app.peer->missing_ends=1;else app.peer->gap_reads=1;
        CHECK(app.Load());app.Pump(200);CompareAudit(*app.serial,app.device,bytes);
        CHECK_EQ(app.peer->audit_read_ids.size(),2u);
        if(app.peer->audit_read_ids.size()==2)CHECK(app.peer->audit_read_ids[0]!=app.peer->audit_read_ids[1]);
        CHECK_EQ(std::count(app.peer->ascii.commands.begin(),app.peer->ascii.commands.end(),"BTBTT1 LOAD 0 BroTracker/development/audit-current-session.btt"),1);
        app.controls->Request(BringUpAction::Exit,"retry checkpoint",app.now);app.Pump(1800);
        CHECK(app.serial->SessionSaveSucceeded());CHECK(app.controls->Quit());
    }
}
TEST_CASE(BtxBtt_audit_readback_exhaustion_fails_bounded_without_unsafe_save) {
    BtxApplication app(true);CHECK(app.Load());app.Pump(200);
    const auto revision=app.serial->WorkingTune().Revision();const auto destination=app.serial->BttDestination();
    AuditResources();DeviceSd::files["/BroTracker/development/audit-current-session.btt"].bytes=AuditGolden();app.peer->list_name="audit-current-session.btt";app.peer->gap_reads=10;
    const auto start=app.now;CHECK(!app.Load());CHECK(app.now-start<15000);
    CHECK_EQ(app.peer->audit_read_ids.size(),3u);CHECK_EQ(app.serial->WorkingTune().Revision(),revision);CHECK_EQ(app.serial->BttDestination(),destination);
    const auto before=std::count_if(app.peer->ascii.commands.begin(),app.peer->ascii.commands.end(),[](const auto& c){return c.rfind("BTSTORE1 SAVE ",0)==0;});
    CHECK(before>0); // Load/Save entry checkpointed the prior complete tune.
    app.controls->Request(BringUpAction::Exit,"failed adoption exit",app.now);app.Pump(9000);
    CHECK(app.controls->Quit());CHECK(app.serial->ExitStatus().find("recovery is required")!=std::string::npos);
    CHECK_EQ(std::count_if(app.peer->ascii.commands.begin(),app.peer->ascii.commands.end(),[](const auto& c){return c.rfind("BTSTORE1 SAVE ",0)==0;}),before);
}

TEST_CASE(BtxBtt_digest_golden_confirms_actual_apply_without_baseline_GET) {
    for(unsigned lost:{0u,1u}){
        BtxApplication app(true,true);
        const auto mark=app.peer->ascii.commands.size();
        AuditResources();const auto bytes=AuditGolden();
        DeviceSd::files["/BroTracker/development/audit-current-session.btt"].bytes=bytes;
        app.peer->list_name="audit-current-session.btt";app.peer->lost_digest_receipts=lost;app.peer->drop_apply_notice=lost!=0;
        CHECK(app.Load());app.Pump(400);CompareAudit(*app.serial,app.device,bytes);
        CHECK_EQ(app.peer->digest_queries,1u+lost);
        unsigned named_loads=0;
        for(auto i=mark;i<app.peer->ascii.commands.size();++i){
            const auto& command=app.peer->ascii.commands[i];
            named_loads+=command.rfind("BTBTT1 LOAD2 1 ",0)==0;
            CHECK(command.rfind("BTPATTERN1 GET ",0)!=0);
        }
        CHECK_EQ(named_loads,1u);
        CHECK(app.editor.Ready());if(!app.editor.Ready())continue;
        CHECK_EQ(app.editor.Draft()->active_rows,32u);
        CHECK(app.editor.Apply(EditorAction::SetValue,62));app.Pump(300);
        btt::Pattern edited;CHECK_EQ(app.serial->WorkingTune().ReadPattern(1,edited),btt::Result::Ok);CHECK_EQ(edited.At(0).note,62u);
        CHECK(app.editor.Apply(EditorAction::SetValue,60));app.Pump(300);
        const auto exit_mark=app.peer->ascii.commands.size();
        app.controls->Request(BringUpAction::Exit,"digest checkpoint",app.now);app.Pump(1800);
        CHECK(app.serial->SessionSaveSucceeded());CHECK(app.controls->Quit());
        CHECK_EQ(std::count_if(app.peer->ascii.commands.begin()+exit_mark,app.peer->ascii.commands.end(),
            [](const auto& c){return c.rfind("BTSTORE1 SAVE ",0)==0;}),1);
    }
}

TEST_CASE(BtxBtt_digest_rejects_mismatch_stale_receipt_changed_tempo_and_total_loss) {
    for(unsigned fault=0;fault<4;++fault){
        BtxApplication app(true,true);
        CHECK(app.serial->WorkingTune().Ready());
        const auto revision=app.serial->WorkingTune().Revision();
        const auto destination=app.serial->BttDestination();
        AuditResources();const auto bytes=AuditGolden();
        DeviceSd::files["/BroTracker/development/audit-current-session.btt"].bytes=bytes;
        app.peer->list_name="audit-current-session.btt";
        app.peer->wrong_digest=fault==0;app.peer->wrong_identity=fault==1;
        app.peer->change_digest_tempo=fault==2;app.peer->lost_digest_receipts=fault==3?3:0;
        const auto mark=app.peer->ascii.commands.size();
        CHECK(!app.Load());CHECK(app.serial->BttMismatch());
        CHECK_EQ(app.serial->WorkingTune().Revision(),revision);
        CHECK_EQ(app.serial->BttDestination(),destination);
        CHECK_EQ(app.device.load->AcceptedPattern(),1u);
        CHECK_EQ(app.peer->digest_queries,fault==3?3u:1u);
        unsigned named_loads=0;
        for(auto i=mark;i<app.peer->ascii.commands.size();++i){
            const auto& command=app.peer->ascii.commands[i];
            named_loads+=command.rfind("BTBTT1 LOAD2 1 ",0)==0;
            CHECK(command.rfind("BTPATTERN1 GET ",0)!=0);
        }
        CHECK_EQ(named_loads,1u);
        const auto exit_mark=app.peer->ascii.commands.size();
        app.controls->Request(BringUpAction::Exit,"digest failed",app.now);app.Pump(4000);
        CHECK(app.controls->Quit());CHECK(app.serial->ExitStatus().find("recovery is required")!=std::string::npos);
        for(auto i=exit_mark;i<app.peer->ascii.commands.size();++i)
            CHECK(app.peer->ascii.commands[i].rfind("BTSTORE1 SAVE ",0)!=0);
    }
}

namespace {
void BootAuditSession(Fixture& f) {
    AuditResources();
    DeviceSd::files["/Tunes/test.btt"].bytes=AuditGolden();
    CHECK(f.Begin(1));f.Ready();f.Commit();DrainPrivate(f);
    auto session=SessionMetadata();
    CHECK_EQ(f.load->Checkpoint(session,true),PatternFileResult::Ok);DrainPrivate(f);
    RestartSessionDevice(f);
    CHECK_EQ(RestoreEither(f,session),PatternFileResult::Ok);DrainPrivate(f);
    f.control.~SelectedPatternBringUpControl();
    new (&f.control) SelectedPatternBringUpControl;
    f.readback=f.load->projection();
    CHECK_EQ(f.control.InitializeAudio(f.load->tempo(),44100,f.readback,f.load->bindings(),f.load->tempo()),
             PatternPlayerStatus::Success);
}
unsigned BootCommands(const FreshContext& host,std::string_view prefix) {
    return unsigned(std::count_if(host.peer->ascii.commands.begin(),host.peer->ascii.commands.end(),
        [prefix](const auto& command){return command.rfind(prefix,0)==0;}));
}
}

TEST_CASE(BtxBtt_boot_receipt_bypasses_reproduced_startup_baseline_gaps) {
    for(bool capable:{false,true}){
        Fixture f;BootAuditSession(f);
        FreshContext host(f);host.peer->boot_cap=capable;host.peer->startup_gaps=true;
        host.Pump(5000);
        CHECK_EQ(host.peer->framed_baseline_reads,capable?0u:3u);
        CHECK_EQ(BootCommands(host,"BTPREVIEW1 GET "),0u);
        CHECK_EQ(host.peer->boot_queries,capable?2u:0u);
        CHECK_EQ(host.serial->WorkingTune().Ready(),capable);
        if(capable){
            CHECK(host.editor.Ready());
            if(host.editor.Ready()){
                CHECK(SamePattern(host.editor.Baseline()->pattern,f.readback));
                CHECK(SamePattern(*host.editor.Draft(),f.readback));
            }
            CHECK(!host.serial->UserActionsBlocked());
            CHECK_EQ(host.serial->BttPatternId(),1u);
            host.controls->Request(BringUpAction::Exit,"verified boot",host.now);host.Pump(1800);
            CHECK(host.controls->Quit());CHECK(host.serial->SessionSaveSucceeded());
            CHECK_EQ(BootCommands(host,"BTSTORE1 SAVE "),1u);
        }else CHECK(host.serial->UserActionsBlocked());
    }
}

namespace {
void MeasureRestoredEditor(FreshContext& host, const RealtimePattern& expected, const char* scenario) {
    unsigned framed_at=0, framed_host_bytes=0, framed_device_bytes=0, framed_commands=0;
    for(unsigned i=0;i<5000;++i) {
        const auto turn=host.now;
        host.Pump(1);
        if(!framed_at && host.peer->owner.Framed()) {
            framed_at=turn;
            framed_host_bytes=host.peer->host_wire_bytes;
            framed_device_bytes=host.peer->device_wire_bytes;
            framed_commands=host.peer->dispatched_commands;
        }
        if(!host.editor.Ready() || !host.serial->WorkingTune().Ready() || host.serial->UserActionsBlocked())continue;
        CHECK(framed_at);
        CHECK(SamePattern(*host.editor.Draft(),expected));
        std::printf("%s CDC fixture: ready at %u logical ms (%u after framing), command lines %u (%u after framing), host/device bytes %u/%u (%u/%u after framing), BTT download acquisitions %u\n",
            scenario,turn-1,turn-framed_at,host.peer->dispatched_commands,host.peer->dispatched_commands-framed_commands,
            host.peer->host_wire_bytes,host.peer->device_wire_bytes,host.peer->host_wire_bytes-framed_host_bytes,
            host.peer->device_wire_bytes-framed_device_bytes,host.peer->acquires);
        return;
    }
    CHECK(false);
}
}

TEST_CASE(BtxBtt_reboot_fixture_measures_verified_editor_readiness) {
    Fixture f;
    BootAuditSession(f);
    FreshContext host(f);
    host.peer->boot_cap=true;
    host.peer->startup_gaps=true;
    MeasureRestoredEditor(host,f.readback,"Reboot");
    CHECK_EQ(host.peer->boot_queries,2u);
    CHECK_EQ(host.peer->framed_baseline_reads,0u);
}

TEST_CASE(BtxBtt_boot_receipt_refuses_uncertain_proof_without_text_fallback_or_SAVE) {
    using Fault=BtxLoadPeer::BootFault;
    for(const auto fault:{Fault::None,Fault::Stale,Fault::Missing,Fault::ExplicitReceipt,Fault::StaleRecheck,Fault::BadDigest}){
        Fixture f;BootAuditSession(f);
        if(fault==Fault::None)
            CHECK(f.control.InitializeAudio(0,44100,f.readback,f.load->bindings())!=PatternPlayerStatus::Success);
        FreshContext host(f);host.peer->boot_cap=true;host.peer->boot_fault=fault;
        host.Pump(fault==Fault::Missing || fault==Fault::ExplicitReceipt?32000:5000);
        CHECK_EQ(host.peer->boot_queries,fault==Fault::StaleRecheck?2u:1u);
        CHECK(!host.serial->WorkingTune().Ready());CHECK(host.serial->UserActionsBlocked());
        CHECK_EQ(host.peer->framed_baseline_reads,0u);
        CHECK_EQ(BootCommands(host,"BTPREVIEW1 GET "),0u);
        host.controls->Request(BringUpAction::Exit,"unverified boot",host.now);host.Pump(9000);
        CHECK(host.controls->Quit());CHECK(!host.serial->SessionSaveSucceeded());
        CHECK_EQ(BootCommands(host,"BTSTORE1 SAVE "),0u);
    }
}

TEST_CASE(BtxBtt_boot_receipt_confirmed_divergence_reads_two_distinct_states) {
    Fixture f;BootAuditSession(f);
    auto working=f.readback;working.cells[0][0].note=74;
    CHECK(f.load->AcceptEdits(working));
    FreshContext host(f);host.peer->boot_cap=true;host.peer->ascii.metadata.working=working;
    host.Pump(5000);
    CHECK_EQ(host.peer->boot_queries,1u);CHECK_EQ(host.peer->framed_baseline_reads,1u);
    CHECK(BootCommands(host,"BTPREVIEW1 GET ")>=1u);
    CHECK(host.serial->WorkingTune().Ready());CHECK(host.editor.Ready());
    if(host.editor.Ready()){
        CHECK(SamePattern(host.editor.Baseline()->pattern,f.readback));
        CHECK(SamePattern(*host.editor.Draft(),working));
    }
}

namespace {
struct SameBootCheckpoint {
    Fixture device;
    PatternPreviewReadback metadata;
    PatternPublication preview;
    explicit SameBootCheckpoint(bool reverse=true,bool tempo_split=false) {
        BootAuditSession(device);
        DeviceSd::files["/BroTracker/development/audit-current-session.btt"].bytes=AuditGolden();
        FreshContext host(device);
        host.peer->boot_cap=host.peer->digest_cap=host.peer->current_cap=true;
        host.peer->list_name="audit-current-session.btt";
        host.Pump(4000);
        CHECK(host.serial->WorkingTune().Ready());
        CHECK_EQ(host.peer->boot_queries,2u);
        CHECK_EQ(host.peer->current_queries,0u);
        host.controls->Request(BringUpAction::ScreenLeft,"enter file screen",host.now);host.Pump(150);
        CHECK(host.controls->LoadSaveScreen());
        host.controls->Request(BringUpAction::BrowserConfirm,"Load menu",host.now);host.Pump(100);
        if(host.controls->WavDirectory()=="/BroTracker") {
            host.controls->Request(BringUpAction::BrowserDown,"development",host.now);host.controls->Request(BringUpAction::BrowserConfirm,"directory",host.now);host.Pump(100);
        }
        host.controls->Request(BringUpAction::BrowserDown,"file",host.now);
        host.controls->Request(BringUpAction::BrowserConfirm,"select",host.now);
        host.controls->Request(BringUpAction::BrowserConfirm,"confirm",host.now);host.Pump(1500);
        CHECK_EQ(host.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
        CHECK_EQ(host.peer->digest_queries,1u);
        CHECK_EQ(device.load->MusicalGeneration(),2u);
        if(!host.editor.Ready()){CHECK(false);return;}
        CHECK_EQ(host.editor.Draft()->cells[0][0].note,60);
        CHECK(host.editor.Apply(EditorAction::SetValue,61));host.Pump(300);
        CHECK_EQ(host.peer->ascii.metadata.working.cells[0][0].note,61);
        if(reverse){
            CHECK(host.editor.Apply(EditorAction::SetValue,60));host.Pump(300);
            CHECK_EQ(device.load->MusicalGeneration(),4u);
        }
        host.controls->Request(BringUpAction::Start,"play",host.now);host.Pump(50);
        host.controls->Request(BringUpAction::Stop,"stop",host.now);host.Pump(100);
        host.controls->Request(BringUpAction::Exit,"save and quit",host.now);host.Pump(1800);
        CHECK(host.controls->Quit());CHECK(host.serial->SessionSaveSucceeded());
        CHECK_EQ(device.load->SessionGeneration(),device.load->MusicalGeneration());
        metadata=host.peer->ascii.metadata;preview=host.peer->ascii.preview;
        if(tempo_split) {
            CHECK_EQ(device.control.SubmitTempo(15600,1),PatternRequestStatus::Accepted);
            host.peer->ascii.Advance();
            CHECK_EQ(device.control.Snapshot().tempo,15600u);
            CHECK_EQ(device.control.Snapshot().published_tempo,15500u);
        }
    }
    void Connect(FreshContext& host) const {
        host.peer->boot_cap=host.peer->current_cap=true;
        host.peer->ascii.metadata=metadata;host.peer->ascii.preview=preview;
    }
};
}

TEST_CASE(BtxBtt_same_boot_generation_four_reconnects_without_text_and_preserves_ids) {
    SameBootCheckpoint checkpoint;
    CHECK(SamePattern(checkpoint.device.readback,checkpoint.metadata.working));
    const auto status=checkpoint.device.control.Snapshot();
    CHECK(status.published_id && status.working_id && !status.pending_preview_id);
    FreshContext host(checkpoint.device);checkpoint.Connect(host);host.peer->startup_gaps=true;
    host.Pump(5000);
    CHECK_EQ(host.peer->current_queries,2u);CHECK_EQ(host.peer->boot_queries,0u);
    CHECK_EQ(host.peer->framed_baseline_reads,0u);CHECK_EQ(BootCommands(host,"BTPREVIEW1 GET "),0u);
    CHECK_EQ(checkpoint.device.load->MusicalGeneration(),4u);
    CHECK(host.serial->WorkingTune().Ready());CHECK(host.editor.Ready());
    if(!host.editor.Ready())return;
    CHECK(SamePattern(host.editor.Baseline()->pattern,checkpoint.device.readback));
    CHECK(SamePattern(*host.editor.Draft(),checkpoint.metadata.working));
    host.editor.RestoreCursor({0,0,EditField::Note,false});
    CHECK(host.editor.Apply(EditorAction::SetValue,62));host.Pump(500);
    CHECK_EQ(BootCommands(host,"BTPREVIEW1 GET "),0u);
    CHECK_EQ(BootCommands(host,"BTPREVIEW1 DBEGIN 1 "+
        std::to_string(checkpoint.preview.NextIdentity())+" "+std::to_string(status.working_id)+" "),1u);
    CHECK_EQ(host.peer->ascii.metadata.published_id,status.published_id);
    CHECK_EQ(host.peer->ascii.metadata.working.cells[0][0].note,62);
}

TEST_CASE(BtxBtt_same_boot_content_or_tempo_split_uses_separate_readbacks) {
    for(bool tempo_split:{false,true}){
        SameBootCheckpoint checkpoint(tempo_split,tempo_split);
        FreshContext host(checkpoint.device);checkpoint.Connect(host);
        host.Pump(5000);
        CHECK_EQ(host.peer->current_queries,1u);
        CHECK_EQ(host.peer->framed_baseline_reads,1u);
        CHECK(BootCommands(host,"BTPREVIEW1 GET ")>=1u);
        CHECK(host.serial->WorkingTune().Ready());CHECK(host.editor.Ready());
        if(host.editor.Ready()){
            CHECK(SamePattern(*host.editor.Draft(),checkpoint.metadata.working));
            CHECK_EQ(host.editor.Baseline()->tempo_hundredths,15500u);
        }
    }
}

TEST_CASE(BtxBtt_same_boot_uncertain_confirmation_fails_without_fallback_or_SAVE) {
    using Fault=BtxLoadPeer::CurrentFault;
    for(const auto fault:{Fault::Race,Fault::Drop,Fault::Replay,Fault::WrongIds}){
        SameBootCheckpoint checkpoint;
        FreshContext host(checkpoint.device);checkpoint.Connect(host);
        host.peer->current_fault=fault;host.Pump(fault==Fault::Drop?32000:5000);
        CHECK_EQ(host.peer->current_queries,2u);
        CHECK_EQ(host.peer->framed_baseline_reads,0u);
        CHECK_EQ(BootCommands(host,"BTPREVIEW1 GET "),0u);
        CHECK(!host.serial->WorkingTune().Ready());CHECK(host.serial->UserActionsBlocked());
        host.controls->Request(BringUpAction::Exit,"unverified reconnect",host.now);host.Pump(9000);
        CHECK(host.controls->Quit());CHECK_EQ(BootCommands(host,"BTSTORE1 SAVE "),0u);
    }
}

TEST_CASE(BtxBtt_SaveTunePrefillsAcceptedNameAndPatternSaveAlwaysStartsEmpty) {
    BtxApplication app;CHECK(app.Load());if(!app.serial->WorkingTune().Ready())return;
    app.controls->Request(BringUpAction::ScreenLeft,"save name",app.now);app.Pump(200);
    app.controls->ChooseLoadSaveAction(5,app.now);CHECK_EQ(app.controls->SaveName(),"ordinary");
    CHECK(app.controls->SaveNameVisible());CHECK(app.controls->LoadSaveEnabled()[5]);
    app.controls->ChooseLoadSaveAction(7,app.now);CHECK(app.controls->SaveName().empty());CHECK(app.controls->LoadSaveEnabled()[7]);
}

TEST_CASE(BtxBtt_LoadRetainsFullBrowserPathOutsideDevelopmentIncludingSpaces) {
    BtxApplication app;
    DeviceSd::files["/BoTracker/My Tunes/ordinary.btt"].bytes=Tune(false,false,15000);
    CHECK(app.serial->RequestPatternLoad("BoTracker/My Tunes/ordinary.btt",app.now));
    for(unsigned n=0;n<10000 && app.serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Pending;++n)app.Pump(1);
    CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
    CHECK_EQ(app.serial->BttDestination(),"BoTracker/My Tunes/ordinary.btt");CHECK(app.serial->WorkingTune().Ready());
}

TEST_CASE(BtxBtt_RootBrowserSelectionDoesNotAliasSameNamedLegacyDevelopmentFile) {
    BtxApplication app;
    const auto root=Tune(false,false,15000),development=Tune(false,false,16000);
    CHECK(root!=development);
    DeviceSd::files["/song.btt"].bytes=root;
    DeviceSd::files["/BroTracker/development/song.btt"].bytes=development;
    app.peer->list_name="song.btt";
    app.controls->Request(BringUpAction::ScreenLeft,"root browser entry",app.now);app.Pump(200);
    CHECK(app.controls->LoadSaveScreen());CHECK_EQ(app.controls->WavDirectory(),"/BroTracker");
    app.controls->Request(BringUpAction::BrowserConfirm,"focus browser",app.now);
    CHECK_EQ(app.controls->BrowserList().names[0],"..");
    app.controls->Request(BringUpAction::BrowserConfirm,"open parent",app.now);app.Pump(150);
    CHECK_EQ(app.controls->WavDirectory(),"/");CHECK_EQ(app.controls->BrowserList().names[0],"song.btt");
    app.controls->Request(BringUpAction::BrowserConfirm,"select root song",app.now);
    app.controls->Request(BringUpAction::BrowserConfirm,"confirm root load",app.now);
    for(unsigned n=0;n<10000 && app.serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Pending;++n)app.Pump(1);
    CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
    CHECK(!app.controls->LoadSaveScreen());CHECK_EQ(app.serial->BttDestination(),"song.btt");
    CHECK_EQ(app.serial->WorkingTune().Bpm(),15000u);
    CHECK_EQ(CandidateBytes(app.device.load->AcceptedBacking()),root);
    app.Pump(200);
    // Existing bare-filename callers retain development-directory resolution.
    CHECK(app.serial->RequestPatternLoad("song.btt",app.now));
    for(unsigned n=0;n<10000 && app.serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Pending;++n)app.Pump(1);
    CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
    CHECK_EQ(app.serial->BttDestination(),"BroTracker/development/song.btt");
    CHECK_EQ(app.serial->WorkingTune().Bpm(),16000u);
    CHECK_EQ(CandidateBytes(app.device.load->AcceptedBacking()),development);
}

TEST_CASE(NewTuneStagesWholeEmptyDocumentAndPersistsUnnamedSessionAfterAudioAck) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    WorkingSession metadata;metadata.EstablishLineage("11111111111111111111111111111111");
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);DrainPrivate(f);
    const auto old_session=DeviceSd::files[kSessionPath].bytes;
    const auto old_bytes=DeviceSd::files["/Tunes/test.btt"].bytes;
    CHECK(f.load->BeginNew(32,"1234567890abcdef1234567890abcdef",true));f.Ready();
    if(f.load->phase()!=LoadPhase::Ready){std::cerr<<f.load->reason()<<"\n";return;}
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,old_session);
    f.Commit();CHECK(f.load->NewSessionPending());
    CHECK_EQ(f.load->CheckpointNew(metadata),PatternFileResult::Ok);DrainPrivate(f);
    CHECK(!f.load->NewSessionPending());CHECK_EQ(std::string(f.load->active_path()),"");
    CHECK_EQ(std::string(f.load->Save(123,true).reason),"no-saved-destination");
    CHECK_EQ(f.control.Snapshot().tempo,kDefaultTempo);CHECK_EQ(f.definitions.Count(),0u);
    for(unsigned r=0;r<32;++r)for(unsigned c=0;c<8;++c){CHECK_EQ(f.load->projection().cells[r][c].note,255u);CHECK_EQ(f.load->projection().cells[r][c].instrument,kNoInstrumentUpdate);}
    BttWorkingTune model;CHECK_EQ(model.AdoptCandidate(f.load->AcceptedBacking()),btt::Result::Ok);
    CHECK_EQ(model.PatternIds(),std::vector<uint32_t>({1}));CHECK_EQ(model.Order(),std::vector<uint32_t>({1}));CHECK(model.InstrumentIds().empty());
    BttTuneSettings settings;CHECK_EQ(model.Settings(settings),btt::Result::Ok);CHECK(settings.name.empty());
    CHECK_EQ(DeviceSd::files["/Tunes/test.btt"].bytes,old_bytes);
    SdBttSession session;BttSessionInfo info;btt::Document document;btt::Workspace work;
    CHECK_EQ(session.Open(kSessionPath,info,document,work),PatternFileResult::Ok);CHECK_EQ(std::string(info.destination),"");CHECK_EQ(info.pattern,1u);
    btt::Pattern pattern;CHECK_EQ(btt::Materialize(document,1,pattern,work),btt::Result::Ok);CHECK_EQ(pattern.rows,32u);CHECK_EQ(pattern.At(0).note,255u);
    document.backing.reset();CHECK(session.FinishRead());
}
TEST_CASE(NewTuneCandidateFailurePreservesPreviousTuneAndDurableSession) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    WorkingSession metadata;CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);DrainPrivate(f);
    const auto session=DeviceSd::files[kSessionPath].bytes;const auto before=CandidateBytes(f.load->AcceptedBacking());
    DeviceSd::fail_write=true;CHECK(f.load->BeginNew(32,"1234567890abcdef1234567890abcdef",true));
    for(unsigned i=0;i<200 && f.load->Busy();++i)f.load->Step(true);
    DeviceSd::fail_write=false;CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK(!f.load->NewSessionPending());
    CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),before);CHECK_EQ(DeviceSd::files[kSessionPath].bytes,session);
}

TEST_CASE(BtxNewTuneReplacesLoadedEditedWholeTuneAndClearsAcceptedNameAndDestination) {
    BtxApplication app;CHECK(app.Load());if(!app.serial->WorkingTune().Ready())return;app.Pump(200);
    CHECK(app.serial->NamedSaveBaseline().known);
    CHECK(app.editor.Apply(EditorAction::SetValue,69));app.Pump(400);CHECK(app.serial->BttModelDirty());
    const auto original=DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes;
    app.controls->Request(BringUpAction::ScreenLeft,"New Tune entry checkpoint",app.now);app.Pump(300);
    CHECK(app.controls->LoadSaveScreen());CHECK(app.controls->LoadSaveEnabled()[1]);
    app.controls->ChooseLoadSaveAction(1,app.now);app.controls->Request(BringUpAction::BrowserConfirm,"create new tune",app.now);
    for(unsigned n=0;n<10000 && app.serial->PatternLoadResult()==BringUpSerial::PatternLoadState::Pending;++n)app.Pump(1);
    app.Pump(200);
    CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
    CHECK(!app.controls->LoadSaveScreen());CHECK(!app.serial->BttMismatch());CHECK(app.serial->BttDestination().empty());
    CHECK(!app.serial->NamedSaveBaseline().known);CHECK(app.serial->NamedSaveBaseline().target.empty());
    CHECK(app.serial->BttNamedSaveUnsaved());CHECK(!app.serial->BttModelDirty());
    CHECK_EQ(std::string(app.serial->PatternSource()),"");
    CHECK_EQ(app.serial->WorkingTune().PatternIds(),std::vector<uint32_t>({1}));CHECK_EQ(app.serial->WorkingTune().Order(),std::vector<uint32_t>({1}));
    CHECK(app.serial->WorkingTune().InstrumentIds().empty());CHECK_EQ(app.serial->WorkingTune().Bpm(),kDefaultTempo);
    BttTuneSettings settings;CHECK_EQ(app.serial->WorkingTune().Settings(settings),btt::Result::Ok);CHECK(settings.name.empty());
    CHECK_EQ(app.editor.Draft()->active_rows,32u);CHECK_EQ(app.editor.Draft()->cells[0][0].note,255u);
    CHECK_EQ(DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes,original);
    SdBttSession session;BttSessionInfo info;btt::Document document;btt::Workspace work;
    CHECK_EQ(session.Open(kSessionPath,info,document,work),PatternFileResult::Ok);CHECK_EQ(std::string(info.destination),"");CHECK_EQ(document.bpm,kDefaultTempo);CHECK_EQ(document.major,btt::kNativeVersion);
    document.backing.reset();CHECK(session.FinishRead());
}

TEST_CASE(NewTuneCheckpointFailureDoesNotReportDurableSuccessOrErasePriorSession) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    WorkingSession metadata;CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);DrainPrivate(f);
    const auto previous=DeviceSd::files[kSessionPath].bytes;
    CHECK(f.load->BeginNew(32,"1234567890abcdef1234567890abcdef",true));f.Ready();
    if(f.load->phase()!=LoadPhase::Ready)return;
    f.Commit();DeviceSd::fail_write=true;
    CHECK(f.load->CheckpointNew(metadata)!=PatternFileResult::Ok);DeviceSd::fail_write=false;
    CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK_EQ(std::string(f.load->reason()),"new-tune-session-save-failed");
    CHECK(!f.load->NewSessionPending());CHECK_EQ(DeviceSd::files[kSessionPath].bytes,previous);
}

namespace {
std::vector<uint8_t> UploadBytes(const btt::ReaderOwner& reader) {
    std::vector<uint8_t> bytes(reader->size());
    for(unsigned at=0;at<bytes.size();) {const auto n=std::min<unsigned>(512,bytes.size()-at);CHECK_EQ(reader->read(at,bytes.data()+at,n),n);at+=n;}
    return bytes;
}
BroTracker::BttWorkingSnapshot UploadSnapshot(BttWorkingTune& model) {
    CHECK_EQ(model.AdoptCandidate(std::make_shared<SavedBytes>(Tune())),btt::Result::Ok);
    CHECK_EQ(model.EditCell(101,1,0,66,33,1),btt::Result::Ok);
    CHECK_EQ(model.EditCell(303,0,0,67,11,0),btt::Result::Ok);
    CHECK_EQ(model.EditBpm(17777),btt::Result::Ok);
    BttWorkingSnapshot snapshot;CHECK_EQ(model.Snapshot(snapshot),btt::Result::Ok);return snapshot;
}
void UploadUnchanged(Fixture& f,const decltype(DeviceSd::files)& files,const void* backing,uint32_t generation,
                     uint32_t session,uint32_t saved,const std::string& path) {
    CHECK_EQ(f.load->AcceptedBacking()->identity(),backing);CHECK_EQ(f.load->MusicalGeneration(),generation);
    CHECK_EQ(f.load->SessionGeneration(),session);CHECK_EQ(f.load->BttGeneration(),saved);
    CHECK_EQ(std::string(f.load->active_path()),path);
    for(const auto& item:files){CHECK(DeviceSd::files.find(item.first)!=DeviceSd::files.end());CHECK(DeviceSd::files[item.first].bytes==item.second.bytes);}
}
}
TEST_CASE(BttUpload_real_host_and_production_private_endpoint_freeze_complete_snapshot_then_release) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);DrainPrivate(f);
    DeviceSd::files["/Tunes/unrelated.btt.candidate"].bytes={42,43};
    DeviceSd::files[BTT_BACKING_DIRECTORY "/unrelated-user-file.btt"].bytes={44,45};
    const auto files=DeviceSd::files;const auto backing=f.load->AcceptedBacking()->identity();
    const auto generation=f.load->MusicalGeneration(),session=f.load->SessionGeneration(),saved=f.load->BttGeneration();
    const std::string path=f.load->active_path();const auto projection=f.load->projection();
    auto peer=std::make_unique<BtxLoadPeer>(f);auto* wire=peer.get();BttBulkTransport host(std::move(peer));CHECK(host.Open(nullptr,nullptr));wire->device_write_limit=13;
    BttWorkingTune model;auto snapshot=UploadSnapshot(model);const auto bytes=UploadBytes(snapshot.Document().backing);const auto revision=snapshot.Revision();
    CHECK_EQ(snapshot.Document().bpm,17777u);CHECK_EQ(model.Order(),std::vector<uint32_t>({101,303,101}));
    btt::Workspace scratch;btt::Pattern first,second;
    CHECK_EQ(btt::Materialize(snapshot.Document(),101,first,scratch),btt::Result::Ok);
    CHECK_EQ(btt::Materialize(snapshot.Document(),303,second,scratch),btt::Result::Ok);
    CHECK_EQ(first.At(8).note,66u);CHECK_EQ(first.At(8).fx[0],601u);CHECK_EQ(first.At(8).fx[2],603u);
    CHECK_EQ(second.At(0).note,67u);CHECK_EQ(second.At(0).instrument,11u);
    for(auto section:std::array<std::pair<const char*,uint32_t>,3>{{{"ORDR",0},{"INST",33},{"XTRA",77}}}) {
        std::vector<uint8_t> original;CHECK_EQ(model.OriginalSection(section.first,section.second,original),btt::Result::Ok);
        const auto* entry=btt::Find(snapshot.Document(),section.first,section.second);CHECK(entry);
        if(entry){std::vector<uint8_t> retained(entry->length);CHECK_EQ(snapshot.Document().backing->read(entry->offset,retained.data(),retained.size()),retained.size());CHECK(retained==original);}
    }
    CHECK(!host.Upload(snapshot,export_boot,0));CHECK(!f.load->UploadOwned()); // Old firmware: no upload capability.
    host.AllowVerifiedUpload(true);
    uint32_t now=0;
    auto pump=[&](unsigned turns){while(turns--){wire->now=++now;host.Poll(now);char text[512];CHECK(host.Read(text,sizeof(text))>=0);}};
    for(unsigned use=0;use<3;++use) {
        wire->async_completion=use==2;
        CHECK(host.Upload(snapshot,export_boot,now));
        CHECK_EQ(model.EditBpm(18000+use),btt::Result::Ok); // Frozen source must not follow later host revisions.
        for(unsigned i=0;i<15000 && host.UploadResult()==BttBulkTransport::Result::Pending;++i)pump(1);
        CHECK_EQ(host.UploadResult(),BttBulkTransport::Result::Verified);CHECK(wire->upload.Verified());CHECK(f.load->UploadOwned());
        CHECK_EQ(host.UploadRevision(),revision);CHECK_EQ(host.UploadLength(),bytes.size());
        unsigned exact=0;for(const auto& item:DeviceSd::files)if(!files.count(item.first) && item.second.bytes==bytes)++exact;
        CHECK_EQ(exact,1u);UploadUnchanged(f,files,backing,generation,session,saved,path);
        CHECK(SamePattern(projection,f.load->projection()));
        CHECK_EQ(f.load->Save(100+use,true).status,SaveStatus::Rejected);CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Busy);
        CHECK(!f.load->Begin("Tunes/test.btt",303,true));CHECK(!f.load->AcquireBinaryExport(true));
        host.ReleaseUpload();for(unsigned i=0;i<1000 && (host.UploadActive() || f.load->UploadOwned());++i)pump(1);
        CHECK(!f.load->UploadOwned());CHECK_EQ(host.UploadResult(),BttBulkTransport::Result::Released);
        CHECK_EQ(DeviceSd::files.size(),files.size());UploadUnchanged(f,files,backing,generation,session,saved,path);
    }
}
TEST_CASE(BttUpload_verified_only_rejects_commit_before_barrier_and_allows_cancel) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    BtxLoadPeer peer(f);BttWorkingTune model;auto snapshot=UploadSnapshot(model);const auto bytes=UploadBytes(snapshot.Document().backing);
    bulk::Descriptor d;static constexpr uint8_t selector[]="candidate";d.path={selector,9};d.total=bytes.size();d.revision=snapshot.Revision();
    d.btt_crc=snapshot.Document().whole_crc;d.raw_crc=bulk::Crc(0xffffffffu,bytes.data(),bytes.size())^0xffffffffu;
    CHECK(peer.owner.Entry("BTBULK1 ENTER 1 11111111111111111111111111111111",export_boot,true,true,1));
    for(int i=0;i<10;++i)peer.owner.Service(peer,peer,1);
    bulk::Id link{},operation{};link.fill(0x11);operation.fill(0x22);
    auto feed=[&](bulk::Kind kind,uint32_t at,bulk::Payload payload={}) {
        bulk::Header h;h.kind=kind;h.link=link;h.operation=(kind==bulk::Kind::LinkAck || kind==bulk::Kind::Stop)?bulk::Id{}:operation;h.flags=(kind==bulk::Kind::LinkAck || kind==bulk::Kind::Stop)?0:1;h.offset=at;
        uint8_t frame[576];const auto n=bulk::Encode(h,payload,frame,sizeof(frame));peer.in.insert(peer.in.end(),frame,frame+n);
    };
    auto tick=[&](unsigned n){while(n--){f.Turn();peer.owner.Service(peer,peer,++peer.now);}};
    feed(bulk::Kind::LinkAck,0);tick(10);CHECK(peer.owner.Framed());peer.out.clear();
    const auto created_before=DeviceSd::created;
    auto unsupported=d;unsupported.object=2;unsupported.path={};
    feed(bulk::Kind::Open,0,bulk::DescribePayload(unsupported));tick(5);CHECK(!f.load->UploadOwned());
    unsupported=d;static constexpr uint8_t named_target[]="Tunes/overwrite.btt";unsupported.path={named_target,sizeof(named_target)-1};
    feed(bulk::Kind::Open,0,bulk::DescribePayload(unsupported));tick(5);CHECK(!f.load->UploadOwned());CHECK_EQ(DeviceSd::created,created_before);
    peer.out.clear();
    feed(bulk::Kind::Open,0,bulk::DescribePayload(d));tick(10);
    for(unsigned at=0;at<bytes.size();) {
        const auto n=std::min<unsigned>(512,bytes.size()-at);feed(bulk::Kind::Data,at,bulk::Payload::Span({bytes.data()+at,uint16_t(n)}));at+=n;tick(8);
    }
    uint8_t end[8];for(unsigned i=0;i<4;++i){end[i]=uint8_t(d.total>>(i*8));end[4+i]=uint8_t(d.raw_crc>>(i*8));}
    feed(bulk::Kind::End,0,bulk::Payload::Span({end,8}));tick(100);CHECK(peer.upload.Verified());peer.out.clear();
    const auto named=DeviceSd::files["/Tunes/test.btt"].bytes;const auto renamed=DeviceSd::rename_calls;
    feed(bulk::Kind::Commit,0);tick(5);CHECK_EQ(peer.owner.State().OperationPhase(),bulk::Phase::Verified);
    bulk::Decoder decoder;uint8_t raw[576];unsigned rejected=0;
    for(auto byte:peer.out)if(decoder.Feed(byte,raw)==bulk::Decoder::Event::Frame){auto h=bulk::ReadHeader(raw);if(h.kind==bulk::Kind::Error && h.value==uint32_t(bulk::Fault::Unsupported))++rejected;}
    CHECK_EQ(rejected,1u);CHECK_EQ(DeviceSd::rename_calls,renamed);CHECK(DeviceSd::files["/Tunes/test.btt"].bytes==named);
    const auto stops=std::count(peer.ascii.commands.begin(),peer.ascii.commands.end(),"BTTEST1 STOP");
    feed(bulk::Kind::Stop,0);tick(5);
    CHECK_EQ(std::count(peer.ascii.commands.begin(),peer.ascii.commands.end(),"BTTEST1 STOP"),stops+1);
    feed(bulk::Kind::Cancel,0);tick(20);CHECK(!f.load->UploadOwned());CHECK(!peer.owner.State().Active());
}
TEST_CASE(BttUpload_storage_faults_invalid_schema_and_cleanup_quarantine_are_explicit) {
    using Code=btt::prototype::Code;
    for(unsigned fault=0;fault<11;++fault) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
        const auto prior=DeviceSd::files;const auto current=f.load->AcceptedBacking()->identity();const auto generation=f.load->MusicalGeneration();
        BtxLoadPeer peer(f);auto bytes=Tune();if(fault==0)bytes[0]='X';
        bulk::Descriptor d;static constexpr uint8_t selector[]="candidate";d.path={selector,9};d.total=bytes.size();d.revision=7;
        d.btt_crc=btt_layout::Get(bytes.data()+20,4)^(fault==10?1u:0u);d.raw_crc=bulk::Crc(0xffffffffu,bytes.data(),bytes.size())^0xffffffffu;
        CHECK(peer.upload.Open(d,false));CHECK_EQ(peer.upload.Sink(0,bytes.data(),512),0);
        std::string candidate;for(auto& file:DeviceSd::files)if(!prior.count(file.first))candidate=file.first;CHECK(!candidate.empty());
        if(fault==1)DeviceSd::fail_write_path=candidate;
        if(fault==2)DeviceSd::short_write=2;
        if(fault==3)DeviceSd::max_file_bytes=1;
        unsigned at=0;bool write_ok=true;
        while(at<bytes.size()) {const auto n=std::min<unsigned>(512,bytes.size()-at);count_save_allocations=true;const int wrote=peer.upload.Sink(at,bytes.data()+at,n);count_save_allocations=false;CHECK_EQ(save_allocations,0u);if(wrote<0){write_ok=false;break;}at+=unsigned(wrote);}
        if(fault==9)DeviceSd::files[candidate].bytes.back()^=1;
        if(fault==4)DeviceSd::fail_sync_path=candidate;
        if(fault==5){DeviceSd::fail_close_path=candidate;DeviceSd::close_failure_closes_inner=true;}
        if(fault==6)DeviceSd::fail_read_path=candidate;
        if(fault==7){DeviceSd::short_read=2;}
        auto result=bulk::Outcome::Pending;
        if(write_ok)for(unsigned n=0;n<100 && result==bulk::Outcome::Pending;++n){count_save_allocations=true;result=peer.upload.Verify(bytes.size(),d.raw_crc);count_save_allocations=false;CHECK_EQ(save_allocations,0u);}
        if(fault!=8)CHECK(!write_ok || result==bulk::Outcome::Failed);else CHECK_EQ(result,bulk::Outcome::Ok);
        if(fault==8)DeviceSd::fail_remove_path=candidate;
        CHECK_EQ(peer.upload.Cancel(),bulk::Outcome::Pending);
        for(unsigned n=0;n<5;++n)f.load->Step(true);
        if(fault==5 || fault==8){CHECK(f.load->UploadOwned());CHECK(f.load->UploadCleanupPending());CHECK_EQ(f.load->UploadCode(),Code::Io);}
        DeviceSd::fail_write_path.clear();DeviceSd::fail_sync_path.clear();DeviceSd::fail_read_path.clear();DeviceSd::fail_close_path.clear();DeviceSd::fail_remove_path.clear();
        DeviceSd::short_write=DeviceSd::short_read=0;DeviceSd::max_file_bytes=SIZE_MAX;
        if(f.load->UploadOwned()){CHECK(f.load->RetryPrivateCleanup(true));for(unsigned n=0;n<5;++n)f.load->Step(true);}
        CHECK(!f.load->UploadOwned());CHECK_EQ(DeviceSd::files.size(),prior.size());
        CHECK_EQ(f.load->AcceptedBacking()->identity(),current);CHECK_EQ(f.load->MusicalGeneration(),generation);
        for(auto& file:prior)CHECK(DeviceSd::files[file.first].bytes==file.second.bytes);
    }
}
TEST_CASE(BttUpload_host_capability_and_current_editor_integration_does_not_advance_named_baseline) {
    BtxApplication app;CHECK(app.Load());app.Pump(200);
    const auto named=app.serial->NamedSaveBaseline();
    CHECK(app.serial->BttUploadSupported());CHECK(app.controls->LoadSaveEnabled()[5]);
    const auto destination=app.serial->BttDestination();
    CHECK(app.editor.Apply(EditorAction::SetValue,74)); // Deliberately not pumped: Request must first observe this edit.
    bool accepted=false;for(unsigned n=0;n<200 && !accepted;++n){accepted=app.serial->RequestBttUpload(app.editor,app.now);if(!accepted)app.Pump(1);}
    CHECK(accepted);if(!accepted)return;
    const auto revision=app.serial->WorkingTune().Revision();
    for(unsigned n=0;n<10000 && app.serial->BttUploadResult()==BttBulkTransport::Result::Pending;++n)app.Pump(1);
    CHECK_EQ(app.serial->BttUploadResult(),BttBulkTransport::Result::Verified);CHECK_EQ(app.serial->BttUploadRevision(),revision);
    CHECK_EQ(app.serial->NamedSaveBaseline().revision,named.revision);CHECK_EQ(app.serial->NamedSaveBaseline().target,named.target);
    CHECK_EQ(app.serial->NamedSaveBaseline().raw_crc,named.raw_crc);CHECK(app.serial->BttNamedSaveUnsaved());
    CHECK_EQ(app.serial->BttDestination(),destination);CHECK(app.serial->BttModelDirty());CHECK(app.controls->LoadSaveEnabled()[5]);
    app.serial->ReleaseBttUpload();app.Pump(200);CHECK(!app.device.load->UploadOwned());
    app.peer->upload_cap=false;app.peer->ascii.healthy=false;app.Pump(1);app.peer->ascii.healthy=true;app.Pump(2000);CHECK(!app.serial->BttUploadSupported());
    CHECK(!app.serial->RequestBttUpload(app.editor,app.now));
}

TEST_CASE(BttUpload_real_transport_zero_IO_corruption_truncation_cancel_and_disconnect_preserve_current) {
    for(unsigned mode=0;mode<6;++mode) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
        CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);DrainPrivate(f);
        const auto files=DeviceSd::files;const auto backing=f.load->AcceptedBacking()->identity();
        const auto gen=f.load->MusicalGeneration(),session=f.load->SessionGeneration(),saved=f.load->BttGeneration();
        const std::string path=f.load->active_path();
        auto peer=std::make_unique<BtxLoadPeer>(f);auto* wire=peer.get();BttBulkTransport host(std::move(peer));CHECK(host.Open(nullptr,nullptr));host.AllowVerifiedUpload(true);
        wire->upload_corrupt=mode==2;wire->upload_truncate=mode==3;wire->force_paused=mode==5;
        BttWorkingTune model;auto snapshot=UploadSnapshot(model);uint32_t now=0;
        auto pump=[&](unsigned turns){while(turns--){wire->now=++now;host.Poll(now);char text[512];CHECK(host.Read(text,sizeof(text))>=0);}};
        CHECK(host.Upload(snapshot,export_boot,now));
        for(unsigned n=0;n<1000 && !f.load->UploadOwned() && host.UploadResult()==BttBulkTransport::Result::Pending;++n)pump(1);
        if(mode==5) {CHECK(!f.load->UploadOwned());CHECK_EQ(DeviceSd::files.size(),files.size());}
        else CHECK(f.load->UploadOwned());
        if(mode==0)host.ReleaseUpload();
        if(mode==1){pump(3);host.Close();for(int i=0;i<5;++i)f.load->Step(true);}
        if(mode==4) {
            wire->stall=true;wire->write_stall=true;wire->output_stall=true;pump(50);CHECK(f.load->UploadOwned());
            CHECK_EQ(host.UploadResult(),BttBulkTransport::Result::Pending);
            wire->stall=wire->write_stall=wire->output_stall=false;
        }
        if(mode!=1) {
            for(unsigned n=0;n<15000 && host.UploadResult()==BttBulkTransport::Result::Pending;++n)pump(1);
            if(mode==4)CHECK_EQ(host.UploadResult(),BttBulkTransport::Result::Verified);
            if(mode==2)CHECK_EQ(host.UploadResult(),BttBulkTransport::Result::Failed);
            if(mode==3) {
                CHECK(wire->upload_faulted);now+=60001;wire->now=now;host.Poll(now);
                CHECK(host.UploadResult()!=BttBulkTransport::Result::Verified);
            }
            host.Close();for(int i=0;i<5;++i)f.load->Step(true);
        }
        CHECK(!f.load->UploadOwned());CHECK_EQ(DeviceSd::files.size(),files.size());
        UploadUnchanged(f,files,backing,gen,session,saved,path);
    }
}

namespace {
BttTargetFacts InspectTarget(Fixture& f,const char* path,uint32_t id=71,bool ready=true) {
    char token[512],command[640],reply[640];CHECK(EncodePathToken(path,token,sizeof(token)));
    std::snprintf(command,sizeof(command),"BTBTT1 TARGETGET 1 %u %s",id,token);
    CHECK(f.load->TargetCommand(command,ready,reply,sizeof(reply)));
    for(unsigned n=0;!reply[0] && n<10000;++n){f.Turn();f.load->TargetReply(reply,sizeof(reply));}
    std::string line(reply);if(!line.empty() && line.back()=='\n')line.pop_back();
    BttTargetFacts facts;char echoed[256];CHECK(ParseBttTargetReply(line,facts,echoed,sizeof(echoed)));
    CHECK_EQ(facts.id,id);CHECK_EQ(std::string(echoed),path);return facts;
}
}
TEST_CASE(BttTarget_production_storage_read_only_root_nested_aliases_and_integrity) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();auto metadata=SessionMetadata();
    CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);DrainPrivate(f);
    DeviceSd::files["/root.btt"].bytes=Tune();DeviceSd::files["/Folder/nested.BTT"].bytes=Tune();
    DeviceSd::files["/bad.btt"].bytes={1,2,3};DeviceSd::files["/directory.btt"].directory=true;
    DeviceSd::files["/root.btt.previous"].bytes={99}; // Inspection never removes recovery evidence.
    const auto files=DeviceSd::files;const auto backing=f.load->AcceptedBacking()->identity();
    const auto gen=f.load->MusicalGeneration(),session=f.load->SessionGeneration(),saved=f.load->BttGeneration();
    const std::string path=f.load->active_path();const auto projection=f.load->projection();
    const auto writes=DeviceSd::write_calls,created=DeviceSd::created,removed=DeviceSd::removed,renames=DeviceSd::rename_calls;
    for(const char* target:{"root.btt","Folder/nested.BTT","folder/NESTED.btt"}) {
        const auto facts=InspectTarget(f,target);CHECK_EQ(facts.status,BttTargetStatus::Valid);
        const auto bytes=Tune();CHECK_EQ(facts.length,bytes.size());
        CHECK_EQ(facts.raw_crc,BttExportCrc(0xffffffffu,bytes.data(),bytes.size())^0xffffffffu);
        btt::Document d;btt::Workspace w;CHECK_EQ(btt::Validate(std::make_shared<SavedBytes>(bytes),d,w),btt::Result::Ok);
        CHECK_EQ(facts.btt_crc,d.whole_crc);
    }
    CHECK_EQ(InspectTarget(f,"empty.btt").status,BttTargetStatus::Absent);
    CHECK_EQ(InspectTarget(f,"Folder/empty.btt").status,BttTargetStatus::Absent);
    CHECK_EQ(InspectTarget(f,"bad.btt").status,BttTargetStatus::Invalid);
    CHECK_EQ(InspectTarget(f,"directory.btt").status,BttTargetStatus::Directory);
    auto corrupt=Tune();corrupt.back()^=1;DeviceSd::files["/corrupt.btt"].bytes=corrupt;
    CHECK_EQ(InspectTarget(f,"corrupt.btt").status,BttTargetStatus::Invalid);
    CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::created,created);CHECK_EQ(DeviceSd::removed,removed);CHECK_EQ(DeviceSd::rename_calls,renames);
    UploadUnchanged(f,files,backing,gen,session,saved,path);CHECK(SamePattern(projection,f.load->projection()));
}
TEST_CASE(BttTarget_paths_busy_read_open_exists_and_quarantined_close_faults) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    for(const char* path:{"BroTracker/.BTT-LOAD/x.btt","BroTracker/.btt-prototype/x.btt","SD1:/x.btt","/x.btt","a/../x.btt","a//x.btt","bad.txt","a.btt.candidate","a b.btt"})
        CHECK_EQ(InspectTarget(f,path).status,BttTargetStatus::Rejected);
    CHECK_EQ(InspectTarget(f,"missing.btt",71,false).status,BttTargetStatus::Busy);
    DeviceSd::fail_exists_path="/missing.btt";
    CHECK_EQ(InspectTarget(f,"missing.btt").status,BttTargetStatus::Io);
    DeviceSd::fail_exists_path.clear();DeviceSd::card_error=0;
    DeviceSd::fail_open_path="/Tunes/test.btt";
    CHECK_EQ(InspectTarget(f,"Tunes/test.btt").status,BttTargetStatus::Io);DeviceSd::fail_open_path.clear();
    DeviceSd::fail_read_path="/Tunes/test.btt";
    CHECK_EQ(InspectTarget(f,"Tunes/test.btt").status,BttTargetStatus::Io);DeviceSd::fail_read_path.clear();
    DeviceSd::short_read=10;
    CHECK_EQ(InspectTarget(f,"Tunes/test.btt").status,BttTargetStatus::Io);DeviceSd::short_read=0;
    DeviceSd::fail_close_path="/Tunes/test.btt";
    CHECK_EQ(InspectTarget(f,"Tunes/test.btt").status,BttTargetStatus::Io);CHECK(f.load->TargetActive());
    CHECK_EQ(InspectTarget(f,"missing.btt",72).status,BttTargetStatus::Busy);
    CHECK(!f.load->BeginUpload(true));CHECK(!f.load->Begin("Tunes/test.btt",1,true));
    DeviceSd::fail_close_path.clear();CHECK(f.load->RetryPrivateCleanup(true));CHECK(!f.load->TargetActive());
    CHECK_EQ(InspectTarget(f,"missing.btt",73).status,BttTargetStatus::Absent);
    CHECK_EQ(f.load->InspectTarget(76,"Tunes/test.btt",true),BttTargetStatus::Pending);
    f.Turn(); // Probe, then one bounded raw read per turn.
    for(unsigned n=0;n<(Tune().size()+511)/512;++n)f.Turn();
    DeviceSd::fail_read_path="/Tunes/test.btt";f.Turn();DeviceSd::fail_read_path.clear();
    f.Turn();char validation_reply[640];CHECK(f.load->TargetReply(validation_reply,sizeof(validation_reply)));
    CHECK_EQ(f.load->TargetFacts().status,BttTargetStatus::Io);
    CHECK_EQ(f.load->InspectTarget(77,"missing.btt",true),BttTargetStatus::Pending);
    CHECK(SdAccess::AcquireWrite());f.load->Step(true);SdAccess::ReleaseWrite();f.Turn();
    CHECK(f.load->TargetReply(validation_reply,sizeof(validation_reply)));CHECK_EQ(f.load->TargetFacts().status,BttTargetStatus::Busy);
    CHECK_EQ(f.load->InspectTarget(74,"Tunes/test.btt",true),BttTargetStatus::Pending);
    CHECK_EQ(InspectTarget(f,"missing.btt",75).status,BttTargetStatus::Busy);
    CHECK(f.load->Cancel());for(unsigned n=0;n<10;++n)f.Turn();char reply[640];CHECK(f.load->TargetReply(reply,sizeof(reply)));
    CHECK(!f.load->TargetActive());CHECK(f.load->RetainsTune());
    CHECK_EQ(f.load->InspectTarget(78,"Tunes/test.btt",true),BttTargetStatus::Pending);
    f.Turn();f.load->ExportDisconnect();f.Turn();CHECK(!f.load->TargetReply(reply,sizeof(reply)));
    CHECK(!f.load->TargetActive());CHECK_EQ(InspectTarget(f,"missing.btt",79).status,BttTargetStatus::Absent);
}
TEST_CASE(BttTarget_host_protocol_correlation_limits_timeout_and_disconnect) {
    BttTargetClient client;char command[640],reply[640];
    CHECK(!client.Request("root.btt",0));client.Capability();CHECK(client.Request("root.btt",0));
    CHECK(client.Command(command,sizeof(command)));CHECK(!client.Command(command,sizeof(command)));
    const auto id=client.Facts().id;
    FormatBttTargetReply({id+1,BttTargetStatus::Absent},"root.btt",reply,sizeof(reply));
    std::string line(reply);line.pop_back();CHECK(client.Reply(line));CHECK(client.Active());
    FormatBttTargetReply({id,BttTargetStatus::Absent},"other.btt",reply,sizeof(reply));line=reply;line.pop_back();client.Reply(line);CHECK(client.Active());
    FormatBttTargetReply({id,BttTargetStatus::Absent},"root.btt",reply,sizeof(reply));line=reply;line.pop_back();client.Reply(line);CHECK_EQ(client.Facts().status,BttTargetStatus::Absent);
    client.Disconnect();CHECK_EQ(client.Facts().status,BttTargetStatus::Unconfirmed);client.Capability();
    CHECK(client.Request("root.btt",1));client.Disconnect();CHECK(!client.Supported());CHECK_EQ(client.Facts().status,BttTargetStatus::Unconfirmed);
    client.Capability();CHECK(client.Request("root.btt",2));client.Tick(15002);CHECK_EQ(client.Facts().status,BttTargetStatus::Unconfirmed);CHECK(!client.Command(command,sizeof(command)));
    std::string maximal(239,'a');maximal+="/x.btt";CHECK_EQ(maximal.size(),245u);CHECK(ValidBttTarget(maximal));
    CHECK(!ValidBttTarget("a"+maximal));CHECK(client.Request(maximal.c_str(),15003));CHECK(client.Command(command,sizeof(command)));
    uint32_t parsed=0;char path[256];std::string request(command);request.pop_back();CHECK(ParseBttTargetRequest(request,parsed,path,sizeof(path)));CHECK_EQ(std::string(path),maximal);
    CHECK(!ParseBttTargetRequest("BTBTT1 TARGETGET 1 4 @zz",parsed,path,sizeof(path)));
    CHECK(!ParseBttTargetRequest("BTBTT1 TARGETGET 1 0 @612e627474",parsed,path,sizeof(path)));
}
TEST_CASE(BttTarget_production_BTX_service_and_old_firmware_gating) {
    BtxApplication app(true,true);CHECK(app.serial->BttTargetSupported());
    const auto files=DeviceSd::files;const auto backing=app.device.load->AcceptedBacking()->identity();
    const auto gen=app.device.load->MusicalGeneration(),session=app.device.load->SessionGeneration(),saved=app.device.load->BttGeneration();
    const std::string path=app.device.load->active_path();
    const auto writes=DeviceSd::write_calls,created=DeviceSd::created,removed=DeviceSd::removed,renames=DeviceSd::rename_calls;
    bool accepted=false;for(unsigned n=0;n<500 && !accepted;++n){accepted=app.serial->RequestBttTarget("Tunes/test.btt",app.now);if(!accepted)app.Pump(1);}
    CHECK(accepted);
    for(unsigned n=0;n<10000 && app.serial->BttTargetResult().status==BttTargetStatus::Pending;++n)app.Pump(1);
    CHECK_EQ(app.serial->BttTargetResult().status,BttTargetStatus::Valid);
    std::cout<<"Target host client bytes="<<sizeof(BttTargetClient)<<" production framed="<<app.peer->owner.Framed()<<'\n';
    CHECK(!app.controls->LoadSaveEnabled()[5]);UploadUnchanged(app.device,files,backing,gen,session,saved,path);
    CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::created,created);CHECK_EQ(DeviceSd::removed,removed);CHECK_EQ(DeviceSd::rename_calls,renames);
    app.peer->target_cap=false;app.peer->ascii.healthy=false;app.Pump(1);app.peer->ascii.healthy=true;app.Pump(2000);
    CHECK(!app.serial->BttTargetSupported());CHECK(!app.serial->RequestBttTarget("Tunes/test.btt",app.now));
}

namespace {
struct NamedHarness {
    Fixture f;BttWorkingTune model;BttWorkingSnapshot snapshot;BtxLoadPeer* wire=nullptr;
    std::unique_ptr<BttBulkTransport> host;uint32_t now=0;
    std::vector<uint8_t> bytes;
    decltype(DeviceSd::files) baseline;
    explicit NamedHarness(bool legacy=false){if(!legacy){CHECK(f.Begin());f.Ready();f.Commit();auto m=SessionMetadata();CHECK_EQ(f.load->Checkpoint(m,true),PatternFileResult::Ok);DrainPrivate(f);}
        baseline=DeviceSd::files;snapshot=UploadSnapshot(model);bytes=UploadBytes(snapshot.Document().backing);
        auto p=std::make_unique<BtxLoadPeer>(f);wire=p.get();host=std::make_unique<BttBulkTransport>(std::move(p));
        CHECK(host->Open(nullptr,nullptr));host->AllowVerifiedUpload(true);host->AllowNamedCommit(true);
        CHECK(host->Upload(snapshot,export_boot,now));
        for(unsigned n=0;n<15000 && host->UploadResult()==BttBulkTransport::Result::Pending;++n)Tick();
        CHECK_EQ(host->UploadResult(),BttBulkTransport::Result::Verified);
    }
    void Tick(){wire->now=++now;host->Poll(now);char text[2048];CHECK(host->Read(text,sizeof(text))>=0);}
    void Finish(){for(unsigned n=0;n<15000;++n){const auto s=host->CommitResult().state;if(s!=BttCommitState::Binding && s!=BttCommitState::Bound && s!=BttCommitState::Pending)break;Tick();}}
};
BttTargetFacts Base(const std::vector<uint8_t>& bytes) {
    btt::Document d;btt::Workspace w;CHECK_EQ(btt::Validate(std::make_shared<SavedBytes>(bytes),d,w),btt::Result::Ok);
    return {1,BttTargetStatus::Valid,uint32_t(bytes.size()),BttExportCrc(0xffffffffu,bytes.data(),bytes.size())^0xffffffffu,d.whole_crc};
}
}
TEST_CASE(BttNamed_actual_production_commit_exact_bytes_and_faults_keep_context_and_recovery) {
    for(unsigned mode=0;mode<20;++mode) {
        NamedHarness h;const std::string target=mode==0?"new.btt":"Other/replace.btt";const std::string file="/"+target;
        const auto old=Tune(false,false,14444);BttTargetFacts expected{1,BttTargetStatus::Absent};
        if(mode){DeviceSd::files[file].bytes=old;expected=Base(old);}
        auto protected_files=h.baseline;
        const auto backing=h.f.load->AcceptedBacking()->identity();const auto gen=h.f.load->MusicalGeneration(),session=h.f.load->SessionGeneration(),saved=h.f.load->BttGeneration();
        const std::string path=h.f.load->active_path();
        if(mode==2)DeviceSd::files[file].bytes=Tune(false,false,12222);
        if(mode==3)expected={1,BttTargetStatus::Absent};
        if(mode==4)DeviceSd::files.erase(file);
        if(mode==5)DeviceSd::files[file].bytes={1,2,3};
        if(mode==6)DeviceSd::files[file].directory=true;
        if(mode==7)DeviceSd::files[file+".candidate"].bytes={77};
        if(mode==8)DeviceSd::files[file+".previous"].bytes={88};
        if(mode==9)DeviceSd::fail_write_path=file+".candidate";
        if(mode==10)DeviceSd::fail_sync_path=file+".candidate";
        if(mode==11)DeviceSd::fail_close_path=file+".candidate";
        if(mode==12)DeviceSd::fail_rename=DeviceSd::rename_calls+1;
        if(mode==13 || mode==14){DeviceSd::fail_rename=DeviceSd::rename_calls+2;if(mode==14)DeviceSd::fail_rename_second=DeviceSd::rename_calls+3;}
        if(mode==15)DeviceSd::fail_remove_path=file+".previous";
        if(mode==16)DeviceSd::read_open_hook=[file](const std::string& p){if(p==file && DeviceSd::rename_calls>=2)DeviceSd::fail_read_path=file;};
        if(mode==17)DeviceSd::fail_exists_path=file;
        if(mode==19)DeviceSd::read_open_hook=[file](const std::string& p){if(p==file+".candidate")DeviceSd::files[file].bytes=Tune(false,false,12222);};
        const std::string spelling=mode==18?"other/REPLACE.BTT":target;
        CHECK(h.host->CommitUpload(100+mode,spelling.c_str(),expected,h.now));h.Finish();
        const auto result=h.host->CommitResult();
        std::cout<<"Named scenario "<<mode<<" state="<<unsigned(result.state)<<" outcome="<<result.outcome<<" artifacts="<<result.artifacts<<'\n';
        if(mode==0 || mode==1 || mode==18){CHECK_EQ(result.state,BttCommitState::Saved);CHECK_EQ(DeviceSd::files[file].bytes,h.bytes);
            CHECK(!h.host->CommitUpload(100+mode,spelling.c_str(),expected,h.now));
            const auto writes=DeviceSd::write_calls,renames=DeviceSd::rename_calls;
            char bind[640];CHECK(FormatBttBind(h.f.load->NamedFacts(),spelling.c_str(),bind,sizeof(bind)));std::string duplicate(bind);duplicate.pop_back();h.wire->Dispatch(duplicate);
            CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::rename_calls,renames);
        }else {CHECK(result.state!=BttCommitState::Saved);
            if(mode>=9 && mode!=17 && mode!=19){const auto canonical=DeviceSd::files.find(file),previous=DeviceSd::files.find(file+".previous");
                CHECK((canonical!=DeviceSd::files.end() && canonical->second.bytes==old) || (previous!=DeviceSd::files.end() && previous->second.bytes==old));}
            if(mode==19){CHECK_EQ(DeviceSd::files[file].bytes,Tune(false,false,12222));CHECK(!DeviceSd::files.count(file+".previous"));}
        }
        if(mode==7)CHECK_EQ(DeviceSd::files[file+".candidate"].bytes,std::vector<uint8_t>({77}));
        if(mode==8)CHECK_EQ(DeviceSd::files[file+".previous"].bytes,std::vector<uint8_t>({88}));
        if(mode==11 || mode==14 || mode==15 || mode==16){CHECK_EQ(result.state,BttCommitState::Recovery);CHECK(result.artifacts);CHECK(!h.f.load->BeginUpload(true));}
        UploadUnchanged(h.f,protected_files,backing,gen,session,saved,path);
        DeviceSd::fail_close_path.clear();DeviceSd::fail_remove_path.clear();DeviceSd::fail_read_path.clear();DeviceSd::read_open_hook={};
    }
}
TEST_CASE(BttNamed_binding_checks_candidate_operation_integrity_and_duplicate_payload) {
    NamedHarness h;BttCommitFacts f;f.id=500;f.operation=h.wire->owner.State().Operation();
    f.length=h.host->UploadLength();f.raw=h.host->UploadRawCrc();f.btt=h.host->UploadBttCrc();
    char command[640],reply[640];const auto writes=DeviceSd::write_calls,renames=DeviceSd::rename_calls;
    const auto request=[&](BttCommitFacts input,const char* path) {
        CHECK(FormatBttBind(input,path,command,sizeof(command)));std::string line(command);line.pop_back();
        CHECK(h.f.load->BindNamed(line,h.wire->owner.State().Operation(),h.wire->upload.Describe(),true,true,reply,sizeof(reply)));
        BttCommitFacts parsed;char target[256];bool bound=false;std::string response(reply);response.pop_back();
        CHECK(ParseBttCommit(response,parsed,target,sizeof(target),bound));return parsed.state;
    };
    auto bad=f;bad.raw^=1;CHECK_EQ(request(bad,"x.btt"),BttCommitState::Rejected);
    bad=f;bad.operation[0]^=1;CHECK_EQ(request(bad,"x.btt"),BttCommitState::Rejected);
    CHECK_EQ(request(f,"BroTracker/.btt-load/x.btt"),BttCommitState::Rejected);
    CHECK_EQ(request(f,"x.btt"),BttCommitState::Bound);
    CHECK_EQ(request(f,"other.btt"),BttCommitState::Rejected);
    CHECK_EQ(request(f,"x.btt"),BttCommitState::Bound);
    CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::rename_calls,renames);
}
TEST_CASE(BttNamed_fresh_connection_accepts_fresh_operation_request_counter_without_replaying_old_commit) {
    NamedHarness h;CHECK(h.host->CommitUpload(500,"before-reconnect.btt",{500,BttTargetStatus::Absent},h.now));h.Finish();
    CHECK_EQ(h.host->CommitResult().state,BttCommitState::Saved);const auto first=DeviceSd::files["/before-reconnect.btt"].bytes;
    h.host->Close();for(unsigned n=0;n<1000;++n)h.f.Turn();
    CHECK(h.host->Open(nullptr,nullptr));h.host->AllowVerifiedUpload(true);h.host->AllowNamedCommit(true);
    CHECK(h.host->Upload(h.snapshot,export_boot,h.now));
    for(unsigned n=0;n<15000 && h.host->UploadResult()==BttBulkTransport::Result::Pending;++n)h.Tick();
    CHECK_EQ(h.host->UploadResult(),BttBulkTransport::Result::Verified);
    CHECK(h.host->CommitUpload(1,"after-reconnect.btt",{1,BttTargetStatus::Absent},h.now));h.Finish();
    CHECK_EQ(h.host->CommitResult().state,BttCommitState::Saved);
    CHECK_EQ(DeviceSd::files["/after-reconnect.btt"].bytes,h.bytes);CHECK_EQ(DeviceSd::files["/before-reconnect.btt"].bytes,first);
}
TEST_CASE(BttNamed_legacy_current_also_excludes_automatic_session_writer_during_upload_commit) {
    NamedHarness h(true);CHECK(!h.f.load->RetainsTune());CHECK(!h.f.load->LegacyCheckpointAllowed());
    CHECK(!DeviceSd::files.count(kSessionPath));const auto before=h.f.control.Snapshot();
    CHECK(h.host->CommitUpload(1,"x.btt",{1,BttTargetStatus::Absent},h.now));h.Finish();
    CHECK_EQ(h.host->CommitResult().state,BttCommitState::Saved);CHECK_EQ(DeviceSd::files["/x.btt"].bytes,h.bytes);
    CHECK(!DeviceSd::files.count(kSessionPath));CHECK(!h.f.load->RetainsTune());CHECK_EQ(h.f.control.Snapshot().tempo,before.tempo);
    for(unsigned n=0;n<10;++n)h.f.Turn();CHECK(h.f.load->LegacyCheckpointAllowed());
}
TEST_CASE(BttNamed_capability_reserved_binding_cancel_and_disconnect_never_fake_saved) {
    for(unsigned mode=0;mode<7;++mode) {
        NamedHarness h;BttTargetFacts absent{1,BttTargetStatus::Absent};
        if(mode==0){h.host->AllowNamedCommit(false);CHECK(!h.host->CommitUpload(1,"x.btt",absent,h.now));continue;}
        if(mode==1){CHECK(!h.host->CommitUpload(1,"BroTracker/.BTT-LOAD/x.btt",absent,h.now));continue;}
        CHECK(h.host->CommitUpload(1,"x.btt",absent,h.now));
        if(mode==2){h.host->ReleaseUpload();for(unsigned n=0;n<1000 && h.host->UploadActive();++n)h.Tick();CHECK(!DeviceSd::files.count("/x.btt"));continue;}
        if(mode==6){
            for(unsigned n=0;n<1000 && !h.f.load->NamedBound();++n)h.Tick();CHECK(h.f.load->NamedBound());
            h.wire->write_stall=true;for(unsigned n=0;n<10;++n)h.Tick();h.now+=16000;h.host->Poll(h.now);
            CHECK_EQ(h.host->CommitResult().state,BttCommitState::Unconfirmed);CHECK(!DeviceSd::files.count("/x.btt"));h.host->Close();continue;
        }
        for(unsigned n=0;n<3000 && h.f.load->NamedFacts().state!=BttCommitState::Pending;++n)h.Tick();
        CHECK_EQ(h.f.load->NamedFacts().state,BttCommitState::Pending);
        if(mode==3){h.host->ReleaseUpload();h.Finish();CHECK_EQ(h.host->CommitResult().state,BttCommitState::Saved);}
        if(mode==4){h.host->Close();CHECK_EQ(h.host->CommitResult().state,BttCommitState::Unconfirmed);
            for(unsigned n=0;n<10000 && h.f.load->NamedFacts().state==BttCommitState::Pending;++n)h.f.Turn();
            CHECK_EQ(h.f.load->NamedFacts().state,BttCommitState::Saved);CHECK_EQ(DeviceSd::files["/x.btt"].bytes,h.bytes);
        }
        if(mode==5){h.wire->output_stall=true;
            for(unsigned n=0;n<10000 && h.f.load->NamedFacts().state==BttCommitState::Pending;++n)h.f.Turn();
            h.now+=16000;h.host->Poll(h.now);CHECK(h.host->CommitResult().state!=BttCommitState::Saved);
            CHECK_EQ(DeviceSd::files["/x.btt"].bytes,h.bytes);
        }
    }
}

namespace {
using SaveState=BringUpSerial::BttSaveState;
void CheckNamedBaseline(const BringUpSerial& serial,const BringUpSerial::BttNamedSaveBaseline& expected) {
    const auto& actual=serial.NamedSaveBaseline();
    CHECK_EQ(actual.known,expected.known);CHECK_EQ(actual.target,expected.target);CHECK_EQ(actual.revision,expected.revision);
    CHECK_EQ(actual.length,expected.length);CHECK_EQ(actual.raw_crc,expected.raw_crc);CHECK_EQ(actual.btt_crc,expected.btt_crc);
}
void FinishHostSave(BtxApplication& app) {
    for(unsigned n=0;n<20000 && (app.serial->BttSaveInProgress() || app.serial->FilePending());++n)app.Pump(1);
    CHECK(!app.serial->BttSaveInProgress());
}
bool BeginHostSave(BtxApplication& app,const char* path) {
    // Admission may wait for an already queued read-only status/definition reply.
    // No mutation is retried: stop immediately once the explicit workflow admits.
    for(unsigned n=0;n<200;++n) {
        if(app.serial->RequestBttSave(app.editor,path,app.now))return true;
        app.Pump(1);
    }
    std::cerr<<"Save admission: "<<app.serial->BttSaveResult().reason<<'\n';return false;
}
template<class Predicate> void PauseHostSaveAt(BtxApplication& app,Predicate reached) {
    // Pause the faultable wire exactly at a production endpoint boundary; a
    // complete serial service can otherwise consume many frames in one Tick.
    app.peer->save_service_hook=[&]{if(reached())app.peer->stall=true;};
    for(unsigned n=0;n<1000 && !app.peer->stall;++n)app.Pump(1);
    CHECK(app.peer->stall);app.peer->save_service_hook={};
}
}
TEST_CASE(BtxSave_workflow_inspect_same_complete_snapshot_commit_without_context_adoption) {
    for(bool replace:{false,true}) {
        BtxApplication app;CHECK(app.Load());app.Pump(200);
        CHECK(app.serial->StepTempo(100));app.Pump(200);
        auto& model=const_cast<BttWorkingTune&>(app.serial->WorkingTune());
        CHECK_EQ(model.EditCell(101,1,0,66,33,1),btt::Result::Ok);
        CHECK(app.editor.Apply(EditorAction::SetValue,69)); // Last edit has not had SyncEditor yet.
        const char* target="Other/workflow.btt";const std::string file="/Other/workflow.btt";
        if(replace)DeviceSd::files[file].bytes=Tune(false,false,14444);
        CHECK(BeginHostSave(app,target));
        const auto protected_files=DeviceSd::files;
        const auto backing=app.device.load->AcceptedBacking()->identity();
        const auto gen=app.device.load->MusicalGeneration(),session=app.device.load->SessionGeneration(),saved=app.device.load->BttGeneration();
        const std::string active=app.device.load->active_path();
        const auto frozen=app.serial->BttSaveResult();
        BttWorkingSnapshot expected;CHECK_EQ(model.Snapshot(expected),btt::Result::Ok);
        const auto bytes=UploadBytes(expected.Document().backing);
        CHECK_EQ(model.EditBpm(18888),btt::Result::Ok); // A later edit is not this Save.
        FinishHostSave(app);
        const auto result=app.serial->BttSaveResult();
        if(result.state!=SaveState::Saved)std::cerr<<"Save result: "<<result.reason<<'\n';
        CHECK_EQ(result.state,SaveState::Saved);CHECK_EQ(result.target,std::string(target));
        CHECK_EQ(result.revision,frozen.revision);CHECK(model.Revision()>result.revision);
        CHECK_EQ(result.length,bytes.size());CHECK_EQ(result.raw_crc,Base(bytes).raw_crc);
        CHECK_EQ(result.btt_crc,expected.Document().whole_crc);
        CHECK_EQ(expected.Document().bpm,15100u);
        CHECK_EQ(result.base.status,replace?BttTargetStatus::Valid:BttTargetStatus::Absent);
        CHECK_EQ(DeviceSd::files[file].bytes,bytes);CHECK_EQ(app.serial->BttDestination(),std::string(target));
        CHECK(app.serial->BttNamedSaveUnsaved()); // Later edits are not this saved snapshot.
        CHECK(app.serial->BttModelDirty());CHECK(app.serial->NamedPatternSaveAvailable());
        CHECK(app.controls->LoadSaveEnabled()[5]);
        auto unchanged=protected_files;unchanged.erase(file);
        UploadUnchanged(app.device,unchanged,backing,gen,session,saved,active);
    }
}
TEST_CASE(BtxSave_workflow_inspection_upload_commit_failure_and_cancel_preserve_context) {
    for(unsigned mode=0;mode<9;++mode) {
        BtxApplication app;CHECK(app.Load());app.Pump(200);
        const auto named=app.serial->NamedSaveBaseline();
        const std::string file="/Other/failure.btt";
        const auto files=DeviceSd::files;const auto destination=app.serial->BttDestination();
        const auto backing=app.device.load->AcceptedBacking()->identity();
        const auto gen=app.device.load->MusicalGeneration(),session=app.device.load->SessionGeneration(),saved=app.device.load->BttGeneration();
        const std::string active=app.device.load->active_path();
        if(mode==0)DeviceSd::files[file].bytes={1,2,3};
        if(mode==1)DeviceSd::fail_exists_path=file;
        if(mode==2)app.peer->upload_corrupt=true;
        if(mode==3)DeviceSd::fail_write_path=file+".candidate";
        CHECK(BeginHostSave(app,"Other/failure.btt"));
        if(mode==4)app.serial->CancelBttSave();
        if(mode==5) {
            PauseHostSaveAt(app,[&]{return app.device.load->NamedBound();});
            CHECK(app.device.load->NamedBound());
            DeviceSd::files[file].bytes=Tune(false,false,12222); // Appeared after inspection.
            app.peer->stall=false;
        }
        if(mode==6) {
            PauseHostSaveAt(app,[&]{return app.device.load->UploadOwned();});
            CHECK(app.device.load->UploadOwned());app.serial->CancelBttSave();
            app.peer->stall=false;
        }
        if(mode==7) {
            PauseHostSaveAt(app,[&]{return app.device.load->NamedFacts().state==BttCommitState::Pending;});
            CHECK_EQ(app.device.load->NamedFacts().state,BttCommitState::Pending);
            app.serial->CancelBttSave(); // After barrier, finish rather than fake cancellation.
            app.peer->stall=false;
        }
        if(mode==8) {
            PauseHostSaveAt(app,[&]{return app.device.load->UploadOwned();});
            CHECK(app.serial->Stop());app.peer->stall=false;
        }
        FinishHostSave(app);const auto result=app.serial->BttSaveResult();
        std::cout<<"Workflow fault "<<mode<<" state="<<unsigned(result.state)<<" active="<<app.serial->BttSaveInProgress()<<" reason="<<result.reason<<'\n';
        if(mode==7)CHECK_EQ(result.state,SaveState::Saved);
        else CHECK(result.state==SaveState::Failed || result.state==SaveState::Rejected);
        if(mode!=7)CheckNamedBaseline(*app.serial,named);
        else CHECK_EQ(app.serial->NamedSaveBaseline().revision,result.revision);
        if(mode==0)CHECK_EQ(DeviceSd::files[file].bytes,std::vector<uint8_t>({1,2,3}));
        else if(mode==5)CHECK_EQ(DeviceSd::files[file].bytes,Tune(false,false,12222));
        else if(mode!=7)CHECK(!DeviceSd::files.count(file));
        CHECK(!result.reason.empty());CHECK_EQ(app.serial->BttDestination(),mode==7?std::string("Other/failure.btt"):destination);
        UploadUnchanged(app.device,files,backing,gen,session,saved,active);
        DeviceSd::fail_exists_path.clear();DeviceSd::fail_write_path.clear();
    }
}
TEST_CASE(BtxSave_complete_context_preserves_host_document_and_checkpoints_exact_saved_bytes) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    app.peer->context_busy=1;
    CHECK(app.editor.Apply(EditorAction::SetValue,72));app.Pump(400);
    CHECK(app.serial->ToggleChannelMute(2));app.Pump(400);CHECK_EQ(app.device.control.Snapshot().mute_mask,4u);
    CHECK(app.editor.Apply(EditorAction::Down));app.Pump(50);
    const auto lineage_before=std::string(app.peer->handoff_metadata.lineage);
    const auto revision=app.serial->WorkingTune().Revision();
    const auto pattern=app.serial->BttPatternId();
    const auto cursor=app.editor.Cursor();
    bool admitted=false;
    for(unsigned n=0;n<200 && !admitted;++n){admitted=app.serial->RequestBttSave(app.editor,"complete.btt",app.now,true);if(!admitted)app.Pump(1);}
    CHECK(admitted);CHECK(app.editor.Locked());
    CHECK(!app.editor.Apply(EditorAction::SetValue,75));
    FinishHostSave(app);
    const auto result=app.serial->BttSaveResult();
    std::cout<<"Complete save state="<<unsigned(result.state)<<" reason="<<result.reason<<'\n';
    CHECK_EQ(result.state,SaveState::Saved);CHECK(result.file_saved);CHECK(result.device_applied);CHECK(result.session_persisted);
    CHECK_EQ(app.serial->WorkingTune().Revision(),revision);CHECK_EQ(app.serial->BttPatternId(),pattern);
    CHECK_EQ(app.editor.Cursor().row,cursor.row);CHECK_EQ(app.editor.Draft()->cells[0][0].note,72);
    CHECK_EQ(app.device.control.Snapshot().mute_mask,4u);CHECK_EQ(std::string(app.peer->handoff_metadata.lineage),lineage_before);
    CHECK_EQ(app.peer->handoff_metadata.view.row,cursor.row);CHECK_EQ(app.peer->handoff_metadata.mute_mask,4u);
    CHECK(!app.serial->BttModelDirty());CHECK(!app.serial->BttNamedSaveUnsaved());
    CHECK_EQ(std::string(app.device.load->active_path()),std::string("complete.btt"));
    CHECK_EQ(app.device.load->SessionGeneration(),app.device.load->MusicalGeneration());
    CHECK_EQ(app.peer->context_busy,0u);
    CHECK(app.peer->handoff_private_waits>0);CHECK(!app.peer->handoff_schedule.Pending());
    const auto bytes=DeviceSd::files["/complete.btt"].bytes;
    CHECK(ExportRestored(app.device)==bytes);
    app.Pump(400);CHECK(!app.editor.Locked());app.editor.RestoreCursor({});CHECK(app.editor.Apply(EditorAction::SetValue,74));app.Pump(500);
    CHECK(app.serial->BttNamedSaveUnsaved());CHECK_EQ(DeviceSd::files["/complete.btt"].bytes,bytes);
    DrainPrivate(app.device);SessionSaveSchedule schedule;schedule.Changed();
    CHECK_EQ(app.device.load->AutomaticCheckpoint(app.peer->handoff_metadata,schedule,true),PatternFileResult::Ok);
    CHECK(!schedule.Pending());const auto lineage=std::string(app.peer->handoff_metadata.lineage);
    app.controls.reset();app.serial.reset();RestartSessionDevice(app.device);WorkingSession restored;
    CHECK_EQ(RestoreEither(app.device,restored),PatternFileResult::Ok);
    CHECK_EQ(std::string(app.device.load->active_path()),std::string("complete.btt"));
    CHECK_EQ(std::string(restored.lineage),lineage);CHECK_EQ(app.device.load->projection().cells[0][0].note,74);
    CHECK_EQ(restored.mute_mask,4u);CHECK_EQ(restored.view.row,cursor.row);
    btt::Document full;btt::Workspace work;btt::Pattern p;
    CHECK_EQ(btt::Validate(app.device.load->AcceptedBacking(),full,work),btt::Result::Ok);
    CHECK_EQ(btt::Materialize(full,101,p,work),btt::Result::Ok);CHECK_EQ(p.At(8).fx[2],603u);
    CHECK(btt::Find(full,"XTRA",77));full.backing.reset();
}
TEST_CASE(BtxSave_UI_uses_accepted_name_and_confirmed_browser_directory) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    app.controls->Request(BringUpAction::ScreenLeft,"save UI",app.now);app.Pump(800);
    app.controls->ChooseLoadSaveAction(5,app.now);app.controls->CycleBrowserFocus();
    CHECK(app.controls->SaveNameFocused());const auto accepted=app.controls->SaveName();
    app.controls->EditSaveName("-copy");CHECK(app.controls->text_entry.active);
    app.controls->SaveNamedPattern(app.now);CHECK(!app.serial->BttSaveInProgress());CHECK_EQ(app.controls->SaveName(),accepted);
    app.controls->ActivateTextKey({"OK",10});CHECK(!app.controls->text_entry.active);
    const auto name=app.controls->SaveName();const auto directory=app.controls->WavDirectory();
    app.controls->SaveNamedPattern(app.now);CHECK(app.controls->TuneSaveConfirming());CHECK(!app.serial->BttSaveInProgress());
    app.controls->ResolveTuneSave(true,app.now);CHECK(app.serial->BttSaveInProgress());FinishHostSave(app);
    const auto expected=(directory=="/"?std::string{}:directory.substr(1)+"/")+name+".btt";
    CHECK_EQ(app.serial->BttSaveResult().target,expected);CHECK(app.serial->BttSaveResult().session_persisted);
    CHECK_EQ(app.serial->BttDestination(),expected);CHECK(app.controls->LoadSaveScreen());
}
TEST_CASE(BtxSave_UI_draft_confirmation_cancel_frozen_target_and_acknowledged_selection) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    const auto committed=app.serial->BttDestination();
    app.controls->Request(BringUpAction::ScreenLeft,"save draft",app.now);app.Pump(800);
    app.controls->ChooseLoadSaveAction(5,app.now);app.controls->CycleBrowserFocus();
    app.controls->BeginNameEdit(TextEntry::Source::Keyboard);app.controls->text_entry.draft="btx-theme-tune";
    app.controls->ActivateTextKey({"OK",10});CHECK_EQ(app.controls->SaveName(),"btx-theme-tune");
    CHECK(!app.serial->BttSaveInProgress());
    app.controls->CycleBrowserFocus();app.controls->CycleBrowserFocus(true);
    CHECK_EQ(app.controls->SaveName(),"btx-theme-tune");
    app.controls->ChooseLoadSaveAction(4,app.now);app.controls->ChooseLoadSaveAction(5,app.now);
    CHECK_EQ(app.controls->SaveName(),"btx-theme-tune");app.controls->CycleBrowserFocus();
    app.controls->CycleBrowserFocus();app.controls->NavigateFileList(std::numeric_limits<std::int64_t>::min());
    app.controls->Request(BringUpAction::BrowserConfirm,"choose destination after accepting name",app.now);app.Pump(200);
    CHECK_EQ(app.controls->WavDirectory(),"/BroTracker");app.controls->CycleBrowserFocus(true);
    CHECK(app.controls->SaveNameFocused());CHECK_EQ(app.controls->SaveName(),"btx-theme-tune");
    app.controls->Request(BringUpAction::BrowserConfirm,"Enter Name",app.now);
    CHECK(app.controls->TuneSaveConfirming());CHECK(!app.serial->BttSaveInProgress());
    const auto target=app.controls->TuneSaveTarget();CHECK_EQ(target,"BroTracker/btx-theme-tune.btt");
    CHECK(app.controls->BrowserText().find("/"+target)!=std::string::npos);
    CHECK(app.controls->BrowserText().find("Save As")!=std::string::npos);
    app.controls->ResolveTuneSave(false,app.now);CHECK_EQ(app.serial->BttDestination(),committed);
    CHECK_EQ(app.controls->SaveName(),"btx-theme-tune");CHECK(!DeviceSd::files.count("/"+target));
    app.controls->ConfirmTuneSave(app.now);app.controls->ChooseLoadSaveAction(4,app.now);
    app.controls->EditSaveName("discard");CHECK(!app.controls->text_entry.active);
    CHECK_EQ(app.controls->TuneSaveTarget(),target);
    app.peer->hold_commit_report=true;
    app.controls->ResolveTuneSave(true,app.now);CHECK(app.serial->BttSaveInProgress());
    for(unsigned n=0;n<10000 && app.peer->held_commit_report.empty();++n)app.Pump(1);
    CHECK(!app.peer->held_commit_report.empty());CHECK(app.serial->BttSaveInProgress());
    CHECK_EQ(app.serial->BttDestination(),committed);CHECK_EQ(app.controls->SaveName(),"btx-theme-tune");
    CHECK(app.controls->LoadSaveFocus()==LoadSaveSection::Name); // No premature success refresh.
    for(unsigned n=0;n<40;++n)app.peer->browser_files.push_back("earlier"+std::to_string(n)+".btt");
    app.peer->browser_files.push_back("btx-theme-tune.btt");app.peer->hold_browser_pages=true;
    app.peer->hold_commit_report=false;app.peer->ascii.rx+=app.peer->held_commit_report;app.peer->held_commit_report.clear();
    FinishHostSave(app);app.Pump(100);
    CHECK_EQ(app.serial->BttDestination(),target);CHECK(!app.peer->held_browser_page.empty());
    CHECK(app.controls->LoadSaveFocus()==LoadSaveSection::Browser);
    app.peer->hold_browser_pages=false;app.peer->ascii.rx+=app.peer->held_browser_page;app.peer->held_browser_page.clear();app.Pump(400);
    const auto view=app.controls->BrowserList();CHECK_EQ(view.names[view.selected],"btx-theme-tune.btt");
    CHECK(view.first<=view.selected && view.selected<view.first+view.rows);
    CHECK_EQ(app.controls->SaveName(),"btx-theme-tune");
}
TEST_CASE(BtxSave_UI_quick_save_uses_committed_target_and_failure_retains_draft) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);const auto committed=app.serial->BttDestination();
    app.controls->Request(BringUpAction::ScreenLeft,"quick Save",app.now);app.Pump(800);
    app.controls->ChooseLoadSaveAction(5,app.now);app.controls->CycleBrowserFocus();
    app.controls->BeginNameEdit(TextEntry::Source::Keyboard);app.controls->text_entry.draft="uncommitted-copy";
    app.controls->ActivateTextKey({"OK",10});
    app.controls->CycleBrowserFocus();app.controls->NavigateFileList(std::numeric_limits<std::int64_t>::min());
    app.controls->Request(BringUpAction::BrowserConfirm,"browse another Save destination",app.now);app.Pump(200);
    CHECK_EQ(app.controls->WavDirectory(),"/BroTracker");
    app.controls->QuickSave(app.now);
    CHECK(app.serial->BttSaveInProgress());CHECK_EQ(app.serial->BttSaveResult().target,committed);
    FinishHostSave(app);app.Pump(200);CHECK_EQ(app.controls->SaveName(),"uncommitted-copy");
    CHECK_EQ(app.serial->BttDestination(),committed);
    app.controls->ChooseLoadSaveAction(6,app.now); // A different filter/selection is not a Quick Save target.
    app.controls->Request(BringUpAction::ScreenRight,"leave draft without saving it",app.now);
    CHECK(!app.controls->LoadSaveScreen());app.controls->QuickSave(app.now);CHECK(app.serial->BttSaveInProgress());
    FinishHostSave(app);app.Pump(200);app.controls->Request(BringUpAction::ScreenLeft,"deferred saved selection",app.now);app.Pump(800);
    const auto refreshed=app.controls->BrowserList();CHECK_EQ(refreshed.names[refreshed.selected],"ordinary.btt");
    CHECK_EQ(app.controls->LoadSaveAction(),5u);CHECK_EQ(app.controls->SaveName(),"uncommitted-copy");
    app.controls->ChooseLoadSaveAction(5,app.now);app.controls->CycleBrowserFocus();
    app.controls->ConfirmTuneSave(app.now);CHECK(app.controls->TuneSaveConfirming());
    const auto target=app.controls->TuneSaveTarget();DeviceSd::files["/"+target].bytes={1,2,3};
    app.controls->ResolveTuneSave(true,app.now);FinishHostSave(app);app.Pump(100);
    CHECK(app.serial->BttSaveResult().state!=SaveState::Saved);CHECK_EQ(app.controls->SaveName(),"uncommitted-copy");
    CHECK_EQ(app.serial->BttDestination(),committed);CHECK(!app.controls->BrowserText().empty());
}
TEST_CASE(BtxSave_UI_unnamed_quick_save_requires_explicit_name_without_inventing_target) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    bool admitted=false;
    for(unsigned n=0;n<200 && !admitted;++n){admitted=app.serial->RequestNewTune(app.now);if(!admitted)app.Pump(1);}
    CHECK(admitted);for(unsigned n=0;n<10000 && app.serial->BttLoadInProgress();++n)app.Pump(1);app.Pump(200);
    CHECK(app.serial->BttDestination().empty());app.controls->QuickSave(app.now);app.Pump(800);
    CHECK(app.controls->GeneralLoadSaveScreen());CHECK_EQ(app.controls->LoadSaveAction(),5u);
    CHECK(app.controls->SaveNameFocused());CHECK(app.controls->SaveName().empty());
    CHECK(!app.serial->BttSaveInProgress());CHECK(!app.controls->TuneSaveConfirming());
    app.controls->ConfirmTuneSave(app.now);CHECK(!app.controls->TuneSaveConfirming());
}
#ifdef BROTRACKER_TEST_HOST_INPUT_ROUTING
TEST_CASE(BtxSave_UI_keyboard_mouse_and_handheld_modal_ownership) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    app.controls->Request(BringUpAction::ScreenLeft,"input Save",app.now);app.Pump(800);
    app.controls->ChooseLoadSaveAction(5,app.now);app.controls->CycleBrowserFocus();
    FileBrowserInput input;input.Select(42);
    auto send=[&](SDL_Event e){return input.Handle(e,*app.controls,app.now,[](int x,int y,int& fx,int& fy){fx=x;fy=y;return true;});};
    auto key=[&](SDL_Keycode sym,bool down=true,bool repeat=false,SDL_Keymod mod=KMOD_NONE) {
        SDL_Event e{};e.type=down?SDL_KEYDOWN:SDL_KEYUP;e.key.keysym.sym=sym;e.key.keysym.mod=mod;e.key.repeat=repeat;
        e.key.keysym.scancode=sym==SDLK_RETURN?SDL_SCANCODE_RETURN:sym==SDLK_LEFT?SDL_SCANCODE_LEFT:
            sym==SDLK_ESCAPE?SDL_SCANCODE_ESCAPE:sym==SDLK_s?SDL_SCANCODE_S:SDL_SCANCODE_TAB;return send(e);
    };
    auto button=[&](int b,bool down=true){SDL_Event e{};e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;e.cbutton.which=42;e.cbutton.button=b;return send(e);};
    app.controls->BeginNameEdit(TextEntry::Source::Keyboard);app.controls->text_entry.draft="keyboard-copy";
    CHECK(key(SDLK_RETURN));CHECK(!app.controls->text_entry.active);CHECK(!app.controls->TuneSaveConfirming());
    CHECK(key(SDLK_RETURN,true,true));CHECK(!app.controls->TuneSaveConfirming());CHECK(key(SDLK_RETURN,false));
    CHECK(key(SDLK_RETURN));CHECK(app.controls->TuneSaveConfirming());CHECK(!app.serial->BttSaveInProgress());
    CHECK(key(SDLK_RETURN));CHECK(key(SDLK_RETURN,true,true)); // Same press/repeat cannot advance dialog.
    CHECK(key(SDLK_s,true,false,SDL_Keymod(KMOD_CTRL)));CHECK(!app.serial->BttSaveInProgress());key(SDLK_s,false);
    CHECK(key(SDLK_RETURN,false));CHECK(key(SDLK_LEFT));key(SDLK_LEFT,false);
    CHECK(key(SDLK_RETURN));CHECK(app.serial->BttSaveInProgress());CHECK(!app.controls->TuneSaveConfirming());
    key(SDLK_RETURN,false);FinishHostSave(app);app.Pump(200);
    const auto name=LoadSaveNameBounds();SDL_Event mouse{};mouse.type=SDL_MOUSEBUTTONDOWN;mouse.button.button=SDL_BUTTON_LEFT;
    mouse.button.x=name.x+5;mouse.button.y=name.y+5;mouse.button.clicks=1;
    CHECK(send(mouse));CHECK(app.controls->SaveNameFocused());CHECK(!app.controls->text_entry.active);
    mouse.button.clicks=2;CHECK(send(mouse));CHECK(app.controls->TuneSaveConfirming());
    CHECK(send(mouse));CHECK(app.controls->TuneSaveConfirming());CHECK(!app.serial->BttSaveInProgress());
    const auto cancel=TuneSaveButtonBounds(false);mouse.button.x=cancel.x+5;mouse.button.y=cancel.y+5;mouse.button.clicks=1;
    CHECK(send(mouse));CHECK(app.controls->TuneSaveConfirming());CHECK(!app.controls->TuneSaveOkSelected());
    mouse.button.clicks=2;CHECK(send(mouse));CHECK(!app.controls->TuneSaveConfirming());CHECK(!app.serial->BttSaveInProgress());
    CHECK(button(SDL_CONTROLLER_BUTTON_Y));CHECK(app.controls->text_entry.active && app.controls->text_entry.overlay);
    button(SDL_CONTROLLER_BUTTON_Y,false);app.controls->text_entry.draft="handheld-copy";
    const auto layout=app.controls->text_entry.Geometry(LoadSaveNameBounds());
    app.controls->text_entry.selected=unsigned(std::find_if(layout.keys.begin(),layout.keys.end(),[](auto& k){return k.action==10;})-layout.keys.begin());
    CHECK(button(SDL_CONTROLLER_BUTTON_A));CHECK(!app.controls->text_entry.active);CHECK(!app.controls->TuneSaveConfirming());
    CHECK(button(SDL_CONTROLLER_BUTTON_A));CHECK(!app.controls->TuneSaveConfirming());button(SDL_CONTROLLER_BUTTON_A,false);
    CHECK(button(SDL_CONTROLLER_BUTTON_A));CHECK(app.controls->TuneSaveConfirming());
    CHECK(button(SDL_CONTROLLER_BUTTON_A));CHECK(!app.serial->BttSaveInProgress());button(SDL_CONTROLLER_BUTTON_A,false);
    CHECK(button(SDL_CONTROLLER_BUTTON_DPAD_LEFT));button(SDL_CONTROLLER_BUTTON_DPAD_LEFT,false);
    CHECK(button(SDL_CONTROLLER_BUTTON_A));CHECK(app.serial->BttSaveInProgress());
    button(SDL_CONTROLLER_BUTTON_A,false);FinishHostSave(app);CHECK(app.serial->BttSaveResult().file_saved);
}
#endif
TEST_CASE(BtxSave_handoff_checkpoint_failure_does_not_hide_saved_file_or_applied_context) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    DeviceSd::fail_write_path=std::string(kSessionPath)+".candidate";
    bool admitted=false;for(unsigned n=0;n<200 && !admitted;++n){admitted=app.serial->RequestBttSave(app.editor,"checkpoint-fail.btt",app.now,true);if(!admitted)app.Pump(1);}
    CHECK(admitted);FinishHostSave(app);const auto result=app.serial->BttSaveResult();
    CHECK_EQ(result.state,SaveState::Saved);CHECK(result.file_saved);CHECK(result.device_applied);CHECK(!result.session_persisted);
    CHECK(!app.peer->handoff_schedule.Ready(true));
    CHECK(DeviceSd::files.count("/checkpoint-fail.btt"));CHECK_EQ(std::string(app.device.load->active_path()),std::string("checkpoint-fail.btt"));
    CHECK(!app.serial->BttNamedSaveUnsaved());DeviceSd::fail_write_path.clear();
}
TEST_CASE(BtxSave_saved_artifact_changed_before_handoff_rejects_before_audio_and_keeps_file_fact) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    const auto old=app.device.load->AcceptedBacking()->identity();const auto gen=app.device.load->MusicalGeneration();
    const auto path=std::string(app.device.load->active_path());bool changed=false;
    app.peer->save_service_hook=[&]{if(!changed && app.device.load->NamedFacts().state==BttCommitState::Saved) {
        changed=true;DeviceSd::files["/changed-artifact.btt"].bytes=Tune(false,false,12345);
    }};
    bool admitted=false;for(unsigned n=0;n<200 && !admitted;++n){admitted=app.serial->RequestBttSave(app.editor,"changed-artifact.btt",app.now,true);if(!admitted)app.Pump(1);}
    CHECK(admitted);FinishHostSave(app);app.peer->save_service_hook={};CHECK(changed);
    const auto result=app.serial->BttSaveResult();CHECK(result.file_saved);CHECK(!result.device_applied);CHECK(!result.session_persisted);
    CHECK_EQ(result.state,SaveState::Saved);CHECK_EQ(app.device.load->MusicalGeneration(),gen);
    CHECK_EQ(app.device.load->AcceptedBacking()->identity(),old);CHECK_EQ(std::string(app.device.load->active_path()),path);
    CHECK(app.serial->BttMismatch());CHECK(!app.serial->BttSaveInProgress());
}
TEST_CASE(BtxSave_disconnect_during_saved_context_handoff_preserves_file_fact_and_never_replays) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    bool admitted=false;for(unsigned n=0;n<200 && !admitted;++n){admitted=app.serial->RequestBttSave(app.editor,"handoff-lost.btt",app.now,true);if(!admitted)app.Pump(1);}
    CHECK(admitted);PauseHostSaveAt(app,[&]{return app.device.load->SameDocumentHandoff();});
    CHECK(app.serial->BttSaveResult().file_saved);const auto id=app.device.load->NamedFacts().id;
    app.peer->ascii.healthy=false;app.peer->stall=false;app.Pump(1);
    const auto result=app.serial->BttSaveResult();CHECK_EQ(result.state,SaveState::Unconfirmed);
    CHECK(result.file_saved);CHECK(!result.session_persisted);CHECK(!app.serial->BttSaveInProgress());
    CHECK_EQ(app.serial->NamedSaveBaseline().target,std::string("handoff-lost.btt"));
    CHECK(!app.serial->RequestBttSave(app.editor,"handoff-lost.btt",app.now,true));
    CHECK_EQ(app.device.load->NamedFacts().id,id);CHECK(DeviceSd::files.count("/handoff-lost.btt"));
}
TEST_CASE(BtxSave_failed_binary_result_waits_for_delayed_correlated_failure_without_replay) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    DeviceSd::fail_write_path="/fault.btt.candidate";app.peer->hold_commit_report=true;
    CHECK(BeginHostSave(app,"fault.btt"));
    for(unsigned n=0;n<10000 && app.peer->held_commit_report.empty();++n)app.Pump(1);
    CHECK(!app.peer->held_commit_report.empty());app.Pump(100);
    CHECK(app.serial->BttSaveInProgress());CHECK_EQ(app.serial->BttCommitResult().state,BttCommitState::Pending);
    app.peer->Reply(app.peer->held_commit_report.c_str());app.peer->held_commit_report.clear();
    FinishHostSave(app);CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Failed);
    CHECK(!DeviceSd::files.count("/fault.btt"));DeviceSd::fail_write_path.clear();
}
TEST_CASE(BtxPattern_export_authoritative_selected_pattern_checked_roundtrip_and_failure) {
    for(unsigned mode=0;mode<4;++mode) {
        BtxApplication app;
        DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes=Tune(false,false,15000,mode==3);
        CHECK(app.Load());app.Pump(400);
        DeviceSd::files["/"].directory=true;DeviceSd::files["/Other"].directory=true;DeviceSd::files["/Other/My Patterns"].directory=true;
        const char* target=mode?"Other/My Patterns/export.btp":"export.btp";
        const std::string file=std::string("/")+target;
        auto protected_files=DeviceSd::files;
        const auto backing=app.device.load->AcceptedBacking()->identity();const auto gen=app.device.load->MusicalGeneration();
        const auto destination=app.serial->BttDestination();const auto named=app.serial->NamedSaveBaseline();
        CHECK(app.editor.Apply(EditorAction::SetValue,73)); // No SyncEditor/publication yet.
        if(mode==2){DeviceSd::files[file].bytes={1,2,3};DeviceSd::fail_write_path=file+".candidate";}
        bool admitted=false;
        for(unsigned n=0;n<200 && !admitted;++n){admitted=app.serial->RequestBttSave(app.editor,target,app.now,false,true);if(!admitted && mode!=3)app.Pump(1);}
        if(mode==3) {
            CHECK(!admitted);CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Rejected);CHECK(!DeviceSd::files.count(file));
        }else {
            CHECK(admitted);FinishHostSave(app);
            const auto result=app.serial->BttSaveResult();
            std::cout<<"Pattern export "<<mode<<" state="<<unsigned(result.state)<<" reason="<<result.reason<<'\n';
            if(mode==2){CHECK_EQ(result.state,SaveState::Failed);CHECK_EQ(DeviceSd::files[file].bytes,std::vector<uint8_t>({1,2,3}));}
            else {
                CHECK_EQ(result.state,SaveState::Saved);CHECK(result.file_saved);
                RealtimePattern roundtrip;uint32_t bpm=0;
                CHECK_EQ(app.peer->pattern_store.LoadRelative(app.peer->pattern_backend,target,roundtrip,bpm),PatternFileResult::Ok);
                CHECK_EQ(roundtrip.cells[0][0].note,73);CHECK_EQ(roundtrip.cells[0][0].instrument,app.editor.Draft()->cells[0][0].instrument);
                CHECK_EQ(bpm,15000u);CHECK(SamePattern(roundtrip,*app.editor.Draft()));
                CHECK_EQ(std::string(app.serial->PatternSource()),std::string(target));
            }
            CHECK_EQ(app.device.load->AcceptedBacking()->identity(),backing);CHECK_EQ(app.device.load->MusicalGeneration(),gen);
        }
        CHECK_EQ(app.serial->BttDestination(),destination);CheckNamedBaseline(*app.serial,named);
        for(const auto& item:protected_files)CHECK_EQ(DeviceSd::files[item.first].bytes,item.second.bytes);
        DeviceSd::fail_write_path.clear();
    }
}
TEST_CASE(BtxPattern_UI_saves_accepted_empty_prefill_name_to_confirmed_directory) {
    BtxApplication app;DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes=Tune(false,false,15000,false);
    // The browser fixture advertises this directory; provide the corresponding
    // real fake-SD directory for SdPatternFiles' required parent check.
    DeviceSd::files["/BroTracker/development"].directory=true;
    CHECK(app.Load());app.Pump(400);const auto tune_target=app.serial->BttDestination();
    app.controls->Request(BringUpAction::ScreenLeft,"Pattern save UI",app.now);app.Pump(800);
    app.controls->ChooseLoadSaveAction(7,app.now);CHECK(app.controls->LoadSaveEnabled()[7]);CHECK(app.controls->SaveName().empty());
    app.controls->CycleBrowserFocus();app.controls->EditSaveName("ui-pattern");
    app.controls->SaveNamedPattern(app.now);CHECK(!app.serial->BttSaveInProgress()); // Unconfirmed draft is not a filename.
    app.controls->ActivateTextKey({"OK",10});const auto directory=app.controls->WavDirectory();
    CHECK(DeviceSd::files.count(directory));CHECK(DeviceSd::files[directory].directory);
    app.controls->SaveNamedPattern(app.now);CHECK(app.serial->BttSaveInProgress());FinishHostSave(app);
    const auto target=(directory=="/"?std::string{}:directory.substr(1)+"/")+"ui-pattern.btp";
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);CHECK_EQ(std::string(app.serial->PatternSource()),target);
    CHECK_EQ(app.serial->BttDestination(),tune_target);CHECK(!app.controls->LoadSaveScreen());
    RealtimePattern decoded;uint32_t bpm=0;
    CHECK_EQ(app.peer->pattern_store.LoadRelative(app.peer->pattern_backend,target,decoded,bpm),PatternFileResult::Ok);
    CHECK(SamePattern(decoded,*app.editor.Draft()));CHECK_EQ(bpm,app.serial->WorkingTune().Bpm());
}
TEST_CASE(BtxSave_workflow_disconnect_after_commit_is_unconfirmed_and_never_replayed) {
    for(bool timeout:{false,true}) {
    BtxApplication app;CHECK(app.Load());app.Pump(200);CHECK(BeginHostSave(app,"uncertain.btt"));
    const auto destination=app.serial->BttDestination();
    const auto named=app.serial->NamedSaveBaseline();
    PauseHostSaveAt(app,[&]{return app.device.load->NamedFacts().state==BttCommitState::Pending;});
    CHECK_EQ(app.device.load->NamedFacts().state,BttCommitState::Pending);
    if(timeout){app.peer->stall=false;app.peer->output_stall=true;app.now+=16000;}
    else app.peer->ascii.healthy=false;
    app.Pump(1);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Unconfirmed);
    CHECK_EQ(app.serial->BttDestination(),destination);
    CheckNamedBaseline(*app.serial,named);
    const auto revision=app.serial->BttSaveResult().revision;
    for(unsigned n=0;n<10000 && app.device.load->NamedFacts().state==BttCommitState::Pending;++n)app.device.Turn();
    const auto writes=DeviceSd::write_calls,renames=DeviceSd::rename_calls;
    app.Pump(100);CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Unconfirmed);
    CHECK_EQ(app.serial->BttSaveResult().revision,revision);
    CHECK_EQ(app.serial->BttDestination(),destination);
    CheckNamedBaseline(*app.serial,named);
    if(timeout) {
        app.peer->output_stall=false;app.Pump(100); // A late successful wire result cannot adopt after uncertainty.
        CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Unconfirmed);
        CHECK_EQ(app.serial->BttDestination(),destination);CheckNamedBaseline(*app.serial,named);
    }
    CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::rename_calls,renames);
    CHECK(!app.serial->RequestBttSave(app.editor,"replay.btt",app.now));
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Unconfirmed);
    }
}
TEST_CASE(BtxSave_workflow_capability_gating_invalid_targets_and_busy_do_not_mutate) {
    for(unsigned mode=0;mode<4;++mode) {
        BtxApplication app;CHECK(app.Load());app.Pump(200);
        if(mode<3) {
            app.peer->upload_cap=mode!=0;app.peer->target_cap=mode!=1;app.peer->commit_cap=mode!=2;
            app.peer->ascii.healthy=false;app.Pump(1);app.peer->ascii.healthy=true;app.Pump(2000);
        }
        const auto writes=DeviceSd::write_calls,renames=DeviceSd::rename_calls;
        CHECK(!app.serial->RequestBttSave(app.editor,mode==3?"SD1/bad.txt":"gated.btt",app.now));
        CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Rejected);
        CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::rename_calls,renames);
    }
}

TEST_CASE(BtxNamedBaseline_confirmed_snapshot_repeated_Save_and_later_edits_are_independent_of_adoption) {
    BtxApplication app;CHECK(app.Load());app.Pump(200);
    const auto loaded=app.serial->NamedSaveBaseline();
    const auto source=Base(DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes);
    CHECK(loaded.known);CHECK_EQ(loaded.target,app.serial->BttDestination());
    CHECK_EQ(loaded.length,source.length);CHECK_EQ(loaded.raw_crc,source.raw_crc);CHECK_EQ(loaded.btt_crc,source.btt_crc);
    CHECK(!app.serial->BttNamedSaveUnsaved());CHECK(!app.serial->BttModelDirty());
    CHECK(app.serial->StepTempo(100));app.Pump(200);
    CHECK(app.serial->BttNamedSaveUnsaved());CheckNamedBaseline(*app.serial,loaded);
    const auto destination=app.serial->BttDestination();
    CHECK(BeginHostSave(app,"Other/baseline.btt"));CheckNamedBaseline(*app.serial,loaded);
    FinishHostSave(app);CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
    const auto saved=app.serial->NamedSaveBaseline();const auto result=app.serial->BttSaveResult();
    CHECK(saved.known);CHECK_EQ(saved.target,result.target);CHECK_EQ(saved.revision,result.revision);
    CHECK_EQ(saved.length,result.length);CHECK_EQ(saved.raw_crc,result.raw_crc);CHECK_EQ(saved.btt_crc,result.btt_crc);
    CHECK(!app.serial->BttNamedSaveUnsaved());CHECK(app.serial->BttModelDirty());
    CHECK_EQ(app.serial->BttDestination(),result.target);CHECK_EQ(std::string(app.device.load->active_path()),destination);
    CHECK(app.controls->LoadSaveEnabled()[5]);

    auto& model=const_cast<BttWorkingTune&>(app.serial->WorkingTune());
    CHECK_EQ(model.EditBpm(18888),btt::Result::Ok);CHECK(app.serial->BttNamedSaveUnsaved());
    CHECK(BeginHostSave(app,"Other/second.btt"));CheckNamedBaseline(*app.serial,saved);
    const auto frozen=app.serial->BttSaveResult();
    CHECK_EQ(model.EditBpm(19999),btt::Result::Ok);
    FinishHostSave(app);CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
    CHECK_EQ(app.serial->NamedSaveBaseline().target,std::string("Other/second.btt"));
    CHECK_EQ(app.serial->NamedSaveBaseline().revision,frozen.revision);
    CHECK_EQ(app.serial->NamedSaveBaseline().raw_crc,Base(DeviceSd::files["/Other/second.btt"].bytes).raw_crc);
    CHECK(app.serial->BttNamedSaveUnsaved());CHECK(app.serial->BttModelDirty());

    CHECK(BeginHostSave(app,"Other/second.btt"));FinishHostSave(app);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
    CHECK_EQ(app.serial->NamedSaveBaseline().revision,model.Revision());
    CHECK(!app.serial->BttNamedSaveUnsaved());CHECK(app.serial->BttModelDirty());
    const auto repeated=app.serial->NamedSaveBaseline();
    CHECK(!app.serial->RequestBttSave(app.editor,"SD1/not-a-target.txt",app.now));
    CheckNamedBaseline(*app.serial,repeated);CHECK_EQ(app.serial->BttDestination(),repeated.target);
    CHECK_EQ(std::string(app.device.load->active_path()),destination);
}

TEST_CASE(BtxNamedBaseline_New_and_replacement_Load_establish_separate_document_lifetimes) {
    BtxApplication app;CHECK(app.Load());app.Pump(200);
    CHECK(BeginHostSave(app,"Other/old-document.btt"));FinishHostSave(app);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
    const auto saved=app.serial->NamedSaveBaseline();CHECK(saved.known);
    bool admitted=false;
    for(unsigned n=0;n<200 && !admitted;++n){admitted=app.serial->RequestNewTune(app.now);if(!admitted)app.Pump(1);}
    CHECK(admitted);CheckNamedBaseline(*app.serial,saved); // No early reset on request.
    CHECK_EQ(app.serial->BttDestination(),saved.target);
    for(unsigned n=0;n<10000 && app.serial->BttLoadInProgress();++n)app.Pump(1);
    app.Pump(200);CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
    CHECK(!app.serial->NamedSaveBaseline().known);CHECK(app.serial->NamedSaveBaseline().target.empty());
    CHECK_EQ(app.serial->NamedSaveBaseline().revision,0u);CHECK(app.serial->BttNamedSaveUnsaved());
    CHECK(app.serial->BttDestination().empty());
    CHECK(!app.serial->BttModelDirty());

    // Same embedded tune ID as the first named Load is still a new host lifetime.
    DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes=Tune(false,false,14444);
    CHECK(app.Load());app.Pump(200);
    const auto replacement=app.serial->NamedSaveBaseline();
    const auto expected=Base(DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes);
    CHECK(replacement.known);CHECK_EQ(replacement.target,std::string("BroTracker/development/ordinary.btt"));
    CHECK(replacement.revision>saved.revision);CHECK_EQ(replacement.revision,app.serial->WorkingTune().Revision());
    CHECK_EQ(replacement.length,expected.length);CHECK_EQ(replacement.raw_crc,expected.raw_crc);CHECK_EQ(replacement.btt_crc,expected.btt_crc);
    CHECK(!app.serial->BttNamedSaveUnsaved());CHECK(!app.serial->BttModelDirty());CHECK(!app.serial->BttMismatch());
}

TEST_CASE(BtxNamedDestination_SaveAs_accepts_root_and_nested_targets_without_device_or_session_adoption) {
    for(const char* target:{"saved.btt","Nested/With Spaces/saved.btt"}) {
        BtxApplication app;CHECK(app.Load());app.Pump(200);
        DeviceSd::files["/Nested"].directory=true;DeviceSd::files["/Nested/With Spaces"].directory=true;
        const auto files=DeviceSd::files;const auto backing=app.device.load->AcceptedBacking()->identity();
        const auto generation=app.device.load->MusicalGeneration(),session_generation=app.device.load->SessionGeneration(),saved_generation=app.device.load->BttGeneration();
        const std::string device_path=app.device.load->active_path(),previous=app.serial->BttDestination();
        CHECK(BeginHostSave(app,target));CHECK_EQ(app.serial->BttDestination(),previous);
        FinishHostSave(app);CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
        CHECK_EQ(app.serial->BttDestination(),std::string(target));
        CHECK_EQ(app.serial->NamedSaveBaseline().target,std::string(target));CHECK(!app.serial->BttNamedSaveUnsaved());
        CHECK(!app.serial->BttModelDirty());CHECK(app.controls->LoadSaveEnabled()[5]);
        UploadUnchanged(app.device,files,backing,generation,session_generation,saved_generation,device_path);

        // Exercise the device's existing complete-session checkpoint consumer.
        // Host destination acceptance must not silently retarget its stored context.
        DrainPrivate(app.device);
        auto metadata=SessionMetadata();CHECK_EQ(app.device.load->Checkpoint(metadata,true),PatternFileResult::Ok);
        SdBttSession stored;BttSessionInfo info;btt::Document document;btt::Workspace work;
        CHECK_EQ(stored.Open(kSessionPath,info,document,work),PatternFileResult::Ok);
        CHECK_EQ(std::string(info.destination),device_path);CHECK_EQ(std::string(app.device.load->active_path()),device_path);
        document.backing.reset();CHECK(stored.FinishRead());
        CHECK_EQ(app.serial->BttDestination(),std::string(target));CHECK_EQ(app.serial->NamedSaveBaseline().target,std::string(target));
    }
}

TEST_CASE(BtxNamedDestination_old_document_completion_cannot_retarget_New_or_its_next_Save) {
    BtxApplication app;CHECK(app.Load());app.Pump(200);
    CHECK(BeginHostSave(app,"old.btt"));FinishHostSave(app);
    const auto old=app.serial->BttSaveResult();CHECK_EQ(old.state,SaveState::Saved);
    char receipt[640];CHECK(FormatBttCommit("COMMITTED",old.commit,old.target.c_str(),receipt,sizeof(receipt)));
    bool admitted=false;
    for(unsigned n=0;n<200 && !admitted;++n){admitted=app.serial->RequestNewTune(app.now);if(!admitted)app.Pump(1);}
    CHECK(admitted);CHECK_EQ(app.serial->BttDestination(),old.target);
    for(unsigned n=0;n<10000 && app.serial->BttLoadInProgress();++n)app.Pump(1);
    app.Pump(200);CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
    CHECK(app.serial->BttDestination().empty());CHECK(!app.serial->NamedSaveBaseline().known);
    app.peer->ascii.rx+=receipt;app.Pump(20); // Actual framed production TEXT, with old operation/snapshot/target facts.
    CHECK(app.serial->BttDestination().empty());CHECK(!app.serial->NamedSaveBaseline().known);
    CHECK(BeginHostSave(app,"fresh.btt"));app.peer->ascii.rx+=receipt;
    PauseHostSaveAt(app,[&]{return app.device.load->NamedBound();});
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Pending);
    CHECK(app.serial->BttDestination().empty());CHECK(!app.serial->NamedSaveBaseline().known);
    app.peer->stall=false;FinishHostSave(app);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);CHECK_EQ(app.serial->BttDestination(),std::string("fresh.btt"));
    CHECK_EQ(app.serial->NamedSaveBaseline().target,std::string("fresh.btt"));
    CHECK(app.device.load->active_path()[0]==0); // New Tune's device context remains unnamed.
}

TEST_CASE(BttStopped_expected_artifact_matches_copied_backing_and_is_copied_at_admission) {
    Fixture f;const auto bytes=DeviceSd::files["/Tunes/test.btt"].bytes;const auto facts=Base(bytes);
    ExpectedArtifact expected{facts.length,facts.raw_crc,facts.btt_crc};
    CHECK(f.load->Begin("Tunes/test.btt",303,true,{},&expected));
    expected={1,2,3}; // A caller-owned temporary cannot change the pending binding.
    f.Ready();CHECK_EQ(f.load->MusicalGeneration(),0u);CHECK_EQ(f.control.Snapshot().tempo,12500u);
    f.Commit();CHECK_EQ(UploadBytes(f.load->AcceptedBacking()),bytes);
    CHECK_EQ(std::string(f.load->active_path()),"Tunes/test.btt");CHECK_EQ(f.control.Snapshot().tempo,14500u);
    DrainPrivate(f);
    DeviceSd::files["/Tunes/ordinary.btt"].bytes=Tune(false,false,15500);
    CHECK(f.load->Begin("Tunes/ordinary.btt",303,true));f.Ready();f.Commit();
    CHECK_EQ(f.control.Snapshot().tempo,15500u); // Ordinary Begin clears the old expected facts.
}

TEST_CASE(BttStopped_expected_artifact_mismatch_rejects_before_Submit_and_preserves_context) {
    for(unsigned mode=0;mode<5;++mode) {
        Fixture f;CHECK(f.Begin());f.Ready();f.Commit();
        auto metadata=SessionMetadata();CHECK_EQ(f.load->Checkpoint(metadata,true),PatternFileResult::Ok);DrainPrivate(f);
        const auto original=Tune(false,false,15500),replacement=Tune(false,false,16666);
        CHECK_EQ(original.size(),replacement.size());const auto facts=Base(original),other=Base(replacement);
        CHECK(facts.raw_crc!=other.raw_crc);CHECK(facts.btt_crc!=other.btt_crc);
        DeviceSd::files["/Tunes/bound.btt"].bytes=original;
        ExpectedArtifact expected{facts.length,facts.raw_crc,facts.btt_crc};
        if(mode==0)++expected.length;if(mode==1)expected.raw_crc^=1;if(mode==2)expected.btt_crc^=1;
        if(mode==3)DeviceSd::files["/Tunes/bound.btt"].bytes=replacement; // Same-size valid file changed since expected facts.
        bool substituted=false;
        if(mode==4) {
            // Only raw CRC differs on the actual sealed copy. A CRC accumulated
            // from pathname/source-copy bytes would incorrectly accept this case.
            expected.btt_crc=other.btt_crc;
            DeviceSd::read_open_hook=[&](const std::string& path){
                if(!substituted && f.load->phase()==LoadPhase::Seal && path.rfind(BTT_BACKING_DIRECTORY "/",0)==0) {
                    DeviceSd::files[path].bytes=replacement;substituted=true;
                }
            };
        }
        const auto files=DeviceSd::files;const auto backing=f.load->AcceptedBacking()->identity();
        const auto generation=f.load->MusicalGeneration(),session=f.load->SessionGeneration(),saved=f.load->BttGeneration();
        const auto selected=f.load->AcceptedPattern();
        const std::string active=f.load->active_path(),lineage=metadata.lineage;
        const auto music=f.control.Snapshot();const auto projection=f.load->projection();const auto next=f.publication.NextIdentity();
        CHECK(f.load->Begin("Tunes/bound.btt",101,true,{},&expected)); // Different selection must not leak on rejection.
        for(unsigned n=0;n<1000 && f.load->Busy();++n)f.Turn();
        CHECK_EQ(f.load->phase(),LoadPhase::Failed);CHECK_EQ(std::string(f.load->reason()),"expected-artifact-mismatch");
        CHECK(!f.load->Submit(f.control,f.publication,100));CHECK_EQ(f.publication.NextIdentity(),next);
        PatternAppliedRequest applied;CHECK(!f.control.TakeApplied(applied));
        CHECK_EQ(f.control.Snapshot().tempo,music.tempo);CHECK_EQ(f.control.Snapshot().transport,music.transport);
        CHECK(SamePattern(f.load->projection(),projection));CHECK_EQ(std::string(metadata.lineage),lineage);
        UploadUnchanged(f,files,backing,generation,session,saved,active);
        CHECK_EQ(f.load->AcceptedPattern(),selected);
        CHECK_EQ(DeviceSd::files.size(),files.size()); // Only the owned failed candidate was retired.
        CHECK_EQ(substituted,mode==4);DeviceSd::read_open_hook={};
        CHECK(f.load->Begin("Tunes/bound.btt",303,true));f.Ready();f.Commit(); // Optional binding never contaminates ordinary Load.
        CHECK_EQ(f.control.Snapshot().tempo,mode==3?16666u:15500u);
    }
}

TEST_CASE(RetainedTunePauseDefersAutomaticCheckpointUntilStopWithoutFileMutation) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    const auto named=DeviceSd::files["/Tunes/test.btt"].bytes;SessionSaveSchedule schedule;schedule.Changed();WorkingSession metadata;
    int16_t out[1];PatternAppliedRequest ack;
    CHECK_EQ(f.control.Submit(PatternRequest::Start),PatternRequestStatus::Accepted);f.control.AudioBlock(out,1,true);CHECK(f.control.TakeApplied(ack));
    CHECK_EQ(f.control.Submit(PatternRequest::Pause),PatternRequestStatus::Accepted);f.control.AudioBlock(out,1,true);CHECK(f.control.TakeApplied(ack));
    CHECK(!f.control.StorageReady());unsigned attempts=0;const auto creates=DeviceSd::created;
    for(unsigned n=0;n<10000;++n)if(schedule.CheckpointReady(true,f.load->RetainsTune(),f.control.StorageReady())){++attempts;(void)f.load->AutomaticCheckpoint(metadata,schedule,f.control.StorageReady());}
    CHECK_EQ(attempts,0u);CHECK_EQ(DeviceSd::created,creates);CHECK(schedule.Pending());
    CHECK_EQ(f.control.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);f.control.AudioBlock(out,1,true);CHECK(f.control.TakeApplied(ack));
    CHECK(f.control.StorageReady());CHECK(schedule.CheckpointReady(true,true,true));CHECK_EQ(f.load->AutomaticCheckpoint(metadata,schedule,true),PatternFileResult::Ok);
    CHECK(!schedule.Pending());CHECK_EQ(DeviceSd::files["/Tunes/test.btt"].bytes,named);
}

#ifndef BROTRACKER_BTX_BINARY_ONLY
TEST_CASE(ProductionFramedHostReceivesColdCacheWaveformBlocks) {
    Fixture fixture;
    CHECK(fixture.Begin()); fixture.Ready(); fixture.Commit(); DrainPrivate(fixture);
    auto peer = std::make_unique<BtxLoadPeer>(fixture);
    auto* wire = peer.get();
    BttBulkTransport host(std::move(peer));
    CHECK(host.Open(nullptr, nullptr));
    CHECK(host.Negotiate(export_boot, 0));
    uint32_t now = 0;
    std::string received;
    auto pump = [&] {
        wire->now = ++now;
        host.Poll(now);
        char bytes[193];
        const int count = host.Read(bytes, sizeof(bytes));
        CHECK(count >= 0);
        if (count > 0) received.append(bytes, count);
    };
    for (unsigned i = 0; i < 200 && !host.Framed(); ++i) pump();
    CHECK(host.Framed());
    for (unsigned i = 0; i < 20; ++i) pump();

    // The two owner traces' exact mono PCM8 lengths and rates. A fresh transfer
    // has no disk cache, and the device peer uses the real production framing.
    const std::array<WaveformSource, 2> sources{{{8,3796,16000,1,8}, {12,1010,8363,1,8}}};
    for (const auto& source : sources) {
        SampleWaveformTransfer transfer;
        transfer.Select(1, "Samples/diagnostic.wav", true);
        char command[256];
        CHECK(transfer.Command(command, sizeof(command), now) > 0);
        transfer.Response("BTWAVE1 META 1 1 " + std::to_string(source.token) + " " +
            std::to_string(source.frames) + " " + std::to_string(source.rate) + " 1 8");
        for (unsigned offset = 0; offset < source.frames;) {
            CHECK(transfer.Command(command, sizeof(command), ++now) > 0);
            CHECK_EQ(std::string(command), "BTWAVE1 NEXT 1 1 " + std::to_string(offset) + "\n");
            uint8_t pcm[kWaveformIdleBytes];
            const unsigned size = WaveformReadBytes(source, offset, sizeof(pcm));
            for (unsigned i = 0; i < size; ++i) pcm[i] = uint8_t(offset + i);
            char line[kWaveformLineCapacity];
            const auto length = FormatWaveformData(line, 1, offset, pcm, size);
            received.clear();
            wire->Reply(line);
            for (unsigned i = 0; i < 200 && received.size() < length; ++i) pump();
            CHECK_EQ(received, std::string(line, length));
            if (received.size() != length) break;
            transfer.Response(std::string_view(received).substr(0, length - 1));
            offset += size;
        }
        CHECK_EQ(transfer.View().Status(), SampleWaveformCache::State::Ready);
    }
}
#endif
TEST_CASE(ProductionHostPriorityStopBypassesOwnedTextWithoutReplacingItsBuffer) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();DrainPrivate(f);
    auto peer=std::make_unique<BtxLoadPeer>(f);auto* wire=peer.get();BttBulkTransport host(std::move(peer));CHECK(host.Open(nullptr,nullptr));
    CHECK(host.Negotiate(export_boot,0));uint32_t now=0;
    auto pump=[&]{wire->now=++now;host.Poll(now);char text[512];CHECK(host.Read(text,sizeof(text))>=0);};
    for(unsigned n=0;n<100 && !host.Framed();++n)pump();CHECK(host.Framed());
    for(unsigned n=0;n<10;++n)pump();
    const std::string status="BTTEST1 STATUS\n";
    CHECK_EQ(host.Write(status.data(),unsigned(status.size())),0); // Owns pending TEXT.
    CHECK(host.PriorityStop());
    for(unsigned n=0;n<100 && std::count(wire->ascii.commands.begin(),wire->ascii.commands.end(),"BTTEST1 STOP")==0;++n)pump();
    CHECK_EQ(std::count(wire->ascii.commands.begin(),wire->ascii.commands.end(),"BTTEST1 STOP"),1);
    int completion=0;for(unsigned n=0;n<100 && !completion;++n){pump();completion=host.Write(status.data(),unsigned(status.size()));}
    CHECK_EQ(completion,int(status.size()));CHECK(host.Healthy());
}
TEST_CASE(BtxPatternImport_both_suffixes_root_nested_preserve_identity_dirty_named_file_and_session) {
    for(const char* target:{"owned.btp","owned.btdev","Nested/With Spaces/owned.btp","Nested/With Spaces/owned.btdev"}) {
        BtxApplication app;CHECK(app.Load());app.Pump(300);
        const auto named_path=app.serial->BttDestination();const auto named=DeviceSd::files["/"+named_path].bytes;
        BttTuneSettings before;CHECK_EQ(app.serial->WorkingTune().Settings(before),btt::Result::Ok);
        const auto order=app.serial->WorkingTune().Order(),ids=app.serial->WorkingTune().PatternIds();
        std::vector<uint8_t> other;CHECK_EQ(app.serial->WorkingTune().OriginalSection("PATT",101,other),btt::Result::Ok);
        RealtimePattern imported{};imported.active_rows=16;imported.active_channels=8;
        imported.cells[0][0]={83,0};imported.cells[15][7]={254,kNoInstrumentUpdate};imported.note_off_timing[15][7]=NoteOffTiming::EndOfPosition;
        std::vector<uint8_t> bytes(kPatternFileCapacity);size_t size;
        CHECK_EQ(EncodePatternFile(PatternFileKind::Development,imported,22222,bytes.data(),bytes.size(),size),PatternFileResult::Ok);bytes.resize(size);
        DeviceSd::files["/Nested"].directory=true;DeviceSd::files["/Nested/With Spaces"].directory=true;
        DeviceSd::files["/"+std::string(target)].bytes=bytes;
        const auto stable=app.device.load->StableId(0);
        bool admitted=false;for(unsigned n=0;n<1000 && !admitted;++n){admitted=app.serial->RequestPatternLoad(target,app.now,BringUpSerial::LoadPath::SdRelative);if(!admitted)app.Pump(1);}
        CHECK(admitted);for(unsigned n=0;n<20000 && app.serial->BttLoadInProgress();++n)app.Pump(1);
        std::cout<<"Pattern import "<<target<<": "<<app.serial->PatternLoadStatus()<<'\n';
        CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);app.Pump(500);
        CHECK_EQ(app.serial->BttPatternId(),303u);CHECK_EQ(app.serial->BttDestination(),named_path);
        CHECK_EQ(app.serial->WorkingTune().Order(),order);CHECK_EQ(app.serial->WorkingTune().PatternIds(),ids);
        BttTuneSettings after;CHECK_EQ(app.serial->WorkingTune().Settings(after),btt::Result::Ok);
        CHECK_EQ(after.identity,before.identity);CHECK_EQ(after.name,before.name);CHECK_EQ(after.bpm,before.bpm);
        std::vector<uint8_t> surrounding;CHECK_EQ(app.serial->WorkingTune().OriginalSection("PATT",101,surrounding),btt::Result::Ok);CHECK_EQ(surrounding,other);
        btt::Pattern pattern;CHECK_EQ(app.serial->WorkingTune().ReadPattern(303,pattern),btt::Result::Ok);
        CHECK_EQ(pattern.rows,16u);CHECK_EQ(pattern.At(0).note,83u);CHECK_EQ(pattern.At(0).instrument,stable);
        CHECK(SamePattern(*app.editor.Draft(),imported));CHECK(SamePattern(app.device.load->projection(),imported));
        CHECK(app.serial->BttNamedSaveUnsaved());CHECK(!app.serial->BttModelDirty());CHECK(!app.serial->BttMismatch());
        CHECK_EQ(DeviceSd::files["/"+named_path].bytes,named);CHECK_EQ(app.device.load->SessionGeneration(),app.device.load->MusicalGeneration());
        app.controls.reset();app.serial.reset();RestartSessionDevice(app.device);WorkingSession restored;
        CHECK_EQ(RestoreEither(app.device,restored),PatternFileResult::Ok);
        CHECK(SamePattern(app.device.load->projection(),imported));CHECK_EQ(std::string(app.device.load->active_path()),named_path);
        CHECK_EQ(DeviceSd::files["/"+named_path].bytes,named);
    }
}
TEST_CASE(BtxPatternImport_invalid_missing_unresolved_and_cancel_preserve_current_work_promptly) {
    for(unsigned mode=0;mode<4;++mode) {
        BtxApplication app;CHECK(app.Load());app.Pump(300);
        const auto revision=app.serial->WorkingTune().Revision();const auto original=*app.editor.Draft();
        const auto generation=app.device.load->MusicalGeneration();
        if(mode==0)DeviceSd::files["/bad.btp"].bytes={1,2,3};
        if(mode==2) {
            auto imported=original;imported.cells[0][0].instrument=98;
            std::vector<uint8_t> bytes(kPatternFileCapacity);size_t n;
            CHECK_EQ(EncodePatternFile(PatternFileKind::Development,imported,12500,bytes.data(),bytes.size(),n),PatternFileResult::Ok);bytes.resize(n);DeviceSd::files["/bad.btp"].bytes=bytes;
        }
        app.peer->hold_pattern_read=mode==3;
        bool admitted=false;for(unsigned n=0;n<1000 && !admitted;++n){admitted=app.serial->RequestPatternLoad("bad.btp",app.now,BringUpSerial::LoadPath::SdRelative);if(!admitted)app.Pump(1);}CHECK(admitted);
        if(mode==3){app.Pump(100);app.serial->CancelBttLoad();}
        for(unsigned n=0;n<2000 && app.serial->BttLoadInProgress();++n)app.Pump(1);
        CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Failed);
        CHECK_EQ(app.serial->WorkingTune().Revision(),revision);CHECK_EQ(app.device.load->MusicalGeneration(),generation);
        CHECK(SamePattern(*app.editor.Draft(),original));CHECK(!app.serial->BttMismatch());CHECK(!app.serial->BttNamedSaveUnsaved());
    }
}

#ifdef BTT_RAM_SESSION
namespace {
std::vector<uint8_t> SessionDescriptor(const BttWorkingSnapshot& snapshot,uint32_t generation=1,unsigned mute=8) {
    const auto& d=snapshot.Document();CompleteSessionInfo info;info.bytes=d.saved_bytes;info.crc=d.whole_crc;
    info.pattern=303;info.mute=mute;info.view={1,2,1,0};
    std::strcpy(info.lineage,"0123456789abcdef0123456789abcdef");std::strcpy(info.destination,"Tunes/test.btt");
    std::vector<uint8_t> path(325);path[0]='S';PatternFilePut32(path.data()+1,generation);
    CHECK(EncodeCompleteSession(info,path.data()+5));return path;
}
Bulk::Descriptor DirectDescriptor(const BttWorkingSnapshot& snapshot,const std::vector<uint8_t>& path) {
    const auto& d=snapshot.Document();Bulk::Descriptor desc;desc.object=3;desc.revision=snapshot.Revision();desc.total=d.saved_bytes;
    desc.btt_crc=d.whole_crc;const auto bytes=CandidateBytes(d.backing);
    desc.raw_crc=Bulk::Crc(0xffffffffu,bytes.data(),bytes.size())^0xffffffffu;
    desc.path={path.data(),uint16_t(path.size())};return desc;
}
bool WriteDirect(DirectStorage& storage,const BttWorkingSnapshot& snapshot,const std::vector<uint8_t>& path,
                 const std::vector<uint8_t>* baseline=nullptr) {
    btt::Document comparison;btt::Workspace work;auto d=DirectDescriptor(snapshot,path);
    if(baseline) {
        d.base_present=true;d.base_length=baseline->size();
        d.base_crc=Bulk::Crc(0xffffffffu,baseline->data(),baseline->size())^0xffffffffu;
    }
    if(!storage.Begin(d,comparison,work))return false;
    const auto bytes=CandidateBytes(snapshot.Document().backing);
    for(unsigned at=0;at<bytes.size();) {
        const auto n=std::min<unsigned>(512,bytes.size()-at);
        if(storage.Write(at,bytes.data()+at,n)!=int(n))return false;at+=n;
    }
    if(!storage.Seal())return false;
    uint32_t crc=0xffffffffu;
    for(unsigned at=0;at<bytes.size();) {const auto n=std::min<unsigned>(512,bytes.size()-at);if(!storage.RawStep(at,n,crc,work))return false;at+=n;}
    if((crc^0xffffffffu)!=d.raw_crc || !storage.ValidateBody(comparison,work))return false;
    return storage.Release();
}
void NoWorkingFiles() {
    for(const auto& item:DeviceSd::files) {
        CHECK(item.first.find(".bttwork")==std::string::npos);
        CHECK(item.first.find("candidate")==std::string::npos);
        CHECK(item.first.find(".btt-load")==std::string::npos);
    }
}
BttWorkingSnapshot EditedSnapshot() {
    BttWorkingTune model;CHECK_EQ(model.AdoptCandidate(std::make_shared<SavedBytes>(Tune())),btt::Result::Ok);
    CHECK_EQ(model.EditCell(303,0,0,69,11,0),btt::Result::Ok);
    CHECK_EQ(model.EditCell(101,1,1,72,22,0),btt::Result::Ok);
    CHECK_EQ(model.EditBpm(15500),btt::Result::Ok);
    BttWorkingSnapshot snapshot;CHECK_EQ(model.Snapshot(snapshot),btt::Result::Ok);return snapshot;
}
}
TEST_CASE(SessionRam_complete_model_two_versions_restore_and_zero_write_adoption) {
    Fixture f;const auto snapshot=EditedSnapshot();const auto bytes=CandidateBytes(snapshot.Document().backing);
    for(unsigned round=0;round<4;++round) {
        DirectStorage storage;CHECK(WriteDirect(storage,snapshot,SessionDescriptor(snapshot)));
        CHECK_EQ(DeviceSd::files[kSessionPath].bytes.size(),320+bytes.size());
        CHECK(std::equal(bytes.begin(),bytes.end(),DeviceSd::files[kSessionPath].bytes.begin()+320));
        NoWorkingFiles();
    }
    size_t written=0;for(const auto& call:DeviceSd::writes){CHECK(call.bytes<=512);if(call.path==kSessionPath)written+=call.bytes;}
    CHECK_EQ(written,4*(bytes.size()+640));
    std::cout<<"Checkpoint payload="<<bytes.size()<<" bytes; four writes total="<<written<<" including BTSC headers; coordinator="<<sizeof(StoppedLoad)<<" bytes\n";
    const auto writes=DeviceSd::write_calls;
    WorkingSession metadata;
    CHECK_EQ(f.load->RestoreSession(kSessionPath,metadata),PatternFileResult::Ok);
    CHECK_EQ(metadata.mute_mask,8u);CHECK_EQ(metadata.view.channel,2u);CHECK_EQ(f.load->tempo(),15500u);
    CHECK_EQ(CandidateBytes(f.load->AcceptedBacking()),bytes);
    BttWorkingTune restored;CHECK_EQ(restored.AdoptCandidate(f.load->AcceptedBacking()),btt::Result::Ok);
    btt::Pattern p;CHECK_EQ(restored.ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,69u);
    CHECK_EQ(restored.ReadPattern(101,p),btt::Result::Ok);CHECK_EQ(p.At(9).note,72u);CHECK_EQ(p.At(8).fx[2],603u);
    std::vector<uint8_t> opaque;CHECK_EQ(restored.OriginalSection("XTRA",77,opaque),btt::Result::Ok);CHECK_EQ(opaque,std::vector<uint8_t>({0,1,255,7}));
    for(unsigned n=0;n<40;++n)f.Turn();CHECK_EQ(DeviceSd::write_calls,writes);NoWorkingFiles();
}
TEST_CASE(SessionRam_failed_session_rotation_preserves_last_good_and_IO_is_not_absence) {
    for(unsigned fault=0;fault<6;++fault) {
        Fixture f;auto snapshot=EditedSnapshot();
        {DirectStorage storage;CHECK(WriteDirect(storage,snapshot,SessionDescriptor(snapshot)));}
        const auto before=DeviceSd::files[kSessionPath].bytes;
        if(fault==0)DeviceSd::fail_write_path=kSessionPath;
        if(fault==1)DeviceSd::fail_sync_path=kSessionPath;
        if(fault==2)DeviceSd::short_write=50;
        if(fault==3)DeviceSd::fail_rename=DeviceSd::rename_calls+1;
        if(fault==4)DeviceSd::fail_exists_path=kSessionPath;
        if(fault==5)DeviceSd::fail_read_path=kSessionPath;
        {DirectStorage storage;CHECK(!WriteDirect(storage,snapshot,SessionDescriptor(snapshot)));CHECK(storage.Release());}
        DeviceSd::fail_write_path.clear();DeviceSd::fail_sync_path.clear();DeviceSd::short_write=0;
        DeviceSd::fail_exists_path.clear();DeviceSd::fail_read_path.clear();DeviceSd::card_error=0;
        const bool current=DeviceSd::files.count(kSessionPath) && DeviceSd::files[kSessionPath].bytes==before;
        const bool previous=DeviceSd::files.count(kSessionPreviousPath) && DeviceSd::files[kSessionPreviousPath].bytes==before;
        CHECK(current || previous);NoWorkingFiles();
        WorkingSession metadata;const auto writes=DeviceSd::write_calls;
        const auto selected=RestoreEither(f,metadata);std::cout<<"Session fault="<<fault<<" selection="<<unsigned(selected)<<'\n';CHECK(selected==PatternFileResult::Ok || selected==PatternFileResult::BackupRetained);
        CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(metadata.mute_mask,8u);
    }
}
TEST_CASE(SessionRam_repeated_Load_failed_cancelled_Load_preserve_device_mute_without_work_files) {
    Fixture f;
    for(unsigned round=0;round<4;++round) {
        CHECK(f.control.SubmitMute(8,f.control.Snapshot().next_mute_id)==PatternRequestStatus::Accepted);
        int16_t out[1];f.control.AudioBlock(out,1,true);PatternAppliedRequest ack;while(f.control.TakeApplied(ack)){}
        CHECK_EQ(f.control.Snapshot().mute_mask,8u);
        const auto writes=DeviceSd::write_calls;
        CHECK(f.load->Begin("missing.btt",303,true));for(unsigned n=0;n<20 && f.load->Busy();++n)f.Turn();
        CHECK_EQ(f.control.Snapshot().mute_mask,8u);
        CHECK(f.Begin());CHECK(f.load->Cancel());for(unsigned n=0;n<20 && f.load->Busy();++n)f.Turn();CHECK_EQ(f.control.Snapshot().mute_mask,8u);
        CHECK(f.Begin());f.Ready();f.Commit();
        CHECK_EQ(f.control.Snapshot().mute_mask,0u);CHECK_EQ(f.control.OutputPlayer().MidiPlayer().MuteMask(),0u);
        CHECK_EQ(DeviceSd::write_calls,writes);NoWorkingFiles();
    }
}
TEST_CASE(SessionRam_actual_BTX_named_Save_uses_edits_without_checkpoint_and_rejects_playback) {
    BtxApplication app(true,true);CHECK(app.serial->WorkingTune().Ready());app.editor.RestoreCursor({});
    CHECK(app.editor.Apply(EditorAction::SetValue,69));app.Pump(150);
    const auto current=DeviceSd::files.find(kSessionPath);const bool had=current!=DeviceSd::files.end();
    const auto before=had?current->second.bytes:std::vector<uint8_t>{};
    CHECK(BeginHostSave(app,"Tunes/direct.btt"));FinishHostSave(app);
    std::cout<<"Direct named: "<<app.serial->BttSaveResult().reason<<'\n';
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);CHECK(app.serial->BttSaveResult().file_saved);
    CHECK(!app.serial->BttSaveResult().session_persisted);
    CHECK_EQ(DeviceSd::files.count(kSessionPath),had?1u:0u);
    if(had)CHECK_EQ(DeviceSd::files[kSessionPath].bytes,before);
    const auto it=DeviceSd::files.find("/Tunes/direct.btt");CHECK(it!=DeviceSd::files.end());
    if(it!=DeviceSd::files.end()) {BttWorkingTune model;CHECK_EQ(model.AdoptCandidate(std::make_shared<SavedBytes>(it->second.bytes)),btt::Result::Ok);
        btt::Pattern p;CHECK_EQ(model.ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,69u);}
    app.peer->force_playing=true;app.peer->Discovery(false);app.Pump(100);CHECK(!app.serial->RequestBttSave(app.editor,"Tunes/playing.btt",app.now,true));
    CHECK(!DeviceSd::files.count("/Tunes/playing.btt"));app.peer->force_playing=false;NoWorkingFiles();
}
TEST_CASE(SessionRam_contextual_close_checkpoints_both_stable_patterns) {
    BtxApplication app(true,false,false,32,32,true);
    auto& serial=*app.serial;
    auto& editor=app.editor;
    auto& peer=*app.peer;
    const auto named=DeviceSd::files["/Tunes/test.btt"].bytes;
    const auto order=serial.WorkingTune().Order();
    CHECK(serial.Start());app.Pump(300);CHECK(serial.Playing());
    editor.RestoreCursor({0,0});
    CHECK(editor.Apply(EditorAction::SetValue,62));app.Pump(350);
    for(unsigned i=0;i<180;++i)peer.AdvanceContext(64);
    app.Pump(200);
    CHECK(serial.PrepareTunePatternTarget(101,0,editor,app.now));app.Pump(1200);
    const auto origin=peer.contextual_targets.active_context;
    for(unsigned i=0;i<9000 && peer.contextual_targets.active_context==origin;++i)peer.AdvanceContext(64);
    app.Pump(1200);
    CHECK_EQ(serial.OwnedTunePattern(),101u);
    editor.RestoreCursor({0,0});
    CHECK(editor.Apply(EditorAction::SetValue,65));app.Pump(350);
    for(unsigned i=0;i<180;++i)peer.AdvanceContext(64);
    app.Pump(300);
    CHECK(serial.PrepareTunePatternTarget(303,0,editor,app.now));app.Pump(1000);
    CHECK_EQ(serial.PatternTarget().Request().phase,TargetPhase::Accepted);
    CHECK(serial.Stop());app.Pump(200);
    CHECK_EQ(serial.PatternTarget().Request().phase,TargetPhase::Canceled);
    CHECK(!serial.RequestBttSave(editor,"Tunes/forbidden.btt",app.now,true));
    CHECK(serial.ToggleChannelMute(4));app.Pump(100);
    editor.RestoreCursor({3,2});
    app.Pump(10);
    serial.BeginExit(app.now);
    for(unsigned i=0;i<2500 && !serial.ExitReady();++i)app.Pump(1);
    CHECK(serial.ExitReady());
    if(!serial.SessionSaveSucceeded())std::cerr<<"Contextual close: "<<serial.BttSaveResult().reason<<'\n';
    CHECK(serial.SessionSaveSucceeded());
    CHECK_EQ(DeviceSd::files["/Tunes/test.btt"].bytes,named);
    const auto& bytes=DeviceSd::files[kSessionPath].bytes;
    CHECK(bytes.size()>320);
    if(bytes.size()<=320)return;
    CompleteSessionInfo info;
    CHECK(DecodeCompleteSession(bytes.data(),info));
    CHECK_EQ(info.pattern,101u);
    CHECK_EQ(info.mute,16u);
    CHECK_EQ(info.view.row,3u);CHECK_EQ(info.view.channel,2u);
    CHECK_EQ(std::string_view(info.lineage),serial.SessionLineage());
    CHECK_EQ(std::string_view(info.destination),"Tunes/test.btt");
    CHECK_EQ(f::Get(bytes.data()+324,2),2u);
    BttWorkingTune model;
    CHECK_EQ(model.AdoptCandidate(std::make_shared<SavedBytes>(std::vector<uint8_t>(bytes.begin()+320,bytes.end()))),btt::Result::Ok);
    CHECK_EQ(model.Order(),order);
    btt::Pattern p;
    CHECK_EQ(model.ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,62u);CHECK_EQ(p.At(0).instrument,11u);
    CHECK_EQ(model.ReadPattern(101,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,65u);CHECK_EQ(p.At(0).instrument,22u);
    app.controls.reset();app.serial.reset();RestartSessionDevice(app.device);
    WorkingSession restored;
    CHECK_EQ(RestoreEither(app.device,restored),PatternFileResult::Ok);
    CHECK_EQ(app.device.load->pattern_id(),101u);
    CHECK_EQ(app.device.load->projection().cells[0][0].note,65u);
}
TEST_CASE(SessionRam_BinaryRejectsLegacyTuneAndPreservesLegacySession) {
    Fixture fixture;
    CHECK(fixture.Begin());
    fixture.Ready();
    fixture.Commit();
    const auto generation=fixture.load->MusicalGeneration();
    const auto accepted=fixture.control.Snapshot();
    const auto legacy=Tune(false,false,14500,true,32,32,false);
    DeviceSd::files["/Tunes/legacy.btt"].bytes=legacy;
    CHECK(fixture.load->Begin("Tunes/legacy.btt",303,true));
    for(unsigned i=0;i<400 && fixture.load->Busy();++i)fixture.Turn();
    CHECK_EQ(fixture.load->phase(),LoadPhase::Failed);
    CHECK_EQ(fixture.load->MusicalGeneration(),generation);
    CHECK_EQ(fixture.control.Snapshot().active_rows,accepted.active_rows);
    CHECK_EQ(DeviceSd::files["/Tunes/legacy.btt"].bytes,legacy);
}

TEST_CASE(SessionRam_BinaryLegacySessionRemainsAvailableForRecovery) {
    Fixture fixture;
    const auto legacy=Tune(false,false,14500,true,64,64,false);
    CompleteSessionInfo info;
    info.bytes=unsigned(legacy.size());
    info.crc=f::Get(legacy.data()+20,4);
    info.pattern=303;
    std::strcpy(info.lineage,"0123456789abcdef0123456789abcdef");
    std::vector<uint8_t> saved(320);
    CHECK(EncodeCompleteSession(info,saved.data()));
    saved.insert(saved.end(),legacy.begin(),legacy.end());
    DeviceSd::files[kSessionPath].bytes=saved;
    WorkingSession metadata;
    CHECK_EQ(fixture.load->RestoreSession(kSessionPath,metadata),PatternFileResult::Ok);
    CHECK(fixture.load->RetainsTune());
    CHECK(fixture.load->PlaybackBlocked());
    const auto replacement=EditedSnapshot();
    const auto path=SessionDescriptor(replacement);
    auto descriptor=DirectDescriptor(replacement,path);
    btt::Document scratch;
    btt::Workspace work;
    DirectStorage checkpoint;
    CHECK(!checkpoint.Begin(descriptor,scratch,work));
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,saved);
    CHECK(DeviceSd::writes.empty());
}

TEST_CASE(SessionRam_context_identity_rejects_stale_or_unsettled_checkpoint) {
    UsbPatternTargetState targets;
    targets.Baseline(42);targets.active_pattern=101;
    PatternBringUpStatus status{};
    status.pattern_context=42;status.working_id=8;status.transport=PatternTransportState::Stopped;
    CHECK(!targets.MatchesCheckpoint(status,42,101,8));
    targets.contextual_only=true;
    CHECK(targets.MatchesCheckpoint(status,42,101,8));
    CHECK(!targets.MatchesCheckpoint(status,41,101,8));
    CHECK(!targets.MatchesCheckpoint(status,42,303,8));
    CHECK(!targets.MatchesCheckpoint(status,42,101,7));
    status.pending_preview_id=9;
    CHECK(!targets.MatchesCheckpoint(status,42,101,8));
    status.pending_preview_id=0;status.pending_target_id=10;
    CHECK(!targets.MatchesCheckpoint(status,42,101,8));
    status.pending_target_id=0;status.transport=PatternTransportState::Paused;
    CHECK(!targets.MatchesCheckpoint(status,42,101,8));
}
TEST_CASE(SessionRam_contextual_uncommitted_body_keeps_previous_recoverable) {
    Fixture fixture;
    const auto snapshot=EditedSnapshot();
    auto path=SessionDescriptor(snapshot);
    DirectStorage initial;
    CHECK(WriteDirect(initial,snapshot,path));
    const auto saved=DeviceSd::files[kSessionPath].bytes;
    path[0]='C';path.resize(329);
    DirectStorage interrupted;
    CHECK(WriteDirect(interrupted,snapshot,path)); // VERIFIED body only, no contextual COMMIT.
    CompleteSessionInfo info;
    CHECK(!DecodeCompleteSession(DeviceSd::files[kSessionPath].bytes.data(),info));
    CHECK_EQ(DeviceSd::files[kSessionPreviousPath].bytes,saved);
    WorkingSession restored;
    CHECK_EQ(RestoreEither(fixture,restored),PatternFileResult::BackupRetained);
    CHECK_EQ(fixture.load->projection().cells[0][0].note,69u);
}
TEST_CASE(SessionRam_canonical_recovery_checks_identity_and_preserves_both_files) {
    Fixture fixture;
    CHECK(fixture.Begin());fixture.Ready();fixture.Commit();
    const auto snapshot=EditedSnapshot();
    const auto path=SessionDescriptor(snapshot);
    DirectStorage initial;
    CHECK(WriteDirect(initial,snapshot,path));
    const auto saved=DeviceSd::files[kSessionPath].bytes;
    DeviceSd::files[kSessionPreviousPath].bytes=saved;
    const auto generation=fixture.load->MusicalGeneration();
    CompleteSessionInfo info;uint32_t stamp=0;unsigned ordinal=0;
    CHECK(fixture.load->InspectCanonical(info,stamp,ordinal));
    CHECK(ordinal>0);
    CHECK_EQ(fixture.load->MusicalGeneration(),generation);
    CHECK(!fixture.load->BeginCanonical(info.pattern,stamp,false));
    CHECK(fixture.load->BeginCanonical(info.pattern,stamp^1,true));
    fixture.load->Step(true);
    CHECK(fixture.load->phase()==LoadPhase::Failed || fixture.load->phase()==LoadPhase::Cleanup);
    CHECK_EQ(fixture.load->MusicalGeneration(),generation);
    for(unsigned i=0;i<100 && fixture.load->Busy();++i)fixture.load->Step(true);
    CHECK(fixture.load->BeginCanonical(info.pattern,stamp,true));
    fixture.Ready();fixture.Commit();
    WorkingSession restored;
    CHECK(fixture.load->FinishCanonical(restored));
    CHECK_EQ(fixture.load->AcceptedPattern(),info.pattern);
    CHECK_EQ(fixture.load->MusicalGeneration(),generation+1);
    CHECK_EQ(std::string_view(restored.lineage),std::string_view(info.lineage));
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,saved);
    CHECK_EQ(DeviceSd::files[kSessionPreviousPath].bytes,saved);
}

#ifdef BTT_RAM_SESSION
namespace {
namespace BS=BroTracker::BinarySession;
namespace BU=BroTracker::BinaryUsb;
using BO=Bulk::Outcome;

void RequireSessionAt(bool ok,const char* expression) {
    CHECK(ok);
    if(!ok)throw std::runtime_error(expression);
}
#define RequireSession(ok) RequireSessionAt((ok),#ok)

struct SessionHostEndpoint final:Bulk::Endpoint {
    btt::ReaderOwner source;
    std::vector<uint8_t> bytes;
    Bulk::Descriptor offered;
    BO outcome=BO::Pending;
    bool verified=false;
    BinaryStorage::NamedMutation* mutation=nullptr;
    const BinaryUsb::Host* host=nullptr;
    const BinaryBtt::Link* link=nullptr;
    bool Open(const Bulk::Descriptor& d,bool sending) override {
        bytes.clear();offered=d;outcome=BO::Pending;verified=false;
        return !sending || bool(source);
    }
    Bulk::Descriptor Describe() const override{return offered;}
    bool Accepted(const Bulk::Descriptor& d) override {
        if(mutation && !mutation->Accepted(*host,*link,d))return false;
        offered=d;return true;
    }
    int Source(uint32_t at,uint8_t* out,unsigned n) override {return int(source->read(at,out,n));}
    int Sink(uint32_t at,const uint8_t* p,unsigned n) override {
        if(at!=bytes.size())return -1;bytes.insert(bytes.end(),p,p+n);return int(n);
    }
    BO Verify(uint32_t length,uint32_t raw) override {
        if(bytes.size()!=length || (Bulk::Crc(0xffffffffu,bytes.data(),length)^0xffffffffu)!=raw)return BO::Failed;
        btt::Document document;btt::Workspace scratch;
        verified=btt::Validate(std::make_shared<SavedBytes>(bytes),document,scratch)==btt::Result::Ok &&
            document.whole_crc==offered.btt_crc;
        return verified?BO::Ok:BO::Failed;
    }
    BO Commit() override{return BO::Failed;}
    BO Cancel() override{bytes.clear();return BO::Ok;}
    void Stop() override{}
    void Text(Bulk::Bytes) override{CHECK(false);}
    void Finished(BO result) override{
        outcome=result;
        if(mutation)mutation->Finished(*host,*link,result);
    }
    void Abandoned() override{
        verified=false;
        if(mutation)mutation->Lost();
    }
};

struct BinarySessionFixture final:BS::Storage,btt::VerifiedBttUpload::Storage,btt::CurrentBttDownload::Provider {
    Fixture& fixture;
    StoppedLoad& load;
    WorkingSession metadata;
    RestartProof proof;
    RecoveryOffer recovery;
    UsbPatternTargetState targets;
    PatternBringUpStatus live;
    SessionSaveSchedule schedule;
    bool saved=false, recovery_completed=false;
    BS::LineageAdmission lineage=BS::LineageAdmission::Rejected;
    const BU::Device* cdc_device=nullptr;
    uint64_t recovery_epoch=0;
    uint32_t recovery_request=0,now=1;
    BU::BootId boot{1};
    BU::Host host;
    BU::Device device{boot};
    Bulk::Buffers host_buffers,device_buffers;
    BinaryBtt::Link host_transfer{host,host_buffers},device_transfer{device,device_buffers};
    BinaryPattern::Packet packet{host_buffers.slots[3].data()};
    SessionHostEndpoint peer;
    btt::VerifiedBttUpload upload{*this};
    btt::CurrentBttDownload download{*this};
    DownloadWire host_wire,device_wire;
    DownloadClock clock;
    BU::RequestId latest_request=0;
    unsigned session_requests=0, encoded_bytes=0;

    explicit BinarySessionFixture(Fixture& f):fixture(f),load(*f.load) {
        live=f.control.Snapshot();
        live.pattern_context=42;live.working_id=8;live.mute_mask=8;
        targets.Baseline(42);targets.active_pattern=303;targets.contextual_only=true;
        Connect(1);
    }
    BS::StateView State() {
        return {live,targets,metadata,load.MusicalGeneration(),saved,targets.contextual_only,
                !load.Busy() && !load.UploadOwned() && !load.ExportActive(),
                PatternFileResult::Missing,lineage};
    }
    void Connect(uint64_t nonce) {
        BU::Control first,second;
        device.Connect();
        RequireSession(host.Start(nonce,first) && device.Receive(first.View(),second) &&
            host.Receive(second.View(),first) && device.Receive(first.View(),second) &&
            host.Receive(second.View(),first));
        RequireSession(host_transfer.Attach() && device_transfer.Attach());
    }
    void Disconnect() {
        host_transfer.Disconnect(peer);
        device_transfer.Disconnect(download);
        host_wire.in.clear();host_wire.out.clear();device_wire.in.clear();device_wire.out.clear();
        recovery={};
    }
    BU::Frame Wire(const BU::Frame& frame,Bulk::Buffers& buffer) {
        const auto size=BU::Encode(frame,buffer.tx.data(),buffer.tx.size());
        RequireSession(size>0);
        encoded_bytes+=size;
        BU::Decoder decoder;BU::Frame output;
        for(unsigned i=0;i<size;++i) {
            const auto event=decoder.Feed(buffer.tx[i],buffer.rx.data(),output);
            RequireSession(event==(i+1==size?BU::Decoder::Event::Frame:BU::Decoder::Event::More));
        }
        return output;
    }
    BS::Reply Request(BS::Command command,bool drop=false) {
        ++session_requests;
        latest_request=host.IssueSession();
        RequireSession(BS::WriteCommand(host,packet,latest_request,command));
        const auto request=Wire(packet.frame,device_buffers);
        // Use the device's existing slot workspace for the outbound reply.
        BinaryPattern::Packet output{device_buffers.slots[3].data()};
        RequireSession(BS::Answer(device,request,output,State(),proof,recovery,*this));
        BS::Reply reply{command.operation,BS::Status::OutcomeUnknown,{}};
        const auto response=Wire(output.frame,host_buffers);
        if(!drop)RequireSession(BS::ReadReply(host,response,command.operation,reply));
        RequireSession(host.FinishSession(latest_request));
        return reply;
    }
    void Tick(Bulk::Endpoint& endpoint) {
        host_transfer.Tick(host_wire,peer,clock,now);
        device_wire.in.insert(device_wire.in.end(),host_wire.out.begin(),host_wire.out.end());host_wire.out.clear();
        device_transfer.Tick(device_wire,endpoint,clock,now++);
        host_wire.in.insert(host_wire.in.end(),device_wire.out.begin(),device_wire.out.end());device_wire.out.clear();
        if(load.UploadOwned())load.Step(true);
    }
    void Transfer(Bulk::Endpoint& device_endpoint) {
        for(unsigned i=0;i<5000 && host_transfer.Handle();++i)Tick(device_endpoint);
        RequireSession(!host_transfer.Handle());
    }
    bool CheckpointBacking(uint32_t crc)const noexcept override{return load.CheckpointBacking(crc);}
    bool InspectCanonical(CompleteSessionInfo& info,uint32_t& stamp,unsigned& ordinal)noexcept override{
        return load.InspectCanonical(info,stamp,ordinal);
    }
    bool BeginCanonical(uint32_t pattern,uint32_t stamp,bool ready)noexcept override{
        return load.BeginCanonical(pattern,stamp,ready);
    }
    void CorrelateRecovery(uint64_t epoch,BU::RequestId request)noexcept override{
        recovery_epoch=epoch;recovery_request=request;recovery_completed=false;
    }
    BS::Status RecoveryStatus(uint64_t epoch,BU::RequestId request)const noexcept override{
        if(epoch!=recovery_epoch || request!=recovery_request)return BS::Status::OutcomeUnknown;
        if(recovery_completed)return BS::Status::Completed;
        if(load.phase()==LoadPhase::Failed || load.phase()==LoadPhase::Cleanup)return BS::Status::Rejected;
        return BS::Status::Pending;
    }
    BS::Status Integrity(bool boot_check,uint32_t generation,uint32_t pattern,uint32_t& digest)noexcept override{
        const auto result=boot_check?load.BootContextDigest(generation,pattern,load.projection(),load.projection(),live.tempo,live,digest):
            load.CurrentContextDigest(generation,pattern,load.projection(),load.projection(),live.tempo,live,
                                      fixture.definitions,fixture.bindings,digest);
        if(result==StoppedLoad::BootProof::Matched)return BS::Status::Completed;
        return result==StoppedLoad::BootProof::Diverged?BS::Status::Diverged:BS::Status::Rejected;
    }
    bool DirectReady(const Bulk::Descriptor& desc) const {
        if(!desc.path.data || !desc.path.size)return false;
        if(desc.path.data[0]=='C')return ContextCheckpointMatches(desc,live,targets,live.working_id,true);
        return !targets.contextual_only && fixture.control.StorageReady() &&
            (desc.path.data[0]=='T' || desc.path.data[0]=='P' || desc.path.data[0]=='S');
    }
    bool Ready()override{return load.UploadOwned() && DirectReady(load.DirectDescriptor());}
    bool Begin()override{return false;}
    bool Begin(const Bulk::Descriptor& desc)override{
        proof.Invalidate();
        return load.BeginDirect(desc,DirectReady(desc));
    }
    int Write(uint32_t at,const uint8_t* p,unsigned n)override{return load.WriteUpload(at,p,n);}
    bool Seal()override{return load.SealUpload();}
    bool RawStep(uint32_t at,unsigned n,uint32_t& crc)override{return load.RawUploadStep(at,n,crc);}
    bool Validate(uint32_t n,uint32_t crc)override{return load.ValidateUpload(n,crc);}
    void Release()override{load.ReleaseUpload();}
    bool Owned()const override{return load.UploadOwned();}
    bool CanCommit()const override{return load.DirectCommitReady();}
    BO Commit()override{
        if(!Ready())return BO::Failed;
        const auto result=load.CommitDirect(&metadata);
        if(result==BO::Ok && load.DirectDescriptor().path.data[0]=='C') {
            saved=metadata.lineage_persisted;
            schedule.Completed(PatternFileResult::Ok);
            proof.Record(BS::Scope(cdc_device?*cdc_device:device),load.DirectDescriptor(),live,targets,load.MusicalGeneration());
        }
        return result;
    }
    bool Acquire()override{
        const auto link=BS::Scope(device);
        proof.DownloadFinished(link,false);
        return BS::CanReadCheckpoint(State(),proof,*this,link) && load.AcquireCheckpointExport(proof.crc);
    }
    btt::Export& Lease()override{return load.ExportLease();}
    uint32_t Micros()override{return now;}
    void DownloadFinished(bool ok)override{proof.DownloadFinished(BS::Scope(device),ok);}

    void VerifyContextualReadback(const RealtimePattern& source, const BS::Checkpoint& checkpoint) {
        PatternPreviewReadback applied;
        applied.working=source;applied.working_id=live.working_id;
        BinaryPattern::Readback sender(fixture.publication);
        PatternSnapshotAssembler snapshots;
        BinaryPattern::Reader reader(snapshots);
        const auto id=host.IssuePattern();
        RequireSession(reader.BeginRead(host, id,checkpoint.active,now));
        BinaryPattern::WriteRead(packet,id,checkpoint.active);
        RequireSession(host.StampPattern(packet.frame));
        const auto request=Wire(packet.frame,device_buffers);
        RequireSession(device.AdmitPattern(request)==BU::Result::Accepted);
        const BinaryPattern::Context active{live.pattern_context,targets.active_pattern,live.working_id};
        RequireSession(sender.Open(device,request,active,applied,live.tempo,now,false)==PublicationStatus::Receiving);
        BinaryPattern::Packet output{device_buffers.slots[3].data()};
        while(sender.Active()) {
            RequireSession(sender.Next(output,device,active,0,now));
            RequireSession(device.StampPattern(output.frame));
            const auto response=Wire(output.frame,host_buffers);
            CHECK_EQ(reader.Receive(host,response,now),sender.Active()?SnapshotAssemblyStatus::Receiving:
                SnapshotAssemblyStatus::Complete);
        }
        const auto* snapshot=reader.VerifiedFor(active);
        RequireSession(snapshot && SamePattern(source,snapshot->pattern));
        CHECK_EQ(snapshot->tempo_hundredths,checkpoint.tempo);
        RequireSession(device.FinishPattern(request.epoch,id) && host.FinishPattern(id));
    }
};
}

TEST_CASE(SessionRam_BinaryDirectNamedSaveAndPatternExport) {
    Fixture fixture;
    RequireSession(fixture.Begin());fixture.Ready();fixture.Commit();
    BinarySessionFixture wire(fixture);
    const auto snapshot=EditedSnapshot();
    const auto original=Tune(), updated=CandidateBytes(snapshot.Document().backing);
    DeviceSd::files["/export.btt"].bytes=original;
    const std::string destination="export.btt";
    std::vector<uint8_t> path(6+destination.size());
    RequireSession(EncodeDirectFileTarget(false,destination,fixture.load->MusicalGeneration(),path.data(),path.size())!=0);
    auto descriptor=DirectDescriptor(snapshot,path);
    descriptor.base_present=true;
    descriptor.base_length=original.size();
    descriptor.base_crc=Bulk::Crc(0xffffffffu,original.data(),original.size())^0xffffffffu;
    wire.peer.source=snapshot.Document().backing;
    RequireSession(wire.host_transfer.Open({6},Bulk::Direction::Upload,descriptor,wire.peer,wire.now));
    for(unsigned i=0;i<5000 && wire.host_transfer.Transfer().OperationPhase()!=Bulk::Phase::Retained;++i)
        wire.Tick(wire.upload);
    RequireSession(wire.host_transfer.Transfer().OperationPhase()==Bulk::Phase::Retained);
    CHECK(DeviceSd::files.at("/export.btt").bytes==original);
    CHECK(!DeviceSd::files.count("/export.btt.previous"));
    wire.Disconnect();
    wire.Connect(2);

    wire.targets.contextual_only=false;
    const auto commit=[&](Bulk::Id key,const Bulk::Descriptor& d) {
        RequireSession(wire.host_transfer.Open(key,Bulk::Direction::Upload,d,wire.peer,wire.now));
        for(unsigned i=0;i<5000 && wire.host_transfer.Transfer().OperationPhase()!=Bulk::Phase::Verified;++i)
            wire.Tick(wire.upload);
        RequireSession(wire.host_transfer.Transfer().OperationPhase()==Bulk::Phase::Verified);
        RequireSession(wire.host_transfer.Commit());
        wire.Transfer(wire.upload);
        for(unsigned i=0;i<10 && wire.load.UploadOwned();++i)wire.Tick(wire.upload);
        RequireSession(wire.peer.outcome==BO::Ok && !wire.load.UploadOwned());
    };
    const auto generation=fixture.load->MusicalGeneration();
    commit({7},descriptor);
    CHECK(DeviceSd::files.at("/export.btt").bytes==updated);
    CHECK(DeviceSd::files.at("/export.btt.previous").bytes==original);
    CHECK_EQ(fixture.load->MusicalGeneration(),generation);

    RealtimePattern pattern=MakeDevelopmentPattern();
    std::vector<uint8_t> pattern_bytes(kPatternFileCapacity);
    size_t size=0;
    RequireSession(EncodePatternFile(PatternFileKind::Development,pattern,15000,pattern_bytes.data(),
                                    pattern_bytes.size(),size)==PatternFileResult::Ok);
    pattern_bytes.resize(size);
    path.resize(6+std::strlen("export.btp"));
    RequireSession(EncodeDirectFileTarget(true,"export.btp",generation,path.data(),path.size())!=0);
    descriptor={};descriptor.object=3;descriptor.revision=1;descriptor.total=size;
    descriptor.raw_crc=Bulk::Crc(0xffffffffu,pattern_bytes.data(),pattern_bytes.size())^0xffffffffu;
    descriptor.path={path.data(),uint16_t(path.size())};
    wire.peer.source=std::make_shared<SavedBytes>(pattern_bytes);
    commit({8},descriptor);
    CHECK(DeviceSd::files.at("/export.btp").bytes==pattern_bytes);
    CHECK(!DeviceSd::files.count("/export.btp.previous"));
    CHECK_EQ(fixture.load->MusicalGeneration(),generation);
}

TEST_CASE(SessionRam_BinaryNamedHostReconcilesOnlyCorrelatedCompletion) {
    namespace Storage=BinaryStorage;
    Fixture fixture;
    RequireSession(fixture.Begin());fixture.Ready();fixture.Commit();
    BinarySessionFixture wire(fixture);
    wire.targets.contextual_only=false;
    const auto snapshot=EditedSnapshot();
    wire.peer.source=snapshot.Document().backing;
    Storage::NamedMutation mutation;
    wire.peer.mutation=&mutation;
    wire.peer.host=&wire.host;
    wire.peer.link=&wire.host_transfer;
    BringUpSerial::BttNamedSaveBaseline baseline;
    std::string destination;
    const auto start=[&](const char* path,Bulk::Id key,const std::vector<uint8_t>* base=nullptr,
                         Bulk::Phase terminal=Bulk::Phase::Verified) {
        std::vector<uint8_t> target(6+std::strlen(path));
        RequireSession(EncodeDirectFileTarget(false,path,fixture.load->MusicalGeneration(),target.data(),target.size())!=0);
        auto descriptor=DirectDescriptor(snapshot,target);
        if(base) {
            descriptor.base_present=true;
            descriptor.base_length=base->size();
            descriptor.base_crc=Bulk::Crc(0xffffffffu,base->data(),base->size())^0xffffffffu;
        }
        RequireSession(mutation.Begin(wire.host,wire.host_transfer,key,descriptor,7,wire.peer,wire.now));
        for(unsigned i=0;i<5000 && wire.host_transfer.Transfer().OperationPhase()!=terminal;++i) {
            wire.Tick(wire.upload);
            mutation.Observe(wire.host,wire.host_transfer);
        }
        RequireSession(wire.host_transfer.Transfer().OperationPhase()==terminal);
        CHECK_EQ(mutation.Result(),terminal==Bulk::Phase::Verified?Storage::MutationResult::Pending:
            Storage::MutationResult::Failed);
        CHECK(!mutation.ApplyBaseline(7,baseline,destination));
    };
    start("Saved.btt",{21});
    RequireSession(mutation.Commit(wire.host,wire.host_transfer));
    wire.Transfer(wire.upload);
    CHECK_EQ(mutation.Result(),Storage::MutationResult::Saved);
    CHECK(!mutation.ApplyBaseline(8,baseline,destination));
    CHECK(mutation.ApplyBaseline(7,baseline,destination));
    CHECK_EQ(destination,"Saved.btt");
    CHECK_EQ(baseline.revision,snapshot.Revision());
    while(wire.load.UploadOwned())wire.Tick(wire.upload);

    start("Cancelled.btt",{22});
    RequireSession(mutation.Cancel(wire.host,wire.host_transfer));
    wire.Transfer(wire.upload);
    CHECK_EQ(mutation.Result(),Storage::MutationResult::Cancelled);
    CHECK(!mutation.ApplyBaseline(7,baseline,destination));
    CHECK_EQ(destination,"Saved.btt");
    while(wire.load.UploadOwned())wire.Tick(wire.upload);

    const auto previous=Tune();
    DeviceSd::files["/Unknown.btt"].bytes=previous;
    start("Unknown.btt",{23},&previous);
    RequireSession(mutation.Commit(wire.host,wire.host_transfer));
    CHECK(!mutation.Cancel(wire.host,wire.host_transfer));
    for(unsigned i=0;i<100 && (wire.device_transfer.Handle() || wire.load.UploadOwned());++i) {
        wire.Tick(wire.upload);
        wire.host_wire.in.clear();
    }
    CHECK(!wire.device_transfer.Handle());
    CHECK(DeviceSd::files.at("/Unknown.btt.previous").bytes==previous);
    CHECK(DeviceSd::files.at("/Unknown.btt").bytes==CandidateBytes(snapshot.Document().backing));
    wire.Disconnect();
    mutation.Lost();
    CHECK_EQ(mutation.Result(),Storage::MutationResult::Unknown);
    CHECK(!mutation.ApplyBaseline(7,baseline,destination));
    CHECK_EQ(destination,"Saved.btt");
    wire.Connect(2);
    CHECK(mutation.AcknowledgeUnknown());
    DeviceSd::fail_write_path="/Failed.btt";
    start("Failed.btt",{24},nullptr,Bulk::Phase::Retained);
    DeviceSd::fail_write_path.clear();
    CHECK_EQ(mutation.Result(),Storage::MutationResult::Failed);
    CHECK(!mutation.ApplyBaseline(7,baseline,destination));
    CHECK_EQ(destination,"Saved.btt");
}

TEST_CASE(SessionRam_BinaryPatternImportReconcilesAfterCheckedApplication) {
    namespace Storage=BinaryStorage;
    Fixture fixture;
    RequireSession(fixture.Begin());fixture.Ready();fixture.Commit();
    BinarySessionFixture wire(fixture);
    BttWorkingTune tune;
    RequireSession(tune.AdoptCandidate(std::make_shared<SavedBytes>(Tune()))==btt::Result::Ok);
    BttWorkingSnapshot frozen;
    RequireSession(tune.Snapshot(frozen)==btt::Result::Ok);
    const BinaryPattern::Context context{42,303,8};
    const uint32_t slots[]{22,11};
    const auto revision=tune.Revision();
    const auto tempo=tune.Bpm();
    std::vector<uint8_t> unrelated;
    RequireSession(tune.OriginalSection("PATT",101,unrelated)==btt::Result::Ok);
    PatternSnapshotAssembler snapshots;
    Storage::PatternImport host_import(snapshots);
    BinaryPattern::Readback readback(fixture.publication);
    BinaryPattern::Packet reply{wire.device_buffers.slots[3].data()};
    auto imported=fixture.readback;
    imported.cells[0][0].note=71;
    const auto begin=[&]() {
        const auto id=wire.host.IssueStorage();
        RequireSession(host_import.Begin(wire.host,id,context,wire.now,7,frozen));
        RequireSession(Storage::WriteQuery(wire.host,wire.packet,id,{Storage::Operation::ReadPatternFile,0,false,false,"Import.btp"}));
        Storage::Query decoded;
        RequireSession(Storage::Admit(wire.device,wire.Wire(wire.packet.frame,wire.device_buffers),decoded)==BU::Result::Accepted);
        return id;
    };
    auto id=begin();
    RequireSession(readback.Stage(id,wire.device.ReadyEpoch(),context,imported,12000,wire.now,false)==PublicationStatus::Receiving);
    const auto cancel=wire.host.IssueStorage();
    RequireSession(Storage::WriteQuery(wire.host,wire.packet,cancel,{Storage::Operation::CancelPatternRead,host_import.ActiveRead()}));
    Storage::Query query;
    RequireSession(Storage::Admit(wire.device,wire.Wire(wire.packet.frame,wire.device_buffers),query)==BU::Result::Accepted);
    const auto cancelled=Storage::CancelPatternRead(wire.device,query,wire.host.ReadyEpoch(),readback);
    CHECK_EQ(cancelled,Storage::LoadStatus::Complete);
    RequireSession(wire.device.FinishStorage(wire.device.ReadyEpoch(),cancel));
    RequireSession(wire.host.FinishStorage(cancel));
    CHECK(host_import.Cancel(wire.host));
    CHECK_EQ(tune.Revision(),revision);

    id=begin();
    RequireSession(Storage::WritePatternFileFailure(wire.device,reply,id,wire.host.ReadyEpoch(),PatternFileResult::Io));
    CHECK_EQ(host_import.Receive(wire.host,wire.Wire(reply.frame,wire.host_buffers),wire.now,context,7,tune,slots,2),
             Storage::ImportResult::Failed);
    RequireSession(wire.device.FinishStorage(wire.device.ReadyEpoch(),id));
    CHECK_EQ(tune.Revision(),revision);

    const auto prepare=[&]() {
        const auto request=begin();
        RequireSession(readback.Stage(request,wire.device.ReadyEpoch(),context,imported,12000,wire.now,false)==PublicationStatus::Receiving);
        while(readback.Active()) {
            RequireSession(readback.Next(reply,wire.device,context,0,wire.now));
            RequireSession(wire.device.StampPattern(reply.frame));
            host_import.Receive(wire.host,wire.Wire(reply.frame,wire.host_buffers),wire.now,context,7,tune,slots,2);
        }
        RequireSession(wire.device.FinishStorage(wire.device.ReadyEpoch(),request));
        RequireSession(host_import.Candidate());
    };
    prepare();
    CHECK_EQ(tune.Revision(),revision);
    CHECK(!host_import.Submitted(wire.host,context,9,8,revision,wire.now));
    RequireSession(host_import.Submitted(wire.host,context,9,7,revision,wire.now));
    CHECK(!host_import.Cancel(wire.host));
    PatternSnapshotAssembler verified_snapshots;
    BinaryPattern::Reader verified(verified_snapshots);
    const BinaryPattern::Context applied{42,303,9};
    CHECK_EQ(host_import.Confirm(wire.host,applied,verified,7,tune),Storage::ImportResult::Applying);
    const auto verify_id=host_import.BeginVerification(wire.host,verified,wire.now);
    RequireSession(verify_id);
    BinaryPattern::WriteRead(wire.packet,verify_id,applied);
    RequireSession(wire.host.StampPattern(wire.packet.frame));
    RequireSession(wire.device.AdmitPattern(wire.Wire(wire.packet.frame,wire.device_buffers))==BU::Result::Accepted);
    RequireSession(readback.Stage(verify_id,wire.device.ReadyEpoch(),applied,imported,tempo,wire.now,false)==PublicationStatus::Receiving);
    while(readback.Active()) {
        RequireSession(readback.Next(reply,wire.device,applied,0,wire.now));
        RequireSession(wire.device.StampPattern(reply.frame));
        verified.Receive(wire.host,wire.Wire(reply.frame,wire.host_buffers),wire.now);
    }
    RequireSession(wire.device.FinishPattern(wire.device.ReadyEpoch(),verify_id));
    CHECK_EQ(host_import.Confirm(wire.host,{42,303,10},verified,7,tune),Storage::ImportResult::Applying);
    CHECK_EQ(host_import.Confirm(wire.host,applied,verified,7,tune),Storage::ImportResult::Applied);
    btt::Pattern result;
    RequireSession(tune.ReadPattern(303,result)==btt::Result::Ok);
    CHECK_EQ(result.At(0).note,71u);
    CHECK_EQ(tune.Bpm(),tempo);
    std::vector<uint8_t> retained;
    RequireSession(tune.OriginalSection("PATT",101,retained)==btt::Result::Ok);
    CHECK(retained==unrelated);

    RequireSession(tune.Snapshot(frozen)==btt::Result::Ok);
    const auto applied_revision=tune.Revision();
    imported.cells[0][0].note=72;
    prepare();
    RequireSession(host_import.Submitted(wire.host,context,11,7,applied_revision,wire.now));
    host_import.Tick(wire.host,wire.now+kPatternPublicationTimeoutMs);
    CHECK_EQ(host_import.Result(),Storage::ImportResult::Unknown);
    CHECK(!host_import.Cancel(wire.host));
    RequireSession(tune.ReadPattern(303,result)==btt::Result::Ok);
    CHECK_EQ(result.At(0).note,71u);
}

TEST_CASE(SessionRam_BinaryLineageRetainsOwnerAndHonorsEphemeralPolicy) {
    Fixture fixture;
    BinarySessionFixture wire(fixture);
    BS::Command command{BS::Operation::EstablishLineage};
    command.lineage.front()=1;
    CHECK_EQ(wire.Request(command).status,BS::Status::Rejected);
    const auto writes=DeviceSd::write_calls;
    wire.lineage=BS::LineageAdmission::Allowed;
    Bulk::Id identity{};
    bool persisted=false;
    RequireSession(BS::ReadLineage(wire.Request(command),identity,persisted));
    CHECK(identity==Bulk::Id{});
    CHECK(!persisted);
    wire.targets.contextual_only=false;
    RequireSession(BS::ReadLineage(wire.Request(command),identity,persisted));
    CHECK(identity==command.lineage);
    CHECK(!persisted);
    const auto retained=identity;
    command.lineage.front()=2;
    RequireSession(BS::ReadLineage(wire.Request(command),identity,persisted));
    CHECK(identity==retained);
    wire.lineage=BS::LineageAdmission::Ephemeral;
    RequireSession(BS::ReadLineage(wire.Request(command),identity,persisted));
    CHECK(identity==Bulk::Id{});
    CHECK(!persisted);
    CHECK_EQ(DeviceSd::write_calls,writes);
}

TEST_CASE(SessionRam_BinarySavedWorkingDigestAllowsPublishedBaselineToDiffer) {
    Fixture fixture;
    RequireSession(fixture.Begin());
    fixture.Ready();
    fixture.Commit();
    DrainPrivate(fixture);
    auto working = fixture.readback;
    working.cells[0][0].note = working.cells[0][0].note == 69 ? 70 : 69;
    RequireSession(fixture.load->AcceptEdits(working));
    const auto live = fixture.control.Snapshot();
    const auto generation = fixture.load->MusicalGeneration();
    const auto pattern = fixture.load->AcceptedPattern();
    uint32_t digest = 0;
    const auto verify = [&](const RealtimePattern& candidate, bool saved) {
        return fixture.load->CurrentContextDigest(generation, pattern,
            fixture.readback, candidate, live.published_tempo, live,
            fixture.definitions, fixture.bindings, digest, saved);
    };
    CHECK_EQ(verify(working, false), StoppedLoad::BootProof::Diverged);
    CHECK_EQ(verify(working, true), StoppedLoad::BootProof::Matched);
    CHECK(digest);
    CHECK_EQ(verify(fixture.readback, true), StoppedLoad::BootProof::Unavailable);
}

TEST_CASE(SessionRam_BinaryContextualCheckpointReleaseAndClaim) {
    Fixture f;
    const auto original=Tune(false,false,14500,true,32,32,true);
    DeviceSd::files["/Tunes/test.btt"].bytes=original;
    RequireSession(f.Begin());f.Ready();f.Commit();
    auto reconciled=f.readback;
    reconciled.cells[0][0].note=69;
    RequireSession(f.load->AcceptEdits(reconciled));
    BinarySessionFixture wire(f);
    BttWorkingTune tune;
    RequireSession(tune.AdoptCandidate(std::make_shared<SavedBytes>(original))==btt::Result::Ok);
    RequireSession(tune.EditCell(303,0,0,69,11,0)==btt::Result::Ok);
    BttWorkingSnapshot snapshot;
    RequireSession(tune.Snapshot(snapshot)==btt::Result::Ok);
    CompleteSessionInfo info;
    info.bytes=snapshot.Document().saved_bytes;info.crc=snapshot.Document().whole_crc;
    info.pattern=303;info.mute=8;
    std::strcpy(info.lineage,"0123456789abcdef0123456789abcdef");
    std::strcpy(info.destination,"Tunes/test.btt");
    std::vector<uint8_t> path(329);
    RequireSession(EncodeSessionCheckpoint(info,42,8,true,path.data()));
    const auto descriptor=DirectDescriptor(snapshot,path);
    wire.peer.source=snapshot.Document().backing;
    wire.schedule.Changed();
    CHECK(wire.schedule.CheckpointReady(true,true,true));
    RequireSession(wire.host_transfer.Open({5},Bulk::Direction::Upload,descriptor,wire.peer,wire.now));
    for(unsigned i=0;i<5000 && wire.host_transfer.Transfer().OperationPhase()!=Bulk::Phase::Verified;++i)
        wire.Tick(wire.upload);
    RequireSession(wire.host_transfer.Transfer().OperationPhase()==Bulk::Phase::Verified);
    CHECK(!wire.proof.Valid());
    RequireSession(wire.host_transfer.Commit());
    wire.Transfer(wire.upload);
    for(unsigned i=0;i<10 && wire.load.UploadOwned();++i)wire.Tick(wire.upload);
    RequireSession(wire.peer.outcome==BO::Ok && wire.proof.Valid());
    CHECK(!wire.schedule.Pending());
    const auto state=wire.Request({BS::Operation::State});
    BS::Checkpoint current;
    Bulk::Id lineage;
    bool persisted=false;
    RequireSession(BS::ReadCheckpoint(state,current) && BS::ReadLineage(state,lineage,persisted));
    CHECK(persisted);CHECK_EQ(lineage[0],0x01u);CHECK_EQ(current.crc,info.crc);
    PatternFileResult boot_result;
    SessionView view_metadata;
    RequireSession(BS::ReadStartupMetadata(wire.Request({BS::Operation::StartupMetadata}),boot_result,view_metadata));
    CHECK_EQ(boot_result,PatternFileResult::Ok);
    CHECK_EQ(view_metadata.row,info.view.row);
    CHECK_EQ(view_metadata.channel,info.view.channel);
    CHECK_EQ(view_metadata.field,info.view.field);
    CHECK_EQ(view_metadata.header,info.view.header);
    const auto canonical=DeviceSd::files[kSessionPath].bytes;
    const auto rotations=DeviceSd::rename_calls;

    const auto seq=wire.proof.Sequence();
    const auto invalid=wire.host.IssueSession();
    RequireSession(BS::WriteCommand(wire.host,wire.packet,invalid,{BS::Operation::Release,42,8,info.crc}));
    auto stale=wire.packet.frame;
    ++stale.epoch;
    auto view=wire.State();
    BinaryPattern::Packet reply{wire.device_buffers.slots[3].data()};
    CHECK(!BS::Answer(wire.device,wire.Wire(stale,wire.device_buffers),reply,view,wire.proof,wire.recovery,wire));
    wire.packet.data[0]=0xff;
    CHECK(!BS::Answer(wire.device,wire.Wire(wire.packet.frame,wire.device_buffers),reply,view,wire.proof,wire.recovery,wire));
    RequireSession(wire.host.FinishSession(invalid));
    CHECK_EQ(wire.Request({BS::Operation::Release,41,8,info.crc}).status,BS::Status::Rejected);
    CHECK_EQ(wire.Request({BS::Operation::Release,42,8,info.crc},true).status,BS::Status::OutcomeUnknown);
    CHECK_EQ(wire.Request({BS::Operation::Release,42,8,info.crc}).status,BS::Status::Completed);
    wire.Disconnect();wire.Connect(2);
    CHECK_EQ(wire.Request({BS::Operation::Claim,seq}).status,BS::Status::Rejected);
    BS::Checkpoint checkpoint;
    RequireSession(BS::ReadCheckpoint(wire.Request({BS::Operation::Restart}),checkpoint));
    CHECK_EQ(checkpoint.active.activation,42u);
    CHECK_EQ(checkpoint.active.revision,8u);
    CHECK_EQ(checkpoint.sequence,seq);
    static constexpr uint8_t selector[]{'c','u','r','r','e','n','t'};
    Bulk::Descriptor read;
    read.path={selector,sizeof(selector)};
    RequireSession(wire.host_transfer.Open({6},Bulk::Direction::Download,read,wire.peer,wire.now));
    for(unsigned i=0;i<3;++i)wire.Tick(wire.download);
    wire.Disconnect();wire.Connect(3);
    const auto request_count=wire.session_requests;
    const auto transmitted=wire.encoded_bytes;
    const auto restart=wire.Request({BS::Operation::Restart});
    RequireSession(BS::ReadCheckpoint(restart,checkpoint));
    Bulk::Id restart_lineage;
    bool restart_persisted=false;
    RequireSession(BS::ReadLineage(restart,restart_lineage,restart_persisted));
    CHECK(restart_persisted && restart_lineage==lineage);
    CHECK_EQ(wire.session_requests-request_count,1u);
    CHECK_EQ(wire.encoded_bytes-transmitted,103u);
    CHECK_EQ(wire.Request({BS::Operation::Claim,seq}).status,BS::Status::Rejected);
    RequireSession(wire.host_transfer.Open({7},Bulk::Direction::Download,read,wire.peer,wire.now));
    wire.Transfer(wire.download);
    RequireSession(wire.peer.verified);
    CHECK_EQ(wire.peer.bytes,CandidateBytes(snapshot.Document().backing));
    CHECK_EQ(Bulk::Crc(0xffffffffu,wire.peer.bytes.data(),wire.peer.bytes.size())^0xffffffffu,checkpoint.raw);
    wire.VerifyContextualReadback(reconciled,checkpoint);
    CHECK_EQ(wire.Request({BS::Operation::Claim,seq+1}).status,BS::Status::Rejected);
    CHECK_EQ(wire.Request({BS::Operation::Claim,seq},true).status,BS::Status::OutcomeUnknown);
    wire.now+=kRestartClaimRetryMs;
    CHECK_EQ(wire.Request({BS::Operation::Claim,seq}).status,BS::Status::Completed);
    CHECK_EQ(wire.Request({BS::Operation::Release,42,8,info.crc}).status,BS::Status::Completed);
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,canonical);
    CHECK_EQ(DeviceSd::rename_calls,rotations);
    wire.proof.Invalidate();
    CHECK_EQ(wire.Request({BS::Operation::Restart}).status,BS::Status::Rejected);
}

TEST_CASE(SessionRam_BinaryRecoveryOfferCancelAndCheckedActivation) {
    Fixture f;
    RequireSession(f.Begin());f.Ready();f.Commit();
    BinarySessionFixture wire(f);
    const auto snapshot=EditedSnapshot();
    DirectStorage initial;
    RequireSession(WriteDirect(initial,snapshot,SessionDescriptor(snapshot)));
    const auto canonical=DeviceSd::files[kSessionPath].bytes;
    DeviceSd::files[kSessionPreviousPath].bytes=canonical;
    const auto generation=f.load->MusicalGeneration();
    BS::Offer offer;
    RequireSession(BS::ReadOffer(wire.Request({BS::Operation::RecoveryInfo}),offer));
    CHECK_EQ(offer.destination,"Tunes/test.btt");
    const auto stamp=offer.stamp;
    CHECK_EQ(f.load->MusicalGeneration(),generation);
    // Cancel is local to the host. A fresh reader does not inherit the offer.
    wire.Disconnect();wire.Connect(2);
    CHECK_EQ(wire.Request({BS::Operation::RecoveryApply,42,stamp}).status,BS::Status::Rejected);
    RequireSession(BS::ReadOffer(wire.Request({BS::Operation::RecoveryInfo}),offer));
    ++wire.live.working_id;
    CHECK_EQ(wire.Request({BS::Operation::RecoveryApply,42,offer.stamp}).status,BS::Status::Rejected);
    RequireSession(BS::ReadOffer(wire.Request({BS::Operation::RecoveryInfo}),offer));
    const auto requests_before_change=wire.session_requests;
    const auto bytes_before_change=wire.encoded_bytes;
    auto& changed=DeviceSd::files[kSessionPath].bytes;
    CompleteSessionInfo changed_info;
    RequireSession(DecodeCompleteSession(changed.data(),changed_info));
    ++changed_info.view.row;
    RequireSession(EncodeCompleteSession(changed_info,changed.data()));
    uint32_t changed_stamp=0;unsigned ordinal=0;
    RequireSession(f.load->InspectCanonical(changed_info,changed_stamp,ordinal));
    CHECK(changed_stamp!=offer.stamp);
    CHECK_EQ(wire.Request({BS::Operation::RecoveryApply,42,offer.stamp}).status,BS::Status::Pending);
    auto apply=wire.latest_request;
    f.load->Step(true);
    CHECK_EQ(wire.Request({BS::Operation::RecoveryStatus,apply}).status,BS::Status::Rejected);
    CHECK_EQ(f.load->MusicalGeneration(),generation);
    for(unsigned i=0;i<100 && f.load->Busy();++i)f.load->Step(true);
    const auto changed_canonical=changed;
    RequireSession(BS::ReadOffer(wire.Request({BS::Operation::RecoveryInfo}),offer));
    CHECK_EQ(wire.Request({BS::Operation::RecoveryApply,42,offer.stamp}).status,BS::Status::Pending);
    apply=wire.latest_request;
    CHECK_EQ(wire.Request({BS::Operation::RecoveryStatus,apply+1}).status,BS::Status::OutcomeUnknown);
    unsigned service_turns=0;
    for(;service_turns<400 && f.load->phase()!=LoadPhase::Ready &&
        f.load->phase()!=LoadPhase::Failed;++service_turns) f.Turn();
    RequireSession(f.load->phase()==LoadPhase::Ready);
    f.Commit();
    wire.recovery_completed=f.load->FinishCanonical(wire.metadata);
    RequireSession(wire.recovery_completed);
    CHECK_EQ(wire.Request({BS::Operation::RecoveryStatus,apply}).status,BS::Status::Completed);
    CHECK_EQ(f.load->MusicalGeneration(),generation+1);
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,changed_canonical);
    CHECK_EQ(DeviceSd::files[kSessionPreviousPath].bytes,canonical);
    std::printf("Changed checkpoint binary fixture: %u requests, %u wire bytes, %u loader turns after reconfirmed APPLY\n",
        wire.session_requests-requests_before_change,wire.encoded_bytes-bytes_before_change,service_turns);
#ifndef BROTRACKER_BTX_BINARY_ONLY
    {
        FreshContext host(f);
        host.peer->handoff_metadata=wire.metadata;
        MeasureRestoredEditor(host,f.readback,"Changed checkpoint follow-on");
    }
#endif
    RestartSessionDevice(f);
    WorkingSession restored;
    CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Ok);
    CHECK_EQ(restored.view.row,changed_info.view.row);
    CHECK_EQ(std::string_view(restored.lineage),std::string_view(wire.metadata.lineage));
}
#endif
TEST_CASE(SessionRam_actual_BTX_checkpoint_complete_RAM_and_mutual_exclusion) {
    BtxApplication app(true,true);app.editor.RestoreCursor({});CHECK(app.editor.Apply(EditorAction::SetValue,70));app.Pump(100);
    CHECK(app.serial->ToggleChannelMute(4));app.Pump(100);
    bool admitted=false;
    for(unsigned n=0;n<250 && !admitted;++n){admitted=app.serial->RequestFile(BringUpSerial::FileAction::Session,app.now);if(!admitted)app.Pump(1);}
    CHECK(admitted);if(!admitted)return;
    CHECK(!app.serial->RequestBttSave(app.editor,"Tunes/overlap.btt",app.now,true));
    FinishHostSave(app);CHECK(app.serial->SessionSaveSucceeded());
    CHECK(DeviceSd::files.count(kSessionPath));
    if(DeviceSd::files.count(kSessionPath)) {
        const auto& bytes=DeviceSd::files[kSessionPath].bytes;CompleteSessionInfo info;CHECK(DecodeCompleteSession(bytes.data(),info));CHECK_EQ(info.mute,16u);
        BttWorkingTune model;CHECK_EQ(model.AdoptCandidate(std::make_shared<SavedBytes>(std::vector<uint8_t>(bytes.begin()+320,bytes.end()))),btt::Result::Ok);
        btt::Pattern p;CHECK_EQ(model.ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,70u);
    }
    NoWorkingFiles();
}
TEST_CASE(SessionRam_actual_BTX_sample_replacement_rollback_keep_and_persist) {
    BtxApplication app(true,true,true);
    CHECK(app.serial->WorkingTune().Ready());
    const auto stable_id=app.device.load->StableId(0);
    CHECK_EQ(stable_id,22u);
    constexpr auto original="Samples/a.wav";
    constexpr auto replacement="Samples/new sample.wav";
    DeviceSd::files[std::string("/")+replacement].bytes=Wav();
    const auto revision=app.serial->WorkingTune().Revision();
    CHECK(app.serial->BeginInstrumentVisit(app.now));app.Pump(100);
    CHECK(app.serial->InstrumentVisitReady());

    app.peer->reject_sample=true;
    CHECK(app.serial->ReplaceLiveDefinition(1,1,replacement,app.now));app.Pump(100);
    CHECK(!app.serial->InstrumentCommitSucceeded());
    CHECK_EQ(app.serial->WorkingTune().Revision(),revision);
    CHECK_EQ(std::string(app.device.definitions.At(0)->resource),original);

    app.peer->reject_sample=false;
    CHECK(app.serial->ReplaceLiveDefinition(1,1,replacement,app.now));app.Pump(100);
    CHECK(app.serial->InstrumentCommitSucceeded());
    CHECK_EQ(std::string(app.device.definitions.At(0)->resource),replacement);
    CHECK(!app.serial->RequestBttSave(app.editor,"Tunes/pending.btt",app.now,true));
    CHECK(app.serial->ReplaceLiveDefinition(1,1,original,app.now,true));app.Pump(100);
    CHECK(app.serial->InstrumentCommitSucceeded());
    CHECK_EQ(std::string(app.device.definitions.At(0)->resource),original);
    app.serial->EndInstrumentVisit();app.Pump(100);
    CHECK(!app.serial->InstrumentVisitActive());

    CHECK(app.serial->BeginInstrumentVisit(app.now));app.Pump(100);
    CHECK(app.serial->ReplaceLiveDefinition(1,1,replacement,app.now));app.Pump(100);
    CHECK(app.serial->InstrumentCommitSucceeded());
    app.serial->EndInstrumentVisit();app.Pump(100);
    CHECK(!app.serial->InstrumentVisitActive());
    CHECK(BeginHostSave(app,"Tunes/replaced.btt"));FinishHostSave(app);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
    bool admitted=false;
    for(unsigned i=0;i<500 && !admitted;++i) {
        admitted=app.serial->RequestFile(BringUpSerial::FileAction::Session,app.now);
        if(!admitted)app.Pump(1);
    }
    CHECK(admitted);FinishHostSave(app);CHECK(app.serial->SessionSaveSucceeded());
    for(const auto path:{"/Tunes/replaced.btt",kSessionPath}) {
        const auto file=DeviceSd::files.find(path);
        CHECK(file!=DeviceSd::files.end());
        if(file==DeviceSd::files.end())continue;
        const auto& bytes=file->second.bytes;
        auto saved=std::make_shared<SavedBytes>(std::vector<uint8_t>(bytes.begin()+(path==std::string(kSessionPath)?320:0),bytes.end()));
        btt::Document tune;btt::Workspace work;btt::SavedInstrument sample;
        CHECK_EQ(btt::Validate(saved,tune,work),btt::Result::Ok);
        CHECK_EQ(btt::InspectInstrument(tune,stable_id,sample,work),btt::Result::Ok);
        if(sample.resource_length<1)continue;
        std::string resource(sample.resource_length-1,'\0');
        CHECK_EQ(saved->read(sample.resource_offset+1,resource.data(),unsigned(resource.size())),resource.size());
        CHECK_EQ(resource,replacement);
    }
}

TEST_CASE(SessionRam_disconnect_discards_unconfirmed_visit_without_replaying_edits) {
    for(bool reboot:{false,true}) {
        BtxApplication app(true,true,true);
        app.controls->Request(BringUpAction::ScreenUp,"scoped visit",app.now);
        app.Pump(100);
        CHECK(app.controls->InstrumentScreen());
        CHECK(app.serial->InstrumentVisitReady());
        constexpr auto replacement="Samples/reboot test.wav";
        DeviceSd::files[std::string("/")+replacement].bytes=Wav();
        CHECK(app.serial->ReplaceLiveDefinition(1,1,replacement,app.now));
        app.Pump(100);
        CHECK(app.serial->InstrumentCommitSucceeded());
        const auto revision=app.serial->WorkingTune().Revision();
        const auto pattern=*app.editor.Draft();
        const auto writes=DeviceSd::writes.size();
        const auto command_at=app.peer->ascii.commands.size();

        if(reboot)CHECK(app.serial->ReplaceLiveDefinition(1,1,"Samples/unconfirmed.wav",app.now));
        app.peer->ascii.healthy=false;app.Pump(2);
        if(reboot)app.serial->EndInstrumentVisit();
        app.peer->reported_boot="unavailable";
        app.peer->ascii.healthy=true;
        app.Pump(2200);
        CHECK(!app.serial->InstrumentVisitActive());
        CHECK(!app.serial->InstrumentVisitReady());
        app.peer->Reply("BTINS1 VISIT ENDED 1 1\nBTINS1 VISIT READY 1 1\n");
        app.Pump(20);
        CHECK(!app.serial->InstrumentVisitActive());
        CHECK(!app.serial->InstrumentVisitReady());
        const auto since_disconnect=[&](std::string_view command) {
            return std::count_if(app.peer->ascii.commands.begin()+command_at,app.peer->ascii.commands.end(),
                [&](const auto& line){return line.rfind(command,0)==0;});
        };
        CHECK_EQ(since_disconnect("BTINS1 VISIT "),0);
        CHECK_EQ(DeviceSd::writes.size(),writes);

        app.peer->reported_boot=reboot?"123456789012345678901234567890ab":export_boot;
        app.peer->Discovery(false);
        app.Pump(500);
        CHECK(!app.serial->InstrumentVisitActive());
        CHECK(!app.controls->InstrumentScreen());
        CHECK(!app.serial->InstrumentVisitReady());
        CHECK_EQ(app.serial->WorkingTune().Revision(),revision);
        CHECK(SamePattern(*app.editor.Draft(),pattern));
        CHECK(!app.serial->InstrumentCommitSucceeded());
        CHECK_EQ(DeviceSd::writes.size(),writes);
        CHECK_EQ(since_disconnect("BTINS1 VISIT END "),0);
        CHECK_EQ(since_disconnect("BTINS1 EDIT "),0);
        CHECK_EQ(since_disconnect("BTINS1 RESTORE "),0);
        CHECK_EQ(since_disconnect("BTTEST1 STOP"),0);
        CHECK_EQ(since_disconnect("BTBTT1 LOAD"),0);
        CHECK_EQ(since_disconnect("BTINS1 VISIT BEGIN "),0);
        CHECK(app.serial->InstrumentVisitError().find("unconfirmed changes discarded")!=std::string::npos);
    }
}

TEST_CASE(SessionRam_actual_BTX_failed_named_write_retains_session_without_recovery_files) {
    BtxApplication app(true,true);app.editor.RestoreCursor({});
    const auto session=DeviceSd::files[kSessionPath].bytes;
    CHECK(app.editor.Apply(EditorAction::SetValue,76));app.Pump(100);
    DeviceSd::fail_write_path="/Tunes/interrupted.btt";
    CHECK(BeginHostSave(app,"Tunes/interrupted.btt"));FinishHostSave(app);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Failed);
    CHECK(!app.serial->BttSaveResult().file_saved);CHECK(!app.serial->BttSaveResult().session_persisted);
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,session);
    CHECK(DeviceSd::files.count("/Tunes/interrupted.btt"));
    CHECK(DeviceSd::files["/Tunes/interrupted.btt"].bytes.empty());
    CHECK(!DeviceSd::files.count("/Tunes/interrupted.btt.candidate"));CHECK(!DeviceSd::files.count("/Tunes/interrupted.btt.previous"));
    DeviceSd::fail_write_path.clear();NoWorkingFiles();
}
TEST_CASE(SessionRam_actual_BTX_coalesces_checkpoints_ignores_cursor_and_persists_on_exit) {
    BtxApplication app(true,true);app.editor.RestoreCursor({});
    CHECK(app.editor.Apply(EditorAction::SetValue,73));app.Pump(100);
    const auto writes=DeviceSd::write_calls;
    app.Pump(300);CHECK_EQ(DeviceSd::write_calls,writes); // Less than quiet period.
    app.Pump(1200);CHECK(app.serial->SessionSaveSucceeded());
    const auto checkpoint=DeviceSd::write_calls;
    CHECK(app.editor.Apply(EditorAction::Down));app.Pump(2000);CHECK_EQ(DeviceSd::write_calls,checkpoint);
    app.editor.RestoreCursor({});CHECK(app.editor.Apply(EditorAction::SetValue,74));app.Pump(100);
    const auto requested=app.now;
    app.serial->BeginExit(requested);for(unsigned n=0;n<20000 && !app.serial->ExitReady();++n)app.Pump(1);
    CHECK(app.now-requested<5000u);
    std::cout<<"Exit: "<<app.serial->ExitStatus()<<'\n';CHECK(app.serial->ExitReady());CHECK(app.serial->SessionSaveSucceeded());CHECK(DeviceSd::write_calls>checkpoint);
    const auto& bytes=DeviceSd::files[kSessionPath].bytes;
    BttWorkingTune model;CHECK_EQ(model.AdoptCandidate(std::make_shared<SavedBytes>(std::vector<uint8_t>(bytes.begin()+320,bytes.end()))),btt::Result::Ok);
    btt::Pattern p;CHECK_EQ(model.ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,74u);NoWorkingFiles();
}
TEST_CASE(SessionRam_normal_BTX_STOP_uses_binary_CDC_and_retires_once) {
    namespace usb = BroTracker::BinaryUsb;
    namespace btt_link = BroTracker::BinaryBtt;
    namespace transport = BroTracker::BinaryTransport;
    Fixture fixture;
    DownloadProvider provider(*fixture.load);
    btt::CurrentBttDownload endpoint(provider);

    struct Peer final : SerialTransport, btt_link::Link::Application {
        usb::Device device{usb::BootId{41}};
        bulk::Buffers buffers;
        btt_link::Link link{device, buffers, this};
        DownloadWire wire;
        DownloadClock clock;
        btt::CurrentBttDownload& endpoint;
        std::array<uint8_t, usb::kMaxPayload> payload{};
        BinaryPattern::Packet packet{payload.data()};
        uint32_t now = 5000;
        bool open = false, binary = false;

        explicit Peer(btt::CurrentBttDownload& transfer) : endpoint(transfer) {}
        bool Open(FILE*, const char*) override { return open = link.StartDevice(now); }
        void Close() override { open = false; link.Disconnect(endpoint); }
        bool Healthy() override { return open; }
        const char* Error() const override { return "Binary test serial closed"; }
        void BinaryMode(bool enabled) override { binary = enabled; }
        int Read(char* output, unsigned size) override {
            const auto count = std::min({size, unsigned(wire.out.size()), 7u});
            std::copy_n(wire.out.begin(), count, output);
            wire.out.erase(wire.out.begin(), wire.out.begin() + count);
            return int(count);
        }
        int Write(const char* data, unsigned size) override {
            CHECK(binary);
            const auto count = std::min(size, 7u);
            wire.in.insert(wire.in.end(), data, data + count);
            return int(count);
        }
        bool Receive(const usb::Frame& frame) override {
            transport::Command command;
            if (transport::Admit(device, frame, command) != usb::Result::Accepted) return true;
            if (command.operation == transport::Operation::Query) {
                transport::Reply reply;
                reply.position.transport = PatternTransportState::Playing;
                reply.tempo = reply.published_tempo = kDefaultTempo;
                CHECK(transport::WriteReply(device, packet, frame.request, command.operation, reply));
            }
            device.FinishPattern(frame.epoch, frame.request);
            return true;
        }
        bool Next(usb::Frame& frame) override {
            frame = packet.frame;
            return frame.message != usb::Message::Invalid;
        }
        void Queued(const usb::Frame&) override { packet.frame = {}; }
        void Disconnected() override { packet.frame = {}; }
        void Turn() { if (open) link.Tick(wire, endpoint, clock, now); }
    };

    auto port = std::make_unique<Peer>(endpoint);
    auto& peer = *port;
    BringUpSerial serial(nullptr, std::move(port), {}, true);
    unsigned completions = 0;
    serial.SetTransportObserver([](void* context, const char* event, uint32_t) {
        if (std::strcmp(event, "STOP") == 0) ++*static_cast<unsigned*>(context);
    }, &completions);
    const auto turn = [&] {
        serial.Tick(++peer.now);
        peer.Turn();
    };
    for (unsigned i = 0; i < 200 && !serial.Connected(); ++i) turn();
    CHECK(serial.Connected());
    CHECK(serial.Playing());
    CHECK(serial.Stop());
    for (unsigned i = 0; i < 200 && !peer.link.PendingStop().request; ++i) turn();
    const auto stop = peer.link.PendingStop();
    CHECK(stop.request != 0);
    CHECK(peer.link.CompleteStop(stop, usb::Result::Accepted));
    for (unsigned i = 0; i < 20; ++i) turn();
    CHECK_EQ(completions, 0u);
    CHECK(serial.TransportPending());
    CHECK(peer.link.CompleteStop(stop, usb::Result::Completed));
    for (unsigned i = 0; i < 20; ++i) turn();
    CHECK_EQ(completions, 1u);
    CHECK(serial.MidiRecoveryStopped());

    const uint8_t completed = uint8_t(usb::Result::Completed);
    std::array<uint8_t, usb::kWire> wire{};
    const auto size = usb::Encode({usb::Message::Result, 0, stop.request, stop.epoch, {&completed, 1}},
                                  wire.data(), wire.size());
    CHECK(size > 0);
    peer.wire.out.insert(peer.wire.out.end(), wire.begin(), wire.begin() + size);
    for (unsigned i = 0; i < 20; ++i) turn();
    CHECK_EQ(completions, 1u);
}

TEST_CASE(SessionRam_binary_BTX_stop_and_close_checkpoint_the_verified_boot_tune) {
    namespace transport = BroTracker::BinaryTransport;
    namespace storage = BroTracker::BinaryStorage;
    using Message = BU::Message;
    for (const unsigned scenario : {0u, 1u, 2u, 3u}) {
        const bool contextual = scenario == 1 || scenario == 2;
        const bool recover = scenario == 2;
        const bool lose_keep = scenario == 3;
        Fixture fixture;
        if (contextual) DeviceSd::files["/Tunes/test.btt"].bytes = Tune(false, false, 14500, true, 32, 32, true);
        CHECK(fixture.Begin());
        fixture.Ready();
        fixture.Commit();
        DrainPrivate(fixture);
        BinarySessionFixture session(fixture);
        session.targets.Baseline(fixture.control.Snapshot().pattern_context);
        session.metadata.RestoreLineage("11223344556677889900112233445566");
        session.metadata.lineage_persisted = session.saved = true;
        if (contextual) {
            session.live = fixture.control.Snapshot();
            session.targets.active_pattern = fixture.load->AcceptedPattern();
            session.targets.contextual_only = true;
            BttWorkingTune model;
            RequireSession(model.AdoptCandidate(fixture.load->AcceptedBacking()) == btt::Result::Ok);
            BttWorkingSnapshot saved;
            RequireSession(model.Snapshot(saved) == btt::Result::Ok);
            CompleteSessionInfo info;
            info.bytes = saved.Document().saved_bytes;
            info.crc = saved.Document().whole_crc;
            info.pattern = session.targets.active_pattern;
            info.mute = session.live.mute_mask;
            std::strcpy(info.lineage, session.metadata.lineage);
            std::strcpy(info.destination, fixture.load->active_path());
            std::vector<uint8_t> path(329);
            RequireSession(EncodeSessionCheckpoint(info, session.live.pattern_context,
                                                   session.live.working_id, true, path.data()));
            session.peer.source = saved.Document().backing;
            RequireSession(session.host_transfer.Open({51}, Bulk::Direction::Upload,
                DirectDescriptor(saved, path), session.peer, session.now));
            for (unsigned i = 0; i < 5000 && session.host_transfer.Transfer().OperationPhase() != Bulk::Phase::Verified; ++i)
                session.Tick(session.upload);
            RequireSession(session.host_transfer.Commit());
            session.Transfer(session.upload);
            for (unsigned i = 0; i < 16 && session.load.UploadOwned(); ++i) session.Tick(session.upload);
            if (recover) session.proof.Invalidate();
            else RequireSession(session.Request({BS::Operation::Release, session.live.pattern_context,
                session.live.working_id, info.crc}).status == BS::Status::Completed);
        }
        DownloadProvider provider(*fixture.load);
        btt::CurrentBttDownload download(provider);

        struct Peer final : SerialTransport, BinaryBtt::Link::Application, Bulk::Endpoint,
                            btt::CurrentBttDownload::Provider {
            BinarySessionFixture& session;
            btt::CurrentBttDownload& download;
            btt::CurrentBttDownload checkpoint_download{*this};
            BU::Device device{session.boot};
            Bulk::Buffers buffers;
            BinaryBtt::Link link{device, buffers, this};
            BinaryPattern::Packet packet{buffers.slots[3].data()};
            PatternPublication read_scratch;
            BinaryPattern::Readback reader{read_scratch};
            transport::StopCompletion stop;
            transport::Completion settings;
            storage::TuneLoad<StoppedLoad> named_load{session.load};
            storage::Inspection<StoppedLoad> inspect{session.load};
            DownloadWire wire;
            DownloadClock clock;
            Bulk::Endpoint* active = nullptr;
            bool open = false;
            uint32_t now = 0;
            unsigned stop_results = 0, committed_sessions = 0, claimed = 0, released = 0;
            BU::RequestId audition_started = 0;
            unsigned audition_cancelled = 0;
            char transfer_kind = 0;
            unsigned named_commits = 0;
            LiveInstrumentVisit visit;
            bool drop_keep_reply = false;
            unsigned refused_volumes = 0;
            bool refuse_volume = false;

            Peer(BinarySessionFixture& state, btt::CurrentBttDownload& source)
                : session(state), download(source) {
                session.cdc_device = &device;
                device.Connect();
                device.Disconnect();
            }
            bool Open(FILE*, const char*) override { return open = link.StartDevice(now); }
            void Close() override { open = false; link.Disconnect(*this); }
            bool Healthy() override { return open; }
            const char* Error() const override { return "Binary session test disconnected"; }
            int Read(char* output, unsigned size) override {
                const auto count = std::min(size, unsigned(wire.out.size()));
                std::copy_n(wire.out.begin(), count, output);
                wire.out.erase(wire.out.begin(), wire.out.begin() + count);
                return int(count);
            }
            int Write(const char* data, unsigned size) override {
                wire.in.insert(wire.in.end(), data, data + size);
                return int(size);
            }
            BinaryPattern::Context Context() const {
                return {session.live.pattern_context, session.targets.active_pattern, session.live.working_id};
            }
            bool Receive(const BU::Frame& frame) override {
                if (packet.frame.message != Message::Invalid) return false;
                const auto id = frame.request;
                if (frame.message == Message::TransportCommand) {
                    transport::Command command;
                    RequireSession(transport::Admit(device, frame, command) == BU::Result::Accepted);
                    if (command.operation == transport::Operation::Query) {
                        RequireSession(transport::WriteReply(device, packet, id, command.operation,
                            transport::FromSnapshot(session.live, PatternRequestStatus::Accepted, PatternPlayerStatus::Success)));
                    } else if (command.operation == transport::Operation::AudioSelect) {
                        transport::DeviceStatus status;
                        status.route = AudioOutputChoice::Pt8211;
                        status.initialization = AudioInitialization::Initialized;
                        std::strcpy(status.board.data(), "123456");
                        RequireSession(transport::WriteDeviceStatus(device, packet, id, command.operation, status));
                    } else if (command.operation >= transport::Operation::Tempo &&
                               command.operation <= transport::Operation::Gains) {
                        if (command.operation == transport::Operation::Volume && refuse_volume) {
                            refuse_volume = false;
                            ++refused_volumes;
                            uint8_t body[4];
                            for (unsigned i = 0; i < 4; ++i) body[i] = uint8_t(id >> (8 * i));
                            std::array<uint8_t, BU::kWire> encoded{};
                            const auto size = BU::Encode({Message::ApplicationBusy, 0, id, frame.epoch,
                                {body, 4}}, encoded.data(), encoded.size());
                            RequireSession(size != 0);
                            wire.out.insert(wire.out.end(), encoded.begin(), encoded.begin() + size);
                            device.FinishPattern(frame.epoch, id);
                            return true;
                        }
                        RequireSession(settings.Begin(session.fixture.control,frame.epoch,id,command,true));
                        return true;
                    } else {
                        RequireSession(transport::WriteClockReply(device, packet, id, command.operation,
                            {command.operation == transport::Operation::ClockGet ? transport::ClockResult::State :
                                transport::ClockResult::Kept, 0, ClockQuality::Unknown}));
                    }
                    device.FinishPattern(frame.epoch, id);
                } else if (frame.message == Message::SessionCommand) {
                    RequireSession(BS::Answer(device, frame, packet, session.State(), session.proof, session.recovery, session));
                    if (packet.frame.body.size >= 2 &&
                        packet.frame.body.data[1] == uint8_t(BS::Status::Completed)) {
                        const auto operation = BS::Operation(frame.body.data[0]);
                        claimed += operation == BS::Operation::Claim;
                        released += operation == BS::Operation::Release;
                    }
                } else if (frame.message == Message::PatternQuery) {
                    RequireSession(device.AdmitPattern(frame) == BU::Result::Accepted);
                    PatternPreviewReadback working;
                    working.Published(session.fixture.readback, session.live.published_id);
                    RequireSession(BinaryPattern::AnswerQuery(device, frame, packet, session.live, session.targets,
                                                        working, read_scratch, read_scratch));
                    device.FinishPattern(frame.epoch, id);
                } else if (frame.message == Message::PatternRead) {
                    RequireSession(device.AdmitPattern(frame) == BU::Result::Accepted);
                    RequireSession(reader.Stage(id, frame.epoch, Context(), session.fixture.readback,
                                         session.live.tempo, now, false) == PublicationStatus::Receiving);
                } else if (frame.message == Message::InstrumentCommand) {
                    namespace instrument = BinaryInstrument;
                    if (frame.body.data[0] >= uint8_t(instrument::Operation::VisitBegin)) {
                        instrument::VisitRequest query;
                        RequireSession(instrument::AdmitVisit(device, frame, query) == BU::Result::Accepted);
                        auto& fixture = session.fixture;
                        unsigned result = 2;
                        if (query.operation == instrument::Operation::Collection) result = fixture.definitions.Count();
                        else if (query.operation == instrument::Operation::VisitBegin) {
                            RequireSession(visit.Begin(query.visit, fixture.definitions, fixture.bindings, query.process));
                            fixture.producer.PinRollback(visit.OriginalBindings());
                            result = 0;
                        } else {
                            RequireSession(visit.OwnedBy(query.process));
                            if (query.operation == instrument::Operation::VisitReplace) {
                                InstrumentDefineRequest replacement;
                                replacement.expected = query.slot;
                                replacement.type = query.type;
                                std::memcpy(replacement.resource, query.path.data(), query.path.size());
                                VariableRateSampleBinding sample;
                                sample.type = InstrumentType::Sample;
                                sample.sample_level_percent = 80;
                                RequireSession(fixture.producer.PreparePath(replacement.resource, sample.sample) ==
                                               InstrumentAvailability::Ready);
                                result = ReplaceInstrumentDefinition(fixture.definitions, fixture.bindings,
                                    replacement, sample, true, [&](const auto& binding) {
                                        return fixture.control.OutputPlayer().MidiPlayer().ReplaceLiveInstrumentBinding(binding);
                                    });
                                if (!result) visit.MarkEdited(query.slot);
                            } else if (query.operation == instrument::Operation::VisitKeep) {
                                RequireSession(visit.End(query.visit, query.process));
                                fixture.producer.UnpinRollback();
                                session.load.AcceptInstrumentEdit();
                                result = 0;
                                if (drop_keep_reply) {
                                    drop_keep_reply = false;
                                    device.FinishInstrument(frame.epoch, id);
                                    wire.out.clear();
                                    open = false;
                                    return true;
                                }
                            }
                        }
                        RequireSession(instrument::WriteVisitResult(device, packet, id, frame.epoch, query, result));
                    } else {
                        instrument::Command query;
                        RequireSession(instrument::Admit(device, frame, query) == BU::Result::Accepted);
                        const auto& definitions = session.fixture.definitions;
                        if (query.operation == instrument::Operation::AuditionStart) {
                            RequireSession(query.path == "Samples/test.wav");
                            audition_started = id;
                            RequireSession(instrument::WriteAuditionResult(device, packet, id,
                                frame.epoch, query.operation, {instrument::Status::Ok, id}));
                        } else if (query.operation == instrument::Operation::AuditionCancel) {
                            RequireSession(query.transfer == audition_started);
                            ++audition_cancelled;
                            RequireSession(instrument::WriteAuditionResult(device, packet, id,
                                frame.epoch, query.operation, {instrument::Status::Ok, query.transfer}));
                        } else if (query.operation == instrument::Operation::Parameters)
                            RequireSession(instrument::WriteParameters(device, packet, id, frame.epoch,
                                instrument::ReadParameters(definitions, query.slot)));
                        else {
                            RequireSession(query.operation == instrument::Operation::Identity);
                            RequireSession(instrument::WriteIdentity(device, packet, id, frame.epoch,
                                InstrumentDefinitionFacts(query.slot, definitions.At(query.slot),
                                    session.fixture.availability[query.slot])));
                        }
                    }
                    device.FinishInstrument(frame.epoch, id);
                } else if (frame.message == Message::StorageCommand) {
                    storage::Query query;
                    RequireSession(storage::Admit(device, frame, query) == BU::Result::Accepted);
                    switch (query.operation) {
                    case storage::Operation::SdStatus:
                    case storage::Operation::WaitReady:
                        RequireSession(storage::WritePage(device, packet, id, frame.epoch, query.operation,
                                                  {storage::Status::Ok}, 0, true, true));
                        break;
                    case storage::Operation::CleanupState:
                        RequireSession(storage::WriteCleanup(device, packet, id, frame.epoch,
                            query.operation, {}));
                        break;
                    case storage::Operation::LoadTune:
                        RequireSession(named_load.Begin(query, id, frame.epoch, true));
                        return true;
                    case storage::Operation::InspectTune:
                        RequireSession(inspect.Begin(query, id, frame.epoch, true));
                        return true;
                    case storage::Operation::TuneContext:
                        RequireSession(storage::WriteTuneContext(device, packet, id, frame.epoch,
                            storage::TuneContext(session.load, session.load.AcceptedPattern())));
                        break;
                    case storage::Operation::TuneMap:
                        RequireSession(storage::WriteTuneMap(device, packet, id, frame.epoch,
                            storage::TuneMap(session.load, query.offset, session.load.AcceptedPattern())));
                        break;
                    case storage::Operation::SampleBrowse: {
                        RequireSession(query.directory == "/Tunes" && !query.sample_metadata);
                        storage::Page page;
                        page.directory = "/Tunes";
                        page.done = true;
                        RequireSession(storage::WritePage(device, packet, id, frame.epoch,
                            query.operation, page, 0, true, true));
                        RequireSession(storage::Append(packet, {"test.btt", false}));
                        break;
                    }
                    default: RequireSession(false);
                    }
                    device.FinishStorage(frame.epoch, id);
                } else RequireSession(false);
                return true;
            }
            bool Next(BU::Frame& frame) override { frame = packet.frame; return frame.message != Message::Invalid; }
            void Queued(const BU::Frame&) override { packet.frame = {}; }
            void Disconnected() override { packet.frame = {}; reader.Cancel(); }
            bool Open(const Bulk::Descriptor& desc, bool sender) override {
                auto& source = session.targets.contextual_only ? checkpoint_download : download;
                active = sender ? static_cast<Bulk::Endpoint*>(&source) : &session.upload;
                transfer_kind = !sender && desc.path.size ? char(desc.path.data[0]) : 0;
                return active->Open(desc, sender);
            }
            Bulk::Descriptor Describe() const override { return active->Describe(); }
            bool Accepted(const Bulk::Descriptor&) override { return false; }
            int Source(uint32_t at, uint8_t* data, unsigned size) override { return active->Source(at, data, size); }
            int Sink(uint32_t at, const uint8_t* data, unsigned size) override { return active->Sink(at, data, size); }
            BO Verify(uint32_t size, uint32_t crc) override { return active->Verify(size, crc); }
            bool CommitSupported() const override { return active && active->CommitSupported(); }
            BO Commit() override {
                const auto result = active->Commit();
                if (result == BO::Ok) {
                    if (transfer_kind == 'T') ++named_commits;
                    else ++committed_sessions;
                }
                return result;
            }
            BO Cancel() override { return active ? active->Cancel() : BO::Ok; }
            void Stop() override {}
            void Text(Bulk::Bytes) override { RequireSession(false); }
            void Finished(BO result) override { if (active) active->Finished(result); }
            void Abandoned() override { if (active) active->Abandoned(); active = nullptr; }
            bool Acquire() override {
                const auto scope = BS::Scope(device);
                session.proof.DownloadFinished(scope, false);
                return BS::CanReadCheckpoint(session.State(), session.proof, session, scope) &&
                    session.load.AcquireCheckpointExport(session.proof.crc);
            }
            btt::Export& Lease() override { return session.load.ExportLease(); }
            uint32_t Micros() override { return now; }
            void DownloadFinished(bool ok) override { session.proof.DownloadFinished(BS::Scope(device), ok); }
            void Turn() {
                if (!open) return;
                link.Tick(wire, *this, clock, now);
                const auto token = link.PendingStop();
                if (token.request) {
                    stop.Track(token.epoch, token.request);
                    stop.Submit(device, session.fixture.control);
                }
                int16_t output[128]{};
                session.fixture.control.AudioBlock(output, 128, true);
                PatternAppliedRequest applied;
                while (session.fixture.control.TakeApplied(applied)) {
                    stop.Applied(applied);
                    settings.Applied(applied);
                }
                if (stop.SendLinkResult(link)) ++stop_results;
                session.live = session.fixture.control.Snapshot();
                if (packet.frame.message == Message::Invalid && settings.Pending())
                    settings.SendResult(device,packet,session.live,[](const BU::Frame&) { return true; });
                if (reader.Active() && packet.frame.message == Message::Invalid) {
                    const auto id = reader.request();
                    if (reader.Next(packet, device, Context(), 0, now) && !reader.Active())
                        device.FinishPattern(device.ReadyEpoch(), id);
                }
                session.fixture.Turn();
                if (session.recovery_request && !session.recovery_completed &&
                    session.load.phase() == LoadPhase::Ready) {
                    session.fixture.Commit();
                    session.recovery_completed = session.load.FinishCanonical(session.metadata);
                    session.live = session.fixture.control.Snapshot();
                    session.targets.Baseline(session.live.pattern_context);
                }
                if (!session.recovery_request && session.load.phase() == LoadPhase::Ready) {
                    session.fixture.Commit();
                    session.live = session.fixture.control.Snapshot();
                    session.targets.Baseline(session.live.pattern_context);
                }
                if (packet.frame.message == Message::Invalid)
                    named_load.Step(device, packet, [](void*, const BU::Frame&) { return true; }, nullptr);
                if (packet.frame.message == Message::Invalid)
                    inspect.Step(device, packet, [](void*, const BU::Frame&) { return true; }, nullptr);
            }
        };
        auto port = std::make_unique<Peer>(session, download);
        auto& peer = *port;
        BringUpSerial serial(nullptr, std::move(port), {}, true);
        LocalPatternEditor editor;
        const auto turn = [&] {
            peer.now += 3;
            serial.Tick(peer.now);
            serial.SyncEditor(editor, peer.now);
            peer.Turn();
        };
        if (recover) {
            for (unsigned i = 0; i < 800 && !serial.SavedRecoveryAvailable(); ++i) turn();
            RequireSession(serial.BeginSavedRecovery(peer.now));
            for (unsigned i = 0; i < 800 && serial.SavedRecoveryText().rfind("Restore saved ", 0) != 0; ++i) turn();
            RequireSession(serial.ConfirmSavedRecovery(peer.now));
        }
        for (unsigned i = 0; i < 2500 && !serial.WorkingTune().Ready(); ++i) turn();
        if (!serial.WorkingTune().Ready())
            std::cerr << "Binary restore: " << serial.PatternLoadStatus() << ", " << serial.Status() << '\n';
        CHECK(serial.WorkingTune().Ready());
        if (!serial.WorkingTune().Ready()) continue;
        CHECK_EQ(peer.claimed, contextual && !recover ? 1u : 0u);
        if (!contextual) {
            for (unsigned i=0; i<80 && !serial.VolumeAvailable(); ++i) turn();
            if (!lose_keep) {
                peer.refuse_volume = true;
                CHECK(serial.StepVolume(-1));
                for (unsigned i = 0; i < 80; ++i) turn();
                CHECK_EQ(peer.refused_volumes, 1u);
                CHECK_EQ(session.live.volume_percent, 100u);
            }
            CHECK(serial.StepVolume(-1));
            for (unsigned i=0; i<80 && std::strcmp(serial.VolumeStatus(),"Vol 95%"); ++i) turn();
            CHECK(std::strcmp(serial.VolumeStatus(),"Vol 95%")==0);
            CHECK_EQ(session.live.volume_percent,95u);
            serial.InspectInstrument(1);
            for (unsigned i = 0; i < 80 && !serial.InspectedSampleTuning(1).Valid(); ++i) turn();
            CHECK_EQ(serial.InspectedType(1), 1u);
            CHECK_EQ(serial.InspectedSampleTuning(1).root, 72u);
            DeviceSd::files["/Samples/visited.wav"].bytes = Wav();
            const auto prior_revision = serial.WorkingTune().Revision();
            CHECK(serial.BeginInstrumentVisit(peer.now));
            for (unsigned i = 0; i < 80 && !serial.InstrumentVisitReady(); ++i) turn();
            CHECK(serial.InstrumentVisitReady());
            CHECK(serial.ReplaceLiveDefinition(1,1,"Samples/visited.wav",peer.now));
            for (unsigned i = 0; i < 80 && serial.InstrumentCommitPending(); ++i) turn();
            CHECK(serial.InstrumentCommitSucceeded());
            CHECK_EQ(serial.WorkingTune().Revision(), prior_revision);
            peer.drop_keep_reply = lose_keep;
            serial.EndInstrumentVisit();
            for (unsigned i = 0; i < 80 && serial.InstrumentVisitActive(); ++i) turn();
            CHECK(!serial.InstrumentVisitActive());
            if (lose_keep) {
                CHECK_EQ(serial.WorkingTune().Revision(), prior_revision);
                for (unsigned i = 0; i < 1800 && serial.WorkingTune().Revision() == prior_revision; ++i) turn();
                if (serial.WorkingTune().Revision() == prior_revision)
                    std::cerr << "Lost Keep verification: " << serial.InstrumentVisitError()
                              << ", " << serial.Status() << '\n';
                CHECK_EQ(serial.WorkingTune().Revision(), prior_revision+1);
                continue;
            }
            CHECK_EQ(serial.WorkingTune().Revision(), prior_revision+1);
            for (unsigned i = 0; i < 80 && serial.UserActionsBlocked(); ++i) turn();
            CHECK(serial.RequestWavAudition("Samples/test.wav"));
            for (unsigned i = 0; i < 80 && !peer.audition_started; ++i) turn();
            CHECK(peer.audition_started);
            turn();
            CHECK(serial.WavAuditionError().empty());
            serial.CancelWavAudition();
            for (unsigned i = 0; i < 80 && !peer.audition_cancelled; ++i) turn();
            CHECK_EQ(peer.audition_cancelled, 1u);
            CHECK(serial.FileBrowserAvailable());
            CHECK(serial.RequestWavDirectory("/Tunes", 0, false, peer.now, true));
            for (unsigned i = 0; i < 80 && !serial.PatternListReady(); ++i) turn();
            CHECK(serial.PatternListReady());
            CHECK_EQ(serial.WavDirectoryPage().count, 1u);
            CHECK(std::strcmp(serial.WavDirectoryPage().entries[0].name, "test.btt") == 0);
            DeviceSd::files["/Tunes/other.btt"].bytes = Tune(false, false, 15000);
            CHECK(serial.RequestPatternLoad("Tunes/other.btt", peer.now, BringUpSerial::LoadPath::SdRelative));
            for (unsigned i = 0; i < 800 && serial.PatternLoadResult() == BringUpSerial::PatternLoadState::Pending; ++i) turn();
            if (serial.PatternLoadResult() != BringUpSerial::PatternLoadState::Succeeded)
                std::cerr << "Binary named load: " << serial.PatternLoadStatus() << '\n';
            CHECK_EQ(serial.PatternLoadResult(), BringUpSerial::PatternLoadState::Succeeded);
            for (unsigned i = 0; i < 100 && *serial.CompleteTuneSaveBlocker(); ++i) turn();
            CHECK(serial.RequestBttSave(editor, "Tunes/saved.btt", peer.now));
            for (unsigned i = 0; i < 800 && serial.BttSaveInProgress(); ++i) turn();
            CHECK_EQ(serial.BttSaveResult().state, BringUpSerial::BttSaveState::Saved);
            CHECK_EQ(peer.named_commits, 1u);
            CHECK(DeviceSd::files.count("/Tunes/saved.btt"));
            CHECK_EQ(serial.BttDestination(), std::string("Tunes/saved.btt"));
        }
        for (unsigned i = 0; i < 10; ++i) turn();
        if (!contextual)
            RequireSession(session.load.AcceptEdits(session.fixture.readback));
        editor.RestoreCursor({2, 0, EditField::Note, false});
        turn();
        const auto requested = peer.now;
        CHECK(serial.Stop());
        for (unsigned i = 0; i < 300 && !serial.SessionSaveSucceeded(); ++i) turn();
        CHECK(peer.now - requested < 1000u);
        if (!serial.SessionSaveSucceeded())
            std::cerr << "Binary checkpoint: " << serial.BttSaveResult().reason
                      << ", " << serial.PatternLoadStatus() << ", " << serial.Status() << '\n';
        CHECK(serial.SessionSaveSucceeded());
        CHECK_EQ(peer.stop_results, 1u);
        CHECK_EQ(peer.committed_sessions, 1u);
        CHECK_EQ(session.metadata.view.row, 2u);
        CHECK(DeviceSd::files.count(kSessionPath));

        editor.RestoreCursor({1, 0, EditField::Note, false});
        turn();
        serial.BeginExit(peer.now);
        for (unsigned i = 0; i < 300 && !serial.ExitReady(); ++i) turn();
        CHECK(serial.ExitReady());
        CHECK(serial.SessionSaveSucceeded());
        CHECK_EQ(peer.committed_sessions, 2u);
        CHECK_EQ(session.metadata.view.row, 1u);
        CHECK_EQ(peer.released, contextual && !recover ? 1u : 0u);
    }
}

#ifndef BROTRACKER_BTX_BINARY_ONLY
TEST_CASE(SessionRam_binary_STOP_completes_the_BTX_checkpoint_owner_once) {
    namespace usb = BroTracker::BinaryUsb;
    namespace btt_link = BroTracker::BinaryBtt;
    BtxApplication app(true,true);
    app.editor.RestoreCursor({});
    CHECK(app.editor.Apply(EditorAction::SetValue,75));
    app.Pump(100);
    const auto writes=DeviceSd::write_calls;
    const auto old_checkpoint=DeviceSd::files[kSessionPath].bytes;

    unsigned completions=0;
    app.serial->SetTransportObserver([](void* context,const char* event,std::uint32_t) {
        if(std::strcmp(event,"STOP")==0)++*static_cast<unsigned*>(context);
    },&completions);
    DownloadProvider provider(*app.device.load);
    btt::CurrentBttDownload host_endpoint(provider),device_endpoint(provider);
    usb::Host host;
    usb::Device device(usb::BootId{41});
    bulk::Buffers host_buffers,device_buffers;
    btt_link::Link host_link(host,host_buffers),device_link(device,device_buffers);
    DownloadWire host_wire,device_wire;
    DownloadClock clock;
    const auto move_wire=[](DownloadWire& from,DownloadWire& to) {
        to.in.insert(to.in.end(),from.out.begin(),from.out.end());
        from.out.clear();
    };
    const auto tick_wire=[&] {
        host_link.Tick(host_wire,host_endpoint,clock,app.now);
        move_wire(host_wire,device_wire);
        device_link.Tick(device_wire,device_endpoint,clock,app.now);
        move_wire(device_wire,host_wire);
    };
    CHECK(device_link.StartDevice(app.now));
    CHECK(host_link.StartHost(3,app.now));
    for (unsigned i=0;i<30 && !host_link.Ready();++i)tick_wire();
    CHECK(host_link.Ready());
    CHECK(app.serial->RequestBinaryStop(host_link,app.now));
    for (unsigned i=0;i<30 && !device_link.PendingStop().request;++i)tick_wire();
    const auto token=device_link.PendingStop();
    CHECK(token.request!=0);
    CHECK(device_link.CompleteStop(token,usb::Result::Accepted));
    for (unsigned i=0;i<10;++i)tick_wire();
    CHECK(app.serial->TransportPending());
    CHECK_EQ(completions,0u);
    CHECK_EQ(DeviceSd::write_calls,writes);

    auto& controller=app.device.control;
    BroTracker::BinaryTransport::StopCompletion completion;
    CHECK(completion.Track(token.epoch,token.request));
    // An earlier STOP in the same audio FIFO cannot confirm this USB request.
    CHECK_EQ(controller.Submit(PatternRequest::Stop),PatternRequestStatus::Accepted);
    completion.Submit(device,controller);
    int16_t output[1];
    controller.AudioBlock(output,1,true);
    PatternAppliedRequest applied;
    CHECK(controller.TakeApplied(applied));
    CHECK_EQ(applied.request,PatternRequest::Stop);
    CHECK(!completion.Applied(applied));
    CHECK(!completion.SendLinkResult(device_link));
    CHECK(controller.TakeApplied(applied));
    CHECK_EQ(applied.request,PatternRequest::Stop);
    CHECK_EQ(applied.result,PatternPlayerStatus::Success);
    CHECK(completion.Applied(applied));
    CHECK(completion.SendLinkResult(device_link));
    for (unsigned i=0;i<10;++i)tick_wire();
    CHECK_EQ(completions,1u);
    CHECK(app.serial->MidiRecoveryStopped());

    // Replay the completed frame on the same connection.
    const uint8_t completed=uint8_t(usb::Result::Completed);
    std::array<uint8_t,usb::kWire> wire{};
    const auto length=usb::Encode({usb::Message::Result,0,token.request,token.epoch,
                                  {&completed,1}},wire.data(),wire.size());
    CHECK(length>0);
    host_wire.in.insert(host_wire.in.end(),wire.begin(),wire.begin()+length);
    tick_wire();
    CHECK_EQ(completions,1u);

    // The edit is still younger than the one-second idle save threshold.
    app.Pump(350);
    CHECK(app.serial->SessionSaveSucceeded());
    CHECK(DeviceSd::write_calls>writes);
    const auto& bytes=DeviceSd::files[kSessionPath].bytes;
    CHECK(bytes!=old_checkpoint);
    if(bytes.size()<=320)return;
    BttWorkingTune model;
    CHECK_EQ(model.AdoptCandidate(std::make_shared<SavedBytes>(
        std::vector<uint8_t>(bytes.begin()+320,bytes.end()))),btt::Result::Ok);
    btt::Pattern p;
    CHECK_EQ(model.ReadPattern(303,p),btt::Result::Ok);
    CHECK_EQ(p.At(0).note,75u);
    const auto saved_writes=DeviceSd::write_calls;
    app.Pump(600);
    CHECK_EQ(DeviceSd::write_calls,saved_writes);

    // Closing while STOP is pending waits for its result and reuses the saved
    // canonical bytes through the production normal-close workflow.
    CHECK(app.serial->RequestBinaryStop(host_link,app.now));
    app.serial->BeginExit(app.now);
    CHECK(!app.serial->ExitReady());
    for (unsigned i=0;i<30 && !device_link.PendingStop().request;++i)tick_wire();
    const auto close_token=device_link.PendingStop();
    CHECK(completion.Track(close_token.epoch,close_token.request));
    completion.Submit(device,controller);
    controller.AudioBlock(output,1,true);
    CHECK(controller.TakeApplied(applied));
    CHECK(completion.Applied(applied));
    CHECK(completion.SendLinkResult(device_link));
    for (unsigned i=0;i<10;++i)tick_wire();
    for (unsigned i=0;i<1500 && !app.serial->ExitReady();++i)app.Pump(1);
    CHECK_EQ(completions,2u);
    CHECK(app.serial->ExitReady());
    CHECK(app.serial->SessionSaveSucceeded());
    CHECK_EQ(DeviceSd::write_calls,saved_writes);
    NoWorkingFiles();
}
#endif
TEST_CASE(SessionRam_reader_pins_and_active_transfer_prevent_replacement) {
    Fixture f;CHECK(f.Begin());f.Ready();f.Commit();
    const auto snapshot=EditedSnapshot();const auto path=SessionDescriptor(snapshot,f.load->MusicalGeneration());
    const auto d=DirectDescriptor(snapshot,path);auto pin=f.load->AcceptedBacking();
    const auto writes=DeviceSd::write_calls;
    CHECK(!f.load->BeginDirect(d,true));CHECK(f.load->AcceptedBacking());CHECK_EQ(DeviceSd::write_calls,writes);
    pin.reset();CHECK(f.load->BeginDirect(d,true));CHECK(!f.load->BeginDirect(d,true));CHECK(!f.load->Begin("Tunes/test.btt",303,true));
    f.load->ReleaseUpload();for(unsigned n=0;n<10 && f.load->UploadOwned();++n)f.Turn();CHECK(!f.load->UploadOwned());NoWorkingFiles();
}
TEST_CASE(SessionRam_actual_BTX_RAM_only_Pattern_import_retains_Tune_and_mute) {
    BtxApplication app(true,true);app.Pump(100);
    RealtimePattern pattern{};pattern.active_rows=32;pattern.active_channels=8;
    pattern.cells[0][0]={81,0};
    std::vector<uint8_t> bytes(kPatternFileCapacity);size_t size=0;
    CHECK_EQ(EncodePatternFile(PatternFileKind::Development,pattern,22222,bytes.data(),bytes.size(),size),PatternFileResult::Ok);
    bytes.resize(size);DeviceSd::files["/import.btp"].bytes=bytes;
    CHECK(app.serial->ToggleChannelMute(4));app.Pump(100);
    bool admitted=false;for(unsigned n=0;n<1000 && !admitted;++n){admitted=app.serial->RequestPatternLoad("import.btp",app.now,BringUpSerial::LoadPath::SdRelative);if(!admitted)app.Pump(1);}
    CHECK(admitted);if(!admitted)return;
    for(unsigned n=0;n<20000 && app.serial->BttLoadInProgress();++n)app.Pump(1);
    std::cout<<"RAM Pattern import: "<<app.serial->PatternLoadStatus()<<'\n';
    CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
    btt::Pattern p;CHECK_EQ(app.serial->WorkingTune().ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.rows,32u);CHECK_EQ(p.At(0).note,81u);
    CHECK_EQ(app.device.control.Snapshot().active_rows,32u);CHECK_EQ(app.device.control.Snapshot().mute_mask,16u);
    CHECK_EQ(app.device.control.OutputPlayer().MidiPlayer().MuteMask(),16u);NoWorkingFiles();
}

TEST_CASE(SessionRam_actual_BTX_Pattern_export_only_BTDP_direct_target_and_no_checkpoint) {
    BtxApplication app(true,true);
    DeviceSd::files["/plain.btt"].bytes=Tune(false,false,14500,false);
    bool loaded=false;for(unsigned n=0;n<1000 && !loaded;++n){loaded=app.serial->RequestPatternLoad("plain.btt",app.now,BringUpSerial::LoadPath::SdRelative);if(!loaded)app.Pump(1);}
    CHECK(loaded);if(!loaded)return;
    for(unsigned n=0;n<10000 && app.serial->BttLoadInProgress();++n)app.Pump(1);
    app.Pump(100);app.editor.RestoreCursor({});CHECK(app.editor.Apply(EditorAction::SetValue,78));app.Pump(100);
    const auto session=DeviceSd::files[kSessionPath].bytes;
    bool admitted=false;for(unsigned n=0;n<250 && !admitted;++n){admitted=app.serial->RequestBttSave(app.editor,"selected.btp",app.now,false,true);if(!admitted)app.Pump(1);}
    CHECK(admitted);if(!admitted)return;FinishHostSave(app);
    std::cout<<"Direct Pattern export: "<<app.serial->BttSaveResult().reason<<'\n';
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);CHECK(app.serial->BttSaveResult().file_saved);
    CHECK(!app.serial->BttSaveResult().session_persisted);CHECK_EQ(DeviceSd::files[kSessionPath].bytes,session);
    const auto bytes=DeviceSd::files["/selected.btp"].bytes;
    CHECK_EQ(ValidatePatternFile(PatternFileKind::Development,bytes.data(),bytes.size()),PatternFileResult::Ok);
    CHECK_EQ(bytes.size(),24+3*32*8);CHECK_EQ(app.serial->BttSaveResult().length,bytes.size());
    RealtimePattern pattern;uint32_t bpm=0;CHECK_EQ(DecodePatternFile(PatternFileKind::Development,bytes.data(),bytes.size(),pattern,bpm),PatternFileResult::Ok);
    CHECK_EQ(pattern.cells[0][0].note,78u);NoWorkingFiles();
}
TEST_CASE(SessionRam_previous_recovery_can_checkpoint_without_rotating_invalid_current) {
    Fixture f;const auto snapshot=EditedSnapshot();const auto path=SessionDescriptor(snapshot);
    {DirectStorage storage;CHECK(WriteDirect(storage,snapshot,path));}
    const auto good=DeviceSd::files[kSessionPath].bytes;
    {DirectStorage storage;DeviceSd::fail_write_path=kSessionPath;CHECK(!WriteDirect(storage,snapshot,path));DeviceSd::fail_write_path.clear();CHECK(storage.Release());}
    CHECK_EQ(DeviceSd::files[kSessionPreviousPath].bytes,good);
    const auto renames=DeviceSd::rename_calls;
    {DirectStorage storage;CHECK(WriteDirect(storage,snapshot,path));}
    CHECK_EQ(DeviceSd::rename_calls,renames);CHECK_EQ(DeviceSd::files[kSessionPreviousPath].bytes,good);NoWorkingFiles();
}

TEST_CASE(SessionRam_saved_mute_full_restart_and_two_fresh_hosts_write_no_payloads) {
    Fixture f;auto snapshot=EditedSnapshot();
    {DirectStorage storage;CHECK(WriteDirect(storage,snapshot,SessionDescriptor(snapshot)));}
    WorkingSession restored;CHECK_EQ(RestoreEither(f,restored),PatternFileResult::Ok);
    f.control=SelectedPatternBringUpControl{};
    CHECK_EQ(f.control.InitializeAudio(f.load->tempo(),44100,f.load->projection(),f.load->bindings()),PatternPlayerStatus::Success);
    CHECK_EQ(f.control.SubmitMute(restored.mute_mask,1),PatternRequestStatus::Accepted);
    int16_t audio[1];f.control.AudioBlock(audio,1,true);f.producer.Publish(f.control.OutputPlayer().MidiPlayer());
    f.readback=f.load->projection();f.definitions=f.load->definitions();f.bindings=f.load->bindings();
    const auto writes=DeviceSd::write_calls;
    for(unsigned n=0;n<2;++n) {
        FreshContext host(f);host.peer->handoff_metadata=restored;host.Pump(5000);
        CHECK(host.serial->WorkingTune().Ready());CHECK_EQ(host.serial->WorkingTune().Bpm(),15500u);
        CHECK(host.serial->PlaybackView(host.now));if(host.serial->PlaybackView(host.now))CHECK_EQ(host.serial->PlaybackView(host.now)->mute_mask,8u);
        CHECK_EQ(f.control.Snapshot().mute_mask,8u);CHECK_EQ(f.control.OutputPlayer().MidiPlayer().MuteMask(),8u);
        CHECK_EQ(DeviceSd::write_calls,writes);
        btt::Pattern p;CHECK_EQ(host.serial->WorkingTune().ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,69u);
    }
    NoWorkingFiles();
}
TEST_CASE(SessionRam_named_Save_preserves_BTX_edits_rejected_by_realtime_projection) {
    BtxApplication app(true,true);app.editor.RestoreCursor({});app.peer->ascii.reject_edit=true;
    const auto old=app.device.control.OutputPlayer().MidiPlayer().MuteMask();
    CHECK(app.editor.Apply(EditorAction::SetValue,77));app.Pump(200);
    btt::Pattern p;CHECK_EQ(app.serial->WorkingTune().ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,77u);
    CHECK(app.peer->ascii.metadata.working.cells[0][0].note!=77u);
    CHECK(BeginHostSave(app,"host-edit.btt"));FinishHostSave(app);CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
    BttWorkingTune model;CHECK_EQ(model.AdoptCandidate(std::make_shared<SavedBytes>(DeviceSd::files["/host-edit.btt"].bytes)),btt::Result::Ok);
    CHECK_EQ(model.ReadPattern(303,p),btt::Result::Ok);CHECK_EQ(p.At(0).note,77u);
    CHECK_EQ(app.device.control.OutputPlayer().MidiPlayer().MuteMask(),old);NoWorkingFiles();
}
TEST_CASE(SessionRam_failed_Pattern_overwrite_is_explicit_and_has_no_siblings) {
    Fixture f;DirectStorage storage;btt::Document comparison;btt::Workspace work;
    RealtimePattern pattern{};pattern.active_rows=3;pattern.active_channels=8;
    std::vector<uint8_t> bytes(kPatternFileCapacity);size_t n=0;
    CHECK_EQ(EncodePatternFile(PatternFileKind::Development,pattern,15500,bytes.data(),bytes.size(),n),PatternFileResult::Ok);bytes.resize(n);
    std::vector<uint8_t> path(6+std::strlen("broken.btp"));path[0]='P';std::strcpy(reinterpret_cast<char*>(path.data()+5),"broken.btp");
    Bulk::Descriptor d;d.object=3;d.revision=1;d.total=bytes.size();d.raw_crc=Bulk::Crc(0xffffffffu,bytes.data(),bytes.size())^0xffffffffu;d.path={path.data(),uint16_t(path.size())};
    DeviceSd::files["/broken.btp"].bytes=bytes;CHECK(storage.Begin(d,comparison,work));DeviceSd::fail_write_path="/broken.btp";
    CHECK_EQ(storage.Write(0,bytes.data(),bytes.size()),-1);CHECK(!storage.Verified());DeviceSd::fail_write_path.clear();CHECK(storage.Release());
    CHECK(DeviceSd::files["/broken.btp"].bytes.empty());CHECK(!DeviceSd::files.count("/broken.btp.candidate"));CHECK(!DeviceSd::files.count("/broken.btp.previous"));NoWorkingFiles();
}

TEST_CASE(SessionRam_direct_named_overwrite_reads_one_checked_baseline) {
    Fixture fixture;
    const auto snapshot=EditedSnapshot();
    const auto original=Tune();
    const char target[]="/named-counted.btt", backup[]="/named-counted.btt.previous";
    std::vector<uint8_t> path(5+sizeof(target)-1);
    RequireSession(EncodeDirectFileTarget(false,target+1,0,path.data(),path.size())==path.size());
    auto descriptor=DirectDescriptor(snapshot,path);
    descriptor.base_present=true;
    descriptor.base_length=original.size();
    descriptor.base_crc=Bulk::Crc(0xffffffffu,original.data(),original.size())^0xffffffffu;
    btt::Document comparison;
    btt::Workspace work;

    DeviceSd::files[target].bytes=original;
    DirectFile reader;
    RequireSession(reader.Open(target,false,comparison,work)==PatternFileResult::Ok);
    comparison.backing.reset();
    RequireSession(reader.Close());
    const auto single=DeviceSd::files.at(target);
    RequireSession(single.reads>0 && single.read_bytes>=original.size());

    for (unsigned failure=0;failure<4;++failure) {
        auto rejected=descriptor;
        auto damaged=original;
        if(failure==0)rejected.base_crc^=1;
        if(failure==1)damaged.back()^=1;
        if(failure==2)damaged.pop_back();
        if(failure==3)DeviceSd::short_read=512;
        DeviceSd::files[target]={false,damaged};
        DeviceSd::files[backup]={false,original};
        const auto renames=DeviceSd::rename_calls;
        const auto writes=DeviceSd::write_calls;
        DirectStorage storage;
        const auto accepted=storage.Begin(rejected,comparison,work);
        DeviceSd::short_read=0;
        CHECK(!accepted);
        CHECK_EQ(DeviceSd::rename_calls,renames);
        CHECK_EQ(DeviceSd::write_calls,writes);
        CHECK(DeviceSd::files.at(target).bytes==damaged);
        CHECK(DeviceSd::files.at(backup).bytes==original);
    }

    DeviceSd::files[target]={false,original};
    DeviceSd::files.erase(backup);
    DirectStorage storage;
    RequireSession(storage.Begin(descriptor,comparison,work));
    const auto& rotated=DeviceSd::files.at(backup);
    std::printf("Named overwrite, %zu-byte fixture: single validation %u reads / %zu bytes; admission %u reads / %zu bytes\n",
        original.size(),single.reads,single.read_bytes,rotated.reads,rotated.read_bytes);
    CHECK_EQ(rotated.reads,single.reads);
    CHECK_EQ(rotated.read_bytes,single.read_bytes);
    CHECK(rotated.bytes==original);

    const auto updated=CandidateBytes(snapshot.Document().backing);
    for(size_t at=0;at<updated.size();at+=512) {
        const auto count=std::min<size_t>(512,updated.size()-at);
        RequireSession(storage.Write(at,updated.data()+at,count)==int(count));
    }
    RequireSession(storage.Seal());
    uint32_t raw=0xffffffffu;
    for(size_t at=0;at<updated.size();at+=512)
        RequireSession(storage.RawStep(at,std::min<size_t>(512,updated.size()-at),raw,work));
    CHECK_EQ(raw^0xffffffffu,descriptor.raw_crc);
    auto& output=DeviceSd::files.at(target);
    CHECK_EQ(output.read_bytes,updated.size());
    RequireSession(storage.ValidateBody(comparison,work));
    CHECK(storage.Release());
    CHECK(output.bytes==updated);

    const auto verified_reads=output.reads;
    const auto verified_bytes=output.read_bytes;
    RequireSession(reader.Open(target,false,comparison,work)==PatternFileResult::Ok);
    comparison.backing.reset();
    RequireSession(reader.Close());
    CHECK_EQ(verified_reads,(updated.size()+511)/512+2*(output.reads-verified_reads));
    CHECK_EQ(verified_bytes,updated.size()+2*(output.read_bytes-verified_bytes));
}

TEST_CASE(SessionRam_direct_named_overwrite_rotates_one_checked_backup) {
    Fixture fixture;
    const auto snapshot=EditedSnapshot();
    const auto original=Tune(), updated=CandidateBytes(snapshot.Document().backing);
    const char target[]="/named.btt", backup[]="/named.btt.previous";
    std::vector<uint8_t> path(5+sizeof(target)-1);
    CHECK_EQ(EncodeDirectFileTarget(false,target+1,0,path.data(),path.size()),path.size());
    DeviceSd::files[target].bytes=original;
    DeviceSd::files[backup].bytes=updated;
    DeviceSd::fail_rename=DeviceSd::rename_calls+1;
    {
        DirectStorage storage;
        CHECK(!WriteDirect(storage,snapshot,path,&original));
        CHECK(DeviceSd::files.at(target).bytes==original);
    }
    DeviceSd::fail_rename=0;
    {
        DirectStorage storage;
        DeviceSd::fail_write_path=target;
        CHECK(!WriteDirect(storage,snapshot,path,&original));
        CHECK(storage.Release());
        DeviceSd::fail_write_path.clear();
        CHECK(DeviceSd::files.at(backup).bytes==original);
        CHECK(DeviceSd::files.at(target).bytes.empty());
    }
    {
        DirectStorage storage;
        const auto renames=DeviceSd::rename_calls;
        CHECK(!WriteDirect(storage,snapshot,path,&original));
        CHECK_EQ(DeviceSd::rename_calls,renames);
        CHECK(DeviceSd::files.at(backup).bytes==original);
    }
    DeviceSd::files.erase(target); // Explicit recovery clears the incomplete destination.
    {
        DirectStorage storage;
        CHECK(WriteDirect(storage,snapshot,path));
        CHECK(DeviceSd::files.at(target).bytes==updated);
        CHECK(DeviceSd::files.at(backup).bytes==original);
    }
    {
        DirectStorage storage;
        CHECK(WriteDirect(storage,snapshot,path,&updated));
        CHECK(DeviceSd::files.at(target).bytes==updated);
        CHECK(DeviceSd::files.at(backup).bytes==updated);
    }
    NoWorkingFiles();
}

TEST_CASE(SessionRam_repeated_New_uses_virtual_empty_source_without_payload_writes) {
    Fixture f;const auto writes=DeviceSd::write_calls;
    CHECK(!f.load->BeginNew(16,"0123456789abcdef0123456789abcdef",true));
    CHECK(!f.load->BeginNew(64,"0123456789abcdef0123456789abcdef",true));
    for(unsigned rows:{32u,32u,32u,32u}) {
        CHECK(f.load->BeginNew(rows,"0123456789abcdef0123456789abcdef",true));f.Ready();f.Commit();
        CHECK_EQ(f.control.Snapshot().active_rows,rows);CHECK(f.load->AcceptedBacking());
        BttWorkingTune model;CHECK_EQ(model.AdoptCandidate(f.load->AcceptedBacking()),btt::Result::Ok);
        CHECK_EQ(DeviceSd::write_calls,writes);NoWorkingFiles();
    }
}

TEST_CASE(SessionRam_no_complete_host_model_browses_without_saving_legacy_projection) {
    Fixture f;auto p=std::make_unique<BtxLoadPeer>(f);auto* peer=p.get();peer->context_cap=true;
    BringUpSerial serial(nullptr,std::move(p));LocalPatternEditor editor;BringUpControls controls(serial,nullptr);controls.ObserveEditor(editor);
    unsigned now=1;const auto pump=[&](unsigned n){while(n--){peer->now=now;serial.Tick(now);serial.SyncEditor(editor,now);controls.Tick(now);now+=2;}};
    pump(5000);CHECK(serial.Connected());CHECK(editor.Ready());CHECK(!serial.WorkingTune().Ready());
    const auto writes=DeviceSd::write_calls;
    controls.Request(BringUpAction::ScreenLeft,"read-only Load entry",now);pump(200);
    CHECK(controls.LoadSaveScreen());CHECK(!serial.SessionSaveSucceeded());CHECK(serial.SessionSaveRecoveryRequired());
    CHECK_EQ(DeviceSd::write_calls,writes);NoWorkingFiles();
}

TEST_CASE(SessionRam_Save_As_checkpoint_then_same_boot_fresh_host_adopts_destination_and_complete_music) {
    BtxApplication app(true,true);const std::string destination="Tunes/review-save-as.btt";
    auto& model=const_cast<BttWorkingTune&>(app.serial->WorkingTune());
    CHECK_EQ(model.EditCell(101,1,1,72,22,0),btt::Result::Ok); // An unselected pattern, beyond the realtime projection.
    const auto session_before=DeviceSd::files[kSessionPath].bytes;
    const auto context_before=std::string(app.device.load->active_path());
    CHECK(BeginHostSave(app,destination.c_str()));FinishHostSave(app);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);CHECK(!app.serial->BttSaveResult().session_persisted);
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,session_before);
    CHECK_EQ(std::string(app.device.load->active_path()),context_before); // Named Save alone must not alter session context.
    bool admitted=false;
    for(unsigned n=0;n<250 && !admitted;++n){admitted=app.serial->RequestFile(BringUpSerial::FileAction::Session,app.now);if(!admitted)app.Pump(1);}
    CHECK(admitted);if(!admitted)return;FinishHostSave(app);CHECK(app.serial->SessionSaveSucceeded());
    CompleteSessionInfo info;const auto session=DeviceSd::files[kSessionPath].bytes;
    CHECK(DecodeCompleteSession(session.data(),info));CHECK_EQ(std::string(info.destination),destination);
    CHECK_EQ(app.peer->committed_context,destination); // Commit receipt, before deferred reader reopening.
    CHECK_EQ(std::string(app.device.load->active_path()),destination); // After ResumeDirectSource.
    const auto bytes=std::vector<uint8_t>(session.begin()+320,session.end());
    CHECK_EQ(bytes,DeviceSd::files["/"+destination].bytes);
    const auto generation=app.device.load->MusicalGeneration(),writes=DeviceSd::write_calls;
    const auto metadata=app.peer->handoff_metadata;
    app.controls.reset();app.serial.reset(); // Release the first serial owner; do NOT restart the device.
    FreshContext host(app.device);host.peer->handoff_metadata=metadata;
    host.Pump(5000);CHECK(host.serial->WorkingTune().Ready());
    CHECK_EQ(app.device.load->MusicalGeneration(),generation);CHECK_EQ(host.serial->BttDestination(),destination);
    CHECK(host.peer->context_queries>=2);CHECK_EQ(DeviceSd::write_calls,writes);
    BttWorkingSnapshot adopted;CHECK_EQ(const_cast<BttWorkingTune&>(host.serial->WorkingTune()).Snapshot(adopted),btt::Result::Ok);
    CHECK_EQ(CandidateBytes(adopted.Document().backing),bytes);
    btt::Pattern pattern;CHECK_EQ(host.serial->WorkingTune().ReadPattern(101,pattern),btt::Result::Ok);CHECK_EQ(pattern.At(9).note,72u);
    std::vector<uint8_t> opaque;CHECK_EQ(host.serial->WorkingTune().OriginalSection("XTRA",77,opaque),btt::Result::Ok);CHECK_EQ(opaque,std::vector<uint8_t>({0,1,255,7}));
    NoWorkingFiles();
}
TEST_CASE(SessionRam_close_deadline_includes_pending_direct_write_and_late_reply_never_relabels_success) {
    BtxApplication app(true,true);app.editor.RestoreCursor({});CHECK(app.editor.Apply(EditorAction::SetValue,79));app.Pump(100);
    app.peer->save_service_hook=[&]{if(app.device.load->UploadOwned())app.peer->stall=true;};
    const auto requested=app.now;app.serial->BeginExit(requested);
    for(unsigned n=0;n<1000 && !app.device.load->UploadOwned() && !app.serial->ExitReady();++n)app.Pump(1);
    CHECK(app.device.load->UploadOwned());CHECK(!app.serial->ExitReady());
    app.peer->stall=true;app.now=requested+4999;app.Pump(1);CHECK(!app.serial->ExitReady());
    app.now=requested+5000;app.Pump(1);
    CHECK(app.serial->ExitReady());CHECK(!app.serial->SessionSaveSucceeded());
    CHECK(app.serial->ExitStatus().find("Overall close deadline")!=std::string::npos);
    CHECK(app.device.load->UploadOwned()); // Expiry is not a rollback/ownership release.
    const auto status=app.serial->ExitStatus();const auto commands=app.peer->ascii.commands.size();const auto writes=DeviceSd::write_calls;
    app.peer->save_service_hook={};app.peer->stall=false;app.Pump(100);
    CHECK_EQ(app.serial->ExitStatus(),status);CHECK(!app.serial->SessionSaveSucceeded());
    CHECK_EQ(app.peer->ascii.commands.size(),commands);CHECK_EQ(DeviceSd::write_calls,writes);NoWorkingFiles();
}

TEST_CASE(SessionRam_production_capabilities_menu_Save_Tune_and_Pattern_are_independent) {
    BtxApplication app(true,true);
    DeviceSd::files["/BroTracker/development/ordinary.btt"].bytes=Tune(false,false,15000,false);
    DeviceSd::files["/BroTracker/development"].directory=true;
    CHECK(app.serial->CompleteTuneSaveAvailable());CHECK(app.serial->NamedPatternSaveAvailable());
    CHECK(app.Load());if(app.serial->PatternLoadResult()!=BringUpSerial::PatternLoadState::Succeeded)return;
    app.Pump(400);app.controls->Request(BringUpAction::ScreenLeft,"Save menu",app.now);app.Pump(800);
    CHECK(app.controls->LoadSaveScreen());if(!app.controls->LoadSaveScreen())return;
    app.controls->ChooseLoadSaveAction(5,app.now);app.controls->CycleBrowserFocus();
    CHECK(app.controls->LoadSaveEnabled()[5]);CHECK_EQ(std::string(app.serial->CompleteTuneSaveBlocker()),std::string{});
    app.controls->EditSaveName("-copy");CHECK(app.controls->text_entry.active);
    if(!app.controls->text_entry.active)return;
    app.controls->ActivateTextKey({"OK",10});const auto session=DeviceSd::files[kSessionPath].bytes;
    app.controls->SaveNamedPattern(app.now);CHECK(app.controls->TuneSaveConfirming());
    app.controls->ResolveTuneSave(true,app.now);CHECK(app.serial->BttSaveInProgress());FinishHostSave(app);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
    CHECK_EQ(app.serial->BttDestination(),std::string("BroTracker/development/ordinary-copy.btt"));
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,session);
    app.controls->Request(BringUpAction::ScreenLeft,"Pattern menu",app.now);app.Pump(1000);
    CHECK(app.controls->LoadSaveScreen());if(!app.controls->LoadSaveScreen())return;
    app.controls->ChooseLoadSaveAction(7,app.now);app.controls->CycleBrowserFocus();
    CHECK(app.controls->LoadSaveEnabled()[7]);app.controls->EditSaveName("part-copy");CHECK(app.controls->text_entry.active);
    app.controls->ActivateTextKey({"OK",10});const auto pattern_session=DeviceSd::files[kSessionPath].bytes;
    app.controls->SaveNamedPattern(app.now);CHECK(app.serial->BttSaveInProgress());FinishHostSave(app);
    CHECK_EQ(app.serial->BttSaveResult().state,SaveState::Saved);
    CHECK_EQ(DeviceSd::files[kSessionPath].bytes,pattern_session);
    const auto& pattern=DeviceSd::files["/BroTracker/development/part-copy.btp"].bytes;
    CHECK_EQ(ValidatePatternFile(PatternFileKind::Development,pattern.data(),pattern.size()),PatternFileResult::Ok);
    app.peer->force_playing=true;app.peer->Discovery(false);app.Pump(100);const auto writes=DeviceSd::write_calls;
    CHECK(!app.controls->LoadSaveEnabled()[5]);CHECK(!app.controls->LoadSaveEnabled()[7]);
    CHECK(!app.serial->RequestBttSave(app.editor,"BroTracker/no-play.btt",app.now,true));
    CHECK(!app.serial->RequestBttSave(app.editor,"BroTracker/no-play.btp",app.now,false,true));
    CHECK_EQ(DeviceSd::write_calls,writes);app.peer->force_playing=false;NoWorkingFiles();
}
TEST_CASE(SessionRam_first_screen_entry_waits_for_its_owned_checkpoint) {
    BtxApplication app(true,true);CHECK(app.serial->ToggleChannelMute(3));app.Pump(150);
    app.peer->save_service_hook=[&]{if(app.device.load->UploadOwned())app.peer->stall=true;};
    app.controls->Request(BringUpAction::ScreenLeft,"first entry",app.now);app.Pump(400);
    CHECK(app.device.load->UploadOwned());CHECK(app.controls->ScreenPending());CHECK(!app.controls->LoadSaveScreen());
    CHECK(!app.controls->LoadSaveEnabled()[5]);CHECK(!app.controls->LoadSaveEnabled()[7]);
    app.peer->save_service_hook={};app.peer->stall=false;app.Pump(1200);
    CHECK(app.controls->LoadSaveScreen());CHECK(!app.controls->ScreenPending());CHECK(app.serial->SessionSaveSucceeded());
    NoWorkingFiles();
}
TEST_CASE(SessionRam_digest_dispatch_accepts_root_Tune_and_rejects_live_export_without_replay) {
    BtxApplication app(true,true);DeviceSd::files["/BroTracker/audit.btt"].bytes=Tune(false,false,15500);
    CHECK(app.device.load->AcquireBinaryExport(true));const auto generation=app.device.load->MusicalGeneration();
    const auto source=app.device.load->AcceptedBacking()->identity();const auto files=DeviceSd::files;
    CHECK(app.serial->RequestPatternLoad("BroTracker/audit.btt",app.now,BringUpSerial::LoadPath::SdRelative));app.Pump(200);
    CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Failed);
    CHECK_EQ(app.device.load->MusicalGeneration(),generation);CHECK_EQ(app.device.load->AcceptedBacking()->identity(),source);
    for(const auto& f:files)CHECK_EQ(DeviceSd::files[f.first].bytes,f.second.bytes);
    app.device.load->ExportLease().ReleaseBinary();
    CHECK(app.serial->RequestPatternLoad("BroTracker/audit.btt",app.now,BringUpSerial::LoadPath::SdRelative));app.Pump(1500);
    CHECK_EQ(app.serial->PatternLoadResult(),BringUpSerial::PatternLoadState::Succeeded);
    CHECK_EQ(app.serial->BttDestination(),std::string("BroTracker/audit.btt"));CHECK_EQ(app.serial->WorkingTune().Bpm(),15500u);
    const auto count=std::count_if(app.peer->ascii.commands.begin(),app.peer->ascii.commands.end(),[](const auto& c){return c.rfind("BTBTT1 LOAD2 1 ",0)==0;});
    CHECK_EQ(count,2); // One explicit rejected request, one explicit later request; no replay.
    for(const char* path:{"BroTracker/current.btsession","BroTracker/current.bttwork","BroTracker/.btt-load/private.btt","BroTracker/.btt-prototype/private.btt"})CHECK(!app.device.load->Begin(path,0,true));
    CHECK(!app.device.load->Begin("BroTracker/audit.btt",0,false));NoWorkingFiles();
}

TEST_CASE(SessionRam_screen_checkpoint_exception_still_cancels_on_disconnect) {
    BtxApplication app(true,true);CHECK(app.serial->ToggleChannelMute(3));app.Pump(150);
    app.peer->save_service_hook=[&]{if(app.device.load->UploadOwned())app.peer->stall=true;};
    app.controls->Request(BringUpAction::ScreenLeft,"entry before disconnect",app.now);app.Pump(400);
    CHECK(app.device.load->UploadOwned());CHECK(app.controls->ScreenPending());
    app.peer->ascii.healthy=false;app.peer->save_service_hook={};app.peer->stall=false;app.Pump(2);
    CHECK(!app.serial->Connected());CHECK(!app.controls->ScreenPending());CHECK(!app.controls->LoadSaveScreen());
    CHECK(!app.serial->SessionSaveSucceeded());NoWorkingFiles();
}
#endif

#ifdef BROTRACKER_TEST_HOST_INPUT_ROUTING
TEST_CASE(DoubleSelectStartExitsTuneConfirmationWithoutConfirmingNamedSave) {
    BtxApplication app;CHECK(app.Load());app.Pump(400);
    app.controls->Request(BringUpAction::ScreenLeft,"exit input test",app.now);app.Pump(800);
    app.controls->ChooseLoadSaveAction(5,app.now);app.controls->CycleBrowserFocus();
    app.controls->ConfirmTuneSave(app.now);CHECK(app.controls->TuneSaveConfirming());
    FileBrowserInput input;input.Select(42);
    auto edge=[&](unsigned b,bool down){SDL_Event e{};e.type=down?SDL_CONTROLLERBUTTONDOWN:SDL_CONTROLLERBUTTONUP;
        e.cbutton.which=42;e.cbutton.button=b;
        return input.Handle(e,*app.controls,app.now,[](int,int,int&,int&){return false;});};
    CHECK(edge(SDL_CONTROLLER_BUTTON_START,true));CHECK(edge(SDL_CONTROLLER_BUTTON_BACK,true));
    CHECK(edge(SDL_CONTROLLER_BUTTON_START,false));CHECK(edge(SDL_CONTROLLER_BUTTON_BACK,false));
    CHECK(app.controls->TuneSaveConfirming());CHECK(!app.controls->Exiting());CHECK(!app.serial->BttSaveInProgress());
    ++app.now;CHECK(edge(SDL_CONTROLLER_BUTTON_BACK,true));CHECK(edge(SDL_CONTROLLER_BUTTON_START,true));
    CHECK(!app.controls->TuneSaveConfirming());CHECK(app.controls->Exiting());CHECK(!app.serial->BttSaveInProgress());
    CHECK(edge(SDL_CONTROLLER_BUTTON_BACK,false));CHECK(edge(SDL_CONTROLLER_BUTTON_START,false));
    app.Pump(800);CHECK(app.controls->Quit());
}
#endif

TEST_CASE(SessionRam_audition_preserves_retained_tune_and_sample_assignment) {
    // The local replays use the owner-provided BTT copies when available.
    // CI runs the same checks with a generated native Tune.
    struct Replay {const char* environment;const char* sample;unsigned rows;std::uint32_t pattern;};
    const Replay cases[]{
        {"BROTRACKER_TEST_JOES04","BroTracker/Mod/Joes04/sample5.wav",64,1},
        {"BROTRACKER_TEST_THEME","Samples/Wav-LQ/Acid/303-02_a.wav",32,1}
    };
    for(const auto& replay:cases) {
        Fixture f;
        const auto* file=std::getenv(replay.environment);
        if(file) {
            std::ifstream input(file,std::ios::binary);
            CHECK(input);
            if(!input)continue;
            DeviceSd::files["/Tunes/test.btt"].bytes.assign(
                std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());
            if(replay.rows==64) {
                for(unsigned i=1;i<=18;++i)
                    DeviceSd::files["/BroTracker/Mod/Joes04/sample"+std::to_string(i)+".wav"].bytes=Wav();
            } else {
                DeviceSd::files["/Samples/test2.wav"].bytes=Wav();
                DeviceSd::files["/Samples/_new/bb1-160bpm.wav"].bytes=Wav();
            }
        }
        const auto original=DeviceSd::files["/Tunes/test.btt"].bytes;
        DeviceSd::files[std::string("/")+replay.sample].bytes=Wav();
        CHECK(f.Begin(file?replay.pattern:303));f.Ready();f.Commit();
        CHECK(f.load->RetainsTune());
        if(!f.load->RetainsTune())continue;
        if(file)CHECK_EQ(f.readback.active_rows,replay.rows);
        const auto generation=f.load->MusicalGeneration();
        const auto before=f.readback;
        std::vector<std::string> paths;
        for(unsigned slot=0;slot<f.definitions.Count();++slot)
            paths.emplace_back(f.definitions.At(slot)->resource?f.definitions.At(slot)->resource:"");
        if(file)CHECK(std::find(paths.begin(),paths.end(),replay.sample)!=paths.end());
        for(const auto command:{"BTINS1 EDIT 2 41 0 2 @2d","BTINS1 RESTORE 1 42 0"}) {
            CHECK_EQ(BttSerialPolicy(command,f.load->Busy(),f.load->RetainsTune()),BttSerialDisposition::Reject);
            char response[96];FormatBttSerialRejection(command,response,sizeof(response));
            std::uint32_t fields[4]{};
            CHECK(SnapshotFields(response,std::strlen(response)-1,"BTINS1 REPLACED ",fields,4));
            CHECK_EQ(fields[2],3u);
        }

        const auto writes=DeviceSd::writes.size();
        SdWavAudition audition(f.producer);
        CHECK(audition.Request(1,replay.sample));
        CHECK_EQ(audition.Snapshot().sample,nullptr);
        for(unsigned i=0;i<100 && audition.Busy();++i)audition.Service(f.bindings);
        unsigned result=99;
        CHECK_EQ(audition.TakeResult(result),1u);CHECK_EQ(result,0u);
        CHECK(audition.Snapshot().sample);
        audition.CancelThrough(1);
        CHECK(!audition.Snapshot().sample);CHECK(!audition.Busy());
        CHECK_EQ(f.load->MusicalGeneration(),generation);
        CHECK_EQ(f.definitions.Count(),paths.size());
        for(unsigned slot=0;slot<paths.size();++slot) {
            const auto* path=f.definitions.At(slot)->resource;
            CHECK_EQ(paths[slot],std::string(path?path:""));
        }
        CHECK(SamePattern(f.load->projection(),before));
        CHECK(DeviceSd::files["/Tunes/test.btt"].bytes==original);
        CHECK_EQ(DeviceSd::writes.size(),writes);
    }
}

TEST_CASE(BinaryNamedTuneInspectionUsesProductionValidator) {
    namespace Storage = BinaryStorage;
    using BinaryUsb::Control;
    Fixture fixture;
    const auto bytes = Tune();
    DeviceSd::files["/My Folder/a_tune.btt"].bytes = bytes;
    const auto original_files = DeviceSd::files;

    BinaryUsb::Host host;
    BinaryUsb::BootId boot{};
    boot.back() = 1;
    BinaryUsb::Device device(boot);
    Control hello, response, probe, confirmed, unused;
    device.Connect();
    CHECK(host.Start(1, hello));
    CHECK(device.Receive(hello.View(), response));
    CHECK(host.Receive(response.View(), probe));
    CHECK(device.Receive(probe.View(), confirmed));
    CHECK(host.Receive(confirmed.View(), unused));

    std::array<uint8_t, Bulk::kPayload> scratch{};
    Storage::Packet packet{scratch.data()};
    const auto id = host.IssueStorage();
    Storage::Query request{Storage::Operation::InspectTune, 0, false, false, "My Folder/a_tune.btt"};
    CHECK(Storage::WriteQuery(host, packet, id, request));
    Storage::Query decoded;
    CHECK(Storage::Admit(device, packet.frame, decoded) == BinaryUsb::Result::Accepted);
    Storage::Inspection<StoppedLoad> inspection(*fixture.load);
    CHECK(inspection.Begin(decoded, id, device.ReadyEpoch(), true));

    struct Client {
        BinaryUsb::Host& host;
        BinaryUsb::RequestId id;
        BttTargetFacts facts{};
        bool room = false;
    } client{host, id};
    const auto send = [](void* context, const BinaryUsb::Frame& frame) {
        auto& client = *static_cast<Client*>(context);
        return client.room && Storage::ReadInspection(client.host, frame, client.id, client.facts);
    };
    for (unsigned i = 0; i < 1000 && !fixture.load->TargetReplyReady(); ++i) {
        fixture.Turn();
        CHECK(inspection.Step(device, packet, send, &client) == Storage::SendResult::Pending);
    }
    CHECK(fixture.load->TargetReplyReady());
    client.room = true;
    CHECK(inspection.Step(device, packet, send, &client) == Storage::SendResult::Complete);
    CHECK(client.facts.status == BttTargetStatus::Valid);
    CHECK_EQ(client.facts.length, bytes.size());
    CHECK_EQ(client.facts.raw_crc, BttExportCrc(0xffffffffu, bytes.data(), bytes.size()) ^ 0xffffffffu);
    CHECK(!fixture.load->TargetActive());
    CHECK(host.FinishStorage(id));
    CHECK_EQ(DeviceSd::files.size(), original_files.size());
    CHECK(DeviceSd::files.at("/My Folder/a_tune.btt").bytes == bytes);

    Storage::TuneLoad<StoppedLoad> load(*fixture.load);
    struct LoadClient {
        BinaryUsb::Host& host;
        Storage::LoadStatus status = Storage::LoadStatus::OutcomeUnknown;
        uint32_t generation = 0, pattern = 0;
        Storage::Operation operation = Storage::Operation::LoadTune;
    } load_client{host};
    const auto load_reply = [](void* context, const BinaryUsb::Frame& frame) {
        auto& client = *static_cast<LoadClient*>(context);
        BinaryUsb::RequestId target = 0;
        return Storage::ReadLoadReply(client.host, frame, frame.request, client.operation,
                                      client.status, target, client.generation, client.pattern);
    };
    request.operation = Storage::Operation::LoadTune;
    auto load_id = host.IssueStorage();
    CHECK(Storage::WriteQuery(host, packet, load_id, request));
    CHECK(Storage::Admit(device, packet.frame, decoded) == BinaryUsb::Result::Accepted);
    CHECK(load.Begin(decoded, load_id, device.ReadyEpoch(), true));
    const auto cancellation = host.IssueStorage();
    CHECK(Storage::WriteQuery(host, packet, cancellation, {Storage::Operation::CancelLoad, load_id}));
    CHECK(Storage::Admit(device, packet.frame, decoded) == BinaryUsb::Result::Accepted);
    CHECK(load.Cancel(decoded, device.ReadyEpoch()) == Storage::LoadStatus::Complete);
    CHECK(device.FinishStorage(device.ReadyEpoch(), cancellation));
    CHECK(host.FinishStorage(cancellation));
    fixture.Turn();
    CHECK(load.Step(device, packet, load_reply, &load_client) == Storage::SendResult::Complete);
    CHECK(load_client.status == Storage::LoadStatus::Cancelled);
    CHECK(host.FinishStorage(load_id));

    load_id = host.IssueStorage();
    CHECK(Storage::WriteQuery(host, packet, load_id, request));
    CHECK(Storage::Admit(device, packet.frame, decoded) == BinaryUsb::Result::Accepted);
    CHECK(load.Begin(decoded, load_id, device.ReadyEpoch(), true));
    fixture.Ready();
    CHECK(load.Step(device, packet, load_reply, &load_client) == Storage::SendResult::Pending);
    fixture.Commit();
    for (unsigned i = 0; i < 1000 && fixture.load->phase() != LoadPhase::Complete; ++i) fixture.Turn();
    CHECK(load.Step(device, packet, load_reply, &load_client) == Storage::SendResult::Complete);
    CHECK(load_client.status == Storage::LoadStatus::Complete);
    CHECK_EQ(load_client.generation, fixture.load->MusicalGeneration());
    CHECK_EQ(load_client.pattern, fixture.load->AcceptedPattern());
    CHECK(host.FinishStorage(load_id));

    const auto context_id = host.IssueStorage();
    CHECK(Storage::WriteQuery(host, packet, context_id, {Storage::Operation::TuneContext}));
    CHECK(Storage::Admit(device, packet.frame, decoded) == BinaryUsb::Result::Accepted);
    const auto actual = Storage::TuneContext(*fixture.load, fixture.load->AcceptedPattern());
    CHECK(Storage::WriteTuneContext(device, packet, context_id, device.ReadyEpoch(), actual));
    Storage::CurrentTune context;
    CHECK(Storage::ReadTuneContext(host, packet.frame, context_id, context));
    CHECK(context.status == Storage::Status::Ok);
    CHECK_EQ(context.generation, load_client.generation);
    CHECK_EQ(context.pattern, load_client.pattern);
    CHECK_EQ(context.destination, "My Folder/a_tune.btt");
    CHECK(device.FinishStorage(device.ReadyEpoch(), context_id));
    CHECK(host.FinishStorage(context_id));

    for (const auto operation : {Storage::Operation::CleanupState, Storage::Operation::CleanupRetry}) {
        const auto cleanup_id = host.IssueStorage();
        CHECK(Storage::WriteQuery(host, packet, cleanup_id, {operation}));
        CHECK(Storage::Admit(device, packet.frame, decoded) == BinaryUsb::Result::Accepted);
        const auto facts = operation == Storage::Operation::CleanupState ?
            Storage::PrivateCleanup(*fixture.load) : Storage::RetryPrivateCleanup(*fixture.load, false);
        CHECK(Storage::WriteCleanup(device, packet, cleanup_id, device.ReadyEpoch(), operation, facts));
        Storage::CleanupFacts received;
        CHECK(Storage::ReadCleanup(host, packet.frame, cleanup_id, operation, received));
        CHECK(received.status == (operation == Storage::Operation::CleanupState ?
            Storage::Status::Ok : Storage::Status::Busy));
        CHECK_EQ(received.code, facts.code);
        CHECK_EQ(received.pending, facts.pending);
        CHECK_EQ(received.retained, facts.retained);
        CHECK(device.FinishStorage(device.ReadyEpoch(), cleanup_id));
        CHECK(host.FinishStorage(cleanup_id));
    }

    for (const uint32_t offset : {0u,96u}) {
        const auto map_id = host.IssueStorage();
        CHECK(Storage::WriteQuery(host, packet, map_id, {Storage::Operation::TuneMap, offset}));
        CHECK(Storage::Admit(device, packet.frame, decoded) == BinaryUsb::Result::Accepted);
        const auto page = Storage::TuneMap(*fixture.load, decoded.offset, fixture.load->AcceptedPattern());
        CHECK(Storage::WriteTuneMap(device, packet, map_id, device.ReadyEpoch(), page));
        auto stale = packet.frame;
        ++stale.epoch;
        Storage::InstrumentMapPage received;
        CHECK(!Storage::ReadTuneMap(host, stale, map_id, received));
        CHECK(Storage::ReadTuneMap(host, packet.frame, map_id, received));
        CHECK(received.status == Storage::Status::Ok);
        CHECK_EQ(received.generation, fixture.load->MusicalGeneration());
        CHECK_EQ(received.pattern, fixture.load->AcceptedPattern());
        CHECK_EQ(received.offset, offset);
        CHECK_EQ(received.count, std::min(8u,99u-offset));
        for (unsigned i = 0; i < received.count; ++i)
            CHECK_EQ(received.stable[i], fixture.load->StableId(offset+i));
        CHECK(device.FinishStorage(device.ReadyEpoch(), map_id));
        CHECK(host.FinishStorage(map_id));
    }

    DrainPrivate(fixture);
    WorkingSession metadata;
    Storage::Query fresh{Storage::Operation::NewTune};
    const auto new_id = host.IssueStorage();
    CHECK(!Storage::WriteQuery(host, packet, new_id, fresh));
    fresh.new_tune.front() = 0xab;
    CHECK(Storage::WriteQuery(host, packet, new_id, fresh));
    CHECK(Storage::Admit(device, packet.frame, decoded) == BinaryUsb::Result::Accepted);
    CHECK(decoded.new_tune == fresh.new_tune);
    CHECK(load.Begin(decoded, new_id, device.ReadyEpoch(), true));
    load_client.operation = Storage::Operation::NewTune;
    fixture.Ready();
    CHECK(load.Step(device, packet, load_reply, &load_client) == Storage::SendResult::Pending);
    fixture.Commit();
    CHECK(fixture.load->NewSessionPending());
    CHECK(load.Step(device, packet, load_reply, &load_client) == Storage::SendResult::Pending);
    CHECK_EQ(fixture.load->CheckpointNew(metadata), PatternFileResult::Ok);
    CHECK(load.Step(device, packet, load_reply, &load_client) == Storage::SendResult::Complete);
    CHECK(load_client.status == Storage::LoadStatus::Complete);
    CHECK_EQ(load_client.pattern, 1u);
    CHECK(host.FinishStorage(new_id));
    CHECK(DeviceSd::files.at("/My Folder/a_tune.btt").bytes == bytes);
}

#ifdef BTT_RAM_SESSION
TEST_CASE(BinaryRetainedInstrumentVisitUsesLoaderIdentityAndFencesLostKeep) {
    namespace Instrument = BinaryInstrument;
    using Instrument::Operation;
    Fixture f;
    CHECK(f.Begin());
    f.Ready();
    f.Commit();
    const auto tune = f.load->MusicalGeneration();
    const auto stable = f.load->StableId(0);
    if (!tune || !stable) { CHECK(false); return; }

    struct Owner {
        Fixture& f;
        const auto& Definitions() const { return f.definitions; }
        const auto& Bindings() const { return f.bindings; }
        void VisitReady(const LiveInstrumentVisit& visit) {
            f.producer.PinRollback(visit.OriginalBindings());
        }
        void VisitKept(bool changed) {
            if (changed) f.load->AcceptInstrumentEdit();
            f.producer.UnpinRollback();
        }
        unsigned EditTuning(LiveInstrumentVisit& visit, unsigned slot, SampleTuning tuning) {
            const auto outcome = EditSampleTuning(f.definitions, f.bindings, slot, tuning,
                [&](unsigned at, SampleTuning value) {
                    return f.control.OutputPlayer().MidiPlayer().SetSampleTuning(at, value);
                });
            if (!outcome) visit.MarkEdited(slot, false);
            return outcome;
        }
        bool Install(unsigned slot, const VariableRateSampleBinding* binding) {
            auto& player = f.control.OutputPlayer().MidiPlayer();
            return binding ? player.ReplaceLiveInstrumentBinding(*binding) : player.RemoveLiveInstrumentBinding(slot);
        }
        unsigned Restore(LiveInstrumentVisit& visit, unsigned slot) {
            return visit.Restore(slot, f.definitions, f.bindings,
                [&](unsigned at, const auto* binding) { return Install(at, binding); });
        }
        unsigned Replace(LiveInstrumentVisit& visit, const InstrumentDefineRequest& request) {
            VariableRateSampleBinding prepared;
            prepared.type = InstrumentType::Sample;
            prepared.sample_level_percent = 80;
            if (f.producer.PreparePath(request.resource, prepared.sample) != InstrumentAvailability::Ready)
                return 4;
            auto& player = f.control.OutputPlayer().MidiPlayer();
            const auto outcome = ReplaceInstrumentDefinition(f.definitions, f.bindings, request, prepared,
                true, [&](const auto& binding) { return player.ReplaceLiveInstrumentBinding(binding); });
            if (!outcome) {
                visit.MarkEdited(request.expected);
                f.producer.Publish(player);
            }
            return outcome;
        }
    } owner{f};
    BinaryUsb::Host host;
    BinaryUsb::BootId boot{};
    boot.back() = 3;
    BinaryUsb::Device device(boot);
    BinaryUsb::Control hello, response, probe, confirmed, unused;
    device.Connect();
    if (!host.Start(3, hello) || !device.Receive(hello.View(), response) ||
        !host.Receive(response.View(), probe) || !device.Receive(probe.View(), confirmed) ||
        !host.Receive(confirmed.View(), unused)) { CHECK(false); return; }
    const auto epoch = host.ReadyEpoch();
    LiveInstrumentVisit visit;
    Instrument::VisitScope scope;
    Instrument::MutationReceipt receipt;
    std::array<uint8_t, Bulk::kPayload> scratch{};
    Instrument::Packet packet{scratch.data()};
    auto apply = [&](const Instrument::VisitRequest& command, bool deliver = true) {
        const auto id = host.IssueInstrument();
        Instrument::VisitRequest admitted;
        if (!Instrument::WriteVisit(host, packet, id, command) ||
            Instrument::AdmitVisit(device, packet.frame, admitted) != BinaryUsb::Result::Accepted) {
            CHECK(false); return;
        }
        CHECK(receipt.Begin(host, id));
        const auto outcome = Instrument::ApplyRetainedVisit(scope, admitted, true, *f.load, visit, owner);
        CHECK(Instrument::WriteVisitResult(device, packet, id, epoch, admitted, outcome));
        CHECK(device.FinishInstrument(epoch, id));
        if (deliver) CHECK(receipt.Receive(host, packet.frame, command, command.tune, command.stable));
        else {
            receipt.Lose(host);
            CHECK(!receipt.Receive(host, packet.frame, command, command.tune, command.stable));
            CHECK(!host.FinishInstrument(id));
        }
    };
    const LiveInstrumentVisit::ProcessIdentity first{1,2,3,4}, second{1,2,3,5};
    const std::string original = f.definitions.At(0)->resource;
    DeviceSd::files["/Samples/b.wav"].bytes = Wav();
    Instrument::VisitRequest replacement{Operation::VisitReplace, tune, 1, stable, first};
    replacement.type = 1;
    replacement.path = "Samples/b.wav";
    apply({Operation::VisitBegin, tune, 1, 0, first});
    apply(replacement);
    CHECK_EQ(receipt.State(), Instrument::MutationOutcome::Applied);
    apply({Operation::VisitBegin, tune, 1, 0, second});
    CHECK_EQ(receipt.State(), Instrument::MutationOutcome::Rejected);
    apply({Operation::VisitRestore, tune, 1, stable, first});
    CHECK_EQ(receipt.State(), Instrument::MutationOutcome::Applied);
    CHECK_EQ(std::string(f.definitions.At(0)->resource), original);
    apply(replacement);
    CHECK(!visit.RollbackNext([&](unsigned slot) { return owner.Restore(visit, slot); }));
    CHECK(visit.RollbackNext([&](unsigned slot) { return owner.Restore(visit, slot); }));
    CHECK_EQ(std::string(f.definitions.At(0)->resource), original);
    apply({Operation::VisitBegin, tune, 2, 0, second});
    replacement.visit = 2;
    replacement.process = second;
    apply(replacement);
    apply({Operation::VisitKeep, tune, 2, 0, second}, false);
    CHECK_EQ(receipt.State(), Instrument::MutationOutcome::Unknown);
    CHECK_EQ(f.load->MusicalGeneration(), tune + 1);
    CHECK_EQ(f.load->StableId(0), stable);
    CHECK_EQ(std::string(f.definitions.At(0)->resource), "Samples/b.wav");
    apply({Operation::VisitBegin, tune, 3, 0, second});
    CHECK_EQ(receipt.State(), Instrument::MutationOutcome::Rejected);
    CHECK(!visit.Active());
}
#endif
