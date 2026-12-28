#include "test_framework.h"
#include "btt_pattern_layout.h"
#include "migration.h"

namespace {
using namespace btt;
namespace fixture=btt_layout;
struct Bytes final:Reader,Writer {
    std::vector<uint8_t> data;
    bool fail=false;
    const void* identity() const override {return this;}
    uint32_t size() const override {return uint32_t(data.size());}
    bool resize(uint32_t n) override {if(fail)return false;data.resize(n);return true;}
    unsigned read(uint32_t at,void* out,unsigned n) const override {
        if(at>size() || n>size()-at)return 0;
        if(n)std::memcpy(out,data.data()+at,n);
        return n;
    }
    unsigned write(uint32_t at,const void* source,unsigned n) override {
        if(fail)return 0;
        if(at+n>size())data.resize(at+n);
        if(n)std::memcpy(data.data()+at,source,n);
        return n;
    }
};
std::vector<fixture::Section> Legacy(const std::vector<unsigned>& rows,const std::vector<uint32_t>& order,
                                     bool fx=false,uint32_t next=100) {
    std::vector<fixture::Section> sections{{"TUNE",0,{}},{"ORDR",0,{}},{"INST",90,{}}};
    auto& tune=sections[0].bytes;
    fixture::Tlv(tune,1,4,std::vector<uint8_t>(16,9));
    fixture::Tlv(tune,2,5,{'T','u','n','e'});
    fixture::Scalar(tune,3,4,13500);
    fixture::Scalar(tune,4,1,8);
    fixture::Scalar(tune,5,4,91);
    fixture::Scalar(tune,6,4,next);
    std::vector<uint8_t> orders;
    for(auto id:order)fixture::Put(orders,id,4);
    fixture::Tlv(sections[1].bytes,1,6,orders);
    fixture::Scalar(sections[2].bytes,1,2,1);
    fixture::Tlv(sections[2].bytes,2,6,{0,'a','.','w','a','v'},false);
    fixture::Scalar(sections[2].bytes,3,2,56,false);
    fixture::Scalar(sections[2].bytes,4,2,7,false);
    fixture::Tlv(sections[2].bytes,6,5,{'S'},false);
    for(unsigned i=0;i<rows.size();++i) {
        fixture::Pattern pattern;pattern.Clear(rows[i]);
        for(unsigned j=0;j<rows[i]*8;++j) {
            fixture::Cell cell;
            cell.note=j%2?uint8_t(24+j%80):254;
            cell.timing=j%2==0;
            cell.instrument=j%3?90:0;
            if(fx && j%2) {cell.fx={17,256,65535};cell.values={0,53,255};}
            pattern.Put(j,cell);
        }
        fixture::Section section{"PATT",i+7,{}};
        CHECK(fixture::Encode(pattern,i%2?3:4,section.bytes));
        sections.push_back(std::move(section));
    }
    return sections;
}
std::shared_ptr<Bytes> Pack(const std::vector<fixture::Section>& sections) {
    auto bytes=std::make_shared<Bytes>();
    bytes->data=fixture::Envelope(sections);
    return bytes;
}
void CheckCells(const Pattern& source,const Pattern& part,unsigned start) {
    CHECK_EQ(part.rows,kNativeRows);
    CHECK_EQ(part.channels,source.channels);
    for(unsigned i=0;i<part.rows*part.channels;++i) {
        const auto a=source.At(i+start),b=part.At(i);
        CHECK(a.note==b.note && a.timing==b.timing && a.instrument==b.instrument &&
              a.fx==b.fx && a.values==b.values);
    }
}
}

