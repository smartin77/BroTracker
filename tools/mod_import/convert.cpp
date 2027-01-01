#include "convert.h"
#include "bringup/resource_path.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace mod_import {
namespace {
struct Bytes final: btt::Reader,btt::Writer {
    std::vector<uint8_t> bytes;
    uint32_t size()const override{return uint32_t(bytes.size());}
    const void* identity()const override{return this;}
    unsigned read(uint32_t at,void* p,unsigned n)const override {
        if(at>bytes.size() || n>bytes.size()-at)return 0;
        std::memcpy(p,bytes.data()+at,n);return n;
    }
    unsigned write(uint32_t at,const void* p,unsigned n)override {
        if(at>bytes.size() || n>bytes.size()-at)return 0;
        std::memcpy(bytes.data()+at,p,n);return n;
    }
    bool resize(uint32_t n)override {if(n>1048576)return false;bytes.resize(n);return true;}
};
void Put(std::vector<uint8_t>& b,unsigned at,uint32_t v,unsigned n) {
    for(unsigned i=0;i<n;++i)b[at+i]=uint8_t(v>>(i*8));
}
std::vector<uint8_t> Wave(const Sample& sample) {
    const auto pcm=UnsignedPcm(sample.pcm);const unsigned n=unsigned(pcm.size());
    std::vector<uint8_t> b(44+n+(n&1));
    std::memcpy(b.data(),"RIFF",4);Put(b,4,unsigned(b.size()-8),4);
    std::memcpy(b.data()+8,"WAVEfmt ",8);Put(b,16,16,4);Put(b,20,1,2);Put(b,22,1,2);
    Put(b,24,8363,4);Put(b,28,8363,4);Put(b,32,1,2);Put(b,34,8,2);
    std::memcpy(b.data()+36,"data",4);Put(b,40,n,4);std::copy(pcm.begin(),pcm.end(),b.begin()+44);
    return b;
}
template<size_t N> std::string Text(const std::array<uint8_t,N>& bytes) {
    std::string s;for(auto b:bytes){if(!b)break;s+=b>=32&&b<127?char(b):'?';}return s;
}
template<size_t N> void Raw(std::ostream& out,const std::array<uint8_t,N>& bytes) {
    for(auto b:bytes)out<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(b);out<<std::dec;
}
struct SampleText {
    std::string utf8;
    bool blank=true, control_replaced=false, suffix_ignored=false;
};
SampleText DecodeName(const std::array<uint8_t,22>& raw) {
    SampleText result;const auto end=std::find(raw.begin(),raw.end(),0);
    // MOD has no charset marker. Use a fixed Latin-1 interpretation, not a
    // guessed UTF-8/codepage detector. First NUL ends the text; retain raw bytes.
    for(auto at=raw.begin();at!=end;++at) {
        const unsigned b=*at;
        const bool whitespace=b==32 || (b>=9 && b<=13) || b==160;
        result.blank&=whitespace;
        if(b<32 || (b>=127 && b<160)) {
            result.utf8+="\xef\xbf\xbd";result.control_replaced=true;
        }else if(b<128)result.utf8+=char(b);
        else {result.utf8+=char(0xc0|(b>>6));result.utf8+=char(0x80|(b&63));}
    }
    if(end!=raw.end())result.suffix_ignored=std::any_of(end+1,raw.end(),[](uint8_t b){return b!=0;});
    return result;
}
std::string ReportText(const std::string& text) {
    // Keep source punctuation literal and readable in Markdown, without allowing
    // markup/HTML from source names to hide or replace the displayed text.
    std::string result;
    for(char c:text) {
        if(c=='&')result+="&amp;";else if(c=='<')result+="&lt;";else if(c=='>')result+="&gt;";
        else {if(std::strchr("\\`*_{}[]()#+-.!|",c))result+='\\';result+=c;}
    }
    return result;
}
constexpr unsigned periods[]={856,808,762,720,678,640,604,570,538,508,480,453,
    428,404,381,360,339,320,302,285,269,254,240,226,
    214,202,190,180,170,160,151,143,135,127,120,113};
}
bool Convert(const Module& mod,const std::string& directory,Conversion& output,std::string& error) {
    auto fail=[&](const std::string& s){error=s;return false;};
    if(!BroTracker::ValidSamplePath(directory) || directory.size()>230)return fail("invalid SD-relative directory");
    constexpr btt::Limits limits;
    constexpr unsigned halves=2;
    if(mod.patterns.empty() || mod.orders.empty())return fail("empty source Pattern or Order List");
    if(mod.patterns.size()>limits.patterns/halves)
        return fail("expanded Pattern count exceeds native BTT capacity ("+std::to_string(limits.patterns)+")");
    if(mod.orders.size()>limits.orders/halves)
        return fail("expanded Order List length exceeds native BTT capacity ("+std::to_string(limits.orders)+")");
    const unsigned source_patterns=unsigned(mod.patterns.size());
    const unsigned native_patterns=source_patterns*halves;
    for(auto p:mod.orders)if(p>=mod.patterns.size())return fail("unresolved source order");
    // Match offline BTT migration: IDs 1..N survive and second halves
    // are allocated starting at the source layout's next ID (N+1).
    std::vector<uint32_t> orders;
    orders.reserve(mod.orders.size()*halves);
    for(auto p:mod.orders) {
        orders.push_back(p+1);
        orders.push_back(p+1+source_patterns);
    }

    Conversion candidate;std::ostringstream report;
    report<<"# MOD partial conversion\n\nProfile: M.K., 31 sample slots, four source channels; eight native channels.\n"
        <<"Title: "<<Text(mod.title)<<"; raw title hex: ";Raw(report,mod.title);
    report<<"\nNative BTT version: "<<btt::kNativeVersion<<".\n"
        <<"Source Patterns: "<<source_patterns<<" (64 rows); native Patterns: "<<native_patterns
        <<" ("<<btt::kNativeRows<<" rows).\n"
        <<"Source Order List entries: "<<mod.orders.size()<<"; native Order List entries: "<<orders.size()<<".\n"
        <<"Orders (source zero-based):";for(auto p:mod.orders)report<<' '<<unsigned(p);
    report<<"\nOrders (native stable Pattern IDs):";for(auto id:orders)report<<' '<<id;
    report<<"\nInstrument ID = source Sample slot.\n\n"
        <<"| Source Pattern (zero-based) | Native ID, rows 0-31 | Native ID, rows 32-63 |\n"
        <<"| ---: | ---: | ---: |\n";
    for(unsigned p=0;p<source_patterns;++p)
        report<<"| "<<p<<" | "<<p+1<<" | "<<p+1+source_patterns<<" |\n";
    report<<"\nSD directory: "<<directory<<"\nRestart byte: "<<unsigned(mod.restart)
        <<" (not executed; 127 is a sentinel). Trailing bytes: "<<mod.trailing_bytes<<".\n\n"
        <<"## Runtime limitations and approximations\n\n"
        <<"Conversion success is not faithful playback. Saved orders/repeats are preserved; current player loops one selected pattern.\n"
        <<"No sample loops, dynamic FX, Amiga filter/mixer or legacy stereo placement; mono plays centered.\n"
        <<"WAV: unsigned PCM8 mono at 8363 Hz; root 60. Period 428 maps to note 60, period 856 to 48.\n"
        <<"Equal-tempered note playback approximates the integer period table. 8363 Hz is about +15.8 cents versus PAL 3546895/428 Hz.\n"
        <<"Nonempty effects are reported below, never copied into unassigned native FX IDs. C00 is not converted to NOTE OFF; 8xx is not PAN.\n"
        <<"Instrument-only cells update selection without a note; original MOD volume/selection side effects are not emulated.\n\n";
    btt::NewTune tune;std::string title=Text(mod.title);tune.title=title.c_str();
    tune.identity[0]='M';tune.identity[1]='O';tune.identity[2]='D'; // Deterministic import identity, not a security digest.
    uint64_t hash=14695981039346656037ull;
    auto hash_byte=[&](uint8_t b){hash=(hash^b)*1099511628211ull;};
    for(auto b:mod.title)hash_byte(b);for(auto p:mod.orders)hash_byte(p);
    for(const auto& s:mod.samples) {
        for(auto b:s.name)hash_byte(b);hash_byte(s.volume);hash_byte(s.finetune);
        for(unsigned n=0;n<4;++n){hash_byte(uint8_t(s.loop_start>>(8*n)));hash_byte(uint8_t(s.loop_length>>(8*n)));}
        for(auto b:s.pcm)hash_byte(b);
    }
    for(const auto& pattern:mod.patterns)for(const auto& cell:pattern) {
        hash_byte(uint8_t(cell.period));hash_byte(uint8_t(cell.period>>8));
        hash_byte(cell.sample);hash_byte(cell.effect);hash_byte(cell.operand);
    }
    for(unsigned i=0;i<8;++i)tune.identity[8+i]=uint8_t(hash>>(8*i));
    unsigned speed=6,bpm=125;
    const unsigned initial=mod.orders.front();
    for(unsigned c=0;c<4;++c) {
        const auto& cell=mod.patterns[initial][c];
        if(cell.effect==15 && cell.operand) {
            if(cell.operand>=32)bpm=cell.operand;else speed=cell.operand;
        }
    }
    tune.bpm=bpm*100;
    report<<"Initial source BPM: "<<bpm<<"; speed: "<<speed<<"; native BPM: "<<bpm<<".\n";
    if(speed!=6)report<<"UNSUPPORTED initial speed: native fixed four rows/quarter assumes speed 6.\n";
    tune.orders=orders.data();tune.order_count=unsigned(orders.size());
    std::array<std::string,31> paths,names;std::vector<btt::NewSample> samples;
    report<<"\n## Sample text policy\n\n"
        <<"Source names are fixed 22-byte fields with no declared charset. Explicit assumption: ISO-8859-1 (Latin-1), converted to UTF-8 without charset guessing.\n"
        <<"First NUL terminates text; remaining bytes are padding. Nonzero suffix bytes and control replacements (U+FFFD) are reported as lossy. All 22 raw bytes remain below.\n"
        <<"Nonblank names, including opaque/hexadecimal labels, are stored unchanged after decoding on actual PCM instruments only. Blank means only spaces, ASCII whitespace or Latin-1 NBSP.\n"
        <<"No truncation of the 22-byte field; at most 66 UTF-8 bytes after decoding, within the native 65536-byte section limit.\n"
        <<"Description tag 7 is unused: MOD provides no separate description. Future user-written descriptions must support instrument notes, including MIDI synth settings and patch notes.\n"
        <<"Current UI still derives Sample Name from the WAV basename; persisted INST Name does not change UI/runtime/protocol behavior.\n";
    report<<"\n## Sample facts (source slot, bytes, volume, signed finetune, loop byte start/length)\n\n";
    for(unsigned i=0;i<31;++i) {
        const auto& s=mod.samples[i];const int fine=s.finetune<8?s.finetune:int(s.finetune)-16;
        const auto text=DecodeName(s.name);
        report<<"slot "<<i+1<<": "<<s.pcm.size()<<", "<<unsigned(s.volume)<<", "<<fine<<", "
            <<s.loop_start<<'/'<<s.loop_length<<"; source text: "
            <<(text.utf8.empty()?"(empty)":ReportText(text.utf8))<<"; name hex ";Raw(report,s.name);report<<'\n';
        if(text.control_replaced)report<<"LOSSY slot "<<i+1<<": source control bytes replaced with U+FFFD in decoded text; raw bytes retained.\n";
        if(text.suffix_ignored)report<<"LOSSY slot "<<i+1<<": nonzero bytes after first NUL omitted from decoded text; raw bytes retained.\n";
        if(s.pcm.empty())continue;
        if(!text.blank)names[i]=text.utf8;
        unsigned cents=0;
        if(fine>0) {
            cents=unsigned(std::lround(fine*12.5));
            if(fine&1)report<<"APPROX slot "<<i+1<<": "<<fine*12.5<<" cents rounded to "<<cents<<" cents.\n";
        }else if(fine<0)report<<"UNSUPPORTED slot "<<i+1<<": negative tuning "<<fine*12.5<<" cents not applied (native unsigned fine field).\n";
        if(s.volume!=64)report<<"UNSUPPORTED slot "<<i+1<<": default volume not applied; PCM unchanged.\n";
        if(s.loop_length>2)report<<"UNSUPPORTED slot "<<i+1<<": forward sample loop not executed; one-shot approximation.\n";
        if(s.loop_length>2 && (s.loop_start>s.pcm.size() || s.loop_length>s.pcm.size()-std::min<size_t>(s.loop_start,s.pcm.size())))
            report<<"INVALID loop range at slot "<<i+1<<" (not used).\n";
        paths[i]=directory+"/sample"+std::to_string(i+1)+".wav";
        samples.push_back({i+1,paths[i].c_str(),60,uint16_t(cents),names[i].c_str()});candidate.waves[i]=Wave(s);
    }
    report<<"Nonempty samples: "<<samples.size()<<".\n\n## Cell diagnostics (zero-based pattern/row/channel)\n\n";
    std::vector<btt::Pattern> patterns(native_patterns);
    std::vector<btt::NewPattern> definitions;
    definitions.reserve(native_patterns);
    for(unsigned i=0;i<native_patterns;++i) {
        patterns[i].Clear(btt::kNativeRows,tune.channels);
        definitions.push_back({i+1,&patterns[i]});
    }
    for(unsigned p=0;p<source_patterns;++p) {
        for(unsigned r=0;r<halves*btt::kNativeRows;++r)for(unsigned c=0;c<4;++c) {
            const auto& source=mod.patterns[p][r*4+c];btt::Cell cell;
            auto where=[&](){report<<"p"<<p<<" r"<<r<<" c"<<c<<": ";};
            if(source.sample) {
                if(source.sample>31 || mod.samples[source.sample-1].pcm.empty())return fail("cell references empty/invalid sample");
                cell.instrument=source.sample;
            }
            if(source.period) {
                const auto it=std::find(std::begin(periods),std::end(periods),source.period);
                if(it==std::end(periods))return fail("non-table source period (no implicit rounding)");
                cell.note=uint8_t(48+(it-std::begin(periods)));
            }
            if(!source.period && source.sample){where();report<<"instrument-only selection retained; no trigger; volume side effects unsupported.\n";}
            if(source.effect || source.operand) {
                where();report<<std::hex<<std::uppercase<<unsigned(source.effect)<<std::setw(2)<<std::setfill('0')
                    <<unsigned(source.operand)<<std::dec<<std::nouppercase<<": ";
                if(source.effect==15 && p==initial && r==0 && source.operand)
                    report<<"initial timing folded into Tune BPM/speed facts";
                else if(source.effect==15 && source.operand==6 && p==initial && r==1 && speed==6)
                    report<<"initial speed 6 confirmation; native fixed grid unchanged";
                else report<<"UNSUPPORTED effect; not executed";
                if(source.effect==8)report<<"; ambiguous marker/pan semantics, no PAN mapping";
                if(source.effect==15 && source.operand<32 && source.operand!=6)report<<"; speed change cannot be represented by fixed native grid";
                report<<".\n";
            }
            const unsigned pattern_index=p+(r/btt::kNativeRows)*source_patterns;
            const unsigned native_row=r%btt::kNativeRows;
            patterns[pattern_index].Put(native_row*tune.channels+c,cell);
        }
    }
    for(auto& pattern:patterns)pattern.ready=true;
    tune.samples=samples.data();tune.sample_count=unsigned(samples.size());
    tune.patterns=definitions.data();tune.pattern_count=unsigned(definitions.size());
    auto bytes=std::make_shared<Bytes>();
    if(btt::WriteTune(*bytes,tune)!=btt::Result::Ok)return fail("native BTT v2 writer rejected conversion");
    btt::Document checked;btt::Workspace work;
    if(btt::Validate(bytes,checked,work)!=btt::Result::Ok)return fail("native reader rejected generated BTT");
    if(checked.status.unresolved_instruments || checked.status.unresolved_patterns || checked.status.unsupported_values)
        return fail("unexpected native BTT unresolved/unsupported data");
    report<<"\nNative BTT Validate: passed; sample paths are final SD-relative references, not host-resolved.\n";
    candidate.btt=bytes;candidate.report=report.str();output=std::move(candidate);error.clear();return true;
}
}
