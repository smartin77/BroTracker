// Reuse the established multi-pattern fixture. Expected edits are patched in
// its independent fixture encoding, not by the production overlay implementation.
#define main PreviousFixtureMain
#include "../sd_session/fixture.cpp"
#undef main
int main(int argc,char** argv) {
    if(argc!=2)return 1;const auto original=Encode();std::vector<f::Section> sections;
    for(unsigned i=0;i<f::Get(original.data()+12,2);++i) {
        const auto* e=original.data()+32+24*i;const auto offset=f::Get(e+8,4),length=f::Get(e+12,4),id=f::Get(e+4,4);
        const char* type=!std::memcmp(e,"TUNE",4)?"TUNE":!std::memcmp(e,"ORDR",4)?"ORDR":!std::memcmp(e,"INST",4)?"INST":!std::memcmp(e,"PATT",4)?"PATT":"XTRA";
        Bytes payload(original.begin()+offset,original.begin()+offset+length);
        if(!std::strcmp(type,"TUNE") || (!std::strcmp(type,"PATT") && id==503)) {
            for(unsigned at=0;at<payload.size();) {
                const auto tag=f::Get(payload.data()+at,2),n=f::Get(payload.data()+at+4,4);at+=8;
                if(!std::strcmp(type,"TUNE") && tag==3)f::Patch(payload,at,13850,4);
                if(!std::strcmp(type,"PATT") && tag==2) {
                    payload.at(at)=69;f::Patch(payload,at+2,701,4);
                    payload.at(at+9*15)=254;payload.at(at+9*15+1)=1;
                }
                at+=n;
            }
        }
        sections.push_back({type,id,payload,f::Get(e+20,4)});
    }
    auto expected=std::make_shared<Reader>(f::Envelope(sections));btt::Document doc;btt::Workspace work;Writer normalized;
    if(btt::Validate(expected,doc,work)!=btt::Result::Ok || btt::Rewrite(doc,normalized,work)!=btt::Result::Ok)return 2;
    for(auto p:{std::make_pair("input.btt",&original),std::make_pair("edited.btt",static_cast<const Bytes*>(&normalized.bytes))}) {
        std::ofstream out(std::string(argv[1])+"/"+p.first,std::ios::binary);out.write(reinterpret_cast<const char*>(p.second->data()),p.second->size());out.close();if(!out)return 3;
    }
    return 0;
}
