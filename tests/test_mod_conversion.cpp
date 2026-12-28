#include "convert.h"
#include "ui/btt_working_tune.h"
#include "core/audio/wav_buffer_loader.h"
#include "core/audio/note_playback_step.h"
#include <cmath>
#include <filesystem>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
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
static void Verify(const mod_import::Module& m,const mod_import::Conversion& c) {
    btt::Document d;btt::Workspace w;Check(btt::Validate(c.btt,d,w)==btt::Result::Ok);
    Check(d.channels==8);BroTracker::BttWorkingTune tune;Check(tune.AdoptCandidate(c.btt)==btt::Result::Ok);
    const auto order=tune.Order();Check(order.size()==m.orders.size());
    for(unsigned i=0;i<order.size();++i)Check(order[i]==m.orders[i]+1u);
    Check(tune.PatternIds().size()==m.patterns.size());
    for(unsigned p=0;p<m.patterns.size();++p) {
        btt::Pattern pattern;Check(btt::Materialize(d,p+1,pattern,w)==btt::Result::Ok);Check(pattern.rows==64);
        for(unsigned r=0;r<64;++r)for(unsigned ch=0;ch<8;++ch) {
            const auto cell=pattern.At(r*8+ch);
            if(ch>=4){Check(cell.note==255 && cell.instrument==0);continue;}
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
            for(unsigned f=0;f<3;++f)Check(cell.fx[f]==0 && cell.values[f]==0);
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
        Check(resource[0]==0);Check(std::string(resource.begin()+1,resource.end())=="BroTracker/Mod/Joes04/sample"+std::to_string(i+1)+".wav");
    }
    Check(samples==tune.InstrumentIds().size());
    for(unsigned i=0;i<31;++i)if(m.samples[i].pcm.empty())Check(!btt::Find(d,"INST",i+1));
    BroTracker::BttWorkingSnapshot snapshot;Check(tune.Snapshot(snapshot)==btt::Result::Ok);
    Check(snapshot.Document().channels==8 && snapshot.Document().bpm==d.bpm);
    // Exercise both changed-Tune and changed-Pattern rewrite paths, without
    // altering any source/candidate/output file or running playback.
    Check(tune.EditBpm(d.bpm+1)==btt::Result::Ok);
    Check(tune.EditCell(m.orders[0]+1,0,0,255,0,0)==btt::Result::Ok);
    Check(tune.Snapshot(snapshot)==btt::Result::Ok);
    auto rewritten=std::make_shared<FileBytes>();
    Check(btt::Rewrite(d,*rewritten,w,d.bpm+2)==btt::Result::Ok);
    btt::Document changed;Check(btt::Validate(rewritten,changed,w)==btt::Result::Ok);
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
int main(int argc,char** argv) {
    try {
        PitchConventions();
        Names();
        mod_import::Module m;m.orders={1,0,1};m.patterns.resize(2);m.samples[0].pcm={0x80,0xff,0,0x7f};m.samples[0].volume=64;
        m.patterns[1][0]={428,1,15,140};m.patterns[1][1]={0,0,15,6};
        m.patterns[1][4]={0,1,8,0x12};m.patterns[0][0]={856,1,12,0};
        m.patterns[1][5]={0,0,15,6}; // Early speed-six reaffirmation, as in JOES04 row 1.
        mod_import::Conversion c;std::string error;
        Check(mod_import::Convert(m,"BroTracker/Mod/Joes04",c,error));Verify(m,c);
        btt::Document d;btt::Workspace w;btt::Pattern p;
        Check(btt::Validate(c.btt,d,w)==btt::Result::Ok && d.bpm==14000);
        Check(btt::Materialize(d,2,p,w)==btt::Result::Ok && p.At(0).note==60 && p.At(8).note==255 && p.At(8).instrument==1);
        Check(btt::Materialize(d,1,p,w)==btt::Result::Ok && p.At(0).note==48);
        Check(c.report.find("ambiguous marker/pan")!=std::string::npos && c.report.find("p1 r1 c0")!=std::string::npos);
        Check(c.report.find("p1 r1 c1: F06: initial speed 6 confirmation")!=std::string::npos);
        const auto original=c.btt;m.patterns[0][0].period=1;Check(!mod_import::Convert(m,"BroTracker/Mod/Joes04",c,error));Check(c.btt==original);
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
                std::vector<uint8_t> expected(c.btt->size());
                Check(c.btt->read(0,expected.data(),unsigned(expected.size()))==expected.size());
                Check(file->bytes==expected);c.btt=file;
                for(unsigned i=0;i<31;++i)if(!c.waves[i].empty())
                    c.waves[i]=ReadFile(directory/("sample"+std::to_string(i+1)+".wav"));
                const auto report=ReadFile(directory/"IMPORT.md");c.report.assign(report.begin(),report.end());
                Verify(m,c);std::cout<<"Reopened local BTT, 17 WAVs and report verified\n";
            }
            std::cout<<"JOES04: 12 patterns, 16 orders, 17 samples, 140 BPM; complete native mapping, WAV PCM and host snapshot verified\n";
        }
        std::cout<<"Native conversion checks passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
