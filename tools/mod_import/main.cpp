#include "convert.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
namespace fs=std::filesystem;
static std::vector<uint8_t> Read(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    if(!in)throw std::runtime_error("cannot open input: "+path.string());
    in.seekg(0,std::ios::end);const auto n=in.tellg();
    if(n<0 || n>8*1024*1024)throw std::runtime_error("invalid/oversize input");
    in.seekg(0);std::vector<uint8_t> bytes(static_cast<size_t>(n));
    if(n && !in.read(reinterpret_cast<char*>(bytes.data()),n))throw std::runtime_error("input read failed");
    return bytes;
}
static void Write(const fs::path& path,const std::vector<uint8_t>& bytes) {
    if(fs::exists(path))throw std::runtime_error("output collision: "+path.string());
    std::ofstream out(path,std::ios::binary);
    if(!out || !out.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size())))
        throw std::runtime_error("output write failed: "+path.string());
    out.close();if(!out)throw std::runtime_error("output close failed: "+path.string());
    if(Read(path)!=bytes)throw std::runtime_error("output reopen comparison failed: "+path.string());
}
int main(int argc,char** argv) {
    if(argc!=4){std::cerr<<"Usage: BroTrackerModConvert INPUT.mod NEW_OUTPUT_DIRECTORY SD_RELATIVE_DIRECTORY\n";return 2;}
    try {
        const fs::path input=argv[1],output=argv[2];auto temporary=output;temporary+=".partial";
        if(fs::exists(output) || fs::exists(temporary))throw std::runtime_error("output collision (destination or .partial exists)");
        const auto source=Read(input);mod_import::Module module;std::string error;
        if(!mod_import::Parse(source,module,error))throw std::runtime_error(error);
        mod_import::Conversion conversion;
        if(!mod_import::Convert(module,argv[3],conversion,error))throw std::runtime_error(error);
        if(!output.parent_path().empty())fs::create_directories(output.parent_path());
        if(!fs::create_directory(temporary))throw std::runtime_error("cannot reserve temporary directory");
        // Failed output remains visibly .partial for diagnosis; never replace source/output.
        for(unsigned i=0;i<31;++i)if(!conversion.waves[i].empty())
            Write(temporary/("sample"+std::to_string(i+1)+".wav"),conversion.waves[i]);
        std::vector<uint8_t> bytes(conversion.btt->size());
        if(conversion.btt->read(0,bytes.data(),unsigned(bytes.size()))!=bytes.size())throw std::runtime_error("BTT read failed");
        auto name=input.stem().string();
        Write(temporary/(name+".btt"),bytes);
        conversion.report="Source: "+input.string()+"\nSource bytes: "+std::to_string(source.size())+"\n\n"+conversion.report;
        Write(temporary/"IMPORT.md",{conversion.report.begin(),conversion.report.end()});
        fs::rename(temporary,output);
        unsigned samples=0;for(const auto& s:module.samples)samples+=!s.pcm.empty();
        std::cout<<input.filename().string()<<": converted partial; "<<module.patterns.size()<<" patterns, "
            <<module.orders.size()<<" orders, "<<samples<<" nonempty samples; native Validate passed; "<<output.string()<<'\n';
        return 0;
    }catch(const std::exception& e){std::cerr<<"MOD conversion failed: "<<e.what()<<'\n';return 1;}
}
