#include "foundation.h"
#if !defined(ARDUINO)
#include "migration.h"
#endif
#include <algorithm>
#include <cstring>

namespace btt {
namespace {
uint32_t LE(const uint8_t* p,unsigned n) { uint32_t v=0; for(unsigned i=0;i<n;++i)v|=uint32_t(p[i])<<(i*8); return v; }
void Put(uint8_t* p,uint32_t v,unsigned n) { for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(8*i)); }
uint32_t Step(uint32_t c,const uint8_t* p,unsigned n) {
    for(unsigned i=0;i<n;++i) { c^=p[i]; for(unsigned b=0;b<8;++b)c=(c>>1)^(0xedb88320u&(0u-(c&1u))); } return c;
}
bool Type(const Entry& e,const char* t) { return !std::memcmp(e.type,t,4); }
bool Known(const Entry& e) { return Type(e,"TUNE")||Type(e,"ORDR")||Type(e,"PATT")||Type(e,"INST"); }
bool Read(const Reader& r,uint32_t at,void* p,unsigned n) {
    return n<=512 && at<=r.size() && n<=r.size()-at && r.read(at,p,n)==n;
}
// A section-limited block cursor. Logical accesses never seek/read per cell.
class Cursor {
    const Reader& r; Workspace& w; uint32_t at,end,base=0; unsigned available=0;
public:
    Cursor(const Reader& reader,Workspace& work,uint32_t begin,uint32_t n):r(reader),w(work),at(begin),end(begin+n){}
    bool bytes(uint8_t* p,unsigned n) {
        ++w.logical_fields;
        if(n>end-at)return false;
        while(n) {
            if(!available || at<base || at>=base+available) {
                base=at; available=std::min<uint32_t>(512u,end-at);
                if(!Read(r,base,w.block.data(),available))return false;
            }
            const auto take=std::min<uint32_t>(n,base+available-at);
            std::memcpy(p,w.block.data()+at-base,take); at+=take; p+=take; n-=take;
        } return true;
    }
};
Result Crc(const Reader& r,uint32_t at,uint32_t length,Workspace& w,uint32_t& value,bool whole=false,uint32_t* raw_crc=nullptr) {
    uint32_t c=0xffffffffu,raw=0xffffffffu;
    while(length) {
        const auto n=std::min<uint32_t>(512u,length);
        if(!Read(r,at,w.block.data(),n))return Result::Io;
        if(raw_crc)raw=Step(raw,w.block.data(),n);
        if(whole && at==0) { c=Step(c,w.block.data(),20); c=Step(c,w.block.data()+24,n-24); }
        else c=Step(c,w.block.data(),n);
        at+=n; length-=n;
    } value=c^0xffffffffu;if(raw_crc)*raw_crc=raw^0xffffffffu;return Result::Ok;
}
Result Check(const Reader& r,const Entry& e,Workspace& w) {
    uint32_t crc=0; const auto result=Crc(r,e.offset,e.length,w,crc);
    return result!=Result::Ok?result:crc==e.crc?Result::Ok:Result::Invalid;
}
unsigned Encoding(const Entry& e,unsigned tag) {
    if(Type(e,"TUNE")) { constexpr unsigned a[]={0,4,5,3,1,3,3}; return tag<7?a[tag]:0; }
    if(Type(e,"PATT")) { constexpr unsigned a[]={0,2,6,2}; return tag<4?a[tag]:0; }
    if(Type(e,"ORDR"))return tag==1?6:0;
    if(Type(e,"INST")) { constexpr unsigned a[]={0,2,6,2,2,2,5,5};return tag<8?a[tag]:0; }
    return 0;
}
unsigned Required(const Entry& e) { return Type(e,"TUNE")?6:Type(e,"PATT")?3:1; }
// Complete TLV framing/duplicates, including unknown tags. Only seven known spans
// survive this scan; optional payloads stay in immutable backing.
void StartFields(const Entry& e,Workspace& w,ValidationFields& scan) {
    w.fields={};
    w.field_count=0;
    scan={};
    scan.field_at=e.offset;
}

Result StepText(const Reader& r,Workspace& w,ValidationFields& scan) {
    const auto n=std::min<uint32_t>(512,scan.text_end-scan.text_at);
    if(!Read(r,scan.text_at,w.block.data(),n))return Result::Io;
    w.logical_fields+=n;
    if(!scan.text.Feed(w.block.data(),n))return Result::Invalid;
    scan.text_at+=n;
    return scan.text_at==scan.text_end && !scan.text.Complete()?Result::Invalid:Result::Ok;
}

void StartText(ValidationFields& scan,uint32_t at,uint32_t length) {
    scan.text={};
    scan.text_at=at;
    scan.text_end=at+length;
}

BTT_FLASHMEM("validation_field") Result StepFields(const Reader& r,const Entry& e,Workspace& w,
                                        Status& status,unsigned version,ValidationFields& scan) {
    if(scan.text_at!=scan.text_end)return StepText(r,w,scan);
    const unsigned last_required=Required(e);
    const unsigned first_required=version==kNativeVersion && Type(e,"PATT")?2:1;
    auto& at=scan.field_at;
    const auto end=e.offset+e.length;
    if(at==end) {
        for(unsigned tag=first_required;tag<=last_required;++tag)if(!w.fields[tag].present)return Result::Invalid;
        scan.done=true;
        return Result::Ok;
    }
    uint8_t h[8]; if(end-at<8)return Result::Invalid;
    if(!Read(r,at,h,8))return Result::Io;
    ++w.logical_fields;
    const unsigned tag=LE(h,2),encoding=h[2],flags=h[3];const uint32_t n=LE(h+4,4); at+=8;
    if(n>end-at)return Result::Invalid;
    if(w.field_count==256)return Result::Capacity;
    for(unsigned i=0;i<w.field_count;++i)if(w.tags[i]==tag)return Result::Invalid;
    w.tags[w.field_count++]=uint16_t(tag);
    if(flags&~1u)return Result::Unsupported;
    if(tag==1 && first_required==2)return Result::Unsupported;
    const auto expected=Encoding(e,tag); const bool required=tag>=first_required && tag<=last_required;
    if(required && flags!=1)return Result::Invalid;
    if(!expected && flags)return Result::Unsupported;
    if(expected && encoding!=expected) {
        if(encoding>=1 && encoding<=6)return Result::Invalid;
        if(required || flags)return Result::Unsupported;
        status.unsupported_values=true;
    }
    if(encoding>=1 && encoding<=4) {
        constexpr unsigned sizes[]={0,1,2,4,16};if(n!=sizes[encoding])return Result::Invalid;
    }
    if(encoding==5)StartText(scan,at,n);
    if(expected)w.fields[tag]={at,n,uint8_t(encoding),true};
    at+=n;
    return Result::Ok;
}

Result Fields(const Reader& r,const Entry& e,Workspace& w,Status& status,unsigned version=kLegacyVersion) {
    ValidationFields scan;
    StartFields(e,w,scan);
    while(!scan.done) {
        const auto result=StepFields(r,e,w,status,version,scan);
        if(result!=Result::Ok)return result;
    }
    return Result::Ok;
}
Result Scalar(const Reader& r,Span s,uint32_t& value) {
    uint8_t b[4];if(s.length>4)return Result::Invalid;
    if(!Read(r,s.offset,b,s.length))return Result::Io;
    value=LE(b,s.length);return Result::Ok;
}
Result Cells(const Document& d,const Entry& e,Workspace& w,Status& status,Pattern* out,unsigned capacity,bool fields_checked=false) {
    const auto& r=*d.backing;
    auto result=Result::Ok;
    if(!fields_checked && (result=Fields(r,e,w,status,d.major))!=Result::Ok)return result;
    uint32_t rows=kNativeRows,codec;
    if(d.major==kLegacyVersion && (result=Scalar(r,w.fields[1],rows))!=Result::Ok)return result;
    if((result=Scalar(r,w.fields[3],codec))!=Result::Ok)return result;
    if(!rows)return Result::Invalid;
    if(rows>64 || rows*d.channels>capacity)return Result::Capacity;
    if(codec<1 || codec>4)return Result::Unsupported;
    const bool sparse=codec==2 || codec==4,wide=codec>=3;
    const unsigned stride=wide?15:12,total=rows*d.channels; unsigned count=total;
    const auto payload=w.fields[2];Cursor cursor(r,w,payload.offset,payload.length);
    uint8_t b[17];
    if(sparse) { if(payload.length<2)return Result::Invalid; if(!cursor.bytes(b,2))return Result::Io;count=LE(b,2); }
    if(count>total || payload.length!=(sparse?2u:0u)+count*(stride+(sparse?2:0)))return Result::Invalid;
    if(out)out->Clear(rows,d.channels);
    unsigned previous=0;
    for(unsigned i=0;i<count;++i) {
        unsigned position=i;
        if(sparse) {
            if(!cursor.bytes(b,2))return Result::Io;
            position=LE(b,2);
            if(position>=total || (i && position<=previous))return Result::Invalid;
            previous=position;
        }
        if(!cursor.bytes(b,stride))return Result::Io;
        Cell c;c.note=b[0];c.timing=b[1];c.instrument=LE(b+2,4);
        if(!((c.note>=24 && c.note<=127)||c.note>=254)||c.timing>1)return Result::Invalid;
        if(c.instrument>=d.next_instrument)return Result::Invalid;
        if(c.instrument && !Find(d,"INST",c.instrument))status.unresolved_instruments=true;
        unsigned at=6;bool nondefault=c.note!=255 || c.timing || c.instrument;
        for(unsigned f=0;f<3;++f) {
            c.fx[f]=uint16_t(LE(b+at,wide?2:1));at+=wide?2:1;c.values[f]=b[at++];
            if(!c.fx[f] && c.values[f])return Result::Invalid;
            if(c.fx[f]) {status.unsupported_values=true;nondefault=true;}
        }
        if(sparse && !nondefault)return Result::Invalid;
        if(out)out->Put(position,c);
    }
    if(out)out->ready=true;
    return Result::Ok;
}
}

