#include "convert.h"
#include "workflow.h"
#include "ui/btt_working_tune.h"
#include "core/audio/wav_buffer_loader.h"
#include "core/audio/note_playback_step.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string_view>
static void CheckAt(bool b,int line,const char* expression) {
    if(!b)throw std::runtime_error("conversion check failed at line "+std::to_string(line)+": "+expression);
}
#define Check(value) CheckAt(bool(value),__LINE__,#value)
static constexpr unsigned periods[]={856,808,762,720,678,640,604,570,538,508,480,453,
    428,404,381,360,339,320,302,285,269,254,240,226,214,202,190,180,170,160,151,143,135,127,120,113};
struct FileBytes final:btt::Reader,btt::Writer {
    std::vector<uint8_t> bytes;
    uint32_t size()const override{return uint32_t(bytes.size());}
    const void* identity()const override{return this;}
    unsigned read(uint32_t at,void* p,unsigned n)const override {
        if(at>bytes.size() || n>bytes.size()-at)return 0;std::memcpy(p,bytes.data()+at,n);return n;
    }
    bool resize(uint32_t n)override {if(n>1048576)return false;bytes.resize(n);return true;}
    unsigned write(uint32_t at,const void* p,unsigned n)override {
        // Existing Rewrite writes directory entries before its final resize,
        // as a file-backed Writer can. Model that contract in this test adapter.
        if(at>1048576 || n>1048576-at)return 0;
        if(at+n>bytes.size())bytes.resize(at+n);
        std::memcpy(bytes.data()+at,p,n);return n;
    }
};
static bool TextField(const btt::Document& doc,unsigned id,unsigned tag,std::string& value) {
    const auto* entry=btt::Find(doc,"INST",id);Check(entry!=nullptr);
    auto u32=[](const uint8_t* b){return unsigned(b[0])|(unsigned(b[1])<<8)|(unsigned(b[2])<<16)|(unsigned(b[3])<<24);};
    for(unsigned at=entry->offset;at<entry->offset+entry->length;) {
        uint8_t h[8];Check(doc.backing->read(at,h,8)==8);const auto n=u32(h+4);at+=8;
        Check(n<=entry->offset+entry->length-at);
        if((unsigned(h[0])|(unsigned(h[1])<<8))==tag) {
            Check(h[2]==5 && h[3]==0);value.resize(n);
            Check(doc.backing->read(at,value.data(),n)==n);return true;
        }
        at+=n;
    }
    value.clear();return false;
}
static std::vector<uint8_t> ReadFile(const std::filesystem::path& path) {
    std::ifstream in(path,std::ios::binary);Check(bool(in));
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in),{}};Check(!in.bad());return bytes;
}
static std::vector<uint8_t> ReadBtt(const btt::Reader& reader) {
    std::vector<uint8_t> bytes(reader.size());
    Check(reader.read(0,bytes.data(),unsigned(bytes.size()))==bytes.size());
    return bytes;
}
static void PitchConventions() {
    // Arithmetic only: call native pitch/rate preparation, never render/play audio.
    for(unsigned i=0;i<36;++i) {
        uint64_t pitch=0,step=0;
        Check(BroTracker::NoteToPlaybackStep(48+i,60,pitch)==BroTracker::NotePlaybackStepStatus::Success);
        Check(BroTracker::ComposeStreamingStep(pitch,8363,44100,step));
        const double actual=double(step)/double(uint64_t{1}<<32)*44100;
        const double expected=8363*std::pow(2.0,(int(i)-12)/12.0);
        Check(std::abs(actual-expected)<0.00002);
        // Integer period table + 8363 reference is explicitly an approximation.
        const double pal=3546895.0/periods[i];
        Check(std::abs(1200*std::log2(actual/pal))<25);
        if(i==12)Check(std::abs(actual-8363)<0.00001);
        if(i==0)Check(std::abs(actual-4181.5)<0.00001);
        if(i==24)Check(std::abs(actual-16726)<0.00001);
    }
    Check(std::abs(1200*std::log2(8363/(3546895.0/428))-15.8)<0.1);
}
struct WaveReader:BroTracker::WavBufferReader {
    const std::vector<uint8_t>& bytes;size_t at=0;
    explicit WaveReader(const std::vector<uint8_t>& b):bytes(b){}
    bool Size(uint64_t& n)noexcept override{n=bytes.size();return true;}
    bool Seek(uint64_t n)noexcept override{if(n>bytes.size())return false;at=size_t(n);return true;}
    size_t Read(uint8_t* b,size_t n)noexcept override{n=std::min(n,bytes.size()-at);std::memcpy(b,bytes.data()+at,n);at+=n;return n;}
};
static void Verify(const mod_import::Module& m,const mod_import::Conversion& c,
                   const std::string& sd_directory="BroTracker/Mod/Joes04") {
    btt::Document d;btt::Workspace w;Check(btt::Validate(c.btt,d,w)==btt::Result::Ok);
    Check(d.major==2 && d.channels==8);
    Check(!d.status.unresolved_patterns && !d.status.unresolved_instruments && !d.status.unsupported_values);
    BroTracker::BttWorkingTune tune;Check(tune.AdoptCandidate(c.btt)==btt::Result::Ok);
    const unsigned source_patterns=unsigned(m.patterns.size());
    const auto order=tune.Order();Check(order.size()==2*m.orders.size());
    for(unsigned i=0;i<m.orders.size();++i) {
        Check(order[2*i]==m.orders[i]+1u);
        Check(order[2*i+1]==m.orders[i]+1u+source_patterns);
    }
    const auto ids=tune.PatternIds();
    Check(ids.size()==2*source_patterns && d.next_pattern==ids.size()+1);
    for(unsigned i=0;i<ids.size();++i)Check(ids[i]==i+1);
    Check(c.report.find("Native BTT version: 2.")!=std::string::npos);
    Check(c.report.find("Source Patterns: "+std::to_string(source_patterns)+" (64 rows); native Patterns: "+
        std::to_string(ids.size())+" (32 rows).")!=std::string::npos);
    Check(c.report.find("Source Order List entries: "+std::to_string(m.orders.size())+
        "; native Order List entries: "+std::to_string(order.size())+".")!=std::string::npos);
    for(unsigned p=0;p<source_patterns;++p) {
        Check(c.report.find("| "+std::to_string(p)+" | "+std::to_string(p+1)+" | "+
            std::to_string(p+1+source_patterns)+" |")!=std::string::npos);
        for(unsigned half=0;half<2;++half) {
            btt::Pattern pattern;
            Check(btt::Materialize(d,p+1+half*source_patterns,pattern,w)==btt::Result::Ok);
            Check(pattern.rows==32 && pattern.channels==8);
            for(unsigned row=0;row<32;++row)for(unsigned ch=0;ch<8;++ch) {
                const auto cell=pattern.At(row*8+ch);
                Check(cell.timing==0);
                for(unsigned f=0;f<3;++f)Check(cell.fx[f]==0 && cell.values[f]==0);
                if(ch>=4){Check(cell.note==255 && cell.instrument==0);continue;}
                const unsigned r=row+32*half;
                const auto source=m.patterns[p][r*4+ch];Check(cell.instrument==source.sample);
                if(!source.period)Check(cell.note==255);
                else {
                    const auto it=std::find(std::begin(periods),std::end(periods),source.period);
                    Check(it!=std::end(periods) && cell.note==48+unsigned(it-std::begin(periods)));
                }
                if(source.effect || source.operand) {
                    std::ostringstream diagnostic;
                    diagnostic<<"p"<<p<<" r"<<r<<" c"<<ch<<": "<<std::hex<<std::uppercase
                        <<unsigned(source.effect)<<std::setw(2)<<std::setfill('0')<<unsigned(source.operand)<<": ";
                    Check(c.report.find(diagnostic.str())!=std::string::npos);
                }
            }
        }
    }
    unsigned samples=0;
    for(unsigned i=0;i<31;++i)if(!m.samples[i].pcm.empty()) {
        ++samples;WaveReader reader(c.waves[i]);BroTracker::WavMetadata metadata;
        Check(BroTracker::InspectWavMetadata(reader,metadata,1024,false,false,true)==BroTracker::WavBufferStatus::Success);
        Check(metadata.sample_rate==8363 && metadata.bits==8 && metadata.channels==1 && metadata.frames==m.samples[i].pcm.size());
        for(unsigned j=0;j<m.samples[i].pcm.size();++j)Check(c.waves[i][metadata.data_offset+j]==(m.samples[i].pcm[j]^128));
        btt::SavedInstrument s;Check(btt::InspectInstrument(d,i+1,s,w)==btt::Result::Ok);Check(s.root==60);
        const auto fine=m.samples[i].finetune;
        Check(s.fine==(fine<8?unsigned(std::lround(fine*12.5)):0));
        std::vector<char> resource(s.resource_length);Check(d.backing->read(s.resource_offset,resource.data(),unsigned(resource.size()))==resource.size());
        Check(resource[0]==0);
        Check(std::string(resource.begin()+1,resource.end())==sd_directory+"/sample"+std::to_string(i+1)+".wav");
    }
    Check(samples==tune.InstrumentIds().size());
    for(unsigned i=0;i<31;++i)if(m.samples[i].pcm.empty())Check(!btt::Find(d,"INST",i+1) && c.waves[i].empty());
    BroTracker::BttWorkingSnapshot snapshot;Check(tune.Snapshot(snapshot)==btt::Result::Ok);
    Check(snapshot.Document().channels==8 && snapshot.Document().bpm==d.bpm);
    // Exercise both changed-Tune and changed-Pattern rewrite paths, without
    // altering any source/candidate/output file or running playback.
    Check(tune.EditBpm(d.bpm+1)==btt::Result::Ok);
    Check(tune.EditCell(m.orders[0]+1,0,0,255,0,0)==btt::Result::Ok);
    const auto second_id=order[1];
    Check(tune.EditCell(second_id,0,0,99,0,0)==btt::Result::Ok);
    Check(tune.Snapshot(snapshot)==btt::Result::Ok);
    Check(snapshot.Document().major==2 && snapshot.Document().bpm==d.bpm+1);
    btt::Pattern edited;
    Check(btt::Materialize(snapshot.Document(),order[0],edited,w)==btt::Result::Ok && edited.At(0).note==255);
    Check(btt::Materialize(snapshot.Document(),second_id,edited,w)==btt::Result::Ok && edited.At(0).note==99);
    auto rewritten=std::make_shared<FileBytes>();
    Check(btt::Rewrite(d,*rewritten,w,d.bpm+2)==btt::Result::Ok);
    btt::Document changed;Check(btt::Validate(rewritten,changed,w)==btt::Result::Ok);
    Check(changed.major==2 && changed.bpm==d.bpm+2);
    for(unsigned i=0;i<31;++i)if(!m.samples[i].pcm.empty()) {
        std::string before,after,other;
        const bool present=TextField(d,i+1,6,before);
        Check(TextField(snapshot.Document(),i+1,6,after)==present && before==after);
        Check(TextField(changed,i+1,6,other)==present && before==other);
        Check(!TextField(d,i+1,7,other) && !TextField(snapshot.Document(),i+1,7,other) && !TextField(changed,i+1,7,other));
    }
}
static void Names() {
    mod_import::Module m;m.orders={0};m.patterns.resize(1);
    auto name=[&](unsigned slot,const std::string& text,bool pcm=true) {
        auto& sample=m.samples[slot-1];Check(text.size()<=22);
        std::copy(text.begin(),text.end(),sample.name.begin());
        if(pcm){sample.pcm={0,128};sample.volume=64;}
    };
    name(1,"09aF00DE");name(2,"   ");name(3,"");name(4,"credits only",false);
    name(5,std::string("Caf\xe9",4));name(6,std::string("A\x01" "B",3));
    name(7,std::string("A\0Z",3));name(8,std::string(22,'Q'));name(9," leading / trailing ");
    name(10,"\t\r\n");name(11,std::string("\xa0",1));
    name(12,std::string("\x80",1));name(13,"<script>*notes*");
    mod_import::Conversion c;std::string error;Check(mod_import::Convert(m,"BroTracker/Mod/Joes04",c,error));Verify(m,c);
    btt::Document d;btt::Workspace w;Check(btt::Validate(c.btt,d,w)==btt::Result::Ok);
    auto expected=[&](unsigned slot,const std::string& value) {
        std::string actual;Check(TextField(d,slot,6,actual) && actual==value);
    };
    expected(1,"09aF00DE");expected(5,"Caf\xc3\xa9");expected(6,"A\xef\xbf\xbd" "B");
    expected(7,"A");expected(8,std::string(22,'Q'));expected(9," leading / trailing ");
    expected(12,"\xef\xbf\xbd");expected(13,"<script>*notes*");
    for(unsigned slot:{2u,3u,10u,11u}){std::string value;Check(!TextField(d,slot,6,value));}
    Check(!btt::Find(d,"INST",4) && c.waves[3].empty());
    Check(c.report.find("source text: credits only")!=std::string::npos);
    Check(c.report.find("source text: Caf\xc3\xa9")!=std::string::npos);
    Check(c.report.find("&lt;script&gt;")!=std::string::npos);
    Check(c.report.find("LOSSY slot 6: source control bytes")!=std::string::npos);
    Check(c.report.find("LOSSY slot 7: nonzero bytes after first NUL")!=std::string::npos);
    Check(c.report.find("name hex 41005a")!=std::string::npos);
    Check(c.report.find("LOSSY slot 8:")==std::string::npos);
    // Composition API's optional Name field: no arbitrary short-name cap or
    // silent truncation; exceeding the native section limit fails explicitly.
    btt::Pattern p;p.Clear(64,8);p.ready=true;btt::NewPattern definition{1,&p};
    uint32_t order=1;btt::NewTune t;t.identity[0]=1;t.orders=&order;t.order_count=1;
    t.patterns=&definition;t.pattern_count=1;
    std::string long_name(65536,'x');btt::NewSample sample{1,"sample.wav",60,0,long_name.c_str()};
    t.samples=&sample;t.sample_count=1;FileBytes writer;
    Check(btt::WriteTune(writer,t,btt::kLegacyVersion)==btt::Result::Capacity && writer.bytes.empty());
    // Individually legal sections can still exceed the existing 1 MiB file
    // profile. Refuse in composition preflight, before any resize/write call.
    struct UnusedWriter final:btt::Writer {
        bool touched=false;
        const void* identity()const override{return this;}
        bool resize(uint32_t)override {touched=true;return true;}
        unsigned write(uint32_t,const void*,unsigned n)override {touched=true;return n;}
    } untouched;
    std::string section_name(60000,'x');std::array<btt::NewSample,18> large;
    for(unsigned i=0;i<large.size();++i)large[i]={i+1,"sample.wav",60,0,section_name.c_str()};
    t.samples=large.data();t.sample_count=unsigned(large.size());
    Check(btt::WriteTune(untouched,t,btt::kLegacyVersion)==btt::Result::Capacity && !untouched.touched);
}
static void Capacity() {
    mod_import::Module module;
    module.patterns.resize(16);
    // Exercise the native Order List ceiling through the conversion API.
    // The parser itself admits at most 128 source orders.
    module.orders.resize(512);
    for(unsigned i=0;i<module.orders.size();++i)module.orders[i]=uint8_t(i%16);
    module.samples[30].pcm={0x80,0x7f};
    module.samples[30].volume=64;
    module.patterns.back().back()={113,31,0,0};
    mod_import::Conversion accepted;std::string error;
    Check(mod_import::Convert(module,"BroTracker/Mod/Joes04",accepted,error));
    Verify(module,accepted);

    auto candidate=accepted;
    module.patterns.resize(17);
    Check(!mod_import::Convert(module,"BroTracker/Mod/Joes04",candidate,error));
    Check(error=="expanded Pattern count exceeds native BTT capacity (32)");
    Check(candidate.btt==accepted.btt && candidate.waves==accepted.waves && candidate.report==accepted.report);
    module.patterns.resize(16);
    module.orders.push_back(0);
    Check(!mod_import::Convert(module,"BroTracker/Mod/Joes04",candidate,error));
    Check(error=="expanded Order List length exceeds native BTT capacity (1024)");
    Check(candidate.btt==accepted.btt && candidate.waves==accepted.waves && candidate.report==accepted.report);
}
static void WriteFixture(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path,std::ios::binary);
    Check(bool(out.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()))));
    out.close();
    Check(bool(out));
}
static void Workflow(const std::filesystem::path& root) {
    namespace fs=std::filesystem;
    using namespace mod_import;
    const auto source=root/"Fixture.mod";
    const auto output=root/"published"/"Fixture";
    const auto sd_directory="BroTracker/Mod/Fixture";
    std::vector<uint8_t> bytes(1084+1024+4);
    bytes[43]=2;                 // Four signed PCM8 bytes in slot 1.
    bytes[45]=64;                // Default volume.
    bytes[950]=1;                // One Order List entry.
    std::memcpy(bytes.data()+1080,"M.K.",4);
    bytes[1084]=0x01;            // Period 428 and Sample slot 1.
    bytes[1085]=0xac;
    bytes[1086]=0x10;
    std::copy_n(std::array<uint8_t,4>{0x80,0xff,0,0x7f}.begin(),4,bytes.end()-4);
    WriteFixture(source,bytes);

    PreparedImport prepared;
    Check(PublishImport(prepared,output).error==ImportError::Publish);
    Check(PrepareImport(source,sd_directory,prepared));
    Check(!fs::exists(output.parent_path()));
    Check(prepared.Counts().patterns==1 && prepared.Counts().orders==1 && prepared.Counts().samples==1);
    Check(prepared.Converted().report.find("Source bytes: "+std::to_string(bytes.size()))!=std::string::npos);
    Check(PublishImport(prepared,output/"")); // A trailing separator still stages beside the destination.
    Check(!fs::exists(output.parent_path()/"Fixture.partial"));
    const auto btt=output/"Fixture.btt";
    const auto wave=output/"sample1.wav";
    const auto report=output/"IMPORT.md";
    Check(std::distance(fs::directory_iterator(output),fs::directory_iterator())==3);
    Check(ReadFile(btt)==ReadBtt(*prepared.Converted().btt));
    Check(ReadFile(wave)==prepared.Converted().waves[0]);
    const auto expected_report=prepared.Converted().report;
    Check(ReadFile(report)==std::vector<uint8_t>(expected_report.begin(),expected_report.end()));
    Module module;
    std::string error;
    Check(Parse(bytes,module,error));
    auto file=std::make_shared<FileBytes>();
    file->bytes=ReadFile(btt);
    auto published=prepared.Converted();
    published.btt=file;
    published.waves[0]=ReadFile(wave);
    Verify(module,published,sd_directory);

    auto result=PublishImport(prepared,output);
    Check(result.error==ImportError::Collision && result.detail.find("output collision")!=std::string::npos);
    Check(ReadFile(btt)==file->bytes && ReadFile(wave)==published.waves[0]);
    const auto blocked=root/"blocked";
    const auto staging=root/"blocked.partial";
    Check(fs::create_directory(staging));
    WriteFixture(staging/"sample1.wav",{5});
    result=PublishImport(prepared,blocked);
    Check(result.error==ImportError::Collision && !fs::exists(blocked));
    Check(ReadFile(staging/"sample1.wav")==std::vector<uint8_t>{5});

    const auto failed=root/"cannot-create"/"Fixture";
    WriteFixture(failed.parent_path(),{6});
    result=PublishImport(prepared,failed);
    Check(result.error==ImportError::Publish && !result.detail.empty());
    Check(ReadFile(failed.parent_path())==std::vector<uint8_t>{6});
#ifdef __linux__
    // The source is valid under a 255-byte component limit, but appending the
    // BTT suffix fails after the first asset has been written to private staging.
    const auto long_source=root/std::string(252,'x');
    WriteFixture(long_source,bytes);
    PreparedImport staged_failure;
    Check(PrepareImport(long_source,sd_directory,staged_failure));
    const auto late=root/"late";
    result=PublishImport(staged_failure,late);
    Check(result.error==ImportError::Publish && result.detail.find("cannot create")!=std::string::npos);
    Check(!fs::exists(late) && ReadFile(root/"late.partial"/"sample1.wav")==published.waves[0]);
    Check(ReadFile(long_source)==bytes);
#endif

    const auto original_candidate=prepared.Converted().btt;
    const auto rejected=root/"rejected.mod";
    const auto reject=[&](const std::vector<uint8_t>& input, const std::string& message) {
        WriteFixture(rejected,input);
        const auto failure=PrepareImport(rejected,sd_directory,prepared);
        Check(failure.error==ImportError::ParseSource && failure.detail.find(message)!=std::string::npos);
        Check(ReadFile(rejected)==input);
        Check(prepared.Converted().btt==original_candidate && prepared.Converted().report==expected_report);
    };
    auto invalid=bytes;
    invalid[950]=0;
    reject(invalid,"invalid song order");
    invalid=bytes;
    invalid[1080]='X';
    reject(invalid,"unsupported signature");
    invalid=bytes;
    invalid.pop_back();
    reject(invalid,"truncated PCM");
    const auto oversized=root/"oversized.mod";
    {
        std::ofstream out(oversized,std::ios::binary);
        out.seekp(8*1024*1024);
        out.put('\0');
        out.close();
        Check(bool(out));
    }
    result=PrepareImport(oversized,sd_directory,prepared);
    Check(result.error==ImportError::ReadSource && result.detail.find("oversize input")!=std::string::npos);
    result=PrepareImport(source,"/invalid",prepared);
    Check(result.error==ImportError::ConvertSource && result.detail.find("SD-relative directory")!=std::string::npos);
    Check(prepared.Converted().btt==original_candidate && ReadFile(source)==bytes);
    std::cout<<"MOD workflow preparation, publication, collision and failure checks passed\n";
}
int main(int argc,char** argv) {
    try {
        if(argc==3 && std::string_view(argv[1])=="--workflow") {
            Workflow(argv[2]);
            return 0;
        }
        PitchConventions();
        Names();
        Capacity();
        mod_import::Module m;m.orders={1,0,1,2};m.patterns.resize(3);m.samples[0].pcm={0x80,0xff,0,0x7f};m.samples[0].volume=64;
        m.patterns[1][0]={428,1,15,140};m.patterns[1][1]={0,0,15,6};
        m.patterns[1][4]={0,1,8,0x12};m.patterns[0][0]={856,1,12,0};
        m.patterns[1][5]={0,0,15,6}; // Early speed-six reaffirmation, as in JOES04 row 1.
        m.patterns[1][31*4+2]={762,1,0,0};
        m.patterns[1][32*4+2]={214,1,14,2};
        m.patterns[2][0]={570,1,0,0};
        m.patterns[2][32*4]=m.patterns[2][0]; // Identical nonempty halves still have separate IDs.
        mod_import::Conversion c;std::string error;
        Check(mod_import::Convert(m,"BroTracker/Mod/Joes04",c,error));Verify(m,c);
        mod_import::Conversion repeated;
        Check(mod_import::Convert(m,"BroTracker/Mod/Joes04",repeated,error));
        Check(ReadBtt(*c.btt)==ReadBtt(*repeated.btt) && c.waves==repeated.waves && c.report==repeated.report);
        btt::Document d;btt::Workspace w;btt::Pattern p;
        Check(btt::Validate(c.btt,d,w)==btt::Result::Ok && d.bpm==14000);
        Check(btt::Materialize(d,2,p,w)==btt::Result::Ok && p.At(0).note==60 && p.At(8).note==255 && p.At(8).instrument==1);
        Check(p.At(31*8+2).note==50);
        Check(btt::Materialize(d,5,p,w)==btt::Result::Ok && p.At(2).note==72);
        Check(btt::Materialize(d,1,p,w)==btt::Result::Ok && p.At(0).note==48);
        Check(c.report.find("ambiguous marker/pan")!=std::string::npos && c.report.find("p1 r1 c0")!=std::string::npos);
        Check(c.report.find("p1 r1 c1: F06: initial speed 6 confirmation")!=std::string::npos);
        const auto original=c;m.patterns[0][0].period=1;
        Check(!mod_import::Convert(m,"BroTracker/Mod/Joes04",c,error));
        Check(c.btt==original.btt && c.waves==original.waves && c.report==original.report);
        if(argc>=2) {
            std::ifstream in(argv[1],std::ios::binary);Check(bool(in));std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in),{}};
            Check(mod_import::Parse(bytes,m,error));Check(m.patterns.size()==12 && m.orders.size()==16);
            unsigned samples=0;for(const auto& s:m.samples)samples+=!s.pcm.empty();Check(samples==17);
            Check(mod_import::Convert(m,"BroTracker/Mod/Joes04",c,error));Verify(m,c);
            Check(btt::Validate(c.btt,d,w)==btt::Result::Ok && d.bpm==14000);
            Check(m.orders==std::vector<uint8_t>({0,1,2,3,4,5,6,9,7,7,8,8,10,10,10,11}));
            Check(c.report.find("slot 15: forward sample loop not executed")!=std::string::npos);
            Check(c.report.find("37.5 cents rounded to 38")!=std::string::npos);
            Check(c.report.find("p0 r1 c0: F06: initial speed 6 confirmation")!=std::string::npos);
            Check(!btt::Find(d,"INST",4));std::string sample_name;
            for(unsigned i=0;i<31;++i)if(!m.samples[i].pcm.empty()) {
                const auto& raw=m.samples[i].name;const auto end=std::find(raw.begin(),raw.end(),0);
                Check(TextField(d,i+1,6,sample_name) && sample_name==std::string(raw.begin(),end));
            }
            if(argc==3) {
                const std::filesystem::path directory=argv[2];auto file=std::make_shared<FileBytes>();
                file->bytes=ReadFile(directory/"Joes04.btt");
                Check(file->bytes==ReadBtt(*c.btt));c.btt=file;
                for(unsigned i=0;i<31;++i) {
                    const auto path=directory/("sample"+std::to_string(i+1)+".wav");
                    if(c.waves[i].empty()){Check(!std::filesystem::exists(path));continue;}
                    auto wave=ReadFile(path);Check(wave==c.waves[i]);c.waves[i]=std::move(wave);
                }
                const auto report=ReadFile(directory/"IMPORT.md");
                const std::string published_report(report.begin(),report.end());
                Check(published_report.size()>=c.report.size() &&
                      published_report.compare(published_report.size()-c.report.size(),c.report.size(),c.report)==0);
                c.report=published_report;
                Verify(m,c);std::cout<<"Reopened local BTT, 17 WAVs and report verified\n";
            }
            std::cout<<"JOES04: 12 x 64 rows -> 24 x 32 rows, 16 -> 32 orders, 17 samples, 140 BPM, BTT v2; "
                <<"complete native mapping, WAV PCM and host snapshot verified\n";
        }
        std::cout<<"Native conversion checks passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
