#include "test_framework.h"
#include "named_save_record_storage.h"
#include <cstring>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>
#include <iostream>

namespace {bool count_allocations=false;unsigned allocations=0;}
void* operator new(std::size_t n){if(count_allocations && !DeviceSd::allocation_scope)++allocations;if(auto* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t n){return ::operator new(n);}
void operator delete(void* p)noexcept{std::free(p);}
void operator delete[](void* p)noexcept{std::free(p);}
void operator delete(void* p,std::size_t)noexcept{std::free(p);}
void operator delete[](void* p,std::size_t)noexcept{std::free(p);}
namespace {
using namespace btt::named_record;
constexpr auto canonical="/RecordTest/slot",candidate="/RecordTest/slot.candidate",previous="/RecordTest/slot.previous";
Record Fixture(){
    Record r;r.sequence=1;r.request=7;r.revision=9;r.length=4096;r.raw=123;r.btt=456;
    r.transaction[0]=1;r.boot[0]=2;r.media[0]=3;std::strcpy(r.target.data(),"Tunes/test.btt");
    std::strcpy(r.source.data(),"/BroTracker/.btt-load/01234567-1-00000001.btt");return r;
}
std::vector<uint8_t> Bytes(const Record& r){std::vector<uint8_t>b(512);CHECK(Encode(r,b.data(),b.size()));return b;}
void Reset(){
    DeviceSd::files.clear();DeviceSd::files["/RecordTest"].directory=true;
    DeviceSd::files["/RecordTest/unrelated"].bytes={1,2,3};DeviceSd::files["/Music/owner.btt"].bytes={4,5,6};
    DeviceSd::fail_write=false;DeviceSd::fail_write_path.clear();DeviceSd::fail_sync_path.clear();DeviceSd::fail_close_path.clear();
    DeviceSd::fail_read_path.clear();DeviceSd::fail_open_path.clear();DeviceSd::fail_exists_path.clear();DeviceSd::fail_remove_path.clear();
    DeviceSd::card_error=0;DeviceSd::short_read=DeviceSd::short_write=0;DeviceSd::max_file_bytes=SIZE_MAX;
    DeviceSd::fail_rename=DeviceSd::fail_rename_second=DeviceSd::rename_calls=0;DeviceSd::read_open_hook={};DeviceSd::close_failure_closes_inner=false;
}
void Unrelated(){CHECK(DeviceSd::files["/RecordTest/unrelated"].bytes==std::vector<uint8_t>({1,2,3}));CHECK(DeviceSd::files["/Music/owner.btt"].bytes==std::vector<uint8_t>({4,5,6}));}
void NoOpen(){for(const auto& f:DeviceSd::files)CHECK_EQ(f.second.opens,0u);}
SlotResult ReadUnchanged(FsSlot& slot,SlotScratch& work){
    auto out=Fixture();out.sequence=333;std::array<uint8_t,sizeof(Record)> before{};std::memcpy(before.data(),&out,sizeof(out));
    const auto result=slot.Read(out,work,true);CHECK(std::memcmp(before.data(),&out,sizeof(out))==0);return result;
}
}
TEST_CASE(NamedRecordStorage_create_update_fresh_instance_and_exact_bytes){
    Reset();SlotScratch work;auto r=Fixture();const auto initial=Bytes(r);
    {
        FsSlot slot(canonical);CHECK_EQ(ReadUnchanged(slot,work).status,SlotStatus::Absent);
        CHECK_EQ(slot.Update(r,work,true).status,SlotStatus::Valid);CHECK_EQ(DeviceSd::files[canonical].bytes,initial);
        r.sequence=2;r.state=State::CandidateReady;CHECK_EQ(slot.Update(r,work,true).status,SlotStatus::Valid);
        CHECK_EQ(DeviceSd::files[canonical].bytes,Bytes(r));CHECK(!DeviceSd::files.count(candidate));CHECK(!DeviceSd::files.count(previous));CHECK(slot.CanDestroy());
    }
    FsSlot fresh(canonical);Record out;CHECK_EQ(fresh.Read(out,work,true).status,SlotStatus::Valid);CHECK_EQ(out.sequence,2u);
    CHECK_EQ(Bytes(out),Bytes(r));r.sequence=3;r.state=State::PromoteArmed;CHECK_EQ(fresh.Update(r,work,true).status,SlotStatus::Valid);
    FsSlot alias("/recordtest/SLOT");CHECK_EQ(alias.Read(out,work,true).status,SlotStatus::Valid);CHECK_EQ(out.sequence,3u);
    Unrelated();NoOpen();
}
TEST_CASE(NamedRecordStorage_immutable_transaction_facts_and_sequence_reject_without_writes){
    for(unsigned field=0;field<15;++field){
        Reset();SlotScratch work;FsSlot slot(canonical);auto old=Fixture();CHECK_EQ(slot.Update(old,work,true).status,SlotStatus::Valid);
        auto next=old;next.sequence=2;next.state=State::CandidateReady;
        switch(field){
        case 0:next.transaction[0]^=1;break;case 1:next.boot[0]^=1;break;case 2:next.media[0]^=1;break;
        case 3:++next.request;break;case 4:++next.revision;break;case 5:++next.length;break;case 6:++next.raw;break;case 7:++next.btt;break;
        case 8:std::strcpy(next.target.data(),"Tunes/else.btt");break;
        case 9:next.source[21]='9';break;
        case 10:next.flags=1;next.base_length=32;break;
        case 11:next.sequence=1;break;case 12:next.sequence=0;break;
        case 13:next.flags=2;break;case 14:next.target[0]=0;break;
        }
        const auto writes=DeviceSd::write_calls,renames=DeviceSd::rename_calls,removed=DeviceSd::removed;
        const auto result=slot.Update(next,work,true);CHECK(result.status==SlotStatus::Conflict || result.status==SlotStatus::Rejected);
        CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::rename_calls,renames);CHECK_EQ(DeviceSd::removed,removed);CHECK_EQ(DeviceSd::files[canonical].bytes,Bytes(old));
        Unrelated();NoOpen();
    }
}
TEST_CASE(NamedRecordStorage_corrupt_conflicting_copies_are_never_selected_or_repaired){
    for(unsigned scenario=0;scenario<8;++scenario){
        Reset();SlotScratch work;const auto r=Fixture();const auto bytes=Bytes(r);
        if(scenario!=0)DeviceSd::files[canonical].bytes=bytes;
        if(scenario<=1)DeviceSd::files[previous].bytes=bytes;
        if(scenario==2)DeviceSd::files[candidate].bytes=bytes;
        if(scenario==3)DeviceSd::files[canonical].bytes.resize(12);
        if(scenario==4)DeviceSd::files[canonical].bytes[300]^=1;
        if(scenario==5)DeviceSd::files[canonical].directory=true;
        if(scenario==6)DeviceSd::files[candidate].bytes={};
        if(scenario==7){auto other=r;other.transaction[0]=99;DeviceSd::files[previous].bytes=Bytes(other);}
        const auto files=DeviceSd::files;const auto writes=DeviceSd::write_calls,renames=DeviceSd::rename_calls,removed=DeviceSd::removed;
        FsSlot slot(canonical);const auto result=ReadUnchanged(slot,work);
        CHECK(result.status==SlotStatus::Corrupt || result.status==SlotStatus::Conflict);
        if(scenario==0)CHECK_EQ(result.valid,4u);
        auto next=r;next.sequence=2;CHECK(slot.Update(next,work,true).status!=SlotStatus::Valid);
        for(const auto& f:files){CHECK_EQ(DeviceSd::files[f.first].bytes,f.second.bytes);CHECK_EQ(DeviceSd::files[f.first].directory,f.second.directory);}
        CHECK_EQ(DeviceSd::write_calls,writes);CHECK_EQ(DeviceSd::rename_calls,renames);CHECK_EQ(DeviceSd::removed,removed);Unrelated();NoOpen();
    }
}
TEST_CASE(NamedRecordStorage_io_never_absence_and_failed_close_requires_explicit_handle_release){
    for(unsigned fault=0;fault<9;++fault){
        Reset();SlotScratch work;FsSlot slot(canonical);DeviceSd::files[canonical].bytes=Bytes(Fixture());
        if(fault<3)DeviceSd::fail_exists_path=fault==0?canonical:fault==1?candidate:previous;
        if(fault==3)DeviceSd::fail_open_path=canonical;
        if(fault==4)DeviceSd::fail_read_path=canonical;
        if(fault==5)DeviceSd::short_read=8;
        if(fault>=6){DeviceSd::fail_close_path=fault==8?"/RecordTest":canonical;DeviceSd::close_failure_closes_inner=fault==7;}
        const auto result=ReadUnchanged(slot,work);CHECK_EQ(result.status,SlotStatus::Io);
        if(fault>=6){CHECK(!slot.CanDestroy());Record unused;CHECK_EQ(slot.Read(unused,work,true).status,SlotStatus::Io);}
        DeviceSd::fail_close_path.clear();DeviceSd::fail_exists_path.clear();DeviceSd::card_error=0;CHECK(slot.CloseHandle(true));CHECK(slot.CanDestroy());Unrelated();NoOpen();
    }
    for(const char* missing:{canonical,candidate,previous}){Reset();SlotScratch work;FsSlot slot(canonical);DeviceSd::fail_exists_path=missing;
        CHECK_EQ(ReadUnchanged(slot,work).status,SlotStatus::Io);DeviceSd::fail_exists_path.clear();DeviceSd::card_error=0;}
}
TEST_CASE(NamedRecordStorage_write_sync_close_rename_remove_faults_preserve_prior_valid_evidence){
    for(unsigned fault=0;fault<15;++fault){
        Reset();SlotScratch work;auto old=Fixture(),next=old;next.sequence=2;next.state=State::CandidateReady;
        const auto old_bytes=Bytes(old);DeviceSd::files[canonical].bytes=old_bytes;FsSlot slot(canonical);
        if(fault==0)DeviceSd::fail_open_path=candidate;
        if(fault==1)DeviceSd::fail_write_path=candidate;
        if(fault==2)DeviceSd::short_write=32;
        if(fault==3)DeviceSd::fail_sync_path=candidate;
        if(fault==4 || fault==5){DeviceSd::fail_close_path=candidate;DeviceSd::close_failure_closes_inner=fault==5;}
        if(fault==6)DeviceSd::fail_read_path=candidate;
        if(fault==7)DeviceSd::fail_rename=1;
        if(fault==8)DeviceSd::fail_rename=2;
        if(fault==9)DeviceSd::fail_remove_path=previous;
        if(fault==10)DeviceSd::read_open_hook=[](const std::string& p){if(p==canonical && DeviceSd::rename_calls>=2)DeviceSd::fail_read_path=canonical;};
        if(fault==11)DeviceSd::read_open_hook=[](const std::string& p){if(p==candidate && DeviceSd::files[p].bytes.size()==512)DeviceSd::files[p].bytes[300]^=1;};
        if(fault==12 || fault==13){auto other=next;other.sequence=33;const auto wrong=Bytes(other);
            DeviceSd::read_open_hook=[fault,wrong](const std::string& p){if((fault==12 && p==candidate)||(fault==13 && p==canonical && DeviceSd::rename_calls>=2))DeviceSd::files[p].bytes=wrong;};}
        if(fault==14)DeviceSd::read_open_hook=[](const std::string& p){if(p==canonical && DeviceSd::rename_calls>=2)DeviceSd::fail_close_path=canonical;};
        const auto result=slot.Update(next,work,true);CHECK(result.status!=SlotStatus::Valid);CHECK(result.status!=SlotStatus::Absent);
        const auto c=DeviceSd::files.find(canonical),p=DeviceSd::files.find(previous);
        CHECK((c!=DeviceSd::files.end() && c->second.bytes==old_bytes)||(p!=DeviceSd::files.end() && p->second.bytes==old_bytes));
        DeviceSd::fail_close_path.clear();CHECK(slot.CloseHandle(true));CHECK(slot.CanDestroy());Unrelated();NoOpen();
        // Fresh owner observes remaining copies, never automatically repairs.
        DeviceSd::fail_read_path.clear();DeviceSd::read_open_hook={};DeviceSd::short_read=0;
        FsSlot fresh(canonical);Record readback;const auto state=fresh.Read(readback,work,true).status;
        CHECK(state==SlotStatus::Valid || state==SlotStatus::Corrupt || state==SlotStatus::Conflict);
        CHECK(fresh.CanDestroy());
    }
}
TEST_CASE(NamedRecordStorage_new_slot_failures_keep_evidence_and_unrelated_files){
    for(unsigned fault=0;fault<5;++fault){
        Reset();SlotScratch work;FsSlot slot(canonical);
        if(fault==0)DeviceSd::fail_write=true;
        if(fault==1)DeviceSd::fail_sync_path=candidate;
        if(fault==2)DeviceSd::fail_close_path=candidate;
        if(fault==3)DeviceSd::fail_rename=1;
        if(fault==4)DeviceSd::read_open_hook=[](const std::string& p){if(p==canonical)DeviceSd::fail_read_path=canonical;};
        CHECK(slot.Update(Fixture(),work,true).status!=SlotStatus::Valid);
        CHECK(DeviceSd::files.count(candidate)||DeviceSd::files.count(canonical));
        DeviceSd::fail_close_path.clear();CHECK(slot.CloseHandle(true));Unrelated();NoOpen();
    }
}
TEST_CASE(NamedRecordStorage_rechecks_preimage_and_siblings_without_deleting_new_evidence){
    for(bool sibling:{false,true}){
        Reset();SlotScratch work;auto old=Fixture(),next=old;next.sequence=2;DeviceSd::files[canonical].bytes=Bytes(old);
        auto changed=old;changed.sequence=33;const auto changed_bytes=Bytes(changed);
        DeviceSd::read_open_hook=[&](const std::string& p){if(p==candidate){if(sibling)DeviceSd::files[previous].bytes=changed_bytes;else DeviceSd::files[canonical].bytes=changed_bytes;}};
        FsSlot slot(canonical);CHECK_EQ(slot.Update(next,work,true).status,SlotStatus::Conflict);
        CHECK_EQ(DeviceSd::files[sibling?previous:canonical].bytes,changed_bytes);CHECK_EQ(DeviceSd::rename_calls,0u);CHECK(DeviceSd::files.count(candidate));
        DeviceSd::read_open_hook={};Unrelated();NoOpen();
    }
    Reset();SlotScratch work;auto old=Fixture(),next=old,foreign=old;next.sequence=2;foreign.transaction[0]=99;
    const auto foreign_bytes=Bytes(foreign);DeviceSd::files[canonical].bytes=Bytes(old);
    const auto removed=DeviceSd::removed;
    DeviceSd::read_open_hook=[&](const std::string& p){if(p==canonical && DeviceSd::rename_calls>=2)DeviceSd::files[previous].bytes=foreign_bytes;};
    FsSlot slot(canonical);CHECK_EQ(slot.Update(next,work,true).status,SlotStatus::Conflict);
    CHECK_EQ(DeviceSd::files[previous].bytes,foreign_bytes);CHECK_EQ(DeviceSd::removed,removed);DeviceSd::read_open_hook={};Unrelated();NoOpen();
}
TEST_CASE(NamedRecordStorage_no_heap_no_directory_creation_and_admission){
    Reset();SlotScratch work;FsSlot slot(canonical);Record out;const auto r=Fixture();
    const auto before=DeviceSd::files;CHECK_EQ(slot.Update(r,work,false).status,SlotStatus::Busy);CHECK_EQ(slot.Read(out,work,false).status,SlotStatus::Busy);
    CHECK(BroTracker::SdAccess::AcquireWrite());CHECK_EQ(slot.Read(out,work,true).status,SlotStatus::Busy);BroTracker::SdAccess::ReleaseWrite();
    allocations=0;count_allocations=true;const auto written=slot.Update(r,work,true);const auto read=slot.Read(out,work,true);count_allocations=false;
    CHECK_EQ(written.status,SlotStatus::Valid);CHECK_EQ(read.status,SlotStatus::Valid);CHECK_EQ(allocations,0u);
    CHECK_EQ(DeviceSd::begin_calls,0u);Unrelated();NoOpen();
    FsSlot bad("../bad");CHECK_EQ(bad.Update(r,work,true).status,SlotStatus::Rejected);
    FsSlot missing("/Missing/slot");CHECK_EQ(missing.Update(r,work,true).status,SlotStatus::Io);CHECK(!DeviceSd::files.count("/Missing"));
    std::cout<<"Native FsSlot="<<sizeof(FsSlot)<<" Scratch="<<sizeof(SlotScratch)<<" Record="<<sizeof(Record)<<'\n';
}
