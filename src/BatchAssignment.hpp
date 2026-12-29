#pragma once
#include "font.hpp"
#include <numeric>

namespace customfont {
inline bool batchLinksValid(std::vector<int> const& links){return !links.empty()&&std::all_of(links.begin(),links.end(),[](int id){return id>0;});}
// A positive native Select Link ID denotes one character. Unlinked
// objects remain separate, even if their positions happen to overlap.
inline std::vector<std::vector<size_t>> clusterSelection(std::vector<int> const& links){
    std::vector<std::vector<size_t>> clusters;
    std::map<int,size_t> groups;
    for(size_t i=0;i<links.size();++i){
        if(links[i]<=0){clusters.push_back({i});continue;}
        auto [it,inserted]=groups.emplace(links[i],clusters.size());
        if(inserted)clusters.emplace_back();
        clusters[it->second].push_back(i);
    }
    return clusters;
}

inline std::optional<std::vector<size_t>> batchReadingOrder(std::vector<Bounds> const& ink){
    if(ink.empty())return {};
    for(auto const& box:ink)if(!box.valid())return {};
    auto centerY=[](Bounds const& b){return b.bottom+b.height()*.5;};
    auto centerX=[](Bounds const& b){return b.left+b.width()*.5;};
    std::vector<size_t> sorted(ink.size());std::iota(sorted.begin(),sorted.end(),0);
    std::stable_sort(sorted.begin(),sorted.end(),[&](size_t a,size_t b){
        if(centerY(ink[a])!=centerY(ink[b]))return centerY(ink[a])>centerY(ink[b]);
        return ink[a].left<ink[b].left;
    });
    struct Row {std::vector<size_t> indices;double bottom=0,top=0,center=0;};
    std::vector<Row> rows;
    auto median=[](std::vector<double> values){
        std::sort(values.begin(),values.end());size_t n=values.size();
        return n%2?values[n/2]:(values[n/2-1]+values[n/2])*.5;
    };
    auto updateRow=[&](Row& row){
        std::vector<double> bottoms,tops,centers;
        for(auto i:row.indices){bottoms.push_back(ink[i].bottom);tops.push_back(ink[i].top);centers.push_back(centerY(ink[i]));}
        row.bottom=median(std::move(bottoms));row.top=median(std::move(tops));row.center=median(std::move(centers));
    };
    for(auto index:sorted){
        auto const& b=ink[index];std::optional<size_t> best;double bestScore=-1;
        for(size_t j=0;j<rows.size();++j){
            auto const& row=rows[j];double h=row.top-row.bottom;
            double overlap=std::min(row.top,b.top)-std::max(row.bottom,b.bottom);
            double ratio=std::max(0.,overlap)/std::min(h,b.height());
            double distance=std::abs(row.center-centerY(b))/std::max(h,b.height());
            if(ratio<.30||distance>.80)continue;
            // Two substantially overlapping horizontal footprints are usually
            // vertically stacked letters, not neighbours on the same row.
            bool stacked=false;
            for(auto other:row.indices){
                auto const& a=ink[other];
                double horizontal=std::min(a.right,b.right)-std::max(a.left,b.left);
                if(horizontal>.55*std::min(a.width(),b.width())&&
                   std::abs(centerY(a)-centerY(b))>.5*std::min(a.height(),b.height())){
                    stacked=true;break;
                }
            }
            if(stacked)continue;
            double score=ratio-.4*distance;
            if(score>bestScore){best=j;bestScore=score;}
        }
        if(best){rows[*best].indices.push_back(index);updateRow(rows[*best]);}
        else rows.push_back(Row{{index},b.bottom,b.top,centerY(b)});
    }
    std::stable_sort(rows.begin(),rows.end(),[](Row const& a,Row const& b){return a.center>b.center;});
    std::vector<size_t> result;result.reserve(ink.size());
    for(auto& row:rows){
        std::stable_sort(row.indices.begin(),row.indices.end(),[&](size_t a,size_t b){
            if(ink[a].left!=ink[b].left)return ink[a].left<ink[b].left;
            return centerX(ink[a])<centerX(ink[b]);
        });
        result.insert(result.end(),row.indices.begin(),row.indices.end());
    }
    return result;
}

// Build the complete result before replacing the persisted font.
inline std::optional<Font> applyBatch(Font const& original,std::vector<Glyph> const& glyphs,bool lower){
    if(glyphs.size()<2||glyphs.size()>26)return {};
    Font next=original;
    auto previous=fontReference(original);
    if(lower&&!next.caseSensitive){
        // Keep uppercase aliases from old case-insensitive lowercase-only fonts.
        for(char ch='A';ch<='Z';++ch)
            if(!next.contains(ch)){
                auto it=next.find(lowerASCII(ch));
                if(it!=next.end())next.emplace(ch,it->second);
            }
        next.caseSensitive=true;
    }
    for(size_t i=0;i<glyphs.size();++i){
        auto const& glyph=glyphs[i];
        if(glyph.objects.empty()||!std::isfinite(glyph.width)||!std::isfinite(glyph.height)
            ||glyph.width<=0||glyph.height<=0)return {};
        char ch=char((lower?'a':'A')+i);
        next[assignmentKey(next,ch)]=glyph;
    }
    if(!previous.character)next.referenceCharacter=assignmentKey(next,lower?'a':'A');
    updateFontReference(next,previous);
    return next;
}
}
