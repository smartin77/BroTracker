#pragma once
#include "file_list.h"
#include <functional>
#include <algorithm>
#include <string>
#include <vector>

// Host-only ASCII editor. Callers explicitly define their storage repertoire.
class TextEntry {
public:
    enum class Source { Keyboard, Controller, Mouse };
    struct Rules {
        std::size_t maximum=24;
        std::function<bool(char)> accepts;
        std::function<std::string(const std::string&)> validate;
        std::string rejection="Character not allowed for this field";
    };
    struct Key { std::string label; int action=0; char character=0; FileBrowserBounds bounds{}; };
    struct Layout { bool compact=false; FileBrowserBounds bounds{}; std::vector<Key> keys; };
    bool active=false,overlay=false,lower=false,abcd=false;
    std::string original,draft,error;
    std::size_t caret=0,selected=0;
    Rules rules;
    void Begin(std::string value,Source source,Rules config) {
        original=draft=std::move(value);rules=std::move(config);caret=draft.size();
        active=true;overlay=source==Source::Controller;selected=0;error.clear();
    }
    bool Accepts(char c)const {return c>=32 && c<127 && rules.accepts && rules.accepts(c);}
    void Insert(std::string_view text) {
        for(char c:text)if(!Accepts(c)){error=rules.rejection;return;}
        if(draft.size()+text.size()>rules.maximum){error="Maximum length: "+std::to_string(rules.maximum);return;}
        draft.insert(caret,text);caret+=text.size();error.clear();
    }
    void Backspace(){if(caret)draft.erase(--caret,1);error.clear();}
    void Delete(){if(caret<draft.size())draft.erase(caret,1);error.clear();}
    void Cancel(){draft=original;caret=draft.size();active=false;error.clear();}
    bool Commit(std::string& target) {
        if(draft.size()>rules.maximum){error="Maximum length: "+std::to_string(rules.maximum);return false;}
        for(char c:draft)if(!Accepts(c)){error=rules.rejection;return false;}
        error=rules.validate?rules.validate(draft):std::string{};
        if(!error.empty())return false;
        target=draft;active=false;return true;
    }
    std::size_t Scroll(std::size_t columns)const {return caret>=columns?caret-columns+1:0;}
    Layout Geometry(FileBrowserBounds field,int width=640,int height=480)const {
        Layout result;
        for(int compact=0;compact<2;++compact) {
            result={};result.compact=compact;
            const TextEntryKeyMetrics metrics(compact);
            const int cw=metrics.width,kh=metrics.height,gap=metrics.gap;
            const int w=10*cw+9*gap+8,h=(overlay?7:1)*(kh+gap)+24;
            int y=field.y+field.height+6;
            if(y+h>height)y=field.y-h-6;
            if(y<0)continue;
            const int x=std::clamp(field.x,0,std::max(0,width-w));
            result.bounds={x,y,w,h};
            auto add=[&](std::string label,int action,char c,int row,int col,int span=1){
                result.keys.push_back({std::move(label),action,c,{x+4+col*(cw+gap),y+4+row*(kh+gap),span*(cw+gap)-gap,kh}});
            };
            if(overlay) {
                const std::string rows=abcd?"1234567890ABCDEFGHIJKLMNOPQRSTUVWXYZ._-\b":"1234567890QWERTYUIOPASDFGHJKL\bZXCVBNM._-";
                for(int i=0;i<40;++i) {
                    char c=rows[i];if(lower && c>='A' && c<='Z')c+=32;
                    add(c=='\b'?"BS":std::string(1,c),c=='\b'?1:0,c,i/10,i%10);
                }
                const std::string symbols="!&+=@#$%()";
                for(int i=0;i<10;++i)add(std::string(1,symbols[i]),0,symbols[i],4,i);
                const char* labels[]={"ABC/abc","QWERTY/ABCD","Space","Left","Right","Home","End","Delete","OK","Cancel"};
                for(int i=0;i<10;++i)add(labels[i],i+2,0,5+i/5,2*(i%5),2);
                // BDF faces are monospaced: size function keys from their glyph count plus padding.
                const int cell=compact?6:8;int fx=x+4;
                for(int i=0;i<5;++i) {
                    auto& key=result.keys[50+i];key.bounds.x=fx;
                    key.bounds.width=int(key.label.size())*cell+cell;
                    fx+=key.bounds.width+gap;
                }
                result.bounds.width=std::max(w,fx-x-2);
                if(result.bounds.x+result.bounds.width>width){const int shift=result.bounds.x+result.bounds.width-width;result.bounds.x-=shift;for(auto& k:result.keys)k.bounds.x-=shift;}
            } else {
                result.keys.push_back({"OK",10,0,TextEntryButtonBounds(x+4,y+4,true,compact)});
                result.keys.push_back({"Cancel",11,0,TextEntryButtonBounds(x+4,y+4,false,compact)});
            }
            return result;
        }
        return result;
    }
    void Move(int dx,int dy,const Layout& layout) {
        if(layout.keys.empty())return;
        selected=std::min(selected,layout.keys.size()-1);
        const auto from=layout.keys[selected].bounds;int best=100000,index=int(selected);
        for(int i=0;i<int(layout.keys.size());++i){const auto b=layout.keys[i].bounds;const int x=b.x+b.width/2-from.x-from.width/2,y=b.y-from.y;
            if((dx && x*dx>0 && y==0)||(dy && y*dy>0)){int cost=dx?abs(x):abs(y)*100+abs(x);if(cost<best){best=cost;index=i;}}
        }selected=index;
    }
    void Activate(const Key& key,std::string& target) {
        switch(key.action){case 0:if(Accepts(key.character))Insert(std::string(1,key.character));break;
        case 1:Backspace();break;case 2:lower=!lower;break;case 3:abcd=!abcd;break;
        case 4:if(Accepts(' '))Insert(" ");break;case 5:if(caret)--caret;break;case 6:if(caret<draft.size())++caret;break;
        case 7:caret=0;break;case 8:caret=draft.size();break;case 9:Delete();break;
        case 10:Commit(target);break;case 11:Cancel();break;}
    }
};