const Entry* Find(const Document& d,const char* type,uint32_t id) {
    for(unsigned i=0;i<d.count;++i)if(d.entries[i].id==id && Type(d.entries[i],type))return &d.entries[i];
    return nullptr;
}
void Validation::Begin(ReaderOwner source,Document& d,Limits limits,bool raw_crc,const uint32_t* stored_crc) noexcept {
    *this=Validation{};
    d.accepted=false;d.backing=std::move(source);d.count=0;d.status={};
    limits_=limits;
    raw_requested_=raw_crc;
    if(stored_crc) {
        whole_checked_=true;
        crc_=*stored_crc^0xffffffffu;
    }
    phase_=Phase::Header;
}

void Validation::Step(Document& d,Workspace& w) {
    if(Done())return;
    instrument_=0;
    result_=Advance(d,w);
    if(result_!=Result::Ok)phase_=Phase::Done;
    d.accepted=Done() && result_==Result::Ok;
}

Result Validation::Advance(Document& d,Workspace& w) {
    if(!d.backing || !d.backing->identity())return Result::Backing;
    const auto& r=*d.backing;
    auto result=Result::Ok;
    switch(phase_) {
    case Phase::Header: {
        uint8_t h[32];
        if(r.size()<32)return Result::Invalid;
        if(r.size()>1048576)return Result::Capacity;
        if(!Read(r,0,h,32))return Result::Io;
        if(std::memcmp(h,"BTT1",4))return Result::Invalid;
        d.major=uint16_t(LE(h+4,2));
        if((d.major!=kLegacyVersion && d.major!=kNativeVersion) || LE(h+24,4))return Result::Unsupported;
        count_=uint16_t(LE(h+12,2));d.minor=uint16_t(LE(h+6,2));
        d.saved_bytes=r.size();d.whole_crc=LE(h+20,4);
        if(LE(h+8,4)!=32 || LE(h+14,2)!=24 || LE(h+16,4)!=r.size() || LE(h+28,4) || !count_)return Result::Invalid;
        if(count_>256 || count_>limits_.entries)return Result::Capacity;
        end_=32+count_*24;
        if(whole_checked_ && (crc_^0xffffffffu)!=d.whole_crc)return Result::Invalid;
        phase_=whole_checked_?Phase::Entry:Phase::Whole;
        return Result::Ok;
    }
    case Phase::Whole: {
        const auto n=std::min<uint32_t>(512,r.size()-position_);
        if(!Read(r,position_,w.block.data(),n))return Result::Io;
        if(raw_requested_)raw_=btt::Step(raw_,w.block.data(),n);
        if(position_==0) {
            crc_=btt::Step(crc_,w.block.data(),20);
            crc_=btt::Step(crc_,w.block.data()+24,n-24);
        } else crc_=btt::Step(crc_,w.block.data(),n);
        position_+=n;
        if(position_!=r.size())return Result::Ok;
        if((crc_^0xffffffffu)!=d.whole_crc)return Result::Invalid;
        phase_=Phase::Entry;
        return Result::Ok;
    }
    case Phase::Entry: {
        if(d.count==count_) {
            if(end_!=r.size() || tunes_!=1 || orders_!=1 || !patterns_)return Result::Invalid;
            if(patterns_>limits_.patterns || instruments_>limits_.instruments)return Result::Capacity;
            StartFields(*Find(d,"TUNE",0),w,fields_);
            phase_=Phase::Tune;
            return Result::Ok;
        }
        uint8_t b[24];if(!Read(r,32+d.count*24,b,24))return Result::Io;
        auto& e=d.entries[d.count];std::memcpy(e.type,b,4);e.id=LE(b+4,4);e.offset=LE(b+8,4);e.length=LE(b+12,4);e.crc=LE(b+16,4);e.flags=LE(b+20,4);
        if(e.offset!=end_ || end_>r.size() || e.length>r.size()-end_)return Result::Invalid;
        if(e.length>65536)return Result::Capacity;
        if(e.flags&~1u)return Result::Unsupported;
        if(Known(e)) {
            if(e.flags!=1)return Result::Invalid;
            if(Type(e,"TUNE")) {if(e.id)return Result::Invalid;++tunes_;}
            if(Type(e,"ORDR")) {if(e.id)return Result::Invalid;++orders_;}
            if(Type(e,"PATT")) {if(!e.id)return Result::Invalid;++patterns_;}
            if(Type(e,"INST")) {if(!e.id)return Result::Invalid;++instruments_;}
        } else if(e.flags)return Result::Unsupported;
        for(unsigned j=0;j<d.count;++j)if(e.id==d.entries[j].id && !std::memcmp(e.type,d.entries[j].type,4))return Result::Invalid;
        position_=e.offset;
        end_+=e.length;
        ++d.count;
        crc_=0xffffffffu;
        phase_=Phase::Section;
        return Result::Ok;
    }
    case Phase::Section: {
        const auto n=std::min<uint32_t>(512,end_-position_);
        if(n && !Read(r,position_,w.block.data(),n))return Result::Io;
        crc_=btt::Step(crc_,w.block.data(),n);
        position_+=n;
        if(position_!=end_)return Result::Ok;
        if((crc_^0xffffffffu)!=d.entries[d.count-1].crc)return Result::Invalid;
        phase_=Phase::Entry;
        return Result::Ok;
    }
    case Phase::Tune: {
        const auto* tune=Find(d,"TUNE",0);
        result=StepFields(r,*tune,w,d.status,kLegacyVersion,fields_);
        if(result!=Result::Ok || !fields_.done)return result;
        uint8_t id[16];if(!Read(r,w.fields[1].offset,id,16))return Result::Io;
        bool nonzero=false;for(auto b:id)nonzero|=b!=0;
        if(!nonzero || w.fields[2].length>255)return Result::Invalid;
        if((result=Scalar(r,w.fields[3],d.bpm))!=Result::Ok)return result;
        uint32_t channels;
        if((result=Scalar(r,w.fields[4],channels))!=Result::Ok)return result;
        d.channels=channels;
        if((result=Scalar(r,w.fields[5],d.next_instrument))!=Result::Ok)return result;
        if((result=Scalar(r,w.fields[6],d.next_pattern))!=Result::Ok)return result;
        if(!d.bpm || !channels || !d.next_instrument || !d.next_pattern)return Result::Invalid;
        if(channels>8)return Result::Capacity;
        if(d.bpm<3200 || d.bpm>30000)d.status.unsupported_values=true;
        phase_=Phase::Content;
        return Result::Ok;
    }
    case Phase::Content: {
        if(index_==d.count) {
            phase_=Phase::Done;
            return Result::Ok;
        }
        const auto& e=d.entries[index_];
        if(!Known(e) || Type(e,"TUNE")) {
            ++index_;
            return Result::Ok;
        }
        if(!fields_started_) {
            StartFields(e,w,fields_);
            fields_started_=true;
        }
        result=StepFields(r,e,w,d.status,d.major,fields_);
        if(result!=Result::Ok || !fields_.done)return result;
        fields_started_=false;
        ++index_;
        if(Type(e,"PATT")) {
            if(e.id>=d.next_pattern)return Result::Invalid;
            return Cells(d,e,w,d.status,nullptr,limits_.cells,true);
        }
        if(Type(e,"ORDR")) {
            const auto orders=w.fields[1];
            if(orders.length%4)return Result::Invalid;
            if(orders.length/4>limits_.orders)return Result::Capacity;
            Cursor cursor(r,w,orders.offset,orders.length);
            uint8_t b[4];
            for(unsigned j=0;j<orders.length/4;++j) {
                if(!cursor.bytes(b,4))return Result::Io;
                const auto ref=LE(b,4);
                if(!ref || ref>=d.next_pattern)return Result::Invalid;
                if(!Find(d,"PATT",ref))d.status.unresolved_patterns=true;
            }
            return Result::Ok;
        }
        if(e.id>=d.next_instrument)return Result::Invalid;
        uint32_t type;
        if((result=Scalar(r,w.fields[1],type))!=Result::Ok)return result;
        if(type<1 || type>3)d.status.unsupported_values=true;
        for(unsigned tag=3;tag<=5;++tag)if(w.fields[tag].present && w.fields[tag].encoding==2) {
            uint32_t value;
            if((result=Scalar(r,w.fields[tag],value))!=Result::Ok)return result;
            if((tag==3 && (type!=1 || value<24 || value>127)) || (tag==4 && (type!=1 || value>99)) ||
               (tag==5 && (type!=2 || value<1 || value>16)))d.status.unsupported_values=true;
        }
        const auto resource=w.fields[2];
        if(resource.present) {
            d.status.resources_unchecked=true;
            if(resource.encoding==6) {
                if(!resource.length)return Result::Invalid;
                StartText(fields_,resource.offset+1,resource.length-1);
                phase_=Phase::Resource;
                return Result::Ok;
            }
        }
        instrument_=e.id;
        return Result::Ok;
    }
    case Phase::Resource:
        if(fields_.text_at!=fields_.text_end) {
            result=StepText(r,w,fields_);
            if(result!=Result::Ok || fields_.text_at!=fields_.text_end)return result;
        }
        instrument_=d.entries[index_-1].id;
        phase_=Phase::Content;
        return Result::Ok;
    case Phase::Done:
        return result_;
    }
    return Result::Invalid;
}

