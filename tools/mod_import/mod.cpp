#include "mod.h"
#include <algorithm>
#include <cstring>
#include <utility>

namespace mod_import {
namespace {
unsigned Word(const uint8_t* p) {return (unsigned(p[0])<<8)|p[1];}
}
bool Parse(const std::vector<uint8_t>& bytes, Module& output, std::string& error) {
    auto fail=[&](const std::string& why){error=why;return false;};
    if(bytes.size()<1084)return fail("truncated M.K. header");
    if(std::memcmp(bytes.data()+1080,"M.K.",4))return fail("unsupported signature (expected M.K.)");
    Module candidate;
    std::copy_n(bytes.begin(),20,candidate.title.begin());
    const unsigned order_count=bytes[950];
    if(!order_count || order_count>128)return fail("invalid song order count");
    candidate.restart=bytes[951];
    candidate.orders.assign(bytes.begin()+952,bytes.begin()+952+order_count);
    unsigned pattern_count=0;
    // All 128 stored entries determine physical pattern extent, including unused
    // tail entries. Only the active prefix becomes the native song order.
    for(unsigned i=0;i<128;++i) {
        const unsigned p=bytes[952+i];
        if(p>127)return fail("invalid pattern index in order table");
        pattern_count=std::max(pattern_count,p+1);
    }
    const size_t sample_begin=1084+size_t(pattern_count)*1024;
    if(sample_begin>bytes.size())return fail("truncated pattern data");
    candidate.patterns.resize(pattern_count);
    for(unsigned p=0;p<pattern_count;++p)for(unsigned i=0;i<256;++i) {
        const auto* b=bytes.data()+1084+size_t(p)*1024+i*4;
        Cell c;
        c.period=uint16_t((unsigned(b[0]&15)<<8)|b[1]);
        c.sample=uint8_t((b[0]&0xf0)|(b[2]>>4));
        c.effect=b[2]&15;c.operand=b[3];
        if(c.sample>31)return fail("invalid sample index at pattern "+std::to_string(p)+
            " row "+std::to_string(i/4)+" channel "+std::to_string(i%4));
        candidate.patterns[p][i]=c;
    }
    size_t offset=sample_begin;
    for(unsigned i=0;i<31;++i) {
        const auto* h=bytes.data()+20+i*30;
        auto& sample=candidate.samples[i];
        std::copy_n(h,22,sample.name.begin());
        const size_t length=Word(h+22)*2u;
        sample.finetune=h[24];sample.volume=h[25];
        if(sample.finetune>15 || sample.volume>64)
            return fail("invalid sample tuning/volume at slot "+std::to_string(i+1));
        sample.loop_start=Word(h+26)*2u;sample.loop_length=Word(h+28)*2u;
        // Loop bounds may be historically inconsistent; preserve them for explicit
        // conversion diagnostics rather than using them to read PCM or play loops.
        if(length>bytes.size()-offset)return fail("truncated PCM at sample slot "+std::to_string(i+1));
        sample.pcm.assign(bytes.begin()+offset,bytes.begin()+offset+length);
        offset+=length;
    }
    candidate.trailing_bytes=bytes.size()-offset;
    output=std::move(candidate);error.clear();return true;
}
std::vector<uint8_t> UnsignedPcm(const std::vector<uint8_t>& pcm) {
    std::vector<uint8_t> result;result.reserve(pcm.size());
    for(auto byte:pcm)result.push_back(byte^0x80);
    return result;
}
}
