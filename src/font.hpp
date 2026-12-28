#pragma once
#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <sstream>
#include <iomanip>
#include <string>
#include <string_view>
#include <vector>

namespace customfont {
struct Glyph { float width=0, height=0; std::vector<std::string> objects; };
using Font = std::map<char,Glyph>;
using Fonts = std::map<std::string,Font>;
inline std::vector<std::string> split(std::string_view s, char sep) {
    std::vector<std::string> result;
    while (!s.empty()) {
        auto i=s.find(sep);
        result.emplace_back(s.substr(0,i));
        if(i==std::string_view::npos) break;
        s.remove_prefix(i+1);
    }
    return result;
}
inline std::optional<std::string> shift(std::string_view object, double dx, double dy) {
    if(!object.empty() && object.back()==';')object.remove_suffix(1);
    auto fields=split(object, ',');
    if(fields.size()<2 || fields.size()%2) return std::nullopt;
    bool x=false,y=false;
    try {
        for(size_t i=0;i<fields.size();i+=2) {
            if(fields[i]!="2" && fields[i]!="3") continue;
            bool isX=fields[i]=="2";
            double v=std::stod(fields[i+1])+(isX?dx:dy);
            if(!std::isfinite(v)) return std::nullopt;
            std::ostringstream value;
            value<<std::fixed<<std::setprecision(6)<<v;
            fields[i+1]=value.str();
            if(isX) x=true; else y=true;
        }
    } catch(...) {return std::nullopt;}
    if(!x||!y) return std::nullopt;
    std::string out;
    for(auto const& field:fields) {if(!out.empty()) out+=','; out+=field;}
    return out;
}
struct Placement { Glyph const* glyph; double x; };
struct Layout {std::vector<Placement> placements; double width=0,height=0; size_t count=0;};
inline std::optional<Layout> layout(Font const& font,std::string_view text,double gap,std::string& error) {
    Layout result;
    double cursor=0,minimum=0,maximum=0;
    if(!std::isfinite(gap)||gap < -1000 || gap > 1000) {error="Invalid kerning.";return {};}
    double space=15;
    if(auto it=font.find('I');it!=font.end()) space=std::max(5.f,it->second.width);
    else if(auto it=font.find('N');it!=font.end()) space=std::max(5.f,it->second.width*.5f);
    bool first=true;
    for(char ch:text) {
        if(!first) cursor+=gap;
        first=false;
        if(ch==' ') {cursor+=space;continue;}
        auto it=font.find(ch);
        if(it==font.end()){error="Character not saved: "+std::string(1,ch);return {};}
        auto const& g=it->second;
        if(g.objects.empty()||g.width<=0 || g.height<=0) {error="Invalid saved character.";return {};}
        result.count+=g.objects.size();
        if(result.count>10000){error="Text exceeds 10,000 objects.";return {};}
        result.placements.push_back({&g,cursor});
        minimum=std::min(minimum,cursor);
        maximum=std::max(maximum,cursor+g.width);
        result.height=std::max(result.height,double(g.height));
        cursor+=g.width;
    }
    if(result.placements.empty()){error="Enter some text.";return {};}
    result.width=maximum-minimum;
    for(auto& p:result.placements) p.x-=minimum;
    return result;
}
inline void write(std::ostream& out,Fonts const& fonts) {
    out<<"CF1\n"<<fonts.size()<<'\n';
    for(auto const& [name,font]:fonts) {
        out<<std::quoted(name)<<' '<<font.size()<<'\n';
        for(auto const& [ch,g]:font) {
            out<<int(static_cast<unsigned char>(ch))<<' '<<g.width<<' '<<g.height<<' '<<g.objects.size()<<'\n';
            for(auto const& obj:g.objects) out<<std::quoted(obj)<<'\n';
        }
    }
}
inline std::optional<Fonts> read(std::istream& in) {
    Fonts result;
    std::string magic;size_t n=0;
    if(!(in>>magic>>n)||magic!="CF1"||n>1000) return {};
    for(size_t f=0;f<n;++f) {
        std::string name;size_t count;
        if(!(in>>std::quoted(name)>>count)||name.empty()||count>95) return {};
        auto& font=result[name];
        for(size_t i=0;i<count;++i){
            int ch; Glyph g; size_t objects;
            if(!(in>>ch>>g.width>>g.height>>objects)||ch<33||ch>126||objects>10000||objects==0||!std::isfinite(g.width)||!std::isfinite(g.height)||g.width<=0||g.height<=0) return {};
            for(size_t j=0;j<objects;++j){std::string obj;if(!(in>>std::quoted(obj)))return {};g.objects.push_back(std::move(obj));}
            font[char(ch)]=std::move(g);
        }
    }
    return result;
}
}