Result Validate(ReaderOwner source,Document& d,Workspace& w,Limits limits,uint32_t* raw_crc) {
    Validation validation;
    validation.Begin(std::move(source),d,limits,raw_crc!=nullptr);
    while(!validation.Done())validation.Step(d,w);
    const auto result=validation.Status();
    if(raw_crc && result==Result::Ok)*raw_crc=validation.RawCrc();
    return result;
}

Result Materialize(const Document& d,uint32_t id,Pattern& p,Workspace& w,unsigned capacity) {
    p.ready=false;
    if(!d.accepted || !d.backing)return Result::Backing;
    const auto* e=Find(d,"PATT",id);if(!e)return Result::Invalid;
    auto result=Check(*d.backing,*e,w);if(result!=Result::Ok)return result;
    auto status=d.status;return Cells(d,*e,w,status,&p,std::min(Pattern::kCellCapacity,capacity));
}

namespace {
BTT_FLASHMEM("instrument_fields") Result ReadInstrumentFields(const Document& d,const Entry& entry,
                                                          const Workspace& w,SavedInstrument& out) {
    const auto* e=&entry;
    const auto id=e->id;
    Result result=Result::Ok;
    SavedInstrument value;value.id=id;value.section_offset=e->offset;value.section_length=e->length;
    uint32_t n=0;result=Scalar(*d.backing,w.fields[1],n);if(result!=Result::Ok)return result;
    value.type=static_cast<uint16_t>(n);
    const auto resource=w.fields[2];
    if(resource.present) {value.resource_present=true;value.resource_offset=resource.offset;value.resource_length=resource.length;value.resource_encoding=resource.encoding;}
    uint16_t* values[]={&value.root,&value.fine,&value.midi};
    for(unsigned i=0;i<3;++i) {
        const auto field=w.fields[3+i];
        if(!field.present)continue;
        value.present|=uint8_t(1u<<i);
        if(field.encoding==2) {
            result=Scalar(*d.backing,field,n);if(result!=Result::Ok)return result;
            value.understood|=uint8_t(1u<<i);*values[i]=static_cast<uint16_t>(n);
        }
    }
    out=value;return Result::Ok;
}
}

