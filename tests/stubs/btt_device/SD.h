#pragma once
// Complete positional file fake for the diagnostic entry-point simulator only.
// Other fake-SD targets keep their established isolated headers.
#include <cstdint>
#include <cstddef>
#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <functional>
constexpr int O_RDONLY=0,O_WRONLY=1,O_CREAT=2,O_EXCL=4,O_RDWR=8,FILE_READ=0,FILE_WRITE=1,BUILTIN_SDCARD=254;
namespace DeviceSd {
// Exclude STL storage belonging to this fake from adapter allocation counts.
inline unsigned allocation_scope=0;
struct AllocationScope {AllocationScope(){++allocation_scope;}~AllocationScope(){--allocation_scope;}};
struct Entry {
    bool directory=false;
    std::vector<uint8_t> bytes;
    unsigned opens=0, reads=0;
    size_t read_bytes=0;
};
struct FatLess {
    bool operator()(std::string a,std::string b) const {
        for(auto& c:a)if(c>='A' && c<='Z')c+=32;
        for(auto& c:b)if(c>='A' && c<='Z')c+=32;
        return a<b;
    }
};
inline std::map<std::string,Entry,FatLess> files;
struct WriteCall {std::string path;size_t offset,bytes;};
inline std::vector<WriteCall> writes;
inline unsigned begin_calls=0,open_calls=0,write_calls=0,created=0,removed=0;
inline unsigned rejected_seeks=0;
inline uint64_t rejected_offset=0,rejected_size=0;
inline bool fail_write=false;
inline std::string fail_write_path,fail_close_path;
inline std::string fail_read_path,fail_sync_path,fail_remove_path;
inline std::string fail_open_path;
inline std::string fail_exists_path;
inline unsigned exists_calls=0;
inline unsigned card_error=0;
inline unsigned fat_type=32;
inline size_t short_write=0,short_read=0,max_file_bytes=SIZE_MAX;
inline unsigned rename_calls=0,fail_rename=0,fail_rename_second=0;
inline bool rename_failure_moves=false;
inline std::function<void(const std::string&)> read_open_hook;
// Optional actual SdFat failure shape: inner close shuts the file even when
// sync fails, while FsBaseFile retains its pointer/isOpen() result on failure.
inline bool close_failure_closes_inner=false;
inline std::string Path(const char* p){return p[0]=='/'?std::string(p):"/"+std::string(p);}
}
class FsFile {
    DeviceSd::Entry* entry_=nullptr;size_t at_=0;bool writable_=false,inner_closed_=false;std::string path_;
    std::vector<std::string> children_;
    bool error_=false;
public:
    FsFile()=default;
    FsFile(const FsFile&)=delete;
    FsFile(FsFile&& other)noexcept{*this=std::move(other);}
    FsFile& operator=(FsFile&& other)noexcept{entry_=other.entry_;at_=other.at_;writable_=other.writable_;inner_closed_=other.inner_closed_;path_=std::move(other.path_);children_=std::move(other.children_);error_=other.error_;other.entry_=nullptr;return *this;}
    ~FsFile(){if(entry_)(void)close();}
    bool isOpen()const{return entry_!=nullptr;}
    explicit operator bool()const{return isOpen();}
    bool open(const char* p,int flags){
        DeviceSd::AllocationScope allocation;
        ++DeviceSd::open_calls;if(entry_ && !close())return false;path_=DeviceSd::Path(p);
        if(flags==O_RDONLY && DeviceSd::read_open_hook)DeviceSd::read_open_hook(path_);
        if(path_==DeviceSd::fail_open_path)return false;
        auto found=DeviceSd::files.find(path_);
        if((flags&O_EXCL) && found!=DeviceSd::files.end())return false;
        if(found==DeviceSd::files.end()){
            if(!(flags&O_CREAT))return false;
            found=DeviceSd::files.emplace(path_,DeviceSd::Entry{}).first;++DeviceSd::created;
        }
        entry_=&found->second;++entry_->opens;at_=0;inner_closed_=false;error_=false;writable_=(flags&(O_WRONLY|O_RDWR))!=0;
        children_.clear();if(entry_->directory)for(const auto& item:DeviceSd::files) {
            const auto prefix=path_+"/";
            if(item.first.compare(0,prefix.size(),prefix)==0 && item.first.find('/',prefix.size())==std::string::npos)children_.push_back(item.first);
        }
        return true;
    }
    bool open(FsFile* dir,uint32_t index,int flags) {
        return dir && index<dir->children_.size() && open(dir->children_[index].c_str(),flags);
    }
    bool openNext(FsFile* dir,int flags) {
        if(!dir || !dir->isDirectory())return false;
        const auto index=uint32_t(dir->at_/32);dir->at_+=32;return open(dir,index,flags);
    }
    size_t getName(char* name,size_t capacity) {
        const auto base=path_.substr(path_.find_last_of('/')+1);if(base.size()+1>capacity)return 0;
        std::memcpy(name,base.c_str(),base.size()+1);return base.size();
    }
    bool isDirectory()const{return entry_ && entry_->directory;}
    size_t size()const{return entry_?(entry_->directory?children_.size()*32:entry_->bytes.size()):0;}
    // Installed SdFat FAT and exFAT reject seeks past logical EOF even O_RDWR.
    bool seekSet(uint64_t n){if(!entry_ || inner_closed_ || n>size()){
        ++DeviceSd::rejected_seeks;DeviceSd::rejected_offset=n;DeviceSd::rejected_size=size();return false;
    }at_=size_t(n);return true;}
    bool seek(uint32_t n){return seekSet(n);}
    uint32_t curPosition()const{return at_;}uint32_t position()const{return at_;}
    int available()const{return int(size()-std::min(size(),at_));}
    unsigned getError()const{return error_;}
    int read(void* p,size_t n){if(!entry_ || path_==DeviceSd::fail_read_path){if(entry_ && entry_->directory)error_=true;return -1;}
        if(entry_->directory) {
            if(at_>=size())return 0;if(n!=32 || at_%32){error_=true;return -1;}
            std::memset(p,0,32);auto* b=static_cast<uint8_t*>(p);b[0]=DeviceSd::files.count(children_[at_/32])?'F':0xe5;
            if(DeviceSd::fat_type==64)b[0]=DeviceSd::files.count(children_[at_/32])?0x85:0x05;
            b[11]=0x20;at_+=32;return 32;
        }
        n=std::min(n,size()-std::min(size(),at_));if(DeviceSd::short_read && n>=DeviceSd::short_read)n=DeviceSd::short_read-1;if(n)std::memcpy(p,entry_->bytes.data()+at_,n);at_+=n;
        ++entry_->reads;entry_->read_bytes+=n;return int(n);}
    size_t write(const void* p,size_t n){++DeviceSd::write_calls;if(!entry_ || !writable_ || DeviceSd::fail_write || path_==DeviceSd::fail_write_path)return 0;
        DeviceSd::AllocationScope allocation;
        if(at_+n>DeviceSd::max_file_bytes)return 0;
        if(DeviceSd::short_write && n>=DeviceSd::short_write)n=DeviceSd::short_write-1;
        DeviceSd::writes.push_back({path_,at_,n});
        if(at_+n>entry_->bytes.size())entry_->bytes.resize(at_+n);std::memcpy(entry_->bytes.data()+at_,p,n);at_+=n;return n;}
    bool truncate(uint32_t n){if(!entry_ || !writable_ || n>size())return false;entry_->bytes.resize(n);at_=n;return true;}
    bool sync(){return entry_!=nullptr && path_!=DeviceSd::fail_sync_path;}
    bool close(){
        if(!entry_)return false;
        if(inner_closed_){entry_=nullptr;return true;}
        if(!DeviceSd::fail_close_path.empty() && path_==DeviceSd::fail_close_path){
            if(DeviceSd::close_failure_closes_inner){--entry_->opens;inner_closed_=true;writable_=false;}
            return false;
        }
        --entry_->opens;entry_=nullptr;return true;
    }
    void flush(){}void print(const char*){}void println(const char*){}void println(){}
    FsFile openNextFile(){return {};}
};
using File=FsFile;
struct DeviceFs {
    FsFile open(const char* path,int flags){FsFile file;file.open(path,flags);return file;}
    unsigned sdErrorCode()const{return DeviceSd::card_error;}
    unsigned fatType()const{return DeviceSd::fat_type;}
    struct Card {unsigned errorCode()const{return DeviceSd::card_error;}} card_;
    Card* card(){return &card_;}
    bool rename(const char* from,const char* to){
        DeviceSd::AllocationScope allocation;
        const auto call=++DeviceSd::rename_calls;
        const bool failed=call==DeviceSd::fail_rename || call==DeviceSd::fail_rename_second;
        if(failed && !DeviceSd::rename_failure_moves)return false;
        auto found=DeviceSd::files.find(DeviceSd::Path(from));
        if(found==DeviceSd::files.end() || found->second.opens || exists(to))return false;
        auto node=DeviceSd::files.extract(found);node.key()=DeviceSd::Path(to);DeviceSd::files.insert(std::move(node));return !failed;
    }
    bool exists(const char* p){DeviceSd::AllocationScope allocation;++DeviceSd::exists_calls;DeviceSd::card_error=DeviceSd::Path(p)==DeviceSd::fail_exists_path;return !DeviceSd::card_error && DeviceSd::files.count(DeviceSd::Path(p));}
    // SdFat mkdir creates the final component exclusively, even with parents=true.
    bool mkdir(const char* p,bool=true){const auto name=DeviceSd::Path(p);if(exists(p))return false;DeviceSd::files[name].directory=true;return true;}
    bool remove(const char* p){DeviceSd::AllocationScope allocation;++DeviceSd::removed;if(DeviceSd::Path(p)==DeviceSd::fail_remove_path)return false;auto found=DeviceSd::files.find(DeviceSd::Path(p));if(found==DeviceSd::files.end() || found->second.opens)return false;DeviceSd::files.erase(found);return true;}
};
struct DeviceSD {
    DeviceFs sdfs;
    bool begin(int){++DeviceSd::begin_calls;return true;}
    File open(const char* path,int flags){File file;file.open(path,flags);return file;}
};
inline DeviceSD SD;
