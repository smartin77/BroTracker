#include "test_framework.h"
#include "btt_pattern_layout.h" // Fixture encoding only, never validation.
#include "ui/btt_working_tune.h"
#include "ui/btt_candidate.h"
#include "temporary_directory.h"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <new>
#include <thread>

// Allocation failures are scoped to synchronous model operations, never the
// export validation worker. Production has no fault switches or filesystem IO.
static long fail_after=-1;
void* operator new(size_t n) {
    if(fail_after==0)throw std::bad_alloc();
    if(fail_after>0)--fail_after;
    if(auto* p=std::malloc(n?n:1))return p;
    throw std::bad_alloc();
}
void* operator new[](size_t n){return ::operator new(n);}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete[](void* p) noexcept {std::free(p);}
void operator delete(void* p,size_t) noexcept {std::free(p);}
void operator delete[](void* p,size_t) noexcept {std::free(p);}

namespace {
using namespace BroTracker;
using btt::Result;
namespace f=btt_layout;
std::filesystem::path artifact_root;
const char* boot="123456789abcdef0123456789abcdef0";
void Require(bool value) {CHECK(value);if(!value)throw std::runtime_error("Fixture precondition failed");}

std::vector<f::Section> Sections(unsigned patterns=3,unsigned optional=512,unsigned codec=4) {
    std::vector<uint8_t> tune,order,ord,sample,unknown;
    f::Tlv(tune,1,4,std::vector<uint8_t>(16,7));f::Tlv(tune,2,5,{'H','o','s','t'});
    f::Scalar(tune,3,4,12500);f::Scalar(tune,4,1,8);
    f::Scalar(tune,5,4,90000);f::Scalar(tune,6,4,100000);
    f::Tlv(tune,700,99,{0,255,33},false);
    for(unsigned id:{17,9001,17,503,9001})f::Put(order,id,4);
    f::Tlv(ord,1,6,order);f::Tlv(ord,701,99,{3,4,5},false);
    f::Scalar(sample,1,2,1);std::vector<uint8_t> path{0};
    for(char c:std::string("Samples/missing.wav"))path.push_back(uint8_t(c));
    f::Tlv(sample,2,6,path,false);f::Scalar(sample,3,2,0,false); // unsupported saved root
    f::Scalar(sample,4,2,199,false);f::Tlv(sample,702,99,{6,7},false);
    f::Scalar(unknown,1,2,999);f::Tlv(unknown,2,99,{8,0,9},false);
    f::Tlv(unknown,703,99,{0,255},false);
    std::vector<f::Section> sections{{"TUNE",0,tune},{"ORDR",0,ord},
        {"INST",7001,sample},{"INST",88003,unknown}};
    for(unsigned i=0;i<patterns;++i) {
        const auto id=i==0?17u:i==1?9001u:i==2?503u:10000u+i;
        f::Pattern p;p.Clear(64);f::Cell c;
        c.note=uint8_t(60+i%12);c.instrument=7001;c.fx={17,65535,42};c.values={0,255,2};p.Put(1,c);
        c.note=254;c.timing=1;c.instrument=7999;p.Put(2,c); // missing definition retained
        std::vector<uint8_t> bytes;Require(f::Encode(p,codec,bytes));
        f::Tlv(bytes,704,99,{uint8_t(i),0,255},false);
        sections.push_back({"PATT",id,bytes});
    }
    sections.push_back({"XTRA",501,std::vector<uint8_t>(optional,0x5a),0});
    return sections;
}
struct Bytes final:btt::Reader {
    std::vector<uint8_t> bytes;
    bool fail=false;
    explicit Bytes(std::vector<uint8_t> b):bytes(std::move(b)){}
    uint32_t size() const override {return uint32_t(bytes.size());}
    const void* identity() const override {return this;}
    unsigned read(uint32_t at,void* p,unsigned n) const override {
        if(fail || at>bytes.size() || n>bytes.size()-at)return 0;
        std::memcpy(p,bytes.data()+at,n);return n;
    }
};
std::vector<uint8_t> All(const btt::ReaderOwner& reader) {
    Require(bool(reader));std::vector<uint8_t> bytes(reader->size());
    for(unsigned at=0;at<bytes.size();) {
        const auto n=std::min<unsigned>(512,unsigned(bytes.size()-at));
        Require(reader->read(at,bytes.data()+at,n)==n);at+=n;
    }
    return bytes;
}
// Drive the real host receiver's existing BEGIN/DATA/validation/END boundary.
// This peer supplies file bytes only; no firmware or device model is linked.
void Export(BttCandidateReceiver& receiver,const std::filesystem::path& root,const std::vector<uint8_t>& bytes,unsigned id=1) {
    Require(receiver.Begin(root,id,boot,0));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(receiver.Active() && std::chrono::steady_clock::now()<deadline) {
        receiver.Tick(1);char line[256];const auto n=receiver.Command(line,sizeof(line),1);
        if(!n){std::this_thread::yield();continue;}
        BttExportRequest request;
        Require(ParseBttExportRequest(std::string_view(line,n-1),request));
        const auto prefix=" 1 "+std::to_string(request.id)+" 7 ";std::string reply;
        if(request.verb==BttExportVerb::Begin)
            reply="BTBTT1 EXPORTBEGIN"+prefix+std::to_string(bytes.size())+" "+std::to_string(f::Get(bytes.data()+20,4))+" "+boot;
        else if(request.verb==BttExportVerb::Next) {
            const auto take=std::min<unsigned>(64,unsigned(bytes.size())-request.offset);
            std::vector<uint8_t> chunk(bytes.begin()+request.offset,bytes.begin()+request.offset+take);
            std::string hex;for(auto b:chunk){hex+="0123456789abcdef"[b>>4];hex+="0123456789abcdef"[b&15];}
            reply="BTBTT1 EXPORTDATA"+prefix+std::to_string(request.offset)+" "+std::to_string(take)+" "+std::to_string(f::Crc(chunk))+" "+hex;
        } else if(request.verb==BttExportVerb::End)
            reply="BTBTT1 EXPORTDONE"+prefix+std::to_string(bytes.size())+" "+std::to_string(f::Get(bytes.data()+20,4));
        else throw std::runtime_error("Unexpected export cancellation: "+receiver.Status());
        Require(receiver.Response(reply+" "+request.nonce,1));
    }
    Require(!receiver.Active());Require(bool(receiver.Candidate()));
}
void Adopt(BttWorkingTune& model,const std::vector<uint8_t>& bytes) {
    TemporaryTestDirectory directory;BttCandidateReceiver receiver;
    Export(receiver,directory.Path(),bytes);
    Require(model.AdoptCandidate(receiver.Candidate())==Result::Ok);
    receiver.Disconnect(); // Neither this nor receiver/directory destruction owns RAM.
}
std::vector<uint8_t> Section(const btt::Document& d,const char* type,uint32_t id) {
    const auto* e=btt::Find(d,type,id);Require(e!=nullptr);
    const auto bytes=All(d.backing);
    return {bytes.begin()+e->offset,bytes.begin()+e->offset+e->length};
}
void SameCell(const btt::Cell& a,const btt::Cell& b) {
    CHECK_EQ(a.note,b.note);CHECK_EQ(a.timing,b.timing);CHECK_EQ(a.instrument,b.instrument);
    CHECK_EQ(a.fx,b.fx);CHECK_EQ(a.values,b.values);
}
TEST_CASE(PreparedSampleEditCommitsWithoutReplacingConcurrentPatternEdits) {
    const auto sections=Sections();
    BttWorkingTune model;
    Adopt(model,f::Envelope(sections));
    const auto revision=model.Revision();
    BttWorkingTune::PreparedSampleEdit replacement,stale;
    Require(model.PrepareSampleEdit(7001,"Samples/another.wav",replacement)==Result::Ok);
    Require(model.PrepareSampleEdit(7001,"Samples/stale.wav",stale)==Result::Ok);
    CHECK_EQ(model.Revision(),revision);
    BttWorkingSnapshot before,after;
    Require(model.Snapshot(before)==Result::Ok);
    CHECK_EQ(Section(before.Document(),"INST",7001),sections[2].bytes);
    Require(model.EditCell(17,0,1,71,7001,0)==Result::Ok);
    Require(model.CommitSampleEdit(std::move(replacement))==Result::Ok);
    CHECK_EQ(model.Revision(),revision+2);
    CHECK_EQ(model.CommitSampleEdit(std::move(stale)),Result::Backing);
    Require(model.Snapshot(after)==Result::Ok);
    btt::SavedInstrument instrument;
    btt::Workspace work;
    Require(btt::InspectInstrument(after.Document(),7001,instrument,work)==Result::Ok);
    const auto bytes=All(after.Document().backing);
    CHECK_EQ(std::string(bytes.begin()+instrument.resource_offset+1,
                         bytes.begin()+instrument.resource_offset+instrument.resource_length),
             std::string("Samples/another.wav"));
    CHECK_EQ(Section(after.Document(),"INST",88003),sections[3].bytes);
    CHECK_EQ(Section(after.Document(),"ORDR",0),sections[1].bytes);
    btt::Pattern pattern;
    Require(btt::Materialize(after.Document(),17,pattern,work)==Result::Ok);
    CHECK_EQ(pattern.At(1).note,71);
    CHECK_EQ(pattern.At(1).instrument,7001u);
}
TEST_CASE(InstrumentVisitStagingIsInvisibleToSnapshotsUntilKeep) {
    const auto sections=Sections();
    BttWorkingTune model;
    Adopt(model,f::Envelope(sections));
    const auto revision=model.Revision();
    BttWorkingTune::PreparedSampleEdit first, latest;
    Require(model.PrepareSampleEdit(7001,"Samples/first.wav",first)==Result::Ok);
    Require(model.PrepareSampleEdit(7001,"Samples/kept.wav",latest,&first)==Result::Ok);
    BttWorkingSnapshot snapshot;
    Require(model.Snapshot(snapshot)==Result::Ok);
    CHECK_EQ(Section(snapshot.Document(),"INST",7001),sections[2].bytes);
    CHECK_EQ(model.Revision(),revision);
    first={}; // Losing an unconfirmed candidate cannot change the confirmed model.
    Require(model.CommitSampleEdit(std::move(latest))==Result::Ok);
    CHECK_EQ(model.Revision(),revision+1);
    Require(model.Snapshot(snapshot)==Result::Ok);
    const auto definition=Section(snapshot.Document(),"INST",7001);
    const std::string path="Samples/kept.wav";
    CHECK(std::search(definition.begin(),definition.end(),path.begin(),path.end())!=definition.end());
}
TEST_CASE(OwnerTuneSampleReplacementSurvivesSnapshotAndReload) {
    struct Replay {const char* variable;const char* original;};
    for(const auto& replay:{
        Replay{"BROTRACKER_TEST_JOES04","BroTracker/Mod/Joes04/sample5.wav"},
        Replay{"BROTRACKER_TEST_THEME","Samples/Wav-LQ/Acid/303-02_a.wav"}
    }) {
        const auto* path=std::getenv(replay.variable);
        if(!path)continue;
        std::ifstream input(path,std::ios::binary);
        Require(bool(input));
        auto source=std::make_shared<Bytes>(std::vector<uint8_t>{
            std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()});
        BttWorkingTune model;
        Require(model.AdoptCandidate(source)==Result::Ok);
        auto saved_path=[](const btt::SavedInstrument& instrument,const btt::Reader& reader) {
            std::string value(instrument.resource_length-1,'\0');
            Require(reader.read(instrument.resource_offset+1,value.data(),unsigned(value.size()))==value.size());
            return value;
        };
        uint32_t id=0;
        for(const auto stable:model.InstrumentIds()) {
            btt::SavedInstrument instrument;
            Require(model.ReadInstrument(stable,instrument)==Result::Ok);
            if(instrument.type==1 && instrument.resource_encoding==6 && instrument.resource_length>1 &&
               saved_path(instrument,*source)==replay.original){id=stable;break;}
        }
        Require(id!=0);
        BttWorkingTune::PreparedSampleEdit replacement;
        const char* new_path="Samples/replacement fixture.wav";
        Require(model.PrepareSampleEdit(id,new_path,replacement)==Result::Ok);
        Require(model.CommitSampleEdit(std::move(replacement))==Result::Ok);
        BttWorkingSnapshot snapshot;
        Require(model.Snapshot(snapshot)==Result::Ok);
        BttWorkingTune reloaded;
        Require(reloaded.AdoptCandidate(snapshot.Document().backing)==Result::Ok);
        CHECK_EQ(reloaded.InstrumentIds(),model.InstrumentIds());
        CHECK_EQ(reloaded.Order(),model.Order());
        CHECK_EQ(reloaded.PatternIds(),model.PatternIds());
        btt::SavedInstrument instrument;
        Require(reloaded.ReadInstrument(id,instrument)==Result::Ok);
        CHECK_EQ(saved_path(instrument,*snapshot.Document().backing),new_path);
        for(const auto& entry:snapshot.Document().entries) {
            if(!entry.length || (entry.id==id && !std::memcmp(entry.type,"INST",4)))continue;
            const char type[]{entry.type[0],entry.type[1],entry.type[2],entry.type[3],0};
            std::vector<uint8_t> original,updated;
            Require(model.OriginalSection(type,entry.id,original)==Result::Ok);
            Require(reloaded.OriginalSection(type,entry.id,updated)==Result::Ok);
            CHECK_EQ(original,updated);
        }
    }
}
void CheckEdited(const BttWorkingSnapshot& snapshot,const std::vector<f::Section>& original) {
    btt::Document reread;btt::Workspace work;
    Require(btt::Validate(snapshot.Document().backing,reread,work)==Result::Ok);
    CHECK_EQ(reread.bpm,14600u);CHECK_EQ(reread.next_instrument,90000u);CHECK_EQ(reread.next_pattern,100000u);
    CHECK(reread.status.unresolved_instruments);CHECK(reread.status.unsupported_values);CHECK(reread.status.resources_unchecked);
    btt::Document source;Require(btt::Validate(std::make_shared<Bytes>(f::Envelope(original)),source,work)==Result::Ok);
    for(const auto& s:original) {
        if(!std::strcmp(s.type,"TUNE") || (!std::strcmp(s.type,"PATT") && (s.id==17 || s.id==9001)))continue;
        CHECK_EQ(Section(reread,s.type,s.id),s.bytes); // Includes untouched pattern, order, instruments, opaque section.
    }
    // Check every cell, not just edited positions; includes every FX lane/value.
    for(uint32_t id:{17,9001,503}) {
        btt::Pattern expected,actual;
        Require(btt::Materialize(source,id,expected,work)==Result::Ok);
        Require(btt::Materialize(reread,id,actual,work)==Result::Ok);
        CHECK_EQ(actual.rows,expected.rows);CHECK_EQ(actual.channels,expected.channels);
        if(id==17){expected.notes[1]=72;expected.instruments[1]=88003;expected.timing[1]=0;expected.notes[9]=254;expected.timing[9]=1;}
        if(id==9001){expected.notes[1]=65;expected.instruments[1]=7001;expected.timing[1]=0;}
        for(unsigned i=0;i<512;++i)SameCell(actual.At(i),expected.At(i));
    }
    // Tune and pattern optional TLVs must survive alongside the intentional edits.
    auto tune=Section(source,"TUNE",0); // Only BPM scalar differs.
    for(size_t at=0;at<tune.size();) {
        const auto tag=f::Get(tune.data()+at,2),n=f::Get(tune.data()+at+4,4);
        if(tag==3)f::Patch(tune,unsigned(at+8),14600,4);at+=8+n;
    }
    CHECK_EQ(Section(reread,"TUNE",0),tune);
    for(uint32_t id:{17,9001}) {
        const auto bytes=Section(reread,"PATT",id),old=Section(source,"PATT",id);
        CHECK(std::equal(old.end()-11,old.end(),bytes.end()-11));
    }
}

TEST_CASE(complete_candidate_adoption_two_patterns_bpm_snapshot_and_preservation) {
    const auto sections=Sections();BttWorkingTune model;Adopt(model,f::Envelope(sections));
    CHECK_EQ(model.Revision(),1u);CHECK_EQ(model.SnapshotRevision(),0u);
    BttTuneSettings settings;Require(model.Settings(settings)==Result::Ok);
    CHECK_EQ(settings.name,"Host");CHECK_EQ(settings.identity,(std::array<uint8_t,16>{7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7}));
    CHECK_EQ(settings.bpm,12500u);CHECK_EQ(settings.channels,8u);
    CHECK_EQ(model.PatternIds(),(std::vector<uint32_t>{17,9001,503}));
    CHECK_EQ(model.InstrumentIds(),(std::vector<uint32_t>{7001,88003}));
    CHECK_EQ(model.Order(),(std::vector<uint32_t>{17,9001,17,503,9001}));
    btt::SavedInstrument instrument;Require(model.ReadInstrument(7001,instrument)==Result::Ok);
    CHECK_EQ(instrument.type,1);CHECK_EQ(instrument.root,0);CHECK_EQ(instrument.fine,199);CHECK(instrument.resource_present);
    Require(model.ReadInstrument(88003,instrument)==Result::Ok);CHECK_EQ(instrument.type,999);
    std::vector<uint8_t> raw;Require(model.OriginalSection("INST",7001,raw)==Result::Ok);CHECK_EQ(raw,sections[2].bytes);
    BttWorkingSnapshot original;Require(model.Snapshot(original)==Result::Ok);const auto original_bytes=All(original.Document().backing);
    CHECK_EQ(original_bytes,f::Envelope(sections));
    Require(model.EditCell(17,0,1,72,88003,0)==Result::Ok);
    Require(model.EditCell(9001,0,1,65,7001,0)==Result::Ok);
    Require(model.EditCell(17,1,1,254,0,1)==Result::Ok);
    Require(model.EditBpm(14600)==Result::Ok);
    CHECK_EQ(model.Memory().edit_count,2u);CHECK_EQ(model.Revision(),5u);CHECK_EQ(model.SnapshotRevision(),1u);
    btt::Pattern p;Require(model.ReadPattern(17,p)==Result::Ok);CHECK_EQ(p.At(1).note,72);CHECK_EQ(p.At(9).timing,1);
    Require(model.Settings(settings)==Result::Ok);CHECK_EQ(settings.bpm,14600u);
    BttWorkingSnapshot snapshot;Require(model.Snapshot(snapshot)==Result::Ok);
    CHECK_EQ(snapshot.Revision(),5u);CHECK_EQ(model.SnapshotRevision(),5u);CheckEdited(snapshot,sections);
    CHECK_EQ(All(original.Document().backing),original_bytes); // Older snapshot is immutable.
    BttWorkingSnapshot again;Require(model.Snapshot(again)==Result::Ok);
    CHECK_EQ(again.Revision(),snapshot.Revision());CHECK_EQ(All(again.Document().backing),All(snapshot.Document().backing));
    CHECK(again.Document().backing->identity()!=snapshot.Document().backing->identity());
    CHECK(f::Write((artifact_root/"edited.btt").string().c_str(),All(snapshot.Document().backing)));
    // Existing unresolved assignment is retained by a note-only edit.
    Require(model.EditCell(17,0,2,64,7999,1)==Result::Ok);Require(model.ReadPattern(17,p)==Result::Ok);CHECK_EQ(p.At(2).instrument,7999u);
    CHECK_EQ(All(snapshot.Document().backing),All(again.Document().backing));
}

TEST_CASE(invalid_adoption_edits_and_capacity_failure_preserve_model_and_output) {
    BttWorkingTune empty;btt::Pattern pattern;BttWorkingSnapshot output;
    CHECK_EQ(empty.ReadPattern(17,pattern),Result::Backing);CHECK_EQ(empty.Snapshot(output),Result::Backing);
    CHECK_EQ(empty.AdoptCandidate({}),Result::Backing);
    auto bytes=f::Envelope(Sections());BttWorkingTune model;Adopt(model,bytes);
    Require(model.EditCell(17,0,1,72,88003,0)==Result::Ok);Require(model.Snapshot(output)==Result::Ok);
    const auto previous=All(output.Document().backing);const auto revision=model.Revision();const auto saved=model.SnapshotRevision();
    auto candidate=std::make_shared<Bytes>(bytes);
    btt::Document checked;
    btt::Workspace scratch;
    uint32_t raw_crc=0;
    Require(btt::Validate(candidate,checked,scratch,{},&raw_crc)==Result::Ok);
    CHECK_EQ(model.AdoptCandidate(candidate,raw_crc^1u),Result::Invalid);
    auto invalid=std::make_shared<Bytes>(bytes);invalid->bytes.back()^=1;
    CHECK_EQ(model.AdoptCandidate(invalid),Result::Invalid);
    invalid->bytes=bytes;invalid->fail=true;CHECK_EQ(model.AdoptCandidate(invalid),Result::Io);
    auto bad_schema=Sections();bad_schema[1].bytes.clear();
    CHECK_EQ(model.AdoptCandidate(std::make_shared<Bytes>(f::Envelope(bad_schema))),Result::Invalid);
    CHECK_EQ(model.EditCell(999,0,0,60,7001,0),Result::Invalid);
    CHECK_EQ(model.EditCell(17,64,0,60,7001,0),Result::Invalid);
    CHECK_EQ(model.EditCell(17,0,8,60,7001,0),Result::Invalid);
    CHECK_EQ(model.EditCell(17,0,0,23,7001,0),Result::Invalid);
    CHECK_EQ(model.EditCell(17,0,0,128,7001,0),Result::Invalid);
    CHECK_EQ(model.EditCell(17,0,0,60,7001,2),Result::Invalid);
    CHECK_EQ(model.EditCell(17,0,0,60,1,0),Result::Invalid); // runtime slot is not stable ID
    CHECK_EQ(model.EditCell(17,0,0,60,7999,0),Result::Invalid); // cannot newly assign missing definition
    CHECK_EQ(model.EditBpm(0),Result::Invalid);CHECK_EQ(model.EditBpm(3199),Result::Invalid);CHECK_EQ(model.EditBpm(30001),Result::Invalid);
    CHECK_EQ(model.EditCell(17,0,1,72,88003,0),Result::Ok); // no-op
    CHECK_EQ(model.EditBpm(12500),Result::Ok);
    CHECK_EQ(model.Revision(),revision);CHECK_EQ(model.SnapshotRevision(),saved);
    // Sparse source fits but the edited dense pattern does not: fail during generation.
    CHECK_EQ(model.Snapshot(output,uint32_t(bytes.size())),Result::Capacity);
    CHECK_EQ(All(output.Document().backing),previous);CHECK_EQ(output.Revision(),saved);
    CHECK_EQ(model.Revision(),revision);CHECK_EQ(model.SnapshotRevision(),saved);
    Require(model.ReadPattern(17,pattern)==Result::Ok);CHECK_EQ(pattern.At(1).note,72);
    Require(model.Snapshot(output)==Result::Ok);CHECK_EQ(All(output.Document().backing),previous);
    // A second successful explicit adoption resets edits/snapshot revision only then.
    CHECK_EQ(model.AdoptCandidate(candidate,raw_crc),Result::Ok);CHECK_EQ(model.Revision(),revision+1);CHECK_EQ(model.SnapshotRevision(),0u);CHECK_EQ(model.Memory().edit_count,0u);
    CHECK_EQ(All(output.Document().backing),previous);
}

TEST_CASE(allocation_failure_at_each_adoption_edit_and_snapshot_allocation_is_transactional) {
    auto source=std::make_shared<Bytes>(f::Envelope(Sections()));BttWorkingTune model;
    Require(model.AdoptCandidate(source)==Result::Ok);Require(model.EditBpm(14600)==Result::Ok);
    BttWorkingSnapshot output;Require(model.Snapshot(output)==Result::Ok);
    const auto old=All(output.Document().backing);const auto old_revision=model.Revision();
    for(long i=0;i<50;++i) {
        fail_after=i;const auto result=model.AdoptCandidate(source);fail_after=-1;
        if(result==Result::Ok)break;
        CHECK_EQ(result,Result::Capacity);CHECK_EQ(model.Revision(),old_revision);BttTuneSettings settings;
        Require(model.Settings(settings)==Result::Ok);CHECK_EQ(settings.bpm,14600u);
        if(i==49)Require(false);
    }
    const auto revision=model.Revision();fail_after=0;
    const auto edit=model.EditCell(17,0,1,72,88003,0);fail_after=-1;
    CHECK_EQ(edit,Result::Capacity);CHECK_EQ(model.Revision(),revision);CHECK_EQ(model.Memory().edit_count,0u);
    Require(model.EditCell(17,0,1,72,88003,0)==Result::Ok);
    Require(model.EditCell(9001,0,1,65,7001,0)==Result::Ok);
    const auto snapshot_revision=model.SnapshotRevision();
    for(long i=0;i<100;++i) {
        fail_after=i;const auto result=model.Snapshot(output);fail_after=-1;
        if(result==Result::Ok)break;
        CHECK_EQ(result,Result::Capacity);CHECK_EQ(model.SnapshotRevision(),snapshot_revision);
        CHECK_EQ(All(output.Document().backing),old);CHECK_EQ(model.Memory().edit_count,2u);
        if(i==99)Require(false);
    }
    CHECK_EQ(model.SnapshotRevision(),model.Revision());
}

TEST_CASE(standalone_pattern_import_is_atomic_preserves_tune_and_resolves_acknowledged_slots) {
    const auto sections=Sections();BttWorkingTune model;Adopt(model,f::Envelope(sections));
    BttWorkingSnapshot before;Require(model.Snapshot(before)==Result::Ok);
    BttTuneSettings settings;Require(model.Settings(settings)==Result::Ok);
    const auto order=model.Order(),ids=model.PatternIds();const auto revision=model.Revision();
    RealtimePattern imported{};imported.active_rows=16;imported.active_channels=8;
    imported.cells[0][0]={81,1};imported.cells[1][0]={254,0};imported.note_off_timing[1][0]=NoteOffTiming::EndOfPosition;
    uint32_t slots[]{88003,7001,0};
    imported.cells[15][7]={99,2};
    CHECK_EQ(model.ImportPattern(17,imported,slots,3),Result::Invalid);CHECK_EQ(model.Revision(),revision);
    btt::Pattern unchanged;Require(model.ReadPattern(17,unchanged)==Result::Ok);CHECK_EQ(unchanged.rows,64u);
    imported.cells[15][7].instrument=kNoInstrumentUpdate;
    Require(model.ImportPattern(17,imported,slots,3)==Result::Ok);CHECK_EQ(model.Revision(),revision+1);
    CHECK_EQ(model.Order(),order);CHECK_EQ(model.PatternIds(),ids);CHECK_EQ(model.Bpm(),12500u);
    BttTuneSettings after;Require(model.Settings(after)==Result::Ok);CHECK_EQ(after.identity,settings.identity);CHECK_EQ(after.name,settings.name);
    BttWorkingSnapshot snapshot;Require(model.Snapshot(snapshot)==Result::Ok);
    for(const auto& section:sections)if(std::strcmp(section.type,"PATT") || section.id!=17)
        CHECK_EQ(Section(snapshot.Document(),section.type,section.id),Section(before.Document(),section.type,section.id));
    btt::Pattern pattern;btt::Workspace work;Require(btt::Materialize(snapshot.Document(),17,pattern,work)==Result::Ok);
    CHECK_EQ(pattern.rows,16u);CHECK_EQ(pattern.At(0).note,81u);CHECK_EQ(pattern.At(0).instrument,7001u);
    CHECK_EQ(pattern.At(8).instrument,88003u);CHECK_EQ(pattern.At(8).timing,1u);CHECK_EQ(pattern.At(127).instrument,0u);
    CHECK_EQ(pattern.At(1).fx,(std::array<uint16_t,3>{}));
    BttWorkingTune restored;Require(restored.AdoptCandidate(snapshot.Document().backing)==Result::Ok);
    Require(restored.ReadPattern(17,pattern)==Result::Ok);CHECK_EQ(pattern.rows,16u);CHECK_EQ(pattern.At(0).note,81u);
    CHECK_EQ(restored.Order(),order);CHECK_EQ(restored.Bpm(),12500u);
}
TEST_CASE(host_ram_scaling_complete_bytes_and_distinct_edited_definitions) {
    std::ofstream csv(artifact_root/"host-memory.csv");Require(bool(csv));
    csv<<"patterns,optional_bytes,source_bytes,source_capacity,edited_patterns,edit_capacity_bytes,metadata_capacity_bytes,object_bytes,snapshot_bytes\n";
    for(unsigned count:{3u,32u})for(unsigned optional:{512u,65536u}) {
        BttWorkingTune model;Require(model.AdoptCandidate(std::make_shared<Bytes>(f::Envelope(Sections(count,optional))))==Result::Ok);
        const auto ids=model.PatternIds();
        for(unsigned edits:{0u,2u,count}) {
            for(unsigned i=0;i<edits;++i)Require(model.EditCell(ids[i],0,1,100,7001,0)==Result::Ok);
            const auto m=model.Memory();BttWorkingSnapshot snapshot;Require(model.Snapshot(snapshot)==Result::Ok);
            CHECK_EQ(m.edit_count,edits);
            csv<<count<<','<<optional<<','<<m.source_bytes<<','<<m.source_capacity<<','<<m.edit_count<<','<<m.edit_capacity_bytes<<','<<m.metadata_capacity_bytes<<','<<m.object_bytes<<','<<snapshot.Document().saved_bytes<<'\n';
        }
    }
}
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    artifact_root=std::filesystem::absolute(argv[1]);std::filesystem::create_directories(artifact_root);
    return test::RunAll();
}
