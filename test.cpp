#include "src/font.hpp"
#include "src/PreviewPan.hpp"
#include "src/KerningSlider.hpp"
#include "src/BatchAssignment.hpp"
#include <cassert>
#include <iostream>
using namespace customfont;
int main(){
    assert(batchLinksValid({8,8,9,9})&&!batchLinksValid({8,0,9})&&!batchLinksValid({})&&!batchLinksValid({-1,2}));
    {
        Fonts fonts;
        fonts["Arial"]['A']=Glyph{10,40,{"a"}};
        fonts["Arial 1"]['Z']=Glyph{20,50,{"z"}};
        assert(availableFontName(fonts,"Arial")=="Arial 2");
        assert(availableFontName(fonts," Arial ","Arial")=="Arial");
        assert(availableFontName(fonts,"  ").empty());
        assert(availableFontName(fonts,"Arial 1","Arial")=="Arial 1 1");
        assert(fontReferenceHeight(fonts.at("Arial"))==40);
        fonts["Arial"].referenceHeight=44;
        fonts["Arial"]['-']=Glyph{10,4,{"minus"},20,0,0,true};
        fonts["Arial"]['*']=Glyph{10,8,{"star"},36,0,0,true};
        assert(defaultSpecial('_')&&defaultSpecial('-')&&defaultSpecial('*')&&!defaultSpecial('g'));
        assert(specialOffset('_',4,44,true)==-4);
        assert(specialOffset('*',8,44,true)==36);
        assert(specialOffset('-',4,44,true)==20);
        assert(specialOffset('p',50,44,false)==0);
        std::ostringstream metadata;writeAlignment(metadata,fonts);
        Fonts restored=fonts;restored["Arial"].referenceHeight=0;restored["Arial"]['-'].special=false;
        std::istringstream stored(metadata.str());readAlignment(stored,restored);
        assert(restored["Arial"].referenceHeight==40&&restored["Arial"]['-'].special&&restored["Arial"]['*'].special);
        assert(restored["Arial"]['-'].vertical==20);
        auto batch=applyBatch(Font{},std::vector<Glyph>{{10,40,{"A"}},{12,28,{"B"}}},false);
        assert(batch&&batch->referenceHeight==40);
    }
    {
        Font font;
        font['A']=Glyph{10,40,{"A"}};
        font['-']=Glyph{8,4,{"dash"},20,0,0,true}; // two units above its default
        font['*']=Glyph{8,8,{"star"},32,0,0,true};
        font['_']=Glyph{8,4,{"underscore"},-4,0,0,true};
        font['g']=Glyph{10,48,{"g"},-8};
        for(char ch:std::string{'"','\'','`'}){
            assert(defaultSpecial(ch)&&specialOffset(ch,5,40,true,3)==38);
            font[ch]=Glyph{5,5,{"quote"},35,0,0,true};
        }
        auto before=fontReference(font);
        font['A'].vertical=7;updateFontReference(font,before,'A');
        assert(fontReference(font).bottom==7);
        assert(font['-'].vertical==23.5&&font['*'].vertical==39&&font['"'].vertical==42);
        assert(font['_'].vertical==-4&&font['g'].vertical==-8);
        before=fontReference(font);
        font['A'].height=50;updateFontReference(font,before,'A');
        assert(font['-'].vertical==28.5&&font['*'].vertical==49&&font['"'].vertical==52);
        Fonts old;old["legacy"]['A']=Glyph{10,40,{"A"},3};
        old["legacy"]['"']=Glyph{5,5,{"quote"}};
        old["legacy"]['\'']=Glyph{5,5,{"apostrophe"},7};
        old["legacy"]['`']=Glyph{5,5,{"backtick"}};
        old["legacy"]['-']=Glyph{8,4,{"dash"},18};
        std::istringstream legacy("CFAL1\n\"legacy\" 40 \"-\"\n");
        readAlignment(legacy,old);
        assert(old["legacy"]['"'].vertical==38&&old["legacy"]['`'].vertical==38);
        assert(old["legacy"]['\''].vertical==7&&old["legacy"]['-'].vertical==19.5);
        // v0.1.29 had its centre line relative to A's ink bottom, not BB.
        Fonts oldMidpoint;oldMidpoint["old"]['A']=Glyph{10,40,{"A"},8};
        oldMidpoint["old"]['-']=Glyph{8,4,{"dash"},28};
        oldMidpoint["old"]['*']=Glyph{8,8,{"star"},40};
        std::istringstream v29("CFAL2\n\"old\" 40 65 \"-*\"\n");
        readAlignment(v29,oldMidpoint);
        assert(oldMidpoint["old"]['-'].vertical==24&&oldMidpoint["old"]['*'].vertical==40);
        std::ostringstream newMeta;writeAlignment(newMeta,oldMidpoint);
        std::istringstream again(newMeta.str());readAlignment(again,oldMidpoint);
        assert(oldMidpoint["old"]['-'].vertical==24);
        assert(specialOffset('-',4,40,true,8)==22);
        std::ostringstream saved;writeAlignment(saved,old);
        std::istringstream reopened(saved.str());readAlignment(reopened,old);
        assert(old["legacy"]['"'].vertical==38&&old["legacy"]['-'].vertical==19.5);
        Font fallback;fallback['Z']=Glyph{10,30,{"Z"}};fallback.referenceCharacter='Z';
        fallback['B']=Glyph{10,35,{"B"}};assert(referenceKey(fallback)=='Z');
        fallback['A']=Glyph{10,40,{"A"}};assert(referenceKey(fallback)=='A');
        auto batch=applyBatch(font,{Glyph{10,60,{"A"},2},Glyph{10,60,{"B"}}},false);
        assert(batch&&fontReference(*batch).height==60&&fontReference(*batch).bottom==2);
        assert(batch->at('*').vertical==54&&batch->at('_').vertical==-4);
    }
    // Native links are identity, not visual proximity; unlinked objects stay separate.
    assert((clusterSelection({8,0,4,8,0,4})==std::vector<std::vector<size_t>>{{0,3},{1},{2,5},{4}}));
    // Unordered two-row selection with different letter widths/heights.
    auto order=batchReadingOrder({{71,0,85,29},{33,41,49,64},{1,0,24,32},{0,42,22,72},{66,43,89,73},{34,-5,51,27}});
    assert((order&&*order==std::vector<size_t>{3,1,4,2,5,0}));
    // Descender and short lowercase letter remain in one row.
    order=batchReadingOrder({{30,35,46,53},{1,39,22,69},{63,29,80,55},{0,-5,18,25},{32,0,50,21}});
    assert((order&&*order==std::vector<size_t>{1,0,2,3,4}));
    assert(!batchReadingOrder({{0,0,0,2}}));
    // Batch saves preserve other characters and uppercase aliases.
    {
        Glyph old{10,20,{"old"}},first{11,20,{"first"}},second{12,20,{"second"}};
        Font font;font.caseSensitive=false;font['a']=old;font['?']=old;font['C']=old;
        auto lower=applyBatch(font,{first,second},true);
        assert(lower&&lower->caseSensitive&&lower->at('A').width==10&&lower->at('a').width==11);
        assert(lower->at('b').width==12&&lower->at('C').width==10&&lower->contains('?'));
        auto upper=applyBatch(font,{first,second},false);
        assert(upper&&!upper->caseSensitive&&findGlyph(*upper,'A')->second.width==11&&findGlyph(*upper,'b')->second.width==12);
        assert(font.at('a').width==10&&!font.contains('B'));
        assert(!applyBatch(font,{first},false)&&!applyBatch(font,{first,Glyph{}},false));
        std::vector<Glyph> all(26,first);
        auto full=applyBatch(Font{},all,true);
        assert(full&&full->size()==26&&full->contains('a')&&full->contains('z'));
        all.push_back(second);assert(!applyBatch(font,all,true));
    }
    assert(customTextOrDefault("")=="A" && customTextOrDefault("   ")=="A");
    assert(customTextOrDefault(" B ")==" B " && customTextOrDefault("a")=="a");
    assert(kerningFromSlider(0)==-10 && kerningFromSlider(1)==20);
    assert(kerningFromSlider(1.f/3.f)==0);
    assert(clampKerning(-500)==-10 && clampKerning(500)==20);
    for(int spacing=-10;spacing<=20;++spacing)assert(kerningFromSlider(kerningSliderValue(spacing))==spacing);

    // Bottom is default, top keeps the original 8x zoom, no zoom-out.
    assert(!previewZoomedIn(0) && previewZoomFactor(0)==1);
    assert(previewZoomFactor(-1)==1 && previewZoomFactor(.00001)==1);
    assert(previewZoomFactor(1)==8 && previewZoomFactor(2)==8);
    double previousZoom=1;
    for(int i=1;i<=100;++i){auto value=previewZoomFactor(i/100.);assert(value>previousZoom);previousZoom=value;}
    // Scrubbing uses only the axis parallel to the focused boundary.
    PreviewPan pan;
    pan.drag(PreviewFocus::Bottom,20,999,2,30,134);
    assert(pan.target==10 && pan.current==0);
    assert(pan.advance(.05) && pan.current>0 && pan.current<pan.target);
    auto eased=pan.current;pan.advance(.05);
    assert(pan.current>eased && std::abs(pan.current-10*(1-std::exp(-1.2)))<1e-8);
    for(int i=0;i<200;++i)pan.advance(.05);
    assert(pan.current==pan.target);
    pan.reset();pan.drag(PreviewFocus::Left,999,-20,2,30,134);
    assert(pan.target==-10);
    pan.reset();pan.drag(PreviewFocus::Right,-999,20,2,30,134);
    assert(pan.target==10);
    pan.drag(PreviewFocus::Right,0,100000,2,30,134);
    assert(pan.target==PreviewPan::limit(30,2,134));
    pan.constrain(30,4,134);
    assert(pan.target==PreviewPan::limit(30,4,134));
    pan.grab();assert(pan.current==pan.target);
    pan.reset();assert(pan.current==0 && pan.target==0);
    auto xy=shift("1,1,2,10,3,20,6,45", -3, 4);
    assert(xy && *xy=="1,1,2,7.000000,3,24.000000,6,45");
    Font f{{'A',{20,30,{"1,1,2,10,3,15"}}},{'I',{5,30,{"1,1,2,2,3,15"}}},{'B',{18,30,{"1,1,2,9,3,15"}}}};
    std::string err;
    auto plan=layout(f,"AIB",3,err);
    assert(plan && plan->width==49 && plan->placements[1].x==23 && plan->placements[2].x==31);
    assert(!layout(f,"AZ",3,err));
    auto spaced=layout(f,"A I",3,err);
    assert(spaced && spaced->placements[1].x==31);
    auto overlap=layout(f,"AIB",-40,err);
    assert(overlap && overlap->width>0 && overlap->placements[0].x==0 && overlap->placements[2].x==-55);
    auto anchored=layout(f," AIB ",3,err);
    assert(anchored && anchored->placements[0].x==0);
    std::vector<Bounds> measured{{15,-75,35,-15},{100,12,104,42},{116,-3,134,27}};
    auto offsets=edgeOffsets(*anchored,measured,200,300,3);
    assert(offsets && offsets->at(0).x==185 && offsets->at(0).y==375);
    assert(measured[1].left+offsets->at(1).x==223);
    assert(measured[2].left+offsets->at(2).x==230);
    for(size_t i=0;i<measured.size();++i)assert(measured[i].bottom+offsets->at(i).y==300);
    auto word=layout(f,"A I",3,err);
    auto wordOffsets=edgeOffsets(*word,{measured[0],measured[1]},200,300,3);
    assert(wordOffsets && measured[1].left+wordOffsets->at(1).x>223);
    assert(!objectOrigin("1,94,2,xyz,3,0"));
    assert(objectOrigin("1,94,2,15,3,-75")->y==-75);
    assert(!edgeOffsets(*anchored,{{0,0,0,0}},0,0,3));
    auto stage=measurementOffset({{579,35,-75},{1835,-15,-30}});
    assert(stage && stage->x==515 && stage->y==575);
    assert(!measurementOffset({}));
    // Texture with transparent padding and an asymmetric visible shape.
    std::vector<unsigned char> rgba(6*6*4,0);
    auto paint=[&](int x,int y){rgba[(y*6+x)*4+3]=255;};
    paint(2,1);paint(2,2);paint(3,2);paint(4,3);
    auto spans=alphaSpans(rgba.data(),6,6,6,6,1,4,4);
    assert(spans.size()==3);
    auto normal=transformedPixels(spans,{1,0,0,1,0,0});
    assert(normal&&normal->left==1&&normal->bottom==0&&normal->right==4&&normal->top==3);
    auto rotated=transformedPixels(spans,{0,1,-1,0,10,20});
    assert(rotated&&rotated->left==7&&rotated->bottom==21&&rotated->right==10&&rotated->top==24);
    auto warped=transformedPixels(spans,{2,0,1,1,0,0});
    assert(warped&&warped->left==2&&warped->right==11&&warped->bottom==0);
    auto reflected=transformedPixels(spans,{-1,0,0,-1,6,8});
    assert(reflected&&reflected->left==2&&reflected->right==5&&reflected->bottom==5&&reflected->top==8);
    std::fill(rgba.begin(),rgba.end(),0);
    assert(alphaSpans(rgba.data(),6,6,6,6,1,4,4).empty());
    assert(gridCorner(15,30)==0&&gridCorner(135,30)==120&&gridCorner(-15,30)==-30);
    assert(gridCorner(60.000001,30)==60&&gridCorner(37,10)==30);
    assert(characterCount(1)=="1 character"&&characterCount(26)=="26 characters"&&characterCount(0)=="0 characters");
    // Position each glyph according to actual visible bounds, not its
    // larger hitbox, using a grid intersection as the starting point.
    auto pixelLayout=layout(f,"AIB",3,err);
    auto pixelOffsets=edgeOffsets(*pixelLayout,{*normal,*rotated,*warped},gridCorner(315,30),gridCorner(105,30),3);
    assert(pixelOffsets&&normal->left+pixelOffsets->at(0).x==300&&normal->bottom+pixelOffsets->at(0).y==90);
    assert(rotated->bottom+pixelOffsets->at(1).y==90&&rotated->left+pixelOffsets->at(1).x==306);
    assert(warped->bottom+pixelOffsets->at(2).y==90&&warped->left+pixelOffsets->at(2).x==312);
    // Strip original links without changing any non-link properties.
    assert(withSelectLink("1,94,2,15,3,30,108,336,57,4.5",0)=="1,94,2,15,3,30,57,4.5");
    assert(withSelectLink("1,94,2,15,3,30,108,336,57,4.5",901)=="1,94,2,15,3,30,57,4.5,108,901");
    assert(withSelectLink("1,94,2,15,3,30",902)=="1,94,2,15,3,30,108,902");
    assert(!withSelectLink("1,94,108",0));
    // Both boundary adjustments affect layout and persist.
    f['A'].vertical=2.5;f['A'].rightMargin=4;
    f['I'].leftMargin=-3;f['I'].vertical=-1.5;
    auto adjusted=layout(f,"AIB",3,err);
    auto adjustedOffsets=edgeOffsets(*adjusted,measured,200,300,3);
    assert(adjustedOffsets);
    assert(measured[0].left+adjustedOffsets->at(0).x==200);
    assert(measured[0].bottom+adjustedOffsets->at(0).y==302.5);
    assert(measured[1].left+adjustedOffsets->at(1).x==230);
    assert(measured[1].bottom+adjustedOffsets->at(1).y==298.5);
    assert(measured[2].left+adjustedOffsets->at(2).x==237);
    Fonts originalFonts{{"Test font",f}};
    std::stringstream adjustments;writeAdjustments(adjustments,originalFonts);
    std::stringstream artwork;write(artwork,originalFonts);
    auto legacy=read(artwork);assert(legacy&&legacy->at("Test font").at('A').vertical==0);
    readAdjustments(adjustments,*legacy);
    assert(legacy->at("Test font").at('A').vertical==2.5&&legacy->at("Test font").at('A').rightMargin==4);
    assert(legacy->at("Test font").at('I').leftMargin==-3&&legacy->at("Test font").at('I').vertical==-1.5);
    assert(legacy->at("Test font").at('B').vertical==0);
    assert(legacy->at("Test font").at('A').objects==f['A'].objects);
    std::stringstream store; write(store,Fonts{{"Test font",f}});
    auto restored=read(store); assert(restored && restored->at("Test font").at('I').width==5);
    // The user's asymmetric rotated bar must retain its long axis.
    auto tbar=objectOrigin("1,579,2,4.933203,3,-33.54,131,270,132,-90,128,0.217,129,4.933");
    assert(tbar);
    auto tr=objectTransform(*tbar,1,1,0,0,15,5);
    auto bar=transformedPixels({{0,0,30,10}},tr);
    assert(bar&&std::abs(bar->width()-49.33)<.0001&&std::abs(bar->height()-6.51)<.0001);
    // Native object 579 has a 30x2 outline trimmed from a 30x10 frame,
    // and two 15x10 custom art children. The former measured ~9.87 units
    // after rotation; the complete shape must measure ~49.33 units.
    auto outline=transformedPixels({{0,8,30,10}},tr);
    auto half1=transformedPixels({{0,0,15,10}},tr);
    auto half2=transformedPixels({{15,0,30,10}},tr);
    assert(outline&&half1&&half2);
    assert(std::abs(outline->width()-9.866)<.0001);
    auto composite=*outline;composite.include(*half1);composite.include(*half2);
    assert(std::abs(composite.width()-49.33)<.0001);
    assert(std::abs(composite.height()-6.51)<.0001);
    Font mixed=f;mixed['a']={8,15,{"1,1,2,3,3,4"}};
    assert(findGlyph(mixed,'a')->second.width==8);
    mixed.caseSensitive=false;
    assert(findGlyph(mixed,'a')->second.width==20&&assignmentKey(mixed,'a')=='A');
    auto casePlan=layout(mixed,"Aa",3,err);assert(casePlan&&casePlan->placements[0].glyph==casePlan->placements[1].glyph);
    assert(glyphCount(mixed)==f.size());
    Fonts caseFonts{{"Mixed",mixed},{"Other",f}};
    std::stringstream caseSettings;writeCaseSettings(caseSettings,caseFonts);
    caseFonts["Mixed"].caseSensitive=true;readCaseSettings(caseSettings,caseFonts);
    assert(!caseFonts["Mixed"].caseSensitive&&caseFonts["Other"].caseSensitive&&caseFonts["Mixed"].contains('a'));
    auto sensitiveChars=pickerCharacters(true), foldedChars=pickerCharacters(false);
    assert(sensitiveChars.size()==94&&foldedChars.size()==68);
    for(int c=33;c<=126;++c){
        assert(std::count(sensitiveChars.begin(),sensitiveChars.end(),char(c))==1);
        assert(std::count(foldedChars.begin(),foldedChars.end(),char(c))==(c>='a'&&c<='z'?0:1));
    }
    assert(findGlyph(mixed,'a')!=mixed.end()&&findGlyph(mixed,'Z')==mixed.end());
    std::cout<<"All font layout, object position, and storage tests passed.\n";
}