TEST_CASE(BttV2NativeWriteValidateAndRewrite) {
    Workspace work;
    uint8_t identity[16]={7};
    auto bytes=std::make_shared<Bytes>();
    CHECK_EQ(WriteEmptyTune(*bytes,work,16,identity,12500),Result::Unsupported);
    CHECK_EQ(WriteEmptyTune(*bytes,work,64,identity,12500),Result::Unsupported);
    CHECK(bytes->data.empty());
    CHECK_EQ(WriteEmptyTune(*bytes,work,32,identity,12500),Result::Ok);
    Document doc;
    CHECK_EQ(Validate(bytes,doc,work),Result::Ok);
    CHECK_EQ(doc.major,kNativeVersion);
    Pattern pattern;
    CHECK_EQ(Materialize(doc,1,pattern,work),Result::Ok);
    CHECK_EQ(pattern.rows,32u);
    CHECK(!work.fields[1].present);
    auto edited=std::make_shared<Bytes>();
    pattern.Put(255,{254,1,0,{17,300,65535},{0,2,3}});
    CHECK_EQ(Rewrite(doc,*edited,work,13300,1,&pattern),Result::Ok);
    Document reopened;
    CHECK_EQ(Validate(edited,reopened,work),Result::Ok);
    CHECK_EQ(reopened.major,kNativeVersion);
    CHECK_EQ(reopened.bpm,13300u);
    Pattern decoded;
    CHECK_EQ(Materialize(reopened,1,decoded,work),Result::Ok);
    CheckCells(pattern,decoded,0);
    pattern.rows=64;
    Bytes unchanged;
    CHECK_EQ(Rewrite(doc,unchanged,work,0,1,&pattern),Result::Unsupported);
    CHECK(unchanged.data.empty());
}

TEST_CASE(BttV2RejectsRowTagAndPayloadWithLegacyGeometry) {
    auto sections=Legacy({64},{7});
    for(bool explicit_rows:{false,true}) {
        auto malformed=sections;
        if(!explicit_rows)
            malformed.back().bytes.erase(malformed.back().bytes.begin(),malformed.back().bytes.begin()+10);
        auto bytes=Pack(malformed);
        fixture::Patch(bytes->data,4,kNativeVersion,2);
        auto crc=fixture::CrcStep(0xffffffffu,bytes->data.data(),20);
        crc=fixture::CrcStep(crc,bytes->data.data()+24,bytes->size()-24);
        fixture::Patch(bytes->data,20,crc^0xffffffffu,4);
        Workspace work;Document document;
        CHECK_EQ(Validate(bytes,document,work),explicit_rows?Result::Unsupported:Result::Invalid);
    }
}

TEST_CASE(BttLegacyRewriteKeepsVersionAndMixedGeometry) {
    auto input=Pack(Legacy({16,32,64},{7,8,9}));
    Workspace work;Document source,checked;
    CHECK_EQ(Validate(input,source,work),Result::Ok);
    auto output=std::make_shared<Bytes>();
    CHECK_EQ(Rewrite(source,*output,work,14400),Result::Ok);
    CHECK_EQ(Validate(output,checked,work),Result::Ok);
    CHECK_EQ(checked.major,kLegacyVersion);
    CHECK_EQ(checked.bpm,14400u);
    Pattern pattern;
    for(unsigned i=0;i<3;++i) {
        CHECK_EQ(Materialize(checked,7+i,pattern,work),Result::Ok);
        CHECK_EQ(pattern.rows,16u<<i);
    }
}

