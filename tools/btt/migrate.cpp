#include "migration.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {
namespace fs=std::filesystem;
struct Bytes final:btt::Reader,btt::Writer {
    std::vector<uint8_t> data;
    const void* identity() const override {return this;}
    uint32_t size() const override {return uint32_t(data.size());}
    bool resize(uint32_t n) override {data.resize(n);return true;}
    unsigned read(uint32_t at,void* out,unsigned n) const override {
        if(at>size() || n>size()-at)return 0;
        if(n)std::memcpy(out,data.data()+at,n);
        return n;
    }
    unsigned write(uint32_t at,const void* source,unsigned n) override {
        if(at>size() || n>size()-at)return 0;
        if(n)std::memcpy(data.data()+at,source,n);
        return n;
    }
};

std::shared_ptr<Bytes> ReadFile(const fs::path& path) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    const auto size=input.tellg();
    if(size<0 || size>1048576)return {};
    auto bytes=std::make_shared<Bytes>();
    bytes->resize(uint32_t(size));
    input.seekg(0);
    if(!input.read(reinterpret_cast<char*>(bytes->data.data()),bytes->size()))return {};
    return bytes;
}

bool WriteDurable(const fs::path& path,const Bytes& bytes) {
#ifdef _WIN32
    auto* out=_wfopen(path.c_str(),L"wb");
#else
    auto* out=std::fopen(path.c_str(),"wb");
#endif
    if(!out)return false;
    bool ok=std::fwrite(bytes.data.data(),1,bytes.size(),out)==bytes.size() && std::fflush(out)==0;
#ifdef _WIN32
    if(ok)ok=_commit(_fileno(out))==0;
#else
    if(ok)ok=fsync(fileno(out))==0;
#endif
    return std::fclose(out)==0 && ok;
}

// The sibling directory is acquired exclusively. The final publish never
// replaces a path, even if another process creates the destination meanwhile.
struct Transaction {
    fs::path directory;
    fs::path Candidate() const {return directory/"candidate";}
    ~Transaction() {
        std::error_code error;
        fs::remove(Candidate(),error);
        fs::remove(directory,error);
    }
};

int Fail(const char* reason,btt::Result result=btt::Result::Io) {
    std::fprintf(stderr,"Migration failed (%u): %s\n",unsigned(result),reason);
    return 1;
}

int Run(const fs::path& input,const fs::path* output) {
    auto bytes=ReadFile(input);
    if(!bytes)return Fail("source could not be read within the 1 MiB BTT limit");
    btt::Document source;
    btt::Workspace work;
    auto result=btt::Validate(bytes,source,work);
    if(result!=btt::Result::Ok)return Fail("source validation",result);
    std::printf("Source BTT %u.%u, %lu bytes, BTT CRC %08lX\n",unsigned(source.major),unsigned(source.minor),
                (unsigned long)source.saved_bytes,(unsigned long)source.whole_crc);
    btt::MigrationMap map;
    const char* reason=nullptr;
    auto candidate=std::make_shared<Bytes>();
    result=btt::MigrateFixed32(source,*candidate,work,map,reason);
    if(result!=btt::Result::Ok)return Fail(reason,result);
    if(!output) {
        result=btt::VerifyFixed32Migration(source,candidate,work,map,reason);
        if(result!=btt::Result::Ok)return Fail(reason,result);
    } else {
        std::error_code error;
        if(fs::symlink_status(*output,error).type()!=fs::file_type::not_found)
            return Fail("destination already exists or could not be checked");
        auto stage=*output;
        stage+=".migration-tmp";
        if(!fs::create_directory(stage,error))return Fail("could not acquire staging directory");
        Transaction transaction{stage};
        if(!WriteDurable(transaction.Candidate(),*candidate))return Fail("staging write, sync or close");
        result=btt::VerifyFixed32Migration(source,ReadFile(transaction.Candidate()),work,map,reason);
        if(result!=btt::Result::Ok)return Fail(reason,result);
#ifdef _WIN32
        if(!MoveFileExW(transaction.Candidate().c_str(),output->c_str(),MOVEFILE_WRITE_THROUGH))
            return Fail("publish failed; destination may already exist");
#else
        fs::create_hard_link(transaction.Candidate(),*output,error);
        if(error)return Fail("publish failed; destination may already exist or filesystem may lack hard links");
#endif
    }
    for(unsigned i=0;i<map.count;++i) {
        const auto ids=map.patterns[i];
        std::printf("Pattern %lu -> %lu",(unsigned long)ids.original,(unsigned long)ids.original);
        if(ids.second)std::printf(", %lu",(unsigned long)ids.second);
        std::puts("");
    }
    std::puts(output?"Verified BTT v2 published":"Verified BTT v2 preview (no files written)");
    return 0;
}
}

#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
#else
int main(int argc,char** argv) {
#endif
    if(argc==2)return Run(fs::path(argv[1]),nullptr);
    if(argc==3) {
        const fs::path output(argv[2]);
        return Run(fs::path(argv[1]),&output);
    }
    std::fputs("Usage: BroTrackerBttMigrate INPUT.btt [NEW-OUTPUT.btt]\n",stderr);
    return 2;
}