Result Validation::ReadCheckedInstrument(const Document& d,const Workspace& w,SavedInstrument& out) const {
    if(!instrument_ || !index_ || !d.backing)return Result::Backing;
    return ReadInstrumentFields(d,d.entries[index_-1],w,out);
}

Result InspectInstrument(const Document& d,uint32_t id,SavedInstrument& out,Workspace& w) {
    if(!d.accepted || !d.backing)return Result::Backing;
    const auto* e=Find(d,"INST",id);if(!e)return Result::Invalid;
    auto result=Check(*d.backing,*e,w);if(result!=Result::Ok)return result;
    auto status=d.status;result=Fields(*d.backing,*e,w,status);if(result!=Result::Ok)return result;
    return ReadInstrumentFields(d,*e,w,out);
}

namespace {
// Build one section at a time, copying opaque data through the one work block.
// This sink supports a dry CRC/length pass, then exact bounded writes.
struct Sink {
    Writer* writer; uint32_t at,crc=0xffffffffu;
    BTT_FLASHMEM("sink_bytes") bool bytes(const uint8_t* b,unsigned n) {
        if(writer && writer->write(at,b,n)!=n)return false;
        crc=Step(crc,b,n);at+=n;return true;
    }
};
BTT_FLASHMEM("copy") Result Copy(const Reader& r,uint32_t at,uint32_t n,Workspace& w,Sink& sink) {
    while(n) {
        const auto take=std::min<uint32_t>(512u,n);
        if(!Read(r,at,w.block.data(),take))return Result::Io;
        if(!sink.bytes(w.block.data(),take))return Result::Io;
        at+=take;n-=take;
    }
    return Result::Ok;
}
bool DenseCells(Sink&,const Pattern&,unsigned first,unsigned count);
BTT_FLASHMEM("emit") Result Emit(const Document& d,const Entry& e,Workspace& w,uint32_t bpm,Sink& sink,
    uint32_t pattern_id,const Pattern* pattern,const SampleResourceEdit* sample,bool insert_sample_defaults) {
    auto& r=*d.backing;
    if(pattern && Type(e,"PATT") && e.id==pattern_id) {
        Status status;auto result=Fields(r,e,w,status,d.major);if(result!=Result::Ok)return result;
        const unsigned rows=pattern->rows;
        if(!pattern->ready || !rows || rows>64 || pattern->channels!=d.channels ||
           rows*d.channels>Pattern::kCellCapacity)return Result::Invalid;
        // Preserve all TLVs and their order. Only cells and their codec change.
        for(uint32_t at=e.offset;at<e.offset+e.length;) {
            uint8_t h[8];if(!Read(r,at,h,8))return Result::Io;
            const auto tag=LE(h,2),n=LE(h+4,4);at+=8;
            if(tag==2)Put(h+4,rows*d.channels*15,4);
            if(!sink.bytes(h,8))return Result::Io;
            if(tag==2) {
                if(!DenseCells(sink,*pattern,0,rows*d.channels))return Result::Io;
            } else if(tag==1) {uint8_t b[4];Put(b,rows,n);if(!sink.bytes(b,n))return Result::Io;}
            else if(tag==3) {uint8_t b[2]={3,0};if(!sink.bytes(b,2))return Result::Io;}
            else if((result=Copy(r,at,n,w,sink))!=Result::Ok)return result;
            at+=n;
        }
        return Result::Ok;
    }
    if(sample && Type(e,"INST")) {
        if(e.id!=sample->instrument_id)return Copy(r,e.offset,e.length,w,sink);
        Status status;
        auto result=Fields(r,e,w,status);if(result!=Result::Ok)return result;
        const auto resource=w.fields[2];
        uint32_t type;
        if((result=Scalar(r,w.fields[1],type))!=Result::Ok)return result;
        if(type!=1 || !resource.present || resource.encoding!=6 || !resource.length)return Result::Unsupported;
        uint8_t header[9];
        if(!Read(r,resource.offset-8,header,sizeof(header)))return Result::Io;
        if(header[8]!=0)return Result::Unsupported;
        const auto begin=resource.offset-8;
        const auto end=resource.offset+resource.length;
        if((result=Copy(r,e.offset,begin-e.offset,w,sink))!=Result::Ok)return result;
        Put(header+4,uint32_t(sample->path.size()+1),4);
        if(!sink.bytes(header,sizeof(header)) ||
           !sink.bytes(reinterpret_cast<const uint8_t*>(sample->path.data()),unsigned(sample->path.size())))return Result::Io;
        return Copy(r,end,e.offset+e.length-end,w,sink);
    }
    if((!Type(e,"INST") || !insert_sample_defaults) && !(Type(e,"TUNE") && bpm))
        return Copy(r,e.offset,e.length,w,sink);
    Status status;auto result=Fields(r,e,w,status);if(result!=Result::Ok)return result;
    if(Type(e,"TUNE")) {
        const auto s=w.fields[3];
        if((result=Copy(r,e.offset,s.offset-e.offset,w,sink))!=Result::Ok)return result;
        uint8_t b[4];Put(b,bpm,4);if(!sink.bytes(b,4))return Result::Io;
        return Copy(r,s.offset+4,e.offset+e.length-s.offset-4,w,sink);
    }
    uint32_t type;if((result=Scalar(r,w.fields[1],type))!=Result::Ok)return result;
    const bool root=!w.fields[3].present,fine=!w.fields[4].present;
    if(type==1 && w.field_count+unsigned(root)+unsigned(fine)>256)return Result::Capacity;
    if((result=Copy(r,e.offset,e.length,w,sink))!=Result::Ok)return result;
    if(type==1)for(unsigned tag=3;tag<=4;++tag)if(tag==3?root:fine) {
        uint8_t b[10]{};Put(b,tag,2);b[2]=2;Put(b+4,2,4);Put(b+8,tag==3?60:0,2);
        if(!sink.bytes(b,10))return Result::Io;
    }
    return Result::Ok;
}
BTT_FLASHMEM("wire") void Wire(const Entry& e,uint8_t* b) {
    std::memcpy(b,e.type,4);Put(b+4,e.id,4);Put(b+8,e.offset,4);Put(b+12,e.length,4);Put(b+16,e.crc,4);Put(b+20,e.flags,4);
}
template<class EmitSection>
Result WriteSections(Writer& output,unsigned version,Entry* entries,unsigned count,EmitSection emit) {
    uint32_t end=32+count*24;
    for(unsigned i=0;i<count;++i) {
        auto& e=entries[i];e.offset=end;
        Sink dry{nullptr,end};if(const auto result=emit(i,dry);result!=Result::Ok)return result;
        e.length=dry.at-end;e.crc=dry.crc^0xffffffffu;end=dry.at;
        if(e.length>65536)return Result::Capacity;
    }
    // Same existing 1 MiB profile as Validate/Rewrite; refuse composition
    // before touching the destination, without changing document acceptance.
    if(end>1048576)return Result::Capacity;
    if(!output.resize(end))return Result::Io;
    uint8_t h[32]{};std::memcpy(h,"BTT1",4);Put(h+4,version,2);Put(h+8,32,4);
    Put(h+12,count,2);Put(h+14,24,2);Put(h+16,end,4);
    uint32_t whole=Step(0xffffffffu,h,20);whole=Step(whole,h+24,8);
    for(unsigned i=0;i<count;++i) {
        uint8_t b[24];Wire(entries[i],b);whole=Step(whole,b,24);
        if(output.write(32+i*24,b,24)!=24)return Result::Io;
    }
    Sink sink{&output,32+count*24};sink.crc=whole;
    for(unsigned i=0;i<count;++i)
        if(const auto result=emit(i,sink);result!=Result::Ok)return result;
    Put(h+20,sink.crc^0xffffffffu,4);
    return output.write(0,h,32)==32?Result::Ok:Result::Io;
}
bool DenseCells(Sink& sink,const Pattern& pattern,unsigned first,unsigned count) {
    for(unsigned i=first;i<first+count;++i) {
        const auto c=pattern.At(i);uint8_t b[15];b[0]=c.note;b[1]=c.timing;Put(b+2,c.instrument,4);
        for(unsigned f=0;f<3;++f){Put(b+6+f*3,c.fx[f],2);b[8+f*3]=c.values[f];}
        if(!sink.bytes(b,15))return false;
    }
    return true;
}

}
Result Rewrite(const Document& d,Writer& output,Workspace& w,uint32_t bpm,uint32_t pattern_id,const Pattern* pattern,
    const SampleResourceEdit* sample,bool insert_sample_defaults) {
    if(!d.accepted || !d.backing || !output.identity() || output.identity()==d.backing->identity())return Result::Backing;
    if(pattern && (!pattern_id || !Find(d,"PATT",pattern_id)))return Result::Invalid;
    if(pattern && d.major==kNativeVersion && pattern->rows!=kNativeRows)return Result::Unsupported;
    if(sample && (!Find(d,"INST",sample->instrument_id) || sample->path.empty() ||
       sample->path.size()>255 || sample->path.find('\0')!=std::string_view::npos))return Result::Invalid;
    // Check immutable backing integrity again before touching temporary output.
    uint8_t h[32];if(!Read(*d.backing,0,h,32))return Result::Io;
    if(d.backing->size()!=d.saved_bytes || LE(h+20,4)!=d.whole_crc)return Result::Backing;
    uint32_t crc;auto result=Crc(*d.backing,0,d.backing->size(),w,crc,true);
    if(result!=Result::Ok)return result;
    if(crc!=d.whole_crc)return Result::Backing;
    uint32_t end=32+d.count*24;
    // Directory is generated from one dry section at a time; no duplicate index.
    for(unsigned i=0;i<d.count;++i) {
        const auto& e=d.entries[i];Sink dry{nullptr,end};
        if((result=Emit(d,e,w,bpm,dry,pattern_id,pattern,sample,insert_sample_defaults))!=Result::Ok)return result;
        Entry changed=e;changed.offset=end;changed.length=dry.at-end;changed.crc=dry.crc^0xffffffffu;
        if(changed.length>65536 || dry.at>1048576)return Result::Capacity;
        uint8_t b[24];Wire(changed,b);if(output.write(32+i*24,b,24)!=24)return Result::Io;
        end=dry.at;
    }
    Put(h+16,end,4);Put(h+20,0,4);
    if(!output.resize(end))return Result::Io;
    // Whole CRC includes the new directory. Recompute its deterministic entries.
    uint32_t whole=Step(0xffffffffu,h,20);whole=Step(whole,h+24,8);
    uint32_t at=32+d.count*24;
    for(unsigned i=0;i<d.count;++i) {
        const auto& e=d.entries[i];Sink dry{nullptr,at};
        if((result=Emit(d,e,w,bpm,dry,pattern_id,pattern,sample,insert_sample_defaults))!=Result::Ok)return result;
        Entry changed=e;changed.offset=at;changed.length=dry.at-at;changed.crc=dry.crc^0xffffffffu;
        uint8_t b[24];Wire(changed,b);whole=Step(whole,b,24);at=dry.at;
    }
    Sink sink{&output,32+d.count*24};sink.crc=whole;
    for(unsigned i=0;i<d.count;++i)
        if((result=Emit(d,d.entries[i],w,bpm,sink,pattern_id,pattern,sample,insert_sample_defaults))!=Result::Ok)return result;
    Put(h+20,sink.crc^0xffffffffu,4);
    if(output.write(0,h,32)!=32)return Result::Io;
    return Result::Ok;
}
Result WriteEmptyTune(Writer& output,Workspace& work,unsigned rows,const uint8_t (&identity)[16],uint32_t bpm) {
    if(rows!=kNativeRows)return Result::Unsupported;
    if(bpm<3200 || bpm>30000)return Result::Invalid;
    bool nonzero=false;for(auto b:identity)nonzero|=b!=0;if(!nonzero)return Result::Invalid;
    auto& b=work.block;b.fill(0);unsigned at=104;
    auto field=[&](unsigned tag,unsigned encoding,const void* bytes,unsigned n) {
        Put(b.data()+at,tag,2);b[at+2]=encoding;b[at+3]=1;Put(b.data()+at+4,n,4);at+=8;
        if(n)std::memcpy(b.data()+at,bytes,n);at+=n;
    };
    auto scalar=[&](unsigned tag,unsigned n,uint32_t value) {
        uint8_t bytes[4];Put(bytes,value,n);field(tag,n==1?1:n==2?2:3,bytes,n);
    };
    Entry sections[3]{};
    std::memcpy(sections[0].type,"TUNE",4);sections[0].offset=at;
    field(1,4,identity,16);field(2,5,nullptr,0);scalar(3,4,bpm);scalar(4,1,8);scalar(5,4,1);scalar(6,4,2);
    sections[0].length=at-sections[0].offset;
    std::memcpy(sections[1].type,"ORDR",4);sections[1].offset=at;
    uint8_t order[4]={1,0,0,0};field(1,6,order,4);sections[1].length=at-sections[1].offset;
    std::memcpy(sections[2].type,"PATT",4);sections[2].id=1;sections[2].offset=at;
    uint8_t empty[2]{};field(2,6,empty,2);scalar(3,2,4);sections[2].length=at-sections[2].offset;
    std::memcpy(b.data(),"BTT1",4);Put(b.data()+4,kNativeVersion,2);Put(b.data()+8,32,4);Put(b.data()+12,3,2);Put(b.data()+14,24,2);Put(b.data()+16,at,4);
    for(unsigned i=0;i<3;++i) {
        auto& e=sections[i];e.flags=1;e.crc=Step(0xffffffffu,b.data()+e.offset,e.length)^0xffffffffu;
        Wire(e,b.data()+32+i*24);
    }
    auto crc=Step(0xffffffffu,b.data(),20);crc=Step(crc,b.data()+24,at-24);Put(b.data()+20,crc^0xffffffffu,4);
    return output.resize(at) && output.write(0,b.data(),at)==at?Result::Ok:Result::Io;
}
Result WriteTune(Writer& output,const NewTune& tune,unsigned version) {
    if(version!=kLegacyVersion && version!=kNativeVersion)return Result::Unsupported;
    if(!tune.title || std::strlen(tune.title)>255 || !tune.channels || tune.channels>8 ||
       tune.bpm<3200 || tune.bpm>30000 || !tune.pattern_count || tune.pattern_count>32 ||
       tune.sample_count>99 || tune.order_count>1024 || !tune.patterns ||
       (tune.sample_count && !tune.samples) || (tune.order_count && !tune.orders))return Result::Invalid;
    bool identity=false;for(auto b:tune.identity)identity|=b!=0;if(!identity)return Result::Invalid;
    uint32_t next_sample=1,next_pattern=1;
    for(unsigned i=0;i<tune.sample_count;++i) {
        const auto& s=tune.samples[i];
        if(!s.id || s.id==UINT32_MAX || !s.path || std::strlen(s.path)>255 ||
           s.root<24 || s.root>127 || s.fine>99)return Result::Invalid;
        if(s.name && std::strlen(s.name)>65536)return Result::Capacity;
        for(unsigned j=0;j<i;++j)if(tune.samples[j].id==s.id)return Result::Invalid;
        next_sample=std::max(next_sample,s.id+1);
    }
    for(unsigned i=0;i<tune.pattern_count;++i) {
        const auto& p=tune.patterns[i];
        if(!p.id || p.id==UINT32_MAX || !p.pattern || !p.pattern->ready ||
           !p.pattern->rows || p.pattern->rows>64 || p.pattern->channels!=tune.channels ||
           p.pattern->rows*tune.channels>Pattern::kCellCapacity)return Result::Invalid;
        if(version==kNativeVersion && p.pattern->rows!=kNativeRows)return Result::Unsupported;
        for(unsigned j=0;j<i;++j)if(tune.patterns[j].id==p.id)return Result::Invalid;
        next_pattern=std::max(next_pattern,p.id+1);
    }
    for(unsigned i=0;i<tune.order_count;++i) {
        bool found=false;for(unsigned j=0;j<tune.pattern_count;++j)found|=tune.orders[i]==tune.patterns[j].id;
        if(!found)return Result::Invalid;
    }
    const unsigned count=2+tune.sample_count+tune.pattern_count;
    auto emit=[&](unsigned index,Sink& sink) {
        auto field=[&](unsigned tag,unsigned encoding,const void* bytes,unsigned n,bool required=true) {
            uint8_t h[8]{};Put(h,tag,2);h[2]=uint8_t(encoding);h[3]=required;Put(h+4,n,4);
            return sink.bytes(h,8) && sink.bytes(static_cast<const uint8_t*>(bytes),n);
        };
        auto scalar=[&](unsigned tag,unsigned n,uint32_t value,bool required=true) {
            uint8_t b[4];Put(b,value,n);return field(tag,n==1?1:n==2?2:3,b,n,required);
        };
        if(index==0)return field(1,4,tune.identity.data(),16) &&
            field(2,5,tune.title,unsigned(std::strlen(tune.title))) && scalar(3,4,tune.bpm) &&
            scalar(4,1,tune.channels) && scalar(5,4,next_sample) && scalar(6,4,next_pattern);
        if(index==1) {
            uint8_t h[8]={1,0,6,1};Put(h+4,tune.order_count*4,4);
            if(!sink.bytes(h,8))return false;
            for(unsigned i=0;i<tune.order_count;++i) {uint8_t b[4];Put(b,tune.orders[i],4);if(!sink.bytes(b,4))return false;}
            return true;
        }
        if(index<2+tune.sample_count) {
            const auto& s=tune.samples[index-2];
            // Resource encoding 6 starts with 0 = SD-relative, then UTF-8 bytes.
            uint8_t resource[256]{};const auto n=unsigned(std::strlen(s.path));
            std::memcpy(resource+1,s.path,n);
            return scalar(1,2,1) && field(2,6,resource,n+1,false) &&
                   scalar(3,2,s.root,false) && scalar(4,2,s.fine,false) &&
                   (!s.name || !*s.name || field(6,5,s.name,unsigned(std::strlen(s.name)),false));
        }
        const auto& p=*tune.patterns[index-2-tune.sample_count].pattern;
        if(version==kLegacyVersion && !scalar(1,2,p.rows))return false;
        uint8_t h[8]={2,0,6,1};Put(h+4,p.rows*tune.channels*15,4);
        if(!sink.bytes(h,8))return false;
        return DenseCells(sink,p,0,p.rows*tune.channels) && scalar(3,2,3);
    };
    std::array<Entry,133> entries{};
    for(unsigned i=0;i<count;++i) {
        auto& e=entries[i];e.flags=1;
        std::memcpy(e.type,i==0?"TUNE":i==1?"ORDR":i<2+tune.sample_count?"INST":"PATT",4);
        e.id=i<2?0:i<2+tune.sample_count?tune.samples[i-2].id:tune.patterns[i-2-tune.sample_count].id;
    }
    return WriteSections(output,version,entries.data(),count,[&](unsigned i,Sink& sink) {
        return emit(i,sink)?Result::Ok:Result::Io;
    });
}

