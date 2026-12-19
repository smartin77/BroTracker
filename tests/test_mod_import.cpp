#include "mod.h"
#include <cstdlib>
#include <iostream>
#include <stdexcept>

static void Check(bool value) {if(!value)throw std::runtime_error("MOD parser check failed");}
static std::vector<uint8_t> Fixture() {
    std::vector<uint8_t> b(1084+2*1024+4);
    b[1080]='M';b[1081]='.';b[1082]='K';b[1083]='.';
    b[950]=3;b[952]=1;b[953]=0;b[954]=1;
    b[42]=0;b[43]=2;b[45]=64; // Sample 1: four bytes, unity volume.
    const size_t at=1084+1024;
    b[at]=0x13;b[at+1]=0x58;b[at+2]=0xf8;b[at+3]=0x94;
    // Sample 31, period 856, ambiguous 8xx retained verbatim.
    b[at+4]=0x00;b[at+5]=0;b[at+6]=0x10; // Instrument-only sample 1.
    b[b.size()-4]=0x80;b[b.size()-3]=0xff;b[b.size()-2]=0;b[b.size()-1]=0x7f;
    return b;
}
int main() {
    try {
        using namespace mod_import;
        auto b=Fixture();Module m;std::string error;
        Check(Parse(b,m,error));Check(error.empty());
        Check(m.orders==std::vector<uint8_t>({1,0,1}));Check(m.patterns.size()==2);
        const auto c=m.patterns[1][0];
        Check(c.sample==31 && c.period==856 && c.effect==8 && c.operand==0x94);
        Check(m.patterns[1][1].period==0 && m.patterns[1][1].sample==1);
        Check(m.samples[0].pcm==std::vector<uint8_t>({0x80,0xff,0,0x7f}));
        Check(UnsignedPcm(m.samples[0].pcm)==std::vector<uint8_t>({0,127,128,255}));
        std::vector<uint8_t> all(256);for(unsigned i=0;i<256;++i)all[i]=uint8_t(i);
        Check(UnsignedPcm(UnsignedPcm(all))==all);
        for(size_t n=0;n<b.size();++n) {
            auto truncated=b;truncated.resize(n);
            Check(!Parse(truncated,m,error));Check(m.patterns.size()==2);
        }
        auto bad=b;bad[1080]='X';Check(!Parse(bad,m,error));
        bad=b;bad[950]=0;Check(!Parse(bad,m,error));
        bad=b;bad[950]=129;Check(!Parse(bad,m,error));
        bad=b;bad[952]=128;Check(!Parse(bad,m,error));
        bad=b;bad[1084]=0xf0;Check(!Parse(bad,m,error));
        bad=b;bad[44]=16;Check(!Parse(bad,m,error));
        bad=b;bad[45]=65;Check(!Parse(bad,m,error));
        b.push_back(42);Check(Parse(b,m,error));Check(m.trailing_bytes==1);
        std::cout<<"MOD bounds, transactional rejection, cell/order decoding and exact PCM checks passed\n";
        return EXIT_SUCCESS;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return EXIT_FAILURE;}
}
