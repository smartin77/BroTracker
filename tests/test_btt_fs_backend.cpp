#include "test_framework.h"
#include <SD.h>
#include "fs_backend.h"
#include <cstdio>

namespace {
using namespace btt;
using namespace btt::prototype;
void Reset() {
    DeviceSd::files.clear();DeviceSd::fail_write=false;DeviceSd::fail_write_path.clear();DeviceSd::fail_close_path.clear();
    DeviceSd::fail_open_path.clear();DeviceSd::fail_exists_path.clear();
    DeviceSd::rejected_seeks=0;DeviceSd::rejected_offset=DeviceSd::rejected_size=0;
}
std::string Path(FsBackings::Token t) {
    char path[96];std::snprintf(path,sizeof(path),BTT_BACKING_DIRECTORY "/%08x-%u-%08x.btt",t.domain,t.slot,t.generation);return path;
}
TEST_CASE(SdFatFileContractRejectsWritableSeekAndTruncatePastEof) {
    Reset();FsFile file;CHECK(file.open(BTT_BACKING_DIRECTORY "/seek.btt",O_RDWR|O_CREAT|O_EXCL));
    CHECK(!file.seekSet(32));CHECK_EQ(file.size(),0u);CHECK(!file.truncate(32));CHECK_EQ(file.getError(),0u);
    CHECK(file.close());CHECK_EQ(DeviceSd::rejected_seeks,1u);
}
TEST_CASE(FsBackendRelocationGatesActualPinsAndPreservesTokenUntilExplicitDiscard) {
    Reset();DeviceSd::card_error=0;DeviceSd::fail_rename=0;
    FsBackend backend(true);FsBackings pool(backend);FsBackings::Output output;FsBackings::Token token;
    CHECK_EQ(pool.Create(output,token),Code::Ok);const uint8_t bytes[]={7,8,9};CHECK_EQ(output.write(0,bytes,3),3u);
    ReaderOwner owner;CHECK_EQ(output.Finish(owner),Code::Ok);const auto identity=owner->identity();
    const auto original=Path(token),destination=std::string(BTT_BACKING_DIRECTORY)+"/abcdef12-0-00000099.btt";
    CHECK_EQ(pool.BeginRelocation(token,destination.c_str()),Code::Ok);
    ReaderOwner rejected;CHECK_EQ(pool.Acquire(token,rejected),Code::Busy);
    CHECK_EQ(pool.Discard(token),Code::Busy);CHECK_EQ(pool.Retire(token),Code::Busy);
    FsBackings::Output blocked;FsBackings::Token unused;CHECK_EQ(pool.CreateFreshStep(blocked,unused),Code::Busy);
    CHECK_EQ(pool.RelocationStep(),Code::Busy);ReaderOwner independent=owner;owner.reset();
    uint8_t read[3];CHECK_EQ(independent->read(0,read,3),3u);CHECK(!std::memcmp(read,bytes,3));
    CHECK_EQ(pool.RelocationStep(),Code::Busy);independent.reset();
    CHECK_EQ(pool.RelocationStep(),Code::Busy);CHECK_EQ(pool.RelocationStep(),Code::Busy);
    CHECK_EQ(pool.RelocationStep(),Code::Ok);CHECK_EQ(pool.Acquire(token,rejected),Code::Busy);
    CHECK_EQ(pool.RelocationPin(owner),Code::Ok);CHECK_EQ(owner->identity(),identity);
    CHECK_EQ(owner->read(0,read,3),3u);CHECK(!std::memcmp(read,bytes,3));
    CHECK_EQ(pool.CompleteRelocation(),Code::Ok);CHECK(!DeviceSd::files.count(original));CHECK(DeviceSd::files.count(destination));
    CHECK_EQ(pool.Acquire(token,independent),Code::Ok);CHECK_EQ(independent->identity(),identity);
    owner.reset();independent.reset();CHECK_EQ(pool.Discard(token),Code::Ok);
    CHECK_EQ(pool.Acquire(token,rejected),Code::Stale);
    CHECK_EQ(pool.Create(output,unused),Code::Ok);CHECK(unused.generation!=token.generation);
    CHECK_EQ(pool.Acquire(token,rejected),Code::Stale);CHECK_EQ(output.Cancel(),Code::Ok);CHECK_EQ(pool.Discard(unused),Code::Ok);
}
TEST_CASE(FsBackendFillsWriteGapsAndResizeGrowthFromActualEof) {
    Reset();FsBackend backend(true);FsBackings pool(backend);FsBackings::Output output;FsBackings::Token token;
    CHECK_EQ(pool.Create(output,token),Code::Ok);uint8_t payload[24];for(unsigned i=0;i<24;++i)payload[i]=i+1;
    // Rewrite's first output is a directory entry at 32 into an empty file.
    CHECK_EQ(output.write(32,payload,sizeof(payload)),sizeof(payload));CHECK(output.resize(600));
    auto& bytes=DeviceSd::files[Path(token)].bytes;CHECK_EQ(bytes.size(),600u);
    for(unsigned i=0;i<600;++i)CHECK_EQ(bytes[i],i>=32 && i<56?payload[i-32]:0u);
    const uint8_t header[]={7,8,9};CHECK_EQ(output.write(4,header,3),3u);CHECK(output.resize(48));
    CHECK_EQ(bytes.size(),48u);CHECK_EQ(bytes[4],7u);CHECK_EQ(bytes[32],1u);
    ReaderOwner owner;CHECK_EQ(output.Finish(owner),Code::Ok);CHECK_EQ(owner->size(),48u);
    uint8_t reopened[48];CHECK_EQ(owner->read(0,reopened,sizeof(reopened)),sizeof(reopened));CHECK(!std::memcmp(reopened,bytes.data(),sizeof(reopened)));
    owner.reset();CHECK(pool.CanDestroy());CHECK_EQ(DeviceSd::rejected_seeks,0u);
}
TEST_CASE(FsBackendGrowthFailureRemainsRecordedAfterCheckedCloseWithoutLiveOwner) {
    Reset();FsBackend backend(true);FsBackings pool(backend);FsBackings::Output output;FsBackings::Token token;
    CHECK_EQ(pool.Create(output,token),Code::Ok);DeviceSd::fail_write=true;const uint8_t value=1;
    CHECK_EQ(output.write(32,&value,1),0u);CHECK_EQ(pool.Inspect(token),Code::Io);
    FsBackings::Resources state;CHECK(pool.InspectResources(token,state));CHECK(state.writer);CHECK(state.open);CHECK(state.poisoned);CHECK(!state.quarantined);
    DeviceSd::fail_write=false;CHECK_EQ(output.Cancel(),Code::Ok);
    CHECK(pool.InspectResources(token,state));CHECK_EQ(state.recorded,Code::Io);CHECK_EQ(state.refs,0u);
    CHECK(!state.writer);CHECK(!state.open);CHECK(!state.quarantined);CHECK(state.poisoned);CHECK(pool.CanDestroy());
    CHECK_EQ(pool.Inspect(token),Code::Io); // Snapshot/cleanup must not erase history.
}
TEST_CASE(FsBackendFreshNamesSkipOnlyPositiveOccupancyAndBoundExhaustion) {
    Reset();FsBackend backend(true);FsBackings pool(backend);FsBackings::Output output;FsBackings::Token token;
    CHECK_EQ(pool.Create(output,token),Code::Ok);const auto domain=token.domain;
    CHECK_EQ(output.Cancel(),Code::Ok);CHECK_EQ(pool.Discard(token),Code::Ok);
    for(unsigned n=2;n<2+FsBackings::kFreshAttempts;++n)
        DeviceSd::files[Path({domain,n,0})].bytes={9,8,7};
    const auto opens=DeviceSd::open_calls,removes=DeviceSd::removed;
    CHECK_EQ(pool.CreateFresh(output,token),Code::NamespaceExhausted);
    CHECK_EQ(DeviceSd::open_calls,opens);CHECK_EQ(DeviceSd::removed,removes);CHECK(!output.identity());
    for(const auto& file:DeviceSd::files)CHECK(file.second.bytes==std::vector<uint8_t>({9,8,7}));
    CHECK_EQ(pool.CreateFresh(output,token),Code::Ok);
    CHECK_EQ(token.generation,2+FsBackings::kFreshAttempts);
    CHECK_EQ(pool.CreateFresh(output,token),Code::Busy); // Existing writer stays owned.
    token=output.token();CHECK_EQ(output.Cancel(),Code::Ok);CHECK_EQ(pool.Discard(token),Code::Ok);
}
TEST_CASE(FsBackendFreshUnknownProbeAndFailedExclusiveCreateAreIoNotExhaustion) {
    for(unsigned fault=0;fault<3;++fault) {
        Reset();FsBackend backend(true);FsBackings pool(backend);FsBackings::Output output;FsBackings::Token token;
        CHECK_EQ(pool.Create(output,token),Code::Ok);const auto domain=token.domain;
        CHECK_EQ(output.Cancel(),Code::Ok);CHECK_EQ(pool.Discard(token),Code::Ok);
        const auto path=Path({domain,2,0});
        if(fault!=0) {DeviceSd::files[path].bytes={1,2,3};DeviceSd::fail_exists_path=path;}
        if(fault!=1)DeviceSd::fail_open_path=path;
        const auto creates=DeviceSd::created,removes=DeviceSd::removed,opens=DeviceSd::open_calls;
        CHECK_EQ(pool.CreateFresh(output,token),Code::Io);
        CHECK_EQ(DeviceSd::created,creates);CHECK_EQ(DeviceSd::removed,removes);
        CHECK_EQ(DeviceSd::open_calls,opens+1);CHECK(!output.identity());CHECK(pool.CanDestroy());
        if(fault)CHECK(DeviceSd::files[path].bytes==std::vector<uint8_t>({1,2,3}));
    }
    Reset();FsBackend unavailable(false);FsBackings pool(unavailable);FsBackings::Output output;FsBackings::Token token;
    CHECK_EQ(pool.CreateFresh(output,token),Code::Io);CHECK(DeviceSd::files.empty());
}
TEST_CASE(FsBackendFreshCollisionLeavesExistingImmutablePinsAndCleanupIntact) {
    Reset();FsBackend backend(true);FsBackings pool(backend);FsBackings::Output output;FsBackings::Token active,next;
    CHECK_EQ(pool.CreateFresh(output,active),Code::Ok);const uint8_t bytes[]={4,5,6};
    CHECK_EQ(output.write(0,bytes,3),3u);ReaderOwner pin;CHECK_EQ(output.Finish(pin),Code::Ok);
    const auto occupied=Path({active.domain,2,1});DeviceSd::files[occupied].bytes={7,8,9};
    CHECK_EQ(pool.CreateFreshStep(output,next),Code::Occupied);CHECK(!pool.Identity(next));
    uint8_t got[3];CHECK_EQ(pin->read(0,got,3),3u);CHECK(!std::memcmp(bytes,got,3));
    CHECK_EQ(pool.Discard(active),Code::Busy);CHECK_EQ(pool.CreateFresh(output,next),Code::Ok);
    CHECK_EQ(output.Cancel(),Code::Ok);CHECK_EQ(pool.Discard(next),Code::Ok);
    DeviceSd::fail_close_path=Path(active);pin.reset();FsBackings::Resources state;
    CHECK(pool.InspectResources(active,state));CHECK(state.quarantined);CHECK(!pool.CanDestroy());
    CHECK_EQ(pool.Discard(active),Code::Io);CHECK(DeviceSd::files.count(occupied));
    DeviceSd::fail_close_path.clear();CHECK_EQ(pool.Discard(active),Code::Ok);
    CHECK(DeviceSd::files[occupied].bytes==std::vector<uint8_t>({7,8,9}));
}
TEST_CASE(FsBackendSweepBorrowedSlotNeverIssuesGenerationZeroOwnership) {
    Reset();DeviceSd::files[BTT_BACKING_DIRECTORY].directory=true;
    FsBackend backend(true);FsBackings pool(backend);FsBackings::Output output;FsBackings::Token token;
    CHECK_EQ(pool.CreateFresh(output,token),Code::Ok);const uint8_t bytes[]={1,2,3};
    CHECK_EQ(output.write(0,bytes,3),3u);ReaderOwner pin;CHECK_EQ(output.Finish(pin),Code::Ok);
    FsFile directory;CHECK(directory.open(BTT_BACKING_DIRECTORY,O_RDONLY));char name[512];
    pool.StartSweep();CHECK_EQ(pool.SweepStep(directory,name,sizeof(name)),Code::Busy);
    CHECK(pool.SweepHandlePending());FsBackings::Token invalid{token.domain,0,1};
    CHECK(!pool.Identity(invalid));ReaderOwner rejected;CHECK_EQ(pool.Acquire(invalid,rejected),Code::Stale);
    CHECK_EQ(pool.Discard(invalid),Code::Stale);CHECK_EQ(pool.Retire(invalid),Code::Stale);
    CHECK_EQ(pool.SweepStep(directory,name,sizeof(name)),Code::Busy);
    CHECK_EQ(pool.SweepStep(directory,name,sizeof(name)),Code::Ok);CHECK_EQ(pool.SweepKept(),1u);
    CHECK(directory.close());CHECK(DeviceSd::files[Path(token)].bytes==std::vector<uint8_t>({1,2,3}));
    pin.reset();CHECK_EQ(pool.Discard(token),Code::Ok);
}
}