namespace {
class CompareWriter final : public Writer {
    const Reader& reader;
public:
    explicit CompareWriter(const Reader& r):reader(r){}
    const void* identity() const override {return this;}
    bool resize(uint32_t n) override {return n==reader.size();}
    BTT_FLASHMEM("compare_write") unsigned write(uint32_t at,const void* p,unsigned n) override {
        uint8_t b[512];
        return Read(reader,at,b,n) && !std::memcmp(p,b,n)?n:0;
    }
};
}
#if !defined(ARDUINO)
Result MigrateFixed32(const Document& d,Writer& output,Workspace& work,MigrationMap& mapping,const char*& reason) {
    mapping={};
    reason="source backing";
    if(!d.accepted || !d.backing || !output.identity() || output.identity()==d.backing->identity())return Result::Backing;
    reason="expected legacy BTT v1.0";
    if(d.major!=kLegacyVersion || d.minor)return Result::Unsupported;
    reason="unresolved Pattern or instrument reference";
    if(d.status.unresolved_patterns || d.status.unresolved_instruments)return Result::Invalid;

    MigrationMap plan;
    uint32_t next=d.next_pattern;
    bool has_fx=false;
    const auto& source=*d.backing;
    Pattern pattern;
    std::array<Entry,133> entries{};
    std::array<const Entry*,133> originals{};
    unsigned count=0, pattern_count=0;
    for(unsigned i=0;i<d.count;++i) {
        const auto& e=d.entries[i];
        reason="opaque section or tagged extension";
        if(!Known(e))return Result::Unsupported;
        Status status;
        auto result=Fields(source,e,work,status);
        if(result!=Result::Ok)return result;
        for(unsigned j=0;j<work.field_count;++j)
            if(!Encoding(e,work.tags[j]))return Result::Unsupported;
        if(status.unsupported_values)return Result::Unsupported;
        if(Type(e,"INST")) {
            uint32_t type;
            if((result=Scalar(source,work.fields[1],type))!=Result::Ok)return result;
            if(type<1 || type>3){reason="unknown instrument type";return Result::Unsupported;}
            if(work.fields[2].present) {
                uint8_t base;
                if(!Read(source,work.fields[2].offset,&base,1))return Result::Io;
                if(base>1){reason="unknown instrument resource base";return Result::Unsupported;}
            }
        }
        reason="expanded directory or Pattern capacity";
        if(count==entries.size())return Result::Capacity;
        entries[count]=e;
        originals[count++]=&e;
        if(!Type(e,"PATT"))continue;
        if(++pattern_count>32)return Result::Capacity;
        reason="Pattern decoding failed";
        if((result=Materialize(d,e.id,pattern,work))!=Result::Ok)return result;
        reason="unsupported legacy Pattern geometry";
        if(pattern.rows!=32 && pattern.rows!=64)return Result::Unsupported;
        auto& ids=plan.patterns[plan.count++];
        ids.original=e.id;
        for(unsigned cell=0;cell<pattern.rows*d.channels;++cell)
            for(auto fx:pattern.fx[cell])has_fx|=fx!=0;
        if(pattern.rows==64) {
            reason="expanded directory, Pattern or stable ID capacity";
            if(++pattern_count>32 || count==entries.size() || next==UINT32_MAX)return Result::Capacity;
            ids.second=next++;
            entries[count]=e;
            entries[count].id=ids.second;
            originals[count++]=&e;
        }
    }
    if(has_fx && next!=d.next_pattern) {
        reason="unassigned FX IDs could refer to changed row or Order List positions";
        return Result::Unsupported;
    }

    std::array<uint32_t,1024> orders{};
    unsigned order_count=0;
    const auto* order=Find(d,"ORDR",0);
    Status status;
    auto result=Fields(source,*order,work,status);
    if(result!=Result::Ok)return result;
    const auto span=work.fields[1];
    Cursor cursor(source,work,span.offset,span.length);
    for(unsigned at=0;at<span.length;at+=4) {
        uint8_t bytes[4];
        reason="Order List read failed";
        if(!cursor.bytes(bytes,4))return Result::Io;
        const auto id=LE(bytes,4);
        const auto end=plan.patterns.begin()+plan.count;
        const auto match=std::find_if(plan.patterns.begin(),end,[id](const auto& pair){return pair.original==id;});
        reason="invalid Order List reference";
        if(match==end)return Result::Invalid;
        reason="expanded Order List capacity";
        if(order_count+1+unsigned(match->second!=0)>orders.size())return Result::Capacity;
        orders[order_count++]=id;
        if(match->second)orders[order_count++]=match->second;
    }

    reason="candidate encoding or output failed";
    result=WriteSections(output,kNativeVersion,entries.data(),count,[&](unsigned index,Sink& sink) {
        const auto& e=*originals[index];
        if(Type(e,"INST"))return Copy(source,e.offset,e.length,work,sink);
        if(Type(e,"TUNE")) {
            if(next==d.next_pattern)return Copy(source,e.offset,e.length,work,sink);
            auto copy=Fields(source,e,work,status);
            if(copy!=Result::Ok)return copy;
            const auto next_id=work.fields[6].offset;
            if((copy=Copy(source,e.offset,next_id-e.offset,work,sink))!=Result::Ok)return copy;
            uint8_t bytes[4];Put(bytes,next,4);
            if(!sink.bytes(bytes,4))return Result::Io;
            return Copy(source,next_id+4,e.offset+e.length-next_id-4,work,sink);
        }
        if(Type(e,"ORDR")) {
            uint8_t header[8]={1,0,6,1};Put(header+4,order_count*4,4);
            if(!sink.bytes(header,8))return Result::Io;
            for(unsigned i=0;i<order_count;++i) {
                uint8_t bytes[4];Put(bytes,orders[i],4);
                if(!sink.bytes(bytes,4))return Result::Io;
            }
            return Result::Ok;
        }
        auto decoded=Materialize(d,e.id,pattern,work);
        if(decoded!=Result::Ok)return decoded;
        if(pattern.rows==kNativeRows) {
            const auto row_tag=work.fields[1].offset-8;
            auto copy=Copy(source,e.offset,row_tag-e.offset,work,sink);
            if(copy!=Result::Ok)return copy;
            return Copy(source,row_tag+10,e.offset+e.length-row_tag-10,work,sink);
        }
        const unsigned cells=kNativeRows*d.channels;
        const unsigned start=entries[index].id==e.id?0:cells;
        uint8_t header[8]={2,0,6,1};Put(header+4,cells*15,4);
        const uint8_t codec[]={3,0,2,1,2,0,0,0,3,0};
        return sink.bytes(header,8) && DenseCells(sink,pattern,start,cells) &&
            sink.bytes(codec,sizeof(codec))?Result::Ok:Result::Io;
    });
    if(result==Result::Ok){mapping=plan;reason="ok";}
    return result;
}

