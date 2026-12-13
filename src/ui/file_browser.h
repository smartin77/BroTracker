#pragma once
#include <cstdio>
#include "bringup/filename_extension.h"
#include "file_list.h"
#include "bringup/wav_directory.h"
// Publish correlated batches from one confirmed directory in scan order.
// Appending never changes the highlight or scroll position; failed navigation
// retains the last confirmed directory until the first new batch arrives.
class FileBrowser {
public:
    enum class Content { Samples, Files };
    enum class Filter { All, Tune, Pattern, Project };
    void ConfigureFilter(Filter filter,bool show_all=false) {
        if(filter_==filter && show_all_==show_all)return;
        const auto selected=view_.selected;
        const auto* identity=SelectedEntry();
        std::optional<unsigned> retained;
        if(!directory_.empty() && directory_!="/" && !view_.names.empty() && selected==0)retained=0;
        filter_=filter;show_all_=show_all;
        view_.names.clear();
        if(!directory_.empty() && directory_!="/")view_.names.push_back("..");
        for(const auto& entry:entries_)if(Visible(entry)) {
            if(&entry==identity)retained=unsigned(view_.names.size());
            view_.names.push_back(Label(entry));
        }
        view_.selected=retained.value_or(view_.names.empty()?0:std::min(selected,unsigned(view_.names.size()-1)));
        if(view_.names.empty())view_.first=0;
        else view_.first=std::min(view_.first,unsigned(view_.names.size()-1));
        view_.KeepVisible();
    }
    void Reset(Content content=Content::Samples){*this=FileBrowser{};content_=content;}
    const std::string& Directory()const{return directory_;}
    const std::string& DisplayDirectory()const{return directory_.empty()?requested_:directory_;}
    const std::string& Requested()const{return requested_;}
    const FileListView& View()const{return view_;}
    bool Loading()const{return awaiting_first_;}
    bool Reading()const{return loading_;}
    bool HasError()const{return !message_.empty();}
    unsigned SamplesRead()const{return samples_;}
    std::string Message()const {
        const auto detail=SelectedMessage();
        const auto count=std::to_string(samples_)+(content_==Content::Samples?" samples read":" files read");
        return detail.empty()?count:count+" | "+detail;
    }
    std::string SelectedMessage()const {
        if(!message_.empty())return message_;
        if(awaiting_first_)return {};
        if(entries_.empty() && !loading_)return content_==Content::Samples?"No supported samples":"Empty folder";
        if(content_==Content::Files)return {};
        const auto* entry=SelectedFile();if(!entry)return {};
        const auto& f=entry->facts;
        if(!f.known)return "Unable to read WAV";
        if(f.status==BroTracker::WavBufferStatus::Success) {
            char resource[BroTracker::kSamplePathMaximum+1];
            const auto rejection=ValidateResource(*entry,resource);
            if(!rejection.empty())return rejection;
        }
        auto detail=FormatFacts(f);
        const auto* reason=FormatRejection(f);
        if(*reason) {
            if(!detail.empty())detail+=" | ";
            detail+=reason;
        }
        return detail;
    }
    void Begin(std::string path,unsigned version=3){version_=version;requested_=std::move(path);pending_directory_.clear();seen_=0;fallback_=0;loading_=awaiting_first_=true;message_.clear();}
    bool Accept(const BroTracker::WavBrowsePage& page) {
        if(!loading_ || !BroTracker::ValidWavDirectory(page.directory) || page.count>BroTracker::kPatternListPageSize || page.fallback>2)return false;
        if(!pending_directory_.empty() && pending_directory_!=page.directory)return false;
        if(awaiting_first_) {
            entries_.clear();samples_=0;directory_=page.directory;pending_directory_=page.directory;
            view_={};view_.rows=SampleBrowserListArea(directory_).rows;
            if(directory_!="/")view_.names.push_back("..");
            awaiting_first_=false;
        }
        if(page.fallback)fallback_=page.fallback;seen_+=page.scanned;
        for(unsigned i=0;i<page.count;++i) {
            const auto& entry=page.entries[i];entries_.push_back(entry);
            if(entry.kind!=BroTracker::WavEntryKind::Directory)++samples_;
            if(Visible(entry))view_.names.push_back(Label(entry));
        }
        loading_=!page.done;
        if(page.fallback)message_=fallback_==1?"Folder not found":"Unable to read folder";
        return true;
    }
    void Fail(BroTracker::WavDirectoryResult result) {
        loading_=awaiting_first_=false;
        message_=result==BroTracker::WavDirectoryResult::Missing?"Folder not found":
            result==BroTracker::WavDirectoryResult::Busy?"Storage busy":
            result==BroTracker::WavDirectoryResult::InvalidPath?"Invalid folder path":
            result==BroTracker::WavDirectoryResult::NotDirectory?"Not a folder":"Unable to read folder";
    }
    void SetRows(unsigned rows){view_.rows=std::max(1u,rows);view_.KeepVisible();}
    void Move(std::int64_t steps){if(!awaiting_first_){message_.clear();view_.Move(steps);}}
    bool Highlight(unsigned index) {
        if(awaiting_first_ || !view_.Highlight(index))return false;
        message_.clear();return true;
    }
    // 0=no action/error, 1=directory, 2=file. Paths come from the confirmed CWD.
    unsigned Select(std::string& path) {
        if(awaiting_first_ || view_.names.empty() || view_.selected>=view_.names.size())return 0;
        if(directory_!="/" && view_.selected==0) {char parent[BroTracker::kSamplePathMaximum+1];std::strcpy(parent,directory_.c_str());BroTracker::ParentWavDirectory(parent);path=parent;return 1;}
        const auto* selected=SelectedEntry();if(!selected)return 0;
        const auto& entry=*selected;
        if(entry.kind==BroTracker::WavEntryKind::Directory) {
            path=(directory_=="/"?directory_:directory_+"/")+entry.name;
            if(!BroTracker::ValidWavDirectory(path)) {message_="Cannot open "+path+": folder path exceeds 255 bytes or uses unsupported characters. Kept "+directory_+".";return 0;}
            return 1;
        }
        if(content_==Content::Files) {
            path=(directory_=="/"?std::string{}:directory_.substr(1)+"/")+entry.name;
            if(!BroTracker::ValidSamplePath(path)){message_="Invalid or overlong SD path";return 0;}
            return 2;
        }
        if(!entry.facts.known || entry.facts.status!=BroTracker::WavBufferStatus::Success)return 0;
        char resource[BroTracker::kSamplePathMaximum+1];const auto rejection=ValidateResource(entry,resource);
        if(!rejection.empty()){message_=rejection;return 0;}
        path=resource;return 2;
    }
private:
    Content content_=Content::Samples;
    Filter filter_=Filter::All;bool show_all_=false;
    bool Visible(const BroTracker::WavDirectoryEntry& entry)const {
        if(content_==Content::Samples || show_all_ || filter_==Filter::All || entry.kind==BroTracker::WavEntryKind::Directory)return true;
        using BroTracker::FilenameExtension;
        return filter_==Filter::Tune?FilenameExtension(entry.name,".btt"):
            filter_==Filter::Project?FilenameExtension(entry.name,".btx"):
            FilenameExtension(entry.name,".btp") || FilenameExtension(entry.name,".btdev");
    }
    static std::string Label(const BroTracker::WavDirectoryEntry& entry) {
        return std::string(entry.name)+(entry.kind==BroTracker::WavEntryKind::Directory?"/":"");
    }
    const BroTracker::WavDirectoryEntry* SelectedEntry()const {
        if(view_.names.empty() || view_.selected>=view_.names.size() || (directory_!="/" && view_.selected==0))return nullptr;
        unsigned index=directory_!="/"?1:0;
        for(const auto& entry:entries_)if(Visible(entry)) {
            if(index++==view_.selected)return &entry;
        }
        return nullptr;
    }
    static std::string EncodingName(unsigned tag) {
        switch(tag) {
            case 0:return {};
            case 1:return "PCM";
            case 2:return "MS ADPCM";
            case 3:return "IEEE float";
            case 6:return "A-law";
            case 7:return "Mu-law";
            case 0x11:return "IMA ADPCM";
            case 0x31:return "GSM 6.10";
            case 0x55:return "MP3 in WAV";
            case 0x674f:case 0x6750:case 0x6751:
            case 0x676f:case 0x6770:case 0x6771:return "Ogg Vorbis";
            case 0xfffe:return "Extensible";
        }
        char name[12];
        std::snprintf(name,sizeof(name),"Tag 0x%04X",tag);
        return name;
    }
    static std::string FormatFacts(const BroTracker::WavFileFacts& f) {
        auto detail=EncodingName(f.format);
        const auto append=[&](const std::string& value) {
            if(!detail.empty())detail+=" \xc2\xb7 ";
            detail+=value;
        };
        // The current wire format uses zero for fields unavailable to the inspector.
        if(f.bits)append(std::to_string(f.bits)+"-bit");
        if(f.sample_rate) {
            auto fraction=std::to_string(1000+f.sample_rate%1000).substr(1);
            while(fraction.size()>1 && fraction.back()=='0')fraction.pop_back();
            append(std::to_string(f.sample_rate/1000)+"."+fraction+" kHz");
        }
        if(f.channels==1)append("Mono");
        else if(f.channels==2)append("Stereo");
        else if(f.channels)append(std::to_string(f.channels)+" ch");
        return detail;
    }
    const char* FormatRejection(const BroTracker::WavFileFacts& f) const {
        using BroTracker::WavBufferStatus;
        switch(f.status) {
            case WavBufferStatus::Success:return "";
            case WavBufferStatus::IoError:return "Unable to read WAV";
            case WavBufferStatus::ChunkLimit:return "WAV inspection limit";
            case WavBufferStatus::Truncated:return "Truncated WAV";
            case WavBufferStatus::InvalidChunk:return "Invalid WAV chunk size or padding";
            case WavBufferStatus::DuplicateChunk:return "Duplicate WAV chunk";
            case WavBufferStatus::MissingChunk:return "Missing WAV format or data";
            case WavBufferStatus::InvalidFormat:return "Invalid WAV format header";
            case WavBufferStatus::InvalidData:return "Empty or partial WAV frames";
            case WavBufferStatus::UnsupportedFormat:
                if(f.format && f.format!=1)return "Unsupported encoding";
                if(f.bits && f.bits!=16 && !(version_>=7 && f.bits==8))return "Unsupported bit depth";
                if(f.sample_rate && !BroTracker::WavBufferDetail::SupportsPcmRate(f.sample_rate,
                    version_>=6,version_>=7,version_>=8))return "Unsupported rate";
                if(f.channels && f.channels!=1 && !(version_>=5 && f.channels==2))return "Unsupported channels";
                return "Unsupported WAV";
            default:return "Invalid WAV";
        }
    }
    std::string ValidateResource(const BroTracker::WavDirectoryEntry& entry,char (&resource)[BroTracker::kSamplePathMaximum+1])const {
        if(!BroTracker::SampleWavName(entry.name))return "WAV reference unavailable or invalid";
        if(!BroTracker::BuildWavResourceAt(directory_,entry.name,resource,sizeof(resource)))
            return "Cannot select "+std::string(entry.name)+": full SD-relative WAV path exceeds the supported 255-byte limit.";
        return {};
    }
    const BroTracker::WavDirectoryEntry* SelectedFile()const {
        const auto* entry=SelectedEntry();
        return entry && entry->kind==BroTracker::WavEntryKind::File?entry:nullptr;
    }
    std::string directory_,requested_,pending_directory_,message_;
    FileListView view_;std::vector<BroTracker::WavDirectoryEntry> entries_;
    unsigned seen_=0,fallback_=0,samples_=0,version_=3;bool loading_=false,awaiting_first_=false;
};
