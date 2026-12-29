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
struct Glyph { float width=0, height=0; std::vector<std::string> objects; double vertical=0,leftMargin=0,rightMargin=0; bool special=false; };
struct Font : std::map<char,Glyph> { using std::map<char,Glyph>::map; bool caseSensitive=true; double referenceHeight=0; char referenceCharacter=0; };
using Fonts = std::map<std::string,Font>;
inline std::string trimFontName(std::string name){
    auto first=name.find_first_not_of(" \t\r\n");
    if(first==std::string::npos)return {};
    return name.substr(first,name.find_last_not_of(" \t\r\n")-first+1);
}
inline std::string availableFontName(Fonts const& fonts,std::string name,std::string const& current={}){
    name=trimFontName(std::move(name));if(name.empty())return {};
    if(name.size()>40)name.resize(40);
    auto free=[&](std::string const& n){return n==current||!fonts.contains(n);};
    if(free(name))return name;
    for(size_t i=1;;++i){
        auto suffix=" "+std::to_string(i);
        auto candidate=name.substr(0,40-suffix.size())+suffix;
        if(free(candidate))return candidate;
    }
}
struct FontReference {char character=0;double height=0,bottom=0;};
inline char referenceKey(Font const& font){
    if(font.contains('A'))return 'A';
    if(!font.caseSensitive&&font.contains('a'))return 'a';
    if(font.referenceCharacter&&font.contains(font.referenceCharacter))return font.referenceCharacter;
    if(font.contains('a'))return 'a';
    for(auto const& [ch,g]:font)if((ch>='A'&&ch<='Z')||(ch>='a'&&ch<='z'))return ch;
    return font.empty()?0:font.begin()->first;
}
inline FontReference fontReference(Font const& font,double fallback=0){
    auto key=referenceKey(font);
    if(key){auto const& glyph=font.at(key);return {key,glyph.height,glyph.vertical};}
    return {0,fallback,0};
}
inline double fontReferenceHeight(Font const& font,double fallback=0){
    return fontReference(font,fallback).height;
}
inline bool quoteMark(char ch){return ch=='"'||ch=='\''||ch=='`';}
inline bool defaultSpecial(char ch){
    return quoteMark(ch)||std::string_view("_-+=~*^").find(ch)!=std::string_view::npos;
}
inline bool topAligned(char ch){return ch=='*'||ch=='^'||quoteMark(ch);}
inline bool centerAligned(char ch){return defaultSpecial(ch)&&ch!='_'&&!topAligned(ch);}
inline double specialOffset(char ch,double height,double reference,bool special,double referenceBottom=0){
    if(!special)return 0;
    if(ch=='_')return -height;
    if(topAligned(ch))return referenceBottom+reference-height;
    return (referenceBottom+reference-height)*.5;
}
// Offsets remain absolute in storage. Move auto-aligned glyphs by the change
// in their target guide, retaining any manual fine-tuning relative to it.
inline void updateFontReference(Font& font,FontReference previous,char edited=0){
    auto next=fontReference(font);
    font.referenceCharacter=next.character;
    font.referenceHeight=next.height;
    if(previous.height<=0||next.height<=0)return;
    for(auto& [ch,g]:font){
        if(ch==edited||ch==next.character||!g.special||!defaultSpecial(ch))continue;
        g.vertical+=specialOffset(ch,g.height,next.height,true,next.bottom)
                   -specialOffset(ch,g.height,previous.height,true,previous.bottom);
    }
}
inline void writeAlignment(std::ostream& out,Fonts const& fonts){
    out<<"CFAL3\n"<<std::setprecision(17);
    for(auto const& [name,font]:fonts){
        auto ref=fontReference(font);
        out<<std::quoted(name)<<' '<<ref.height<<' '<<int(static_cast<unsigned char>(ref.character))<<' ';
        std::string specials;
        for(auto const& [ch,g]:font)if(g.special)specials+=ch;
        out<<std::quoted(specials)<<'\n';
    }
}
inline void readAlignment(std::istream& in,Fonts& fonts){
    std::string magic,name,specials;double height;int key=0;
    bool valid=bool(in>>magic),legacy=magic!="CFAL2"&&magic!="CFAL3";
    bool oldMidpoint=magic=="CFAL2";
    if(valid&&(magic=="CFAL1"||magic=="CFAL2"||magic=="CFAL3")){
        while(in>>std::quoted(name)>>height){
            key=0;
            if(!legacy&&!(in>>key))break;
            if(!(in>>std::quoted(specials)))break;
            if(!std::isfinite(height)||height<0)continue;
            if(auto it=fonts.find(name);it!=fonts.end()){
                it->second.referenceHeight=height;
                it->second.referenceCharacter=key>=33&&key<=126?char(key):0;
                for(auto& [ch,g]:it->second)g.special=specials.find(ch)!=std::string::npos;
            }
        }
    }
    for(auto& [name,font]:fonts){
        auto ref=fontReference(font);
        if(legacy){
            double previous=font.referenceHeight>0?font.referenceHeight:ref.height;
            updateFontReference(font,{0,previous,0});
            // Old versions treated quotation marks as ordinary baseline glyphs.
            // Correct untouched defaults, but don't erase users' manual offsets.
            for(auto& [ch,g]:font)if(ch!=ref.character&&quoteMark(ch)&&!g.special){
                if(std::abs(g.vertical)<1e-9&&ref.height>0)
                    g.vertical=specialOffset(ch,g.height,ref.height,true,ref.bottom);
                g.special=true;
            }
        }else{
            font.referenceCharacter=ref.character;font.referenceHeight=ref.height;
            if(oldMidpoint)for(auto& [ch,g]:font)if(ch!=ref.character&&g.special&&centerAligned(ch))g.vertical-=ref.bottom*.5;
        }
    }
}
inline std::string customTextOrDefault(std::string_view text){return text.find_first_not_of(" ")==std::string_view::npos?"A":std::string(text);}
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
// Object property 108 is the independent editor Select Link ID.
inline std::optional<std::string> withSelectLink(std::string_view object,int link){
    if(!object.empty() && object.back()==';')object.remove_suffix(1);
    auto fields=split(object,',');
    if(fields.empty()||fields.size()%2||link<0)return {};
    std::string result;
    for(size_t i=0;i<fields.size();i+=2){
        if(fields[i]=="108")continue;
        if(!result.empty())result+=',';
        result+=fields[i];result+=',';result+=fields[i+1];
    }
    if(result.empty())return {};
    if(link)result+=",108,"+std::to_string(link);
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
struct ObjectOrigin {
    int id=0; double x=0,y=0;
    std::optional<double> rotation,rotationX,rotationY,scale,scaleX,scaleY;
};
inline std::optional<ObjectOrigin> objectOrigin(std::string_view object) {
    if(!object.empty() && object.back()==';')object.remove_suffix(1);
    auto parts=split(object,',');
    if(parts.size()%2)return {};
    ObjectOrigin origin;bool id=false,x=false,y=false;
    try {
        for(size_t i=0;i<parts.size();i+=2){
            size_t consumed=0;
            if(parts[i]=="1"){origin.id=std::stoi(parts[i+1],&consumed);id=origin.id>0;}
            else if(parts[i]=="2"){origin.x=std::stod(parts[i+1],&consumed);x=std::isfinite(origin.x);}
            else if(parts[i]=="3"){origin.y=std::stod(parts[i+1],&consumed);y=std::isfinite(origin.y);}
            else if(parts[i]=="6")origin.rotation=std::stod(parts[i+1],&consumed);
            else if(parts[i]=="131")origin.rotationX=std::stod(parts[i+1],&consumed);
            else if(parts[i]=="132")origin.rotationY=std::stod(parts[i+1],&consumed);
            else if(parts[i]=="32")origin.scale=std::stod(parts[i+1],&consumed);
            else if(parts[i]=="128")origin.scaleX=std::stod(parts[i+1],&consumed);
            else if(parts[i]=="129")origin.scaleY=std::stod(parts[i+1],&consumed);
            else continue;
            if(consumed!=parts[i+1].size())return {};
        }
    }catch(...){return {};}
    if(!id||!x||!y)return {};
    return origin;
}
struct Bounds {
    double left=0,bottom=0,right=0,top=0;
    bool valid() const {return std::isfinite(left)&&std::isfinite(bottom)&&std::isfinite(right)&&std::isfinite(top)&&right>left&&top>bottom;}
    double width() const {return right-left;}
    double height() const {return top-bottom;}
    void include(Bounds const& b){left=std::min(left,b.left);bottom=std::min(bottom,b.bottom);right=std::max(right,b.right);top=std::max(top,b.top);}
};
// Alpha spans contain the visible interval in each raster row. Mapping
// the four corners of every row interval gives exact bounds for an affine
// transform, including rotated, flipped, skewed and nonuniform sprites.
struct AlphaSpan {double left,bottom,right,top;};
inline std::vector<AlphaSpan> alphaSpans(unsigned char const* rgba,int width,int height,
    double rasterWidth,double rasterHeight,double pad,double spriteWidth,double spriteHeight) {
    std::vector<AlphaSpan> spans;
    if(!rgba||width<=0||height<=0||rasterWidth<=0||rasterHeight<=0)return spans;
    double px=rasterWidth/width,py=rasterHeight/height;
    for(int y=0;y<height;++y){
        double bottom=std::max(0.,y*py-pad),top=std::min(spriteHeight,(y+1)*py-pad);
        if(top<=bottom)continue;
        int first=-1,last=-1;
        for(int x=0;x<width;++x){
            if((x+1)*px<=pad||x*px>=pad+spriteWidth)continue;
            if(rgba[(size_t(y)*width+x)*4+3]!=0){if(first<0)first=x;last=x;}
        }
        if(first>=0){
            double left=std::max(0.,first*px-pad),right=std::min(spriteWidth,(last+1)*px-pad);
            if(right>left)spans.push_back({left,bottom,right,top});
        }
    }
    return spans;
}
struct Affine { double a,b,c,d,tx,ty; };
inline Affine objectTransform(ObjectOrigin const& o,double fallbackX,double fallbackY,
        double fallbackRotationX,double fallbackRotationY,double anchorX,double anchorY){
    double sx=o.scaleX.value_or(o.scale.value_or(fallbackX));
    double sy=o.scaleY.value_or(o.scale.value_or(fallbackY));
    if(fallbackX<0&&sx>0)sx=-sx;
    if(fallbackY<0&&sy>0)sy=-sy;
    constexpr double radians=3.14159265358979323846/180.;
    double rx=o.rotationX.value_or(o.rotation.value_or(fallbackRotationX))*radians;
    double ry=o.rotationY.value_or(o.rotation.value_or(fallbackRotationY))*radians;
    Affine t{cos(ry)*sx,-sin(ry)*sx,sin(rx)*sy,cos(rx)*sy,o.x,o.y};
    t.tx-=t.a*anchorX+t.c*anchorY;
    t.ty-=t.b*anchorX+t.d*anchorY;
    return t;
}
inline std::optional<Bounds> transformedPixels(std::vector<AlphaSpan> const& spans,
    Affine const& transform,double offsetX=0,double offsetY=0){
    std::optional<Bounds> result;
    for(auto const& span:spans){
        for(double x:{span.left+offsetX,span.right+offsetX}){
            for(double y:{span.bottom+offsetY,span.top+offsetY}){
                double xx=transform.a*x+transform.c*y+transform.tx;
                double yy=transform.b*x+transform.d*y+transform.ty;
                if(!std::isfinite(xx)||!std::isfinite(yy))return {};
                Bounds point{xx,yy,xx,yy};
                if(result)result->include(point);else result=point;
            }
        }
    }
    if(!result||!result->valid())return {};
    return result;
}
// A native text object is normally centred in its grid cell. The new
// glyph's bottom-left belongs at the lower-left grid intersection.
inline double gridCorner(double coordinate,double grid) {
    if(!std::isfinite(coordinate)||!std::isfinite(grid)||grid<=0)return coordinate;
    double cell=coordinate/grid;
    double nearest=std::round(cell);
    if(std::abs(cell-nearest)<.00001)return nearest*grid;
    return std::floor(cell)*grid;
}
inline std::string characterCount(size_t count){
    return std::to_string(count)+(count==1?" character":" characters");
}
inline char upperASCII(char c){return c>='a'&&c<='z'?char(c-'a'+'A'):c;}
inline char lowerASCII(char c){return c>='A'&&c<='Z'?char(c-'A'+'a'):c;}
inline std::string pickerCharacters(bool sensitive){
    std::string chars="ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    if(sensitive)chars+="abcdefghijklmnopqrstuvwxyz";
    chars+="0123456789";
    for(int c=33;c<=126;++c)
        if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')))chars+=char(c);
    return chars;
}
inline Font::const_iterator findGlyph(Font const& font,char ch){
    if(font.caseSensitive)return font.find(ch);
    auto it=font.find(upperASCII(ch));
    return it!=font.end()?it:font.find(lowerASCII(ch));
}
inline char assignmentKey(Font const& font,char ch){
    if(font.caseSensitive)return ch;
    auto it=findGlyph(font,ch);
    return it!=font.end()?it->first:upperASCII(ch);
}
inline size_t glyphCount(Font const& font){
    if(font.caseSensitive)return font.size();
    size_t n=0;for(auto const& [ch,glyph]:font)
        if(ch==upperASCII(ch)||!font.contains(upperASCII(ch)))++n;
    return n;
}
inline void writeCaseSettings(std::ostream& out,Fonts const& fonts){
    out<<"CFC1\n";
    for(auto const& [name,font]:fonts)if(!font.caseSensitive)out<<std::quoted(name)<<' '<<0<<'\n';
}
inline void readCaseSettings(std::istream& in,Fonts& fonts){
    std::string magic,name;int flag;
    if(!(in>>magic)||magic!="CFC1")return;
    while(in>>std::quoted(name)>>flag)if(auto it=fonts.find(name);it!=fonts.end())it->second.caseSensitive=flag!=0;
}
struct Placement { Glyph const* glyph; double x; size_t spacesBefore=0; };
struct Layout {std::vector<Placement> placements; double width=0,height=0; size_t count=0;};
inline std::optional<Layout> layout(Font const& font,std::string_view text,double gap,std::string& error) {
    Layout result;
    double cursor=0,minimum=0,maximum=0;
    if(!std::isfinite(gap)||gap < -1000 || gap > 1000) {error="Invalid kerning.";return {};}
    double space=15;
    if(auto it=findGlyph(font,'I');it!=font.end()) space=std::max(5.f,it->second.width);
    else if(auto it=findGlyph(font,'N');it!=font.end()) space=std::max(5.f,it->second.width*.5f);
    size_t spaces=0;
    for(char ch:text) {
        if(ch==' ') {if(!result.placements.empty())++spaces;continue;}
        auto it=findGlyph(font,ch);
        if(it==font.end()){error="Character not saved: "+std::string(1,ch);return {};}
        auto const& g=it->second;
        if(g.objects.empty()||!std::isfinite(g.width)||!std::isfinite(g.height)||g.width<=0||g.height<=0) {error="Invalid saved character.";return {};}
        if(g.objects.size()>10000-result.count){error="Text exceeds 10,000 objects.";return {};}
        result.count+=g.objects.size();
        if(!result.placements.empty())cursor+=gap+spaces*(space+gap);
        result.placements.push_back({&g,cursor,spaces});
        spaces=0;
        minimum=std::min(minimum,cursor);
        maximum=std::max(maximum,cursor+g.width);
        result.height=std::max(result.height,double(g.height));
        cursor+=g.width;
    }
    if(result.placements.empty()){error="Enter some text.";return {};}
    result.width=maximum-minimum;
    return result;
}
struct Offset {double x,y;};
// Use a neutral positive stage origin, independent of the text anchor.
// This preserves arbitrary legacy glyph coordinates without letting the
// editor's floor or movement limits distort the measurement.
inline std::optional<Offset> measurementOffset(std::vector<ObjectOrigin> const& origins){
    if(origins.empty())return {};
    double x=origins.front().x,y=origins.front().y;
    for(auto const& o:origins){
        if(!std::isfinite(o.x)||!std::isfinite(o.y))return {};
        x=std::min(x,o.x);y=std::min(y,o.y);
    }
    return Offset{500-x,500-y};
}
// Measured bounds may have any origin, including negative offsets from
// legacy captures. Keep the first visible character exactly at the anchor.
inline std::optional<std::vector<Offset>> edgeOffsets(Layout const& plan,
    std::vector<Bounds> const& measured,double anchorX,double baseline,double gap) {
    if(plan.placements.empty()||measured.size()!=plan.placements.size()||
       !std::isfinite(anchorX)||!std::isfinite(baseline)||!std::isfinite(gap))return {};
    std::vector<double> heights;
    for(auto const& b:measured){if(!b.valid())return {};heights.push_back(b.height());}
    std::sort(heights.begin(),heights.end());
    double wordSpace=std::max(5.,heights[heights.size()/2]*.35);
    std::vector<Offset> result;
    double cursor=anchorX;
    for(size_t i=0;i<measured.size();++i){
        auto const& b=measured[i];
        if(i)cursor+=gap+plan.placements[i].spacesBefore*(wordSpace+gap);
        auto const& glyph=*plan.placements[i].glyph;
        double left=b.left+glyph.leftMargin,right=b.right+glyph.rightMargin;
        if(!std::isfinite(left)||!std::isfinite(right)||right-left<.01)return {};
        Offset delta{cursor-left,baseline-b.bottom+glyph.vertical};
        if(!std::isfinite(delta.x)||!std::isfinite(delta.y))return {};
        result.push_back(delta);
        cursor+=right-left;
    }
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
// Store optional overrides independently from the CF1 artwork, so old
// builds can still read the saved font and no character needs recapturing.
inline void writeAdjustments(std::ostream& out,Fonts const& fonts){
    out<<"CFA1\n"<<std::setprecision(17);
    for(auto const& [name,font]:fonts)for(auto const& [ch,g]:font)
        if(g.vertical!=0||g.leftMargin!=0||g.rightMargin!=0)
            out<<std::quoted(name)<<' '<<int(static_cast<unsigned char>(ch))<<' '
               <<g.vertical<<' '<<g.leftMargin<<' '<<g.rightMargin<<'\n';
}
inline void readAdjustments(std::istream& in,Fonts& fonts){
    std::string magic;
    if(!(in>>magic)||magic!="CFA1")return;
    std::string name;int ch;double vertical,left,right;
    while(in>>std::quoted(name)>>ch>>vertical>>left>>right){
        if(ch<33||ch>126||!std::isfinite(vertical)||!std::isfinite(left)||!std::isfinite(right)||
           std::abs(vertical)>1000||std::abs(left)>1000||std::abs(right)>1000)continue;
        auto font=fonts.find(name);
        if(font==fonts.end())continue;
        auto glyph=font->second.find(char(ch));
        if(glyph==font->second.end())continue;
        glyph->second.vertical=vertical;glyph->second.leftMargin=left;glyph->second.rightMargin=right;
    }
}
}


