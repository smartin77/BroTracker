// Host-only expected bytes for the verified fixture's accepted tempo snapshot.
// Reuses the real rewriter (including existing insertion of absent tuning).
#include "tools/btt/foundation.h"
#include <fstream>
#include <vector>
#include <memory>
#include <cstring>
#include <cstdlib>
struct Input final:btt::Reader {
    std::vector<uint8_t> bytes;
    uint32_t size()const override{return bytes.size();}
    const void* identity()const override{return this;}
    unsigned read(uint32_t at,void* p,unsigned n)const override {
        if(n>512 || at>bytes.size() || n>bytes.size()-at)return 0;
        std::memcpy(p,bytes.data()+at,n);return n;
    }
};
struct Output final:btt::Writer {
    std::vector<uint8_t> bytes;
    const void* identity()const override{return this;}
    bool resize(uint32_t n)override{bytes.resize(n);return true;}
    unsigned write(uint32_t at,const void* p,unsigned n)override {
        if(at+n>bytes.size())bytes.resize(at+n);std::memcpy(bytes.data()+at,p,n);return n;
    }
};
int main(int argc,char** argv) {
    if(argc!=4)return 1;
    auto input=std::make_shared<Input>();std::ifstream source(argv[1],std::ios::binary);
    input->bytes.assign(std::istreambuf_iterator<char>(source),{});
    btt::Document document;btt::Workspace work;btt::Pattern pattern;Output output;
    if(btt::Validate(input,document,work)!=btt::Result::Ok ||
       btt::Materialize(document,503,pattern,work)!=btt::Result::Ok ||
       btt::Rewrite(document,output,work,std::strtoul(argv[2],nullptr,10),503,&pattern)!=btt::Result::Ok)return 2;
    std::ofstream file(argv[3],std::ios::binary);file.write(reinterpret_cast<const char*>(output.bytes.data()),output.bytes.size());
    file.close();return file?0:3;
}