TEST_CASE(BttFixed32MigrationPreservesCellsMetadataIdsAndRepeatedOrders) {
    for(bool split:{false,true}) {
        const std::vector<unsigned> rows=split?std::vector<unsigned>{64,32,64}:std::vector<unsigned>{32,32,32};
        const auto sections=Legacy(rows,{7,8,7,9},!split);
        const auto legacy=Pack(sections);
        const auto original=legacy->data;
        Workspace work;
        Document source;
        CHECK_EQ(Validate(legacy,source,work),Result::Ok);
        CHECK_EQ(source.major,kLegacyVersion);
        auto output=std::make_shared<Bytes>();
        MigrationMap map;
        const char* reason=nullptr;
        CHECK_EQ(MigrateFixed32(source,*output,work,map,reason),Result::Ok);
        CHECK_EQ(VerifyFixed32Migration(source,output,work,map,reason),Result::Ok);
        CHECK_EQ(map.count,3u);
        CHECK_EQ(map.patterns[0].original,7u);
        CHECK_EQ(map.patterns[0].second,split?100u:0u);
        CHECK_EQ(map.patterns[1].second,0u);
        CHECK_EQ(map.patterns[2].second,split?101u:0u);
        CHECK_EQ(legacy->data,original);
        Document migrated;
        CHECK_EQ(Validate(output,migrated,work),Result::Ok);
        CHECK_EQ(migrated.major,kNativeVersion);
        CHECK_EQ(migrated.next_pattern,split?102u:100u);
        CHECK_EQ(migrated.bpm,source.bpm);
        const auto* inst=Find(migrated,"INST",90);
        CHECK(inst!=nullptr);
        if(inst)CHECK_EQ(std::vector<uint8_t>(output->data.begin()+inst->offset,
            output->data.begin()+inst->offset+inst->length),sections[2].bytes);
        const auto* order=Find(migrated,"ORDR",0);
        CHECK(order!=nullptr);
        if(order) {
            const std::vector<uint32_t> expected=split?std::vector<uint32_t>{7,100,8,7,100,9,101}
                                                       :std::vector<uint32_t>{7,8,7,9};
            CHECK_EQ(order->length,8+4*expected.size());
            for(unsigned i=0;i<expected.size() && 12+4*i<=order->length;++i)
                CHECK_EQ(fixture::Get(output->data.data()+order->offset+8+4*i,4),expected[i]);
        }
        for(unsigned i=0;i<map.count;++i) {
            const auto ids=map.patterns[i];
            Pattern original_pattern,part;
            CHECK_EQ(Materialize(source,ids.original,original_pattern,work),Result::Ok);
            CHECK_EQ(Materialize(migrated,ids.original,part,work),Result::Ok);
            CheckCells(original_pattern,part,0);
            if(ids.second) {
                CHECK_EQ(Materialize(migrated,ids.second,part,work),Result::Ok);
                CheckCells(original_pattern,part,32*8);
            }
        }
        output->data.back()^=1;
        CHECK(VerifyFixed32Migration(source,output,work,map,reason)!=Result::Ok);
        CHECK_EQ(map.count,0u);
    }
}

TEST_CASE(BttFixed32MigrationRejectsUnsafeConversionsBeforeWriting) {
    const auto reject=[](const auto& sections,Result expected) {
        Workspace work;Document source;
        auto input=Pack(sections);const auto original=input->data;
        CHECK_EQ(Validate(input,source,work),Result::Ok);
        Bytes output;output.data={42};
        MigrationMap map;const char* reason=nullptr;
        CHECK_EQ(MigrateFixed32(source,output,work,map,reason),expected);
        CHECK_EQ(output.data,std::vector<uint8_t>({42}));
        CHECK_EQ(input->data,original);
        CHECK_EQ(map.count,0u);
    };
    reject(Legacy({16},{7}),Result::Unsupported);
    reject(Legacy({64},{7},true),Result::Unsupported);
    reject(Legacy({32},{8}),Result::Invalid);
    reject(Legacy({64},std::vector<uint32_t>(513,7)),Result::Capacity);
    reject(Legacy(std::vector<unsigned>(17,64),{7}),Result::Capacity);
    reject(Legacy({64},{7},false,UINT32_MAX),Result::Capacity);
    auto sections=Legacy({32},{7});
    fixture::Tlv(sections.back().bytes,40,6,{7},false);
    reject(sections,Result::Unsupported);
    sections=Legacy({32},{7});
    sections.push_back({"XTRA",0,{7},0});
    reject(sections,Result::Unsupported);
    Workspace work;Document source;
    auto input=Pack(Legacy({32},{7}));
    CHECK_EQ(Validate(input,source,work),Result::Ok);
    MigrationMap map;const char* reason=nullptr;
    CHECK_EQ(MigrateFixed32(source,*input,work,map,reason),Result::Backing);
    Bytes failed;failed.fail=true;
    CHECK_EQ(MigrateFixed32(source,failed,work,map,reason),Result::Io);
    CHECK_EQ(map.count,0u);
}
