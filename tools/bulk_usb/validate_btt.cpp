// Developer receiver validation: same complete BTT codec as BTX, host RAM only.
#include "tools/btt/foundation.h"
#include <cstdio>
#include <vector>
#include <memory>
#include <cstring>
struct Input final:btt::Reader {
 std::vector<uint8_t> bytes;
 uint32_t size()const override{return uint32_t(bytes.size());}
 const void* identity()const override{return this;}
 unsigned read(uint32_t at,void* out,unsigned n)const override{
  if(at>bytes.size() || n>bytes.size()-at)return 0;std::memcpy(out,bytes.data()+at,n);return n;
 }
};
int main(int argc,char** argv){
 if(argc!=2)return 2;FILE* f=std::fopen(argv[1],"rb");if(!f)return 3;
 auto input=std::make_shared<Input>();uint8_t block[512];bool ok=true;
 for(;;){auto n=std::fread(block,1,sizeof(block),f);input->bytes.insert(input->bytes.end(),block,block+n);if(input->bytes.size()>1048576){ok=false;break;}if(n<sizeof(block)){ok=!std::ferror(f);break;}}
 if(std::fclose(f))ok=false;if(!ok)return 4;
 btt::Document document;btt::Workspace work;
 const auto result=btt::Validate(input,document,work);
 std::printf("BTT_VALIDATE result=%u bytes=%lu crc=%lu\n",unsigned(result),(unsigned long)input->size(),(unsigned long)document.whole_crc);
 return result==btt::Result::Ok?0:5;
}