Result VerifyFixed32Migration(const Document& source,ReaderOwner reopened,Workspace& work,MigrationMap& map,const char*& reason) {
    map={};
    Document candidate;
    reason="reopened candidate validation";
    const auto result=Validate(std::move(reopened),candidate,work);
    if(result!=Result::Ok)return result;
    if(candidate.major!=kNativeVersion || candidate.status.unresolved_patterns ||
       candidate.status.unresolved_instruments)return Result::Invalid;
    CompareWriter compare(*candidate.backing);
    return MigrateFixed32(source,compare,work,map,reason);
}
#endif

Result Save(const Document& d,Writer& output,Store& store,Document& candidate,Workspace& w,uint32_t bpm) {
    if(&d==&candidate)return Result::Backing;
    candidate.accepted=false;
    auto result=Rewrite(d,output,w,bpm);if(result!=Result::Ok)return result;
    if(!store.finish())return Result::Io;
    auto backing=store.reopen();
    if(!backing || backing->identity()==d.backing->identity())return Result::Backing;
    if((result=Validate(std::move(backing),candidate,w))!=Result::Ok)return result;
    CompareWriter compare(*candidate.backing);
    if((result=Rewrite(d,compare,w,bpm))!=Result::Ok) {candidate.accepted=false;return result;}
    if(!store.promote()) {candidate.accepted=false;return Result::Io;}
    return Result::Ok;
}
}
