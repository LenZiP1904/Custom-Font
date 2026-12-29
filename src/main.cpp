#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/CustomizeObjectLayer.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <memory>
#include <tuple>
#include <functional>
#include <limits>
#include <unordered_set>
#include <Geode/binding/SliderThumb.hpp>
#include "font.hpp"
#include "PreviewPan.hpp"
#include "KerningSlider.hpp"
#include "EditorToolSelection.hpp"
#include "ToolbarArtwork.hpp"
#include "BatchAssignment.hpp"

using namespace geode::prelude;
using namespace customfont;
#include "KnobFont.hpp"
namespace {
Fonts loadFonts(){
    auto data=Mod::get()->getSavedValue<std::string>("fonts");
    std::istringstream in(data);
    auto fonts=read(in).value_or(Fonts{});
    std::istringstream adjustments(Mod::get()->getSavedValue<std::string>("glyph-adjustments"));
    readAdjustments(adjustments,fonts);
    std::istringstream cases(Mod::get()->getSavedValue<std::string>("case-settings"));
    readCaseSettings(cases,fonts);
    std::istringstream alignment(Mod::get()->getSavedValue<std::string>("font-alignment"));readAlignment(alignment,fonts);
    return fonts;
}
void saveFonts(Fonts const& fonts){
    std::ostringstream out;
    write(out,fonts);
    Mod::get()->setSavedValue("fonts",out.str());
    std::ostringstream adjustments;writeAdjustments(adjustments,fonts);
    Mod::get()->setSavedValue("glyph-adjustments",adjustments.str());
    std::ostringstream cases;writeCaseSettings(cases,fonts);
    Mod::get()->setSavedValue("case-settings",cases.str());
    std::ostringstream alignment;writeAlignment(alignment,fonts);Mod::get()->setSavedValue("font-alignment",alignment.str());
}
void message(std::string const& msg){
    createQuickPopup("Custom Font",msg,"OK");
}
// Use the renderer's actual vertex/UV quads, including RobTop's per-vertex
// modifications. A normal texture rectangle cannot represent all warps.
struct NativePiece {
    Ref<CCTexture2D> texture;
    ccV3F_C4B_T2F_Quad quad;
};
struct GlyphRaster {
    Ref<CCTexture2D> texture;
    CCRect textureRect;
    bool flipped=false;
    Bounds ink;
    double left=0,bottom=0,scale=1;
};
std::array<ccV3F_C4B_T2F*,4> vertices(ccV3F_C4B_T2F_Quad& q){
    return {&q.bl,&q.br,&q.tl,&q.tr};
}
std::optional<Bounds> quadBounds(ccV3F_C4B_T2F_Quad q){
    std::optional<Bounds> result;
    for(auto* v:vertices(q)){
        auto x=double(v->vertices.x),y=double(v->vertices.y);
        if(!std::isfinite(x)||!std::isfinite(y))return {};
        Bounds point{x,y,x,y};
        if(result)result->include(point);else result=point;
    }
    if(!result||!result->valid())return {};
    return result;
}
// Build object-local geometry instead of relying on the camera's current
// batch atlas. Serialized positions are the authoritative level coordinates.
CCAffineTransform localTransform(CCNode* sprite){
    return sprite->CCNode::nodeToParentTransform();
}
CCAffineTransform localToObjectParent(CCSprite* sprite,GameObject* root,ObjectOrigin const& origin){
    auto pos=root->getPosition();
    auto ap=root->getAnchorPointInPoints();
    auto t0=objectTransform(origin,root->m_fScaleX,root->m_fScaleY,
        root->m_fRotationX,root->m_fRotationY,ap.x,ap.y);
    auto rootTransform=CCAffineTransformMake(float(t0.a),float(t0.b),float(t0.c),float(t0.d),float(t0.tx),float(t0.ty));
    if(sprite==root)return rootTransform;
    auto t=localTransform(sprite);
    // Native custom art is attached as a subtree. Combine local transforms
    // across that subtree without involving camera/world coordinates.
    auto* parent=sprite->getParent();
    for(auto* ancestor=parent;ancestor;ancestor=ancestor->getParent()){
        if(ancestor!=root)continue;
        for(auto* node=parent;node!=root;node=node->getParent())
            t=CCAffineTransformConcat(t,localTransform(node));
        return CCAffineTransformConcat(t,rootTransform);
    }
    if(sprite->getParent()&&root->getParent()){
        auto parentTransform=CCAffineTransformConcat(sprite->getParent()->nodeToWorldTransform(),root->getParent()->worldToNodeTransform());
        t=CCAffineTransformConcat(t,parentTransform);
    }
    t.tx+=float(origin.x-pos.x);t.ty+=float(origin.y-pos.y);
    return t;
}
void applyTransform(ccV3F_C4B_T2F_Quad& q,CCAffineTransform t){
    for(auto* v:vertices(q)){
        auto p=CCPointApplyAffineTransform({v->vertices.x,v->vertices.y},t);
        v->vertices.x=p.x;v->vertices.y=p.y;v->vertices.z=0;
    }
}
// Rebuild the local sprite rectangle and UVs using the source's own
// trimmed frame metadata. Apply the object transform once, after that.
// This works for both live and newly imported/off-camera objects.
std::optional<ccV3F_C4B_T2F_Quad> localQuad(CCSprite* source){
    auto* texture=source->getTexture();
    if(!texture)return {};
    auto rect=source->getTextureRect();
    if(rect.size.width<=0||rect.size.height<=0)return {};
    auto* sprite=CCSprite::createWithTexture(texture,rect);
    if(!sprite)return {};
    sprite->setTextureRect(rect,source->isTextureRectRotated(),source->getContentSize());
    sprite->setFlipX(source->isFlipX());sprite->setFlipY(source->isFlipY());
    // Trimming offsets must be applied in local axes before rotation.
    auto q=sprite->getQuad();
    auto offset=source->m_obOffsetPosition;
    q.bl.vertices={offset.x,offset.y,0};
    q.br.vertices={offset.x+rect.size.width,offset.y,0};
    q.tl.vertices={offset.x,offset.y+rect.size.height,0};
    q.tr.vertices={offset.x+rect.size.width,offset.y+rect.size.height,0};
    if(source->m_bUseVertexMod){
        auto* batch=CCSpriteBatchNode::createWithTexture(texture,1);
        if(!batch)return {};
        sprite->m_obOffsetPosition=offset;
        sprite->m_obUnflippedOffsetPositionFromCenter=source->m_obUnflippedOffsetPositionFromCenter;
        sprite->m_bUseVertexMod=true;
        sprite->m_fTlVertexMod=source->m_fTlVertexMod;
        sprite->m_fTrVertexMod=source->m_fTrVertexMod;
        sprite->m_fBlVertexMod=source->m_fBlVertexMod;
        sprite->m_fBrVertexMod=source->m_fBrVertexMod;
        sprite->m_fTextureLeft=source->m_fTextureLeft;
        sprite->m_fTextureRight=source->m_fTextureRight;
        sprite->m_fTextureBottom=source->m_fTextureBottom;
        sprite->m_fTextureTop=source->m_fTextureTop;
        sprite->setAnchorPoint({0,0});sprite->setPosition({0,0});
        batch->addChild(sprite);sprite->setDirty(true);sprite->updateTransform();
        auto native=sprite->getQuad();
        if(quadBounds(native))q=native;
    }
    return quadBounds(q)?std::optional(q):std::nullopt;
}
bool appendPiece(GameObject* root,CCSprite* sprite,ObjectOrigin const& origin,std::vector<NativePiece>& out){
    if(!sprite||!sprite->getTexture())return false;
    auto q=localQuad(sprite);
    if(!q)return sprite->getTextureRect().size.width<=0||sprite->getTextureRect().size.height<=0;
    applyTransform(*q,localToObjectParent(sprite,root,origin));
    if(!quadBounds(*q)){
        return std::abs(sprite->getScaleX())<1e-7f||std::abs(sprite->getScaleY())<1e-7f;
    }
    for(auto* v:vertices(*q))v->colors={0,0,0,255};
    out.push_back({sprite->getTexture(),*q});
    return true;
}
bool appendObject(GameObject* obj,ObjectOrigin const& origin,std::vector<NativePiece>& pieces){
    // GameObject::setupCustomSprites uses addCustomChild for perspective
    // blocks (including 579), and addInternalChild for nested art. The
    // root's "persp_outline" sprite is not the filled artwork by itself.
    // Traverse all native artwork, once per sprite, excluding glow.
    std::unordered_set<CCNode*> visited;
    size_t before=pieces.size();
    std::function<bool(CCNode*)> collect=[&](CCNode* node){
        if(!node||node==obj->m_glowSprite||!visited.insert(node).second)return true;
        if(node!=obj){
            if(!node->isVisible()||typeinfo_cast<GameObject*>(node))return true;
            // The selection/highlight widgets aren't part of the object's art.
            auto id=node->getID();
            if(id.find("selection")!=std::string::npos||id.find("hitbox")!=std::string::npos)return true;
        }
        if(auto* sprite=typeinfo_cast<CCSprite*>(node);sprite&&sprite->getTexture())
            if(!appendPiece(obj,sprite,origin,pieces))return false;
        if(auto* children=node->getChildren())
            for(auto* child:CCArrayExt<CCNode*>(children))
                if(!collect(child))return false;
        return true;
    };
    if(!collect(obj))return false;
    // Some objects put their colour sprite into a different native batch.
    if(obj->m_colorSprite&&!collect(obj->m_colorSprite))return false;
    if(obj->m_objectID==579)
        log::debug("Custom font perspective piece 579: {} artwork layers",pieces.size()-before);
    return pieces.size()>before;
}
std::optional<GlyphRaster> rasterize(std::vector<NativePiece> const& pieces){
    std::optional<Bounds> coarse;
    for(auto const& piece:pieces){
        auto b=quadBounds(piece.quad);
        if(!b)return {};
        if(coarse)coarse->include(*b);else coarse=b;
    }
    if(!coarse||!coarse->valid())return {};
    // Render all the source quads together, using their real texture and
    // UVs. An alpha scan of the composite is the final glyph measurement.
    constexpr double pad=4.;
    double s=std::min(3.,360./std::max(coarse->width(),coarse->height()));
    if(!std::isfinite(s)||s<=0)return {};
    int w=int(std::ceil(coarse->width()*s+2*pad));
    int h=int(std::ceil(coarse->height()*s+2*pad));
    if(w<=0||h<=0||w>376||h>376)return {};
    double left=coarse->left-pad/s,bottom=coarse->bottom-pad/s;
    auto* target=CCRenderTexture::create(w,h,kCCTexture2DPixelFormat_RGBA8888);
    if(!target)return {};
    // Prepare every clone before binding the framebuffer, so failures
    // cannot leave the render target bound in the game.
    std::vector<CCSprite*> clones;
    clones.reserve(pieces.size());
    for(auto const& piece:pieces){
        auto* clone=CCSprite::createWithTexture(piece.texture.data());
        if(!clone)return {};
        clone->setAnchorPoint({0,0});
        clone->setPosition({0,0});
        clone->setBlendFunc({GL_ONE,GL_ONE_MINUS_SRC_ALPHA});
        auto q=piece.quad;
        for(auto* v:vertices(q)){
            v->vertices.x=float((v->vertices.x-left)*s);
            v->vertices.y=float((v->vertices.y-bottom)*s);
            v->vertices.z=0;v->colors={0,0,0,255};
        }
        clone->m_sQuad=q;
        clones.push_back(clone);
    }
    target->beginWithClear(0,0,0,0);
    for(auto* clone:clones)clone->visit();
    target->end();
    std::unique_ptr<CCImage> image(target->newCCImage(false));
    if(!image||!image->hasAlpha()||!image->getData()||!image->getWidth()||!image->getHeight())return {};
    auto spans=alphaSpans(image->getData(),image->getWidth(),image->getHeight(),w,h,0,w,h);
    auto ink=transformedPixels(spans,{1/s,0,0,1/s,left,bottom});
    auto* rendered=target->getSprite();
    if(!ink||!rendered||!rendered->getTexture())return {};
    return GlyphRaster{rendered->getTexture(),rendered->getTextureRect(),rendered->isFlipY(),*ink,left,bottom,s};
}
struct CapturedGlyph {Glyph glyph;GlyphRaster raster;};
std::optional<CapturedGlyph> captureObjects(EditorUI* ui,std::vector<GameObject*> const& objects){
    if(!ui||objects.empty()||objects.size()>10000)return {};
    Glyph g;
    std::vector<NativePiece> pieces;
    for(auto* obj:objects){
        if(!obj||typeinfo_cast<TextGameObject*>(obj))return {};
        auto raw=obj->getSaveString(ui->m_editorLayer);
        auto origin=objectOrigin(raw);
        if(!origin||!appendObject(obj,*origin,pieces))return {};
        auto unlinked=withSelectLink(raw,0);
        if(!unlinked)return {};
        g.objects.push_back(std::move(*unlinked));
    }
    auto raster=rasterize(pieces);
    if(!raster)return {};
    g.width=float(std::max(1.,raster->ink.width()));
    g.height=float(std::max(1.,raster->ink.height()));
    for(auto& raw:g.objects){
        auto normalized=shift(raw,-raster->ink.left,-raster->ink.bottom);
        if(!normalized)return {};
        raw=std::move(*normalized);
    }
    return CapturedGlyph{std::move(g),std::move(*raster)};
}
std::optional<CapturedGlyph> capture(EditorUI* ui){
    if(!ui)return {};
    auto* selected=ui->getSelectedObjects();
    if(!selected||selected->count()==0||selected->count()>10000)return {};
    std::vector<GameObject*> objects;
    for(auto* obj:CCArrayExt<GameObject*>(selected))objects.push_back(obj);
    return captureObjects(ui,objects);
}
struct BatchGlyph {Glyph glyph;GlyphRaster raster;};
std::optional<std::vector<BatchGlyph>> captureBatch(EditorUI* ui,std::string& error){
    if(!ui){error="No editor available.";return {};}
    auto* selected=ui->getSelectedObjects();
    if(!selected||selected->count()==0||selected->count()>10000){
        error="Select the character objects first.";return {};
    }
    std::vector<GameObject*> objects;
    std::vector<int> links;
    for(auto* obj:CCArrayExt<GameObject*>(selected)){
        if(!obj||typeinfo_cast<TextGameObject*>(obj)){
            error="Select built character objects, not native text.";return {};
        }
        objects.push_back(obj);links.push_back(obj->m_linkedGroup);
    }
    auto clusters=clusterSelection(links);
    if(!batchLinksValid(links)){error="Link the objects of each character separately using Select Link before batch assigning.";return {};}
    // Do not silently assign only part of a linked character.
    for(auto const& cluster:clusters){
        int link=links[cluster.front()];
        if(link<=0)continue;
        auto* group=ui->m_editorLayer->getStickyGroup(link);
        if(!group||group->count()!=cluster.size()||std::any_of(cluster.begin(),cluster.end(),[&](size_t i){return !group->containsObject(objects[i]);})){
            error="Select every object in each linked character.";return {};
        }
    }
    if(clusters.size()>26){error="Select no more than 26 individually linked characters.";return {};}
    std::vector<BatchGlyph> captured;
    std::vector<Bounds> bounds;
    for(auto const& cluster:clusters){
        std::vector<GameObject*> members;
        for(auto index:cluster)members.push_back(objects[index]);
        auto result=captureObjects(ui,members);
        if(!result){error="A character could not be captured.";return {};}
        bounds.push_back(result->raster.ink);
        captured.push_back({std::move(result->glyph),std::move(result->raster)});
    }
    auto order=batchReadingOrder(bounds);
    if(!order){error="Character positions could not be sorted.";return {};}
    std::vector<BatchGlyph> ordered;
    for(auto index:*order)ordered.push_back(std::move(captured[index]));
    return ordered;
}
struct MeasuredGlyph {GlyphRaster raster;std::vector<std::string> objects;};
std::optional<MeasuredGlyph> measureGlyph(LevelEditorLayer* editor,Glyph const& glyph,std::string& error){
    std::vector<ObjectOrigin> origins;
    for(auto const& raw:glyph.objects){
        auto origin=objectOrigin(raw);
        if(!origin){error="A saved object could not be read.";return {};}
        origins.push_back(*origin);
    }
    auto stage=measurementOffset(origins);
    if(!stage){error="Invalid character coordinates.";return {};}
    std::string data;
    for(auto const& raw:glyph.objects){
        auto unlinked=withSelectLink(raw,0);
        auto str=unlinked?shift(*unlinked,stage->x,stage->y):std::nullopt;
        if(!str){error="A saved object could not be read.";return {};}
        data+=*str;data+=';';
    }
    Ref<CCArray> sample=editor->createObjectsFromString(data,true,false);
    std::vector<Ref<GameObject>> staged;
    if(sample)for(auto* obj:CCArrayExt<GameObject*>(sample))if(obj)staged.emplace_back(obj);
    // The guard removes every temporary object before returning even if
    // an unsupported piece or texture prevents rendering.
    struct Cleanup {
        LevelEditorLayer* editor;
        std::vector<Ref<GameObject>>& objects;
        ~Cleanup(){for(auto const& object:objects)editor->removeObject(object.data(),true);}
    } cleanup{editor,staged};
    if(staged.size()!=glyph.objects.size()){
        error=fmt::format("Loaded {} of {} objects.",staged.size(),glyph.objects.size());return {};
    }
    std::vector<NativePiece> pieces;
    std::vector<std::string> objects;
    for(auto const& object:staged){
        auto* obj=object.data();
        auto raw=obj->getSaveString(editor);
        auto origin=objectOrigin(raw);
        if(!origin||!appendObject(obj,*origin,pieces)){
            error=fmt::format("Could not render object {}.",obj->m_objectID);return {};
        }
        objects.push_back(std::move(raw));
    }
    auto raster=rasterize(pieces);
    if(!raster){error="No visible pixels found for the character.";return {};}
    return MeasuredGlyph{std::move(*raster),std::move(objects)};
}
CCArray* generateAnchored(EditorUI* ui,TextGameObject* anchor,customfont::Layout const& plan,double gap,std::string& error){
    if(!ui||!anchor||!ui->m_editorLayer){error="Editor is unavailable.";return nullptr;}
    auto* editor=ui->m_editorLayer;
    auto rawAnchor=objectOrigin(anchor->getSaveString(editor));
    if(!rawAnchor){error="The text anchor has no valid level position.";return nullptr;}
    double grid=ui->m_customGridEnabled?ui->m_customGridSize:ui->m_gridSize;
    if(!std::isfinite(grid)||grid<=0)grid=30.;
    CCPoint position{float(gridCorner(rawAnchor->x,grid)),float(gridCorner(rawAnchor->y,grid))};
    struct Metric {Bounds ink;std::vector<std::string> objects;};
    std::map<Glyph const*,Metric> metrics;
    std::vector<Bounds> measured;
    auto fail=[&](std::string const& reason){
        log::warn("Custom font generation: {}",reason);
        error=reason+" Original text was kept.";
        return static_cast<CCArray*>(nullptr);
    };
    for(size_t index=0;index<plan.placements.size();++index){
        auto const* glyph=plan.placements[index].glyph;
        if(auto it=metrics.find(glyph);it!=metrics.end()){
            measured.push_back(it->second.ink);continue;
        }
        std::string reason;
        auto metric=measureGlyph(editor,*glyph,reason);
        if(!metric)return fail(fmt::format("Character {}: {}",index+1,reason));
        measured.push_back(metric->raster.ink);
        log::debug("Custom font character {} ink {} x {}",index+1,metric->raster.ink.width(),metric->raster.ink.height());
        metrics.emplace(glyph,Metric{metric->raster.ink,std::move(metric->objects)});
    }
    auto offsets=edgeOffsets(plan,measured,position.x,position.y,gap);
    if(!offsets)return fail("The character layout is invalid.");
    // Import each glyph independently and let GD register its actual Select Link group.
    // Never transfer the saved source object's group ID to the new glyph.
    int highestExistingLink=0;
    if(auto* all=editor->getAllObjects()){
        for(auto* object:CCArrayExt<GameObject*>(all))
            if(object)highestExistingLink=std::max(highestExistingLink,object->m_linkedGroup);
    }else return fail("Could not read existing Select Link groups.");
    int lastLink=std::max(highestExistingLink,editor->m_lastUsedLinkedID);
    if(plan.placements.size()>size_t(std::numeric_limits<int>::max()-lastLink))
        return fail("No more Select Link IDs are available.");
    std::vector<std::string> glyphData;
    for(size_t i=0;i<plan.placements.size();++i){
        auto const& metric=metrics.at(plan.placements[i].glyph);
        auto const& delta=(*offsets)[i];
        std::string data;
        for(auto const& raw:metric.objects){
            auto str=shift(raw,delta.x,delta.y);
            if(!str)return fail("A final object position is invalid.");
            auto unlinked=withSelectLink(*str,0);
            if(!unlinked)return fail("A final object link is invalid.");
            data+=*unlinked;data+=';';
        }
        glyphData.push_back(std::move(data));
    }
    if(!editor->m_undoObjects)return fail("Editor undo is unavailable.");
    Ref<CCArray> created=CCArray::create();
    std::unordered_set<int> usedLinks;
    auto rollback=[&](std::string const& reason){
        for(auto* obj:CCArrayExt<GameObject*>(created))if(obj)editor->removeObject(obj,true);
        return fail(reason);
    };
    editor->m_lastUsedLinkedID=std::max(editor->m_lastUsedLinkedID,lastLink);
    for(size_t i=0;i<glyphData.size();++i){
        Ref<CCArray> glyph=editor->createObjectsFromString(glyphData[i],true,false);
        if(glyph)for(auto* obj:CCArrayExt<GameObject*>(glyph))if(obj)created->addObject(obj);
        if(!glyph||glyph->count()!=metrics.at(plan.placements[i].glyph).objects.size())
            return rollback(fmt::format("Could not generate character {}.",i+1));
        for(auto* obj:CCArrayExt<GameObject*>(glyph))
            if(!obj||obj->m_linkedGroup>0)return rollback("A generated object retained an unexpected link.");
        if(glyph->count()>1){
            editor->groupStickyObjects(glyph);
            auto* first=static_cast<GameObject*>(glyph->objectAtIndex(0));
            int id=first->m_linkedGroup;
            if(id<=highestExistingLink||!usedLinks.insert(id).second)
                return rollback("GD did not allocate an independent character link.");
            auto* group=editor->getStickyGroup(id);
            if(!group||group->count()!=glyph->count())
                return rollback("GD did not register the complete character link.");
            for(auto* obj:CCArrayExt<GameObject*>(glyph))
                if(obj->m_linkedGroup!=id||!group->containsObject(obj))
                    return rollback("GD did not link every object in the character.");
        }
    }
    if(created->count()!=plan.count)
        return rollback("Generated object count does not match the layout.");
    auto* undo=UndoObject::createWithArray(created,UndoCommand::Paste);
    if(!undo)return rollback("Could not create an undo record.");
    editor->m_undoObjects->addObject(undo);
    log::info("Custom font generated {} objects, {} characters, anchor ({}, {})",plan.count,plan.placements.size(),position.x,position.y);
    return created.data();
}
// Same targeted, swallowing touch model as the Parallen preview.
class GlyphScrubSurface : public CCLayer {
public:
    std::function<bool(CCPoint)> began;
    std::function<void(CCPoint)> moved;
    std::function<void()> ended;
    static GlyphScrubSurface* create(){
        auto* p=new GlyphScrubSurface;
        if(p->init()){p->autorelease();p->setTouchEnabled(true);return p;}
        delete p;return nullptr;
    }
    void registerWithTouchDispatcher() override {CCTouchDispatcher::get()->addTargetedDelegate(this,-510,true);}
    bool ccTouchBegan(CCTouch* t,CCEvent*)override{return began&&began(convertToNodeSpace(t->getLocation()));}
    void ccTouchMoved(CCTouch* t,CCEvent*)override{if(moved)moved(convertToNodeSpace(t->getLocation()));}
    void ccTouchEnded(CCTouch*,CCEvent*)override{if(ended)ended();}
    void ccTouchCancelled(CCTouch*,CCEvent*)override{if(ended)ended();}
};
class GlyphPreviewPane : public CCNode {
    std::optional<GlyphRaster> m_raster;
    CCClippingNode* m_preview=nullptr;
    CCSprite* m_art=nullptr;
    CCDrawNode* m_guides=nullptr;
    CCSprite* m_leftBand=nullptr;
    CCSprite* m_rightBand=nullptr;
    Slider* m_vertical=nullptr;
    Slider* m_zoom=nullptr;
    Slider* m_lb=nullptr;
    Slider* m_rb=nullptr;
    double m_referenceHeight=0,m_referenceBottom=0; bool m_referenceTracksGlyph=false;
    double m_offset=0,m_range=15,m_left=0,m_right=0,m_horizontalRange=15;
    using Focus=PreviewFocus;
    Focus m_focus=Focus::Bottom;
    PreviewPan m_pan;
    GlyphScrubSurface* m_scrub=nullptr;
    CCPoint m_lastScrub{};
    bool m_scrubbing=false;
    bool zoomedIn()const{return m_zoom&&previewZoomedIn(m_zoom->getValue());}
    double previewScale()const{
        if(!m_raster||!m_zoom)return 0;
        auto const& r=*m_raster;
        double guideTop=m_referenceHeight+(m_referenceTracksGlyph?m_offset:m_referenceBottom);
        return std::min({side*.70/r.ink.width(),side*.60/std::max({r.ink.height(),m_referenceHeight,r.ink.height()+m_offset,guideTop}),side*.24/std::max({1.,-m_offset,-(m_referenceTracksGlyph?m_offset:m_referenceBottom)})})*previewZoomFactor(m_zoom->getValue());
    }
    double panExtent()const{return m_raster?(m_focus==Focus::Bottom?m_raster->ink.width():m_raster->ink.height()):0;}
    void focus(Focus value){
        if(value!=m_focus){m_pan.reset();m_scrubbing=false;}
        m_focus=value;
    }
    void update(float dt)override{
        if(isVisible()&&m_raster&&zoomedIn()&&m_pan.advance(dt))refreshPreview();
    }
    bool m_updating=false,m_edited=false;
    std::function<void(double,double,double)> m_adjusted;
    static constexpr float side=134.f,previewX=43.f,previewY=38.f;
    static CCDrawNode* rounded(float x,float y,float w,float h,float r,ccColor4F color){
        auto* node=CCDrawNode::create();
        if(!node)return nullptr;
        std::vector<CCPoint> points;
        constexpr double pi=3.141592653589793;
        for(int corner=0;corner<4;++corner){
            CCPoint center{x+(corner==0||corner==3?w-r:r),y+(corner<2?h-r:r)};
            for(int j=0;j<=8;++j){
                double a=(corner*90.+j*90./8.)*pi/180.;
                points.push_back({center.x+r*float(std::cos(a)),center.y+r*float(std::sin(a))});
            }
        }
        node->drawPolygon(points.data(),unsigned(points.size()),color,0,color);
        return node;
    }
    static void labelKnob(Slider* slider,char const* caption){
        auto* thumb=slider->getThumb();
        if(!thumb)return;
        auto size=thumb->getContentSize();
        auto add=[&](CCPoint offset,ccColor3B color,int z){
            auto* label=CCLabelBMFont::create(caption,"bigFont.fnt");
            if(!label)return;
            knobFontFillOnly(label);
            label->setColor(color);
            label->setScale(std::min(size.width*.59f/label->getContentWidth(),
                                     size.height*.34f/label->getContentHeight()));
            label->setPosition(size/2.f+CCPoint{size.width*.012f,size.height*.017f}+offset);
            thumb->addChild(label,z);
        };
        float stroke=std::max(.18f,size.width*.013f);
        for(int i=0;i<8;++i){
            float angle=float(i)*.78539816f;
            add({stroke*std::cos(angle),stroke*std::sin(angle)},{0,0,0},10);
        }
        add({0,0},{255,223,70},11);
    }
    static void shortenHorizontal(Slider* slider,float fraction){
        auto* groove=slider->m_groove;
        if(!groove||!groove->getTexture())return;
        auto oldRect=groove->getTextureRect();
        auto* texture=groove->getTexture();
        float width=oldRect.size.width,height=oldRect.size.height;
        float target=width*fraction,cap=height/2.f;
        if(target<=cap*2||width<=target)return;
        // Crop out only the middle. The cap sprites retain their exact native
        // pixel proportions and the groove itself retains its normal scale.
        auto slice=[&](float source,float amount,float x){
            auto* part=CCSprite::createWithTexture(texture,{oldRect.origin.x+source,oldRect.origin.y,amount,height});
            if(!part)return;
            part->setAnchorPoint({0,0});part->setPosition({x,0});
            groove->addChild(part,1);part->setOpacity(255);
        };
        groove->setCascadeOpacityEnabled(false);
        groove->setTextureRect({oldRect.origin.x,oldRect.origin.y,target,height});
        groove->setOpacity(0);slider->m_sliderBar->setOpacity(255);
        float middle=target-2*cap;
        slice(0,cap,0);
        slice((width-middle)/2,middle,cap);
        slice(width-cap,cap,target-cap);
        // Draw the original gold/rim slices above the fill and mask the fill
        // to the rounded inner opening, including the transparent cap corners.
        Ref<CCSprite> bar=slider->m_sliderBar;
        float inset=height*3.75f/16.f;
        float leftInset=height*2.f/16.f;
        if(auto* mask=rounded(leftInset,inset,target-leftInset-inset,height-2*inset,(height-2*inset)/2.f,{1,1,1,1})){
            auto* clip=CCClippingNode::create(mask);
            if(clip){
                bar->removeFromParentAndCleanup(false);
                clip->addChild(bar);
                groove->addChild(clip,-1);
            }
        }
        // The native blue fill width and thumb travel stay in lock step.
        float travel=std::max(1.f,slider->m_width-(width-target));
        slider->m_width=travel;
        slider->setMaxOffset(travel);
        slider->setValue(.5f);
        slider->updateBar();
        // Extend the blue art underneath the rim, not beyond the rounded mask.
        bar->setPosition({height/16.f,(height-slider->m_height)/2.f});
    }
    static void magnifierKnob(Slider* slider){
        auto* thumb=slider->getThumb();
        if(!thumb)return;
        // Supersample a continuous circle and rounded handle into one texture.
        // This avoids the visible segment joints of CCDrawNode ring strokes.
        static Ref<CCTexture2D> texture;
        if(!texture){
            constexpr int n=128,ss=4;
            std::vector<unsigned char> pixels(n*n*4,0);
            constexpr double cx=.425,cy=.575,r=.19,stroke=.043,outline=.014;
            constexpr double ax=cx+r*.70710678,ay=cy-r*.70710678,bx=cx+.30,by=cy-.30;
            constexpr double vx=bx-ax,vy=by-ay,len2=vx*vx+vy*vy;
            for(int y=0;y<n;++y)for(int x=0;x<n;++x){
                int opaque=0,gold=0;
                for(int sy=0;sy<ss;++sy)for(int sx=0;sx<ss;++sx){
                    double px=(x+(sx+.5)/ss)/n,py=1-(y+(sy+.5)/ss)/n;
                    double ring=std::abs(std::hypot(px-cx,py-cy)-r)-stroke;
                    double t=std::clamp(((px-ax)*vx+(py-ay)*vy)/len2,0.,1.);
                    double handle=std::hypot(px-(ax+t*vx),py-(ay+t*vy))-stroke*1.35;
                    double shape=std::min(ring,handle);
                    if(shape<=outline)++opaque;
                    if(shape<=0)++gold;
                }
                if(!opaque)continue;
                auto* p=&pixels[(y*n+x)*4];
                p[0]=unsigned(255*gold/opaque);p[1]=unsigned(223*gold/opaque);p[2]=unsigned(70*gold/opaque);
                p[3]=unsigned(255*opaque/(ss*ss));
            }
            auto* created=new CCTexture2D;
            if(!created->initWithData(pixels.data(),kCCTexture2DPixelFormat_RGBA8888,n,n,{n,n})){created->release();return;}
            created->setAntiAliasTexParameters();texture=created;created->release();
        }
        auto* icon=CCSprite::createWithTexture(texture);
        if(!icon)return;
        auto size=thumb->getContentSize();
        icon->setScale(std::min(size.width,size.height)*.62f/icon->getContentWidth());
        icon->setBlendFunc({GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA});
        icon->setPosition(size/2.f);
        thumb->addChild(icon,10);
    }
    static CCSprite* spacingBand(){
        static Ref<CCTexture2D> texture;
        if(!texture){
            constexpr unsigned char rgba[16]={255,0,0,51,255,0,0,51,255,0,0,51,255,0,0,51};
            auto* made=new CCTexture2D;
            if(!made->initWithData(rgba,kCCTexture2DPixelFormat_RGBA8888,2,2,{2,2})){made->release();return nullptr;}
            texture=made;made->release();
        }
        auto* sprite=CCSprite::createWithTexture(texture);
        if(sprite){
            sprite->setAnchorPoint({0,0});sprite->setOpacityModifyRGB(false);
            sprite->setBlendFunc({GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA});
            sprite->setVisible(false);
        }
        return sprite;
    }
    void refreshPreview(){
        if(!m_raster||!m_art||!m_guides)return;
        auto const& r=*m_raster;
        double scale=previewScale();
        if(zoomedIn())m_pan.constrain(panExtent(),scale,side);
        double cx=side*.5,baseline=side*.27;
        double center=(r.ink.left+r.ink.right)*.5;
        // At any non-default zoom, snap the view to the most recently
        // adjusted guide. The zoom value itself never changes on adjustment.
        if(zoomedIn()){
            if(m_focus==Focus::Bottom)baseline=side*.5;
            else{
                double focus=m_focus==Focus::Left?r.ink.left+m_left:r.ink.right+m_right;
                cx=side*.5-(focus-center)*scale;
                baseline=side*.5-(r.ink.height()*.5+m_offset)*scale;
            }
        }
        if(zoomedIn()){
            if(m_focus==Focus::Bottom)cx+=m_pan.current*scale;
            else baseline+=m_pan.current*scale;
        }
        m_art->setScale(float(scale/r.scale));
        m_art->setPosition({float(cx+(r.left-center)*scale),
            float(baseline+(r.bottom-r.ink.bottom+m_offset)*scale)});
        m_guides->clear();
        ccColor4F white{1,1,1,1};
        ccColor4F red{1,.12f,.12f,1};
        if(m_referenceHeight>0)for(double factor:{.5,1.}){
            double y=baseline+((m_referenceTracksGlyph?m_offset:m_referenceBottom)+m_referenceHeight)*factor*scale;
            if(y>=0&&y<=side)m_guides->drawSegment({-2,float(y)},{side+2,float(y)},.14f,red);
        }
        double lx=cx+(r.ink.left+m_left-center)*scale;
        double rx=cx+(r.ink.right+m_right-center)*scale;
        // The native DrawNode path ignores polygon alpha on some GD builds.
        // Use a normal RGBA sprite with explicit source-alpha blending instead.
        auto band=[&](CCSprite* sprite,double left,double right){
            if(!sprite)return;
            float a=float(std::clamp(left,-2.,double(side)+2));
            float b=float(std::clamp(right,-2.,double(side)+2));
            sprite->setVisible(b>a);
            if(b<=a)return;
            sprite->setPosition({a,-2});
            sprite->setScaleX((b-a)/sprite->getContentWidth());
            sprite->setScaleY((side+4)/sprite->getContentHeight());
        };
        double gap=Mod::get()->getSavedValue<double>("kerning",5.);
        double distance=std::isfinite(gap)?std::max(0.,gap)*scale:0.;
        band(m_leftBand,lx-distance,lx);
        band(m_rightBand,rx,rx+distance);
        m_guides->drawSegment({-2,float(baseline)},{side+2,float(baseline)},.31f,white);
        if(lx>=0&&lx<=side)m_guides->drawSegment({float(lx),-2},{float(lx),side+2},.31f,white);
        if(rx>=0&&rx<=side)m_guides->drawSegment({float(rx),-2},{float(rx),side+2},.31f,white);
    }
    void verticalChanged(CCObject*){
        if(m_updating||!m_raster)return;
        m_edited=true;focus(Focus::Bottom);
        m_offset=std::round((m_vertical->getValue()-.5)*2*m_range*10)/10;
        refreshPreview();
        if(m_adjusted)m_adjusted(m_offset,m_left,m_right);
    }
    void boundaryChanged(bool left){
        if(m_updating||!m_raster)return;
        m_edited=true;focus(left?Focus::Left:Focus::Right);
        auto* slider=left?m_lb:m_rb;
        double value=std::round((slider->getValue()-.5)*2*m_horizontalRange*10)/10;
        if(left)m_left=std::min(value,m_raster->ink.width()+m_right-.1);
        else m_right=std::max(value,m_left-m_raster->ink.width()+.1);
        m_updating=true;slider->setValue(float(.5+(left?m_left:m_right)/(2*m_horizontalRange)));m_updating=false;
        refreshPreview();
        if(m_adjusted)m_adjusted(m_offset,m_left,m_right);
    }
    void leftChanged(CCObject*){boundaryChanged(true);}
    void rightChanged(CCObject*){boundaryChanged(false);}
    void zoomChanged(CCObject*){
        if(m_updating)return;
        if(!zoomedIn()){m_pan.reset();m_scrubbing=false;}
        refreshPreview();
    }
    bool init(std::optional<GlyphRaster> raster){
        if(!CCNode::init())return false;
        setContentSize({210,194});
        auto* frame=rounded(previewX-3,previewY-3,side+6,side+6,9,{.46f,.23f,.12f,1});
        auto* blue=rounded(0,0,side,side,7,{.14f,.47f,.94f,1});
        auto* stencil=rounded(0,0,side,side,7,{1,1,1,1});
        if(!frame||!blue||!stencil)return false;
        addChild(frame);
        m_preview=CCClippingNode::create(stencil);
        if(!m_preview)return false;
        m_preview->setPosition({previewX,previewY});m_preview->addChild(blue,0);
        addChild(m_preview);
        m_scrub=GlyphScrubSurface::create();
        if(!m_scrub)return false;
        m_scrub->setContentSize({side,side});m_scrub->setAnchorPoint({0,0});m_scrub->ignoreAnchorPointForPosition(false);m_scrub->setPosition({previewX,previewY});
        m_scrub->began=[this](CCPoint p){
            if(!isVisible()||!m_raster||!zoomedIn()||!CCRect{0,0,side,side}.containsPoint(p))return false;
            m_pan.grab();m_lastScrub=p;m_scrubbing=true;return true;
        };
        m_scrub->moved=[this](CCPoint p){
            if(!m_scrubbing||!isVisible()||!m_raster||!zoomedIn())return;
            auto delta=p-m_lastScrub;m_lastScrub=p;
            m_pan.drag(m_focus,delta.x,delta.y,previewScale(),panExtent(),side);
        };
        m_scrub->ended=[this]{m_scrubbing=false;};
        addChild(m_scrub,2);
        m_leftBand=spacingBand();m_rightBand=spacingBand();
        if(m_leftBand)m_preview->addChild(m_leftBand,8);
        if(m_rightBand)m_preview->addChild(m_rightBand,8);
        m_guides=CCDrawNode::create();
        if(!m_guides)return false;
        m_preview->addChild(m_guides,10);
        m_vertical=Slider::create(this,menu_selector(GlyphPreviewPane::verticalChanged),.65f);
        m_zoom=Slider::create(this,menu_selector(GlyphPreviewPane::zoomChanged),.65f);
        m_lb=Slider::create(this,menu_selector(GlyphPreviewPane::leftChanged),.65f);
        m_rb=Slider::create(this,menu_selector(GlyphPreviewPane::rightChanged),.65f);
        if(!m_vertical||!m_zoom||!m_lb||!m_rb)return false;
        m_vertical->setRotated(true);m_vertical->setPosition({27,previewY+side/2});
        m_vertical->setLiveDragging(true);addChild(m_vertical,4);
        m_zoom->setRotated(true);m_zoom->setPosition({previewX+side+16,previewY+side/2});m_zoom->setLiveDragging(true);addChild(m_zoom,4);
        m_lb->setPosition({previewX+side*.25f,previewY-16.f});m_lb->setLiveDragging(true);addChild(m_lb,4);
        m_rb->setPosition({previewX+side*.75f,previewY-16.f});m_rb->setLiveDragging(true);addChild(m_rb,4);
        m_updating=true;for(auto* slider:{m_lb,m_rb})shortenHorizontal(slider,.40f);m_updating=false;
        labelKnob(m_vertical,"BB");labelKnob(m_lb,"LB");labelKnob(m_rb,"RB");magnifierKnob(m_zoom);
        m_updating=true;m_zoom->setValue(0.f);m_updating=false;
        setRaster(std::move(raster));
        scheduleUpdate();return true;
    }
public:
    static GlyphPreviewPane* create(std::optional<GlyphRaster> raster={}){
        auto* p=new GlyphPreviewPane;
        if(p->init(raster)){p->autorelease();return p;}
        delete p;return nullptr;
    }
    void setAdjustmentCallback(std::function<void(double,double,double)> cb){m_adjusted=std::move(cb);}
    void setRaster(std::optional<GlyphRaster> raster,double value=0,double left=0,double right=0){
        if(m_art){m_art->removeFromParentAndCleanup(true);m_art=nullptr;}
        m_raster=std::move(raster);
        m_guides->clear();
        if(m_leftBand)m_leftBand->setVisible(false);
        if(m_rightBand)m_rightBand->setVisible(false);
        if(m_raster){
            auto const& r=*m_raster;
            m_art=CCSprite::createWithTexture(r.texture.data(),r.textureRect);
            if(m_art){m_art->setFlipY(!r.flipped);m_art->setAnchorPoint({0,0});m_preview->addChild(m_art,1);}
            else m_raster.reset();
        }
        m_edited=false;m_focus=Focus::Bottom;m_pan.reset();m_scrubbing=false;
        m_updating=true;m_zoom->setValue(0.f);m_vertical->setValue(.5f);m_lb->setValue(.5f);m_rb->setValue(.5f);m_updating=false;
        loadOffsets(value,left,right);
        showPreview(isVisible());
    }
    void setReference(FontReference reference,bool track=false){m_referenceHeight=std::max(0.,reference.height);m_referenceBottom=reference.bottom;m_referenceTracksGlyph=track;refreshPreview();}
    void resetOffsets(double value,double left,double right){m_edited=false;loadOffsets(value,left,right);}
    void loadOffsets(double value,double left,double right){
        if(m_edited||!m_raster)return;
        m_offset=value;m_left=left;m_right=right;
        m_horizontalRange=std::min(1000.,std::max({15.,m_raster->ink.width()*.5,std::abs(left),std::abs(right)}));
        if(m_raster->ink.width()+m_right-m_left<.1)m_left=m_right=0;
        m_range=std::min(1000.,std::max({15.,m_raster->ink.height()*.5,std::abs(value)}));
        m_updating=true;m_vertical->setValue(float(.5+value/(2*m_range)));
        m_lb->setValue(float(.5+m_left/(2*m_horizontalRange)));
        m_rb->setValue(float(.5+m_right/(2*m_horizontalRange)));m_updating=false;
        refreshPreview();
    }
    void showPreview(bool visible){
        setVisible(visible);
        if(!visible)m_scrubbing=false;
        if(m_scrub)m_scrub->setTouchEnabled(visible&&m_raster.has_value());
        for(auto* slider:{m_vertical,m_zoom,m_lb,m_rb}){
            slider->m_touchLogic->setTouchEnabled(visible&&m_raster.has_value());slider->getThumb()->setEnabled(visible&&m_raster.has_value());
        }
    }
    double vertical() const{return m_offset;}
    double left() const{return m_left;}
    double right() const{return m_right;}
};
class CharacterPicker : public CCNode {
    std::function<void(char)> m_choose;
    ScrollLayer* m_scroll=nullptr;
    std::vector<CCMenuItemSpriteExtra*> m_cells;
    std::string m_state;
    static constexpr float gap=3.2f,width=134.f,bevel=6.f,cell=(width-2*bevel-3*gap)/4,pitch=cell+gap;
    float height=150.f,viewHeight=height-2*bevel;
    static CCDrawNode* roundedRect(float w,float h,float r,ccColor4F color){
        auto* node=CCDrawNode::create();
        std::vector<CCPoint> points;
        for(int corner=0;corner<4;++corner){
            CCPoint c{(corner==0||corner==3)?w-r:r,corner<2?h-r:r};
            for(int j=0;j<=8;++j){
                float a=(corner*90.f+j*90.f/8.f)*.01745329252f;
                points.push_back(c+CCPoint{r*std::cos(a),r*std::sin(a)});
            }
        }
        node->drawPolygon(points.data(),unsigned(points.size()),color,0,color);
        return node;
    }
    void picked(CCObject* sender){
        auto ch=static_cast<char>(static_cast<CCNode*>(sender)->getTag());
        if(m_choose)m_choose(ch);
    }
    bool init(Font const& font,std::function<void(char)> choose,float panelHeight){
        if(!CCNode::init())return false;
        setContentSize({210,194});
        m_choose=std::move(choose);height=panelHeight;viewHeight=height-2*bevel;
        auto* border=roundedRect(width+6,height+6,9,{.46f,.23f,.12f,1});
        border->setPosition({40,19});addChild(border);
        auto* panel=roundedRect(width,height,6,{.63f,.345f,.173f,1});
        panel->setPosition({43,22});addChild(panel);
        m_scroll=ScrollLayer::create(CCSize{width,viewHeight});
        m_scroll->setAnchorPoint({0,0});m_scroll->setPosition({43,22+bevel});
        m_scroll->setStealingTouches(true);m_scroll->setCancelTouchLimit(5);
        addChild(m_scroll,2);
        updateFont(font);scheduleUpdate();update(0);
        return true;
    }
    void update(float)override{
        if(!m_scroll)return;
        float y=m_scroll->m_contentLayer->getPositionY(),h=m_scroll->getContentHeight();
        for(auto* cell:m_cells){auto b=cell->boundingBox();cell->setVisible(b.origin.y+y<h&&b.origin.y+b.size.height+y>0);}
    }
public:
    void updateFont(Font const& font){
        auto chars=pickerCharacters(font.caseSensitive);
        std::string state=chars;
        for(char ch:chars)state+=findGlyph(font,ch)!=font.end()?'1':'0';
        if(state==m_state)return;
        bool first=m_state.empty();float fromTop=first?0.f:m_scroll->getScrollFromTop();
        m_state=std::move(state);m_cells.clear();m_scroll->m_contentLayer->removeAllChildren();
        float contentHeight=std::max(viewHeight,float((chars.size()+3)/4)*pitch-gap);
        m_scroll->m_contentLayer->setContentSize({width,contentHeight});
        auto* menu=CCMenu::create();menu->setAnchorPoint({0,0});
        menu->ignoreAnchorPointForPosition(false);menu->setPosition({0,0});
        menu->setContentSize({width,contentHeight});m_scroll->m_contentLayer->addChild(menu);
        for(size_t i=0;i<chars.size();++i){
            char ch=chars[i];bool assigned=findGlyph(font,ch)!=font.end();
            auto* node=CCNode::create();node->setContentSize({cell,cell});
            node->addChild(roundedRect(cell,cell,4,{.48f,.24f,.12f,1}));
            auto caption=std::string(1,ch);
            auto* label=CCLabelBMFont::create(caption.c_str(),"bigFont.fnt");
            if(label){
                label->setScale(std::min({.70f,23.f/std::max(1.f,label->getContentWidth()),23.f/std::max(1.f,label->getContentHeight())}));
                label->setColor(assigned?ccColor3B{255,255,255}:ccColor3B{145,145,145});
                label->setPosition({cell/2+.4f,cell/2+.65f});node->addChild(label);
            }
            auto* item=CCMenuItemSpriteExtra::create(node,this,menu_selector(CharacterPicker::picked));
            if(!item)continue;
            item->setTag(int(ch));item->setPosition({bevel+cell/2+float(i%4)*pitch,contentHeight-cell/2-float(i/4)*pitch});
            menu->addChild(item);m_cells.push_back(item);
        }
        m_scroll->scrollToFromTop(std::clamp(fromTop,0.f,contentHeight-viewHeight));update(0);
    }
    static CharacterPicker* create(Font const& font,std::function<void(char)> choose,float panelHeight=150.f){
        auto* p=new CharacterPicker;
        if(p->init(font,std::move(choose),panelHeight)){p->autorelease();return p;}
        delete p;return nullptr;
    }
};
class FontNameController {
    Popup* owner=nullptr;
    TextInput* input=nullptr;
    std::function<void()> changed;
    std::string selected;
    bool pending=false,closing=false,updating=false;
    void display(){
        updating=true;input->setString(selected);updating=false;
        if(changed)changed();
    }
public:
    std::string const& name()const{return selected;}
    bool commit(){
        if(closing||pending||updating)return false;
        auto typed=trimFontName(input->getString());
        if(typed==selected)return true;
        auto fonts=loadFonts();
        if(typed.empty()){
            if(selected.empty())return true;
            pending=true;
            auto old=selected;Ref<Popup> keep=owner;
            createQuickPopup("Delete Font",fmt::format("Delete the entire font '{}'?",old),"Back","OK",
                [this,keep,old](auto*,bool yes){
                    pending=false;
                    if(closing)return;
                    if(yes){
                        auto fonts=loadFonts();fonts.erase(old);saveFonts(fonts);
                        selected.clear();
                        Mod::get()->setSavedValue("last-font",selected);
                    }
                    display();
                });
            return false;
        }
        auto name=availableFontName(fonts,typed,selected);
        if(auto it=fonts.find(selected);!selected.empty()&&it!=fonts.end()){
            if(name!=selected){auto node=fonts.extract(it);node.key()=name;fonts.insert(std::move(node));}
        }else{
            if(fonts.size()>=1000){message("Too many saved fonts.");display();return false;}
            fonts.try_emplace(name);
        }
        selected=name;
        saveFonts(fonts);Mod::get()->setSavedValue("last-font",selected);display();return true;
    }
    void bind(Popup* popup,TextInput* field,std::function<void()> callback){
        owner=popup;input=field;changed=std::move(callback);selected=field->getString();
        input->setPlaceholder("New Font");input->setPlaceholderColor({140,140,140,255});
        input->setEnabled(true);
        input->setEnterCallback([this](std::string const&){commit();});
        input->setFocusCallback([this](TextInput::FocusState state){if(state==TextInput::FocusState::Unfocused)commit();});
    }
    bool ready(){return commit()&&!selected.empty();}
    void cycle(int delta){
        if(!commit())return;
        auto fonts=loadFonts();std::vector<std::string> names;
        for(auto const& [name,font]:fonts)names.push_back(name);
        names.emplace_back(); // New Font is the final slot.
        auto it=std::find(names.begin(),names.end(),selected);
        int i=it==names.end()?int(names.size()-1):int(it-names.begin());
        selected=names[(i+delta+int(names.size()))%int(names.size())];display();
    }
    void close(){closing=true;}
};
class FontPopup : public Popup {
    Fonts m_fonts;
    FontNameController m_names;
    std::string activeName()const{return m_assign?m_names.name():m_font->getString();}
    std::optional<Glyph> m_glyph;
    GlyphPreviewPane* m_preview=nullptr;
    CharacterPicker* m_picker=nullptr;
    CCMenuItemSpriteExtra* m_listButton=nullptr;
    CCMenuItemSpriteExtra* m_eyeButton=nullptr;
    EditorUI* m_ui=nullptr;
    CustomizeObjectLayer* m_parent=nullptr;
    TextGameObject* m_anchor=nullptr;
    TextInput* m_font=nullptr;
    TextInput* m_text=nullptr;
    TextInput* m_gap=nullptr;
    CCLabelBMFont* m_status=nullptr;
    bool m_assign=false,m_manager=false;
    std::string m_managerFont;
    std::optional<char> m_managerCharacter;
    std::string m_offsetKey;
    FontReference reference()const{
        auto it=m_fonts.find(activeName());
        double fallback=m_glyph?m_glyph->height:0;
        return it==m_fonts.end()?FontReference{0,fallback,0}:fontReference(it->second,fallback);
    }
    bool assigningReference()const{
        if(!m_glyph||!m_text)return false;
        auto text=m_text->getString();if(text.size()!=1)return false;
        if(text[0]=='A')return true;
        auto it=m_fonts.find(activeName());
        if(it==m_fonts.end()||it->second.empty())return true;
        return referenceKey(it->second)==assignmentKey(it->second,text[0]);
    }
    void updateAssignReference(){
        auto ref=reference();
        bool tracks=assigningReference();
        if(tracks)ref.height=m_glyph->height;
        m_preview->setReference(ref,tracks);
    }
    void selectManagedGlyph(char ch){
        m_managerCharacter.reset();

        auto it=m_fonts.find(activeName());
        if(it==m_fonts.end()){m_preview->setRaster({});return;}
        auto g=findGlyph(it->second,ch);
        if(g==it->second.end()){m_preview->setRaster({});return;}
        std::string error;
        auto measured=measureGlyph(m_ui->m_editorLayer,g->second,error);
        if(!measured){m_preview->setRaster({});message(error);return;}
        m_managerCharacter=g->first;
        m_preview->setReference(reference(),g->first==reference().character);
        m_preview->setRaster(std::move(measured->raster),g->second.vertical,g->second.leftMargin,g->second.rightMargin);
    }
    void manageAdjustment(double v,double l,double r){
        if(!m_managerCharacter)return;
        auto it=m_fonts.find(m_managerFont);
        if(it==m_fonts.end())return;
        auto g=it->second.find(*m_managerCharacter);
        if(g==it->second.end())return;
        auto previous=fontReference(it->second);
        g->second.vertical=v;g->second.leftMargin=l;g->second.rightMargin=r;
        updateFontReference(it->second,previous,g->first);
        std::ostringstream adjustments;writeAdjustments(adjustments,m_fonts);
        Mod::get()->setSavedValue("glyph-adjustments",adjustments.str());
        std::ostringstream alignment;writeAlignment(alignment,m_fonts);Mod::get()->setSavedValue("font-alignment",alignment.str());
    }
    void dockPreview(float baseWidth,float baseHeight){
        constexpr float paneWidth=210.f,gap=0.f;
        auto win=CCDirector::get()->getWinSize();
        auto scale=std::min({1.f,(win.width-24.f)/(paneWidth+gap+baseWidth),(win.height-24.f)/baseHeight});
        m_mainLayer->setScale(scale);
        m_mainLayer->setPosition({win.width*.5f+(paneWidth+gap)*scale*.5f,win.height*.5f});
        m_preview->setPosition({-paneWidth-gap,0});
        m_mainLayer->addChild(m_preview);m_mainLayer->setLayout(nullptr);
        m_bgSprite->setContentSize({paneWidth+baseWidth,baseHeight});m_bgSprite->setPosition({(baseWidth-paneWidth)/2,baseHeight/2});
        m_closeBtn->setPosition({-paneWidth+3,baseHeight-3});
    }
    CCMenuItemToggler* m_case=nullptr;
    std::string m_caseFont;
    bool m_caseSensitive=true;
    void refresh(){
        auto it=m_fonts.find(activeName());
        std::string status;
        if(it==m_fonts.end())status=m_assign?"0 characters":"Select a saved font";
        else status=characterCount(glyphCount(it->second));
        m_status->setString(status.c_str());
        if(m_preview){knobFontFillOnly(m_status);m_status->setColor({119,59,30});m_status->limitLabelWidth(220.f,.36f,.27f);}
        else m_status->limitLabelWidth(284.f,.42f,.30f);
        auto name=activeName();
        if(m_case&&name!=m_caseFont){
            m_caseFont=name;m_caseSensitive=it==m_fonts.end()||it->second.caseSensitive;
            m_case->toggle(m_caseSensitive);
        }
        if(m_picker){Font font;if(it!=m_fonts.end())font=it->second;if(!m_manager)font.caseSensitive=m_caseSensitive;m_picker->updateFont(font);}
        if(m_manager&&name!=m_managerFont){
            m_managerFont=name;m_managerCharacter.reset();
            m_preview->setRaster({});
            if(it!=m_fonts.end()){
                Mod::get()->setSavedValue("last-font",name);
                for(char ch:pickerCharacters(it->second.caseSensitive))if(findGlyph(it->second,ch)!=it->second.end()){selectManagedGlyph(ch);break;}
            }
        }
        if(m_preview&&m_text&&m_glyph){
            updateAssignReference();
            auto ch=m_text->getString();
            auto key=name+"\n"+ch;
            if(key!=m_offsetKey){
                m_offsetKey=key;
                double value=0,left=0,right=0;
                bool saved=false;
                if(it!=m_fonts.end()&&ch.size()==1)
                    if(auto g=findGlyph(it->second,ch[0]);g!=it->second.end()){
                        value=g->second.vertical;left=g->second.leftMargin;right=g->second.rightMargin;
                        saved=true;
                    }
                if(!saved&&ch.size()==1&&!assigningReference()){auto ref=reference();value=specialOffset(ch[0],m_glyph->height,ref.height,defaultSpecial(ch[0]),ref.bottom);}

                m_preview->resetOffsets(value,left,right);
            }
        }
    }
    void cycle(int delta){
        if(m_assign){m_names.cycle(delta);return;}
        if(m_fonts.empty())return;
        std::vector<std::string> names;
        for(auto const& [name,font]:m_fonts)names.push_back(name);
        auto it=std::find(names.begin(),names.end(),activeName());
        int idx=it==names.end()?(delta>0?-1:0):int(it-names.begin());
        idx=(idx+delta+int(names.size()))%int(names.size());
        m_font->setString(names[idx]);refresh();
    }
    void caseChanged(CCObject*){
        if(!m_names.commit())return;
        m_caseSensitive=!m_caseSensitive;
        auto name=activeName();
        m_fonts=loadFonts();
        if(auto it=m_fonts.find(name);it!=m_fonts.end()){
            it->second.caseSensitive=m_caseSensitive;saveFonts(m_fonts);
        }
        refresh();
    }
    void prev(CCObject*){cycle(-1);}
    void next(CCObject*){cycle(1);}
    void addButton(char const* caption,CCPoint p,SEL_MenuHandler handler,float scale=.75f){
        auto* sprite=ButtonSprite::create(caption);
        if(!sprite)return;
        auto* item=CCMenuItemSpriteExtra::create(sprite,this,handler);
        if(!item)return;
        item->setScale(scale);item->m_baseScale=scale;
        item->m_animationEnabled=true;
        item->setPosition(p);m_buttonMenu->addChild(item);
    }
    void openCharacters(CCObject*){
        if(!m_names.commit())return;
        if(!m_preview||!m_listButton||!m_eyeButton)return;
        m_text->unfocus();m_font->unfocus();
        if(m_picker){
            m_picker->removeFromParentAndCleanup(true);m_picker=nullptr;
            m_preview->showPreview(true);
            m_listButton->setVisible(true);m_listButton->setEnabled(true);
            m_eyeButton->setVisible(false);m_eyeButton->setEnabled(false);
            return;
        }
        m_fonts=loadFonts();
        Font font;
        if(auto it=m_fonts.find(activeName());it!=m_fonts.end())font=it->second;
        font.caseSensitive=m_caseSensitive;
        m_picker=CharacterPicker::create(font,[this](char ch){
            m_text->setString(std::string(1,ch));refresh();
        });
        if(!m_picker)return;
        m_picker->setPosition(m_preview->getPosition());m_mainLayer->addChild(m_picker);
        m_preview->showPreview(false);
        m_listButton->setVisible(false);m_listButton->setEnabled(false);
        m_eyeButton->setVisible(true);m_eyeButton->setEnabled(true);
    }
    static CCNode* eyeArtworkFallback(){
        // The native editor view icon is a rotated atlas frame. Its top 15/26
        // contains only the eye; the lower portion contains the VIEW caption.
        auto* frame=CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName("edit_viewBtn_001.png");
        if(!frame)return nullptr;
        auto rect=frame->getRect();
        float w=rect.size.width,h=rect.size.height*15.f/26.f;

        auto* eye=CCNode::create();eye->setContentSize({w,h});
        eye->setAnchorPoint({.5f,.5f});eye->ignoreAnchorPointForPosition(false);
        auto draw=[&](CCPoint offset,ccColor4F color,int z){
            auto* stencil=CCSprite::createWithTexture(frame->getTexture());
            stencil->setTextureRect(rect,frame->isRotated(),rect.size);
            stencil->setAnchorPoint({0,0});stencil->setPosition({0,h-rect.size.height});
            auto* clip=CCClippingNode::create(stencil);clip->setAlphaThreshold(.05f);
            clip->setPosition(offset);
            auto* ink=CCDrawNode::create();CCPoint corners[4]={{0,0},{w,0},{w,h},{0,h}};
            ink->drawPolygon(corners,4,color,0,color);clip->addChild(ink);eye->addChild(clip,z);
        };
        for(int i=0;i<8;++i){float a=i*.78539816f;draw({.9f*std::cos(a),.9f*std::sin(a)},{0,0,0,1},0);}
        draw({0,0},{1,1,1,1},1);
        return eye;
    }
    static CCNode* eyeArtwork(){
        static Ref<CCTexture2D> texture;
        if(!texture){
            auto* frame=CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName("edit_viewBtn_001.png");
            if(!frame||!frame->getTexture())return eyeArtworkFallback();
            auto* native=frame->getTexture();
            Ref<CCImage> image;
            for(auto path:{"GJ_GameSheet03-uhd.png","GJ_GameSheet03-hd.png","GJ_GameSheet03.png"}){
                auto* candidate=new CCImage;
                if(candidate->initWithImageFile(path)&&candidate->hasAlpha()&&candidate->getBitsPerComponent()==8
                    &&candidate->getWidth()==native->getPixelsWide()&&candidate->getHeight()==native->getPixelsHigh()){
                    image=candidate;candidate->release();break;
                }
                candidate->release();
            }
            if(!image)return eyeArtworkFallback();
            auto rect=frame->getRectInPixels();
            int x0=int(std::round(rect.origin.x)),y0=int(std::round(rect.origin.y));
            int width=int(std::round(rect.size.width)),height=int(std::round(rect.size.height));
            int top=std::max(1,int(std::round(height*15.f/26.f)));
            if(width<1||height<1||x0<0||y0<0||x0+(frame->isRotated()?height:width)>image->getWidth()
                ||y0+(frame->isRotated()?width:height)>image->getHeight())return eyeArtworkFallback();
            auto* data=image->getData();
            std::vector<float> alpha(size_t(width)*top);
            float peak=0;
            for(int y=0;y<top;++y)for(int x=0;x<width;++x){
                int sx=frame->isRotated()?x0+height-1-y:x0+x;
                int sy=frame->isRotated()?y0+x:y0+y;
                float a=data[(size_t(sy)*image->getWidth()+sx)*4+3];
                alpha[size_t(y)*width+x]=a;peak=std::max(peak,a);
            }
            if(peak<=0)return eyeArtworkFallback();
            int minX=width,minY=top,maxX=-1,maxY=-1;
            for(int y=0;y<top;++y)for(int x=0;x<width;++x){
                auto& a=alpha[size_t(y)*width+x];a/=peak;
                if(a>.025f){minX=std::min(minX,x);maxX=std::max(maxX,x);minY=std::min(minY,y);maxY=std::max(maxY,y);}
            }
            if(maxX<minX||maxY<minY)return eyeArtworkFallback();
            // Bilinearly sample the native antialiased pupil and eye outline.
            // Dilation of the alpha mask gives a single smooth black border.
            auto sample=[&](float x,float y){
                x-=.5f;y-=.5f;int ix=int(std::floor(x)),iy=int(std::floor(y));float fx=x-ix,fy=y-iy;
                auto at=[&](int a,int b){return a>=0&&a<width&&b>=0&&b<top?alpha[size_t(b)*width+a]:0.f;};
                return (at(ix,iy)*(1-fx)+at(ix+1,iy)*fx)*(1-fy)+(at(ix,iy+1)*(1-fx)+at(ix+1,iy+1)*fx)*fy;
            };
            float factor=width/std::max(1.f,frame->getRect().size.width);
            float stroke=.62f*factor,pad=1.4f*factor;
            float sw=maxX-minX+1+2*pad,sh=maxY-minY+1+2*pad;
            constexpr int outW=256;int outH=std::max(1,int(std::round(outW*sh/sw)));
            std::vector<unsigned char> pixels(size_t(outW)*outH*4);
            for(int y=0;y<outH;++y)for(int x=0;x<outW;++x){
                float u=minX-pad+(x+.5f)*sw/outW,v=minY-pad+(y+.5f)*sh/outH;
                float fill=sample(u,v),edge=fill;
                for(int j=0;j<32;++j){float angle=j*.19634954f;edge=std::max(edge,sample(u+stroke*std::cos(angle),v+stroke*std::sin(angle)));}
                auto* dst=&pixels[(size_t(y)*outW+x)*4];
                if(edge>0){auto value=static_cast<unsigned char>(std::round(255*std::clamp(fill/edge,0.f,1.f)));dst[0]=dst[1]=dst[2]=value;dst[3]=static_cast<unsigned char>(std::round(255*std::clamp(edge,0.f,1.f)));}
            }
            auto* made=new CCTexture2D;
            if(!made->initWithData(pixels.data(),kCCTexture2DPixelFormat_RGBA8888,outW,outH,{float(outW),float(outH)})){
                made->release();return eyeArtworkFallback();
            }
            made->setAntiAliasTexParameters();texture=made;made->release();
        }
        auto* sprite=CCSprite::createWithTexture(texture);
        if(!sprite)return eyeArtworkFallback();
        sprite->setOpacityModifyRGB(false);sprite->setBlendFunc({GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA});
        return sprite;
    }
    void addCharacterButtons(float center,float y){
        auto* x=CCSprite::createWithSpriteFrameName("GJ_deleteBtn_001.png");
        if(x){
            auto* item=CCMenuItemSpriteExtra::create(x,this,menu_selector(FontPopup::deleteGlyph));
            if(item){item->setScale(.57f);item->m_baseScale=.57f;item->m_animationEnabled=true;item->setPosition({center+75,y});m_buttonMenu->addChild(item);}
        }
        if(!m_preview)return;
        auto* list=CCSprite::createWithSpriteFrameName("GJ_menuBtn_001.png");
        auto* circle=CircleButtonSprite::create(CCNode::create());
        auto* eye=eyeArtwork();
        if(!list||!circle||!eye)return;
        auto size=circle->getContentSize();
        eye->setScale(size.width*.70f/eye->getContentWidth());
        eye->setPosition(size/2.f+CCPoint{0,-size.height*.0125f});circle->addChild(eye,5);
        auto add=[&](CCNode* sprite){
            auto* item=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(FontPopup::openCharacters));
            if(!item)return item;
            float scale=27.36f/sprite->getContentHeight();
            item->setScale(scale);item->m_baseScale=scale;
            item->setPosition({center-75,y});item->m_animationEnabled=true;m_buttonMenu->addChild(item);
            return item;
        };
        m_listButton=add(list);m_eyeButton=add(circle);
        if(m_eyeButton){m_eyeButton->setVisible(false);m_eyeButton->setEnabled(false);}
    }
    void addArrow(bool next,CCPoint p,SEL_MenuHandler handler){
        auto* sprite=CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        if(!sprite)return;
        sprite->setFlipX(next);
        auto* item=CCMenuItemSpriteExtra::create(sprite,this,handler);
        if(!item)return;
        item->setScale(.65f);item->m_baseScale=.65f;item->m_animationEnabled=true;
        item->setPosition(p);m_buttonMenu->addChild(item);
    }
    bool init(EditorUI* ui,std::optional<CapturedGlyph> glyph,CustomizeObjectLayer* parent,TextGameObject* anchor){
        bool docked=parent==nullptr;
        m_manager=docked&&!glyph.has_value();
        float baseWidth=docked?250.f:310.f,baseHeight=docked?194.f:190.f;
        float center=baseWidth*.5f,fontY=docked?132.f:145.f;
        if(!Popup::init(baseWidth,baseHeight))return false;
        m_ui=ui;m_parent=parent;m_anchor=anchor;m_assign=parent==nullptr;
        if(glyph)m_glyph=std::move(glyph->glyph);
        m_fonts=loadFonts();
        setTitle(m_assign?(m_glyph?"Assign Character":"Font Manager"):"Custom Text");
        m_font=TextInput::create(m_assign?140.f:190.f,m_assign?"Font name":"Select font");
        m_font->setMaxCharCount(40);m_font->setEnabled(m_assign);
        m_font->setPosition({center,fontY});m_mainLayer->addChild(m_font);
        auto last=Mod::get()->getSavedValue<std::string>("last-font");
        if(m_fonts.contains(last))m_font->setString(last);
        else if(!m_fonts.empty())m_font->setString(m_fonts.begin()->first);
        addArrow(false,{docked?33.f:m_assign?62.f:35.f,fontY},menu_selector(FontPopup::prev));
        addArrow(true,{docked?217.f:m_assign?248.f:275.f,fontY},menu_selector(FontPopup::next));
        m_status=CCLabelBMFont::create("","bigFont.fnt");m_status->setPosition({center,docked?156.f:120.f});m_mainLayer->addChild(m_status);
        if(m_manager){
            m_preview=GlyphPreviewPane::create();
            if(!m_preview)return false;
            dockPreview(baseWidth,baseHeight);
            m_preview->setAdjustmentCallback([this](double v,double l,double r){manageAdjustment(v,l,r);});
            Font font;
            if(auto it=m_fonts.find(activeName());it!=m_fonts.end())font=it->second;
            m_picker=CharacterPicker::create(font,[this](char ch){selectManagedGlyph(ch);},90.f);
            if(!m_picker)return false;
            m_picker->setPosition({center-110.f,0});m_mainLayer->addChild(m_picker);

            m_names.bind(this,m_font,[this]{m_fonts=loadFonts();refresh();});
            refresh();return true;
        }
        m_text=TextInput::create(m_assign?106.f:250.f,m_assign?"Character":"Enter text");
        std::string allowed; for(char c=32;c<127;++c)allowed+=c; m_text->setFilter(allowed);
        m_text->setMaxCharCount(m_assign?1:150);
        m_text->setPosition({center,docked?90.f:m_assign?92.f:88.f});m_mainLayer->addChild(m_text);
        if(m_assign){
            auto* off=CCSprite::createWithSpriteFrameName("GJ_checkOff_001.png");
            auto* on=CCSprite::createWithSpriteFrameName("GJ_checkOn_001.png");
            if(off&&on){
                m_case=CCMenuItemToggler::create(off,on,this,menu_selector(FontPopup::caseChanged));
                if(m_case){
                    m_case->setScale(.58f);m_case->setPosition({center-54,docked?56.f:62.f});m_buttonMenu->addChild(m_case);
                    auto* label=CCLabelBMFont::create("Case Sensitive","bigFont.fnt");
                    label->setScale(.43f);label->setAnchorPoint({0,.5f});label->setPosition({center-40,docked?56.f:62.f});m_mainLayer->addChild(label);
                    m_caseFont=activeName();
                    auto it=m_fonts.find(m_caseFont);
                    m_caseSensitive=it==m_fonts.end()||it->second.caseSensitive;m_case->toggle(m_caseSensitive);
                }
            }
            if(m_glyph){
                m_preview=GlyphPreviewPane::create(glyph->raster);
                if(!m_preview){message("Could not create the character preview.");return false;}
                dockPreview(baseWidth,baseHeight);
            }
            addCharacterButtons(center,docked?90.f:92.f);

            if(m_glyph)addButton("Save",{center,docked?25.f:36.f},menu_selector(FontPopup::saveGlyph),.75f);
        } else {
            if(anchor)m_text->setString(anchor->m_text);
            m_gap=TextInput::create(66.f,"Kerning");
            m_gap->setCommonFilter(CommonFilter::Float);
            m_gap->setString(fmt::format("{}",Mod::get()->getSavedValue<double>("kerning",5.)));
            m_gap->setPosition({113,40});m_mainLayer->addChild(m_gap);
            auto* label=CCLabelBMFont::create("Kerning","bigFont.fnt");label->setScale(.42f);label->setPosition({48,40});m_mainLayer->addChild(label);
            addButton("Generate",{232,40},menu_selector(FontPopup::generate));
        }
        if(m_assign)m_names.bind(this,m_font,[this]{m_fonts=loadFonts();refresh();});
        else m_font->setCallback([this](std::string const&) { refresh(); });
        if(m_preview)m_text->setCallback([this](std::string const&) { refresh(); });
        refresh();
        return true;
    }
    void saveGlyph(CCObject*){
        if(!m_glyph)return;
        if(!m_names.ready()){if(m_names.name().empty())message("Select New Font and enter a name.");return;}
        auto name=activeName(), str=m_text->getString();
        if(name.empty()||str.size()!=1||str[0]<33||str[0]>126){message("Enter a font name and one printable character.");return;}
        m_fonts=loadFonts();
        auto& font=m_fonts[name];font.caseSensitive=m_caseSensitive;
        auto previous=fontReference(font);
        auto key=assignmentKey(font,str[0]);auto& saved=font[key];
        saved=*m_glyph;saved.special=defaultSpecial(str[0])&&previous.character!=0&&key!=referenceKey(font);
        if(m_preview){saved.vertical=m_preview->vertical();saved.leftMargin=m_preview->left();saved.rightMargin=m_preview->right();}
        if(!previous.character)font.referenceCharacter=key;
        updateFontReference(font,previous,key);
        saveFonts(m_fonts);Mod::get()->setSavedValue("last-font",name);
        Notification::create("Character saved",NotificationIcon::Success)->show();
        m_font->unfocus();m_text->unfocus();onClose(nullptr);
    }
    void deleteGlyph(CCObject*){
        if(!m_names.ready())return;
        m_fonts=loadFonts();
        auto name=activeName(),str=m_text->getString();
        auto it=m_fonts.find(name);
        if(it==m_fonts.end()||str.size()!=1){message("That character is not saved.");return;}
        auto previous=fontReference(it->second);
        if(!it->second.erase(assignmentKey(it->second,str[0]))){message("That character is not saved.");return;}
        if(!it->second.caseSensitive){it->second.erase(upperASCII(str[0]));it->second.erase(lowerASCII(str[0]));}
        updateFontReference(it->second,previous);
        saveFonts(m_fonts);refresh();
        Notification::create("Character deleted",NotificationIcon::Success)->show();
    }
    void generate(CCObject*){
        if(!m_ui||!m_parent||!m_anchor)return;
        m_fonts=loadFonts();
        auto name=activeName();
        auto it=m_fonts.find(name);
        if(it==m_fonts.end()){message("Create a custom font first.");return;}
        double gap=0;
        auto value=m_gap->getString();
        try{size_t pos=0;gap=std::stod(value,&pos);if(pos!=value.size())throw 1;}catch(...){message("Enter a valid kerning value.");return;}
        std::string error;
        auto plan=layout(it->second,m_text->getString(),gap,error);
        if(!plan){message(error);return;}
        auto* made=generateAnchored(m_ui,m_anchor,*plan,gap,error);
        if(!made){message(error);return;}
        Mod::get()->setSavedValue("last-font",name);
        Mod::get()->setSavedValue("kerning",gap);
        // Close both dialogs before removing their target.
        Ref<TextGameObject> original=m_anchor;
        Ref<CCArray> objects=made;
        auto* ui=m_ui;auto* parent=m_parent;
        onClose(nullptr);
        parent->onClose(nullptr);
        ui->deselectAll();
        ui->deleteObject(original,false);
        ui->selectObjects(objects,true);
        ui->updateButtons();
    }
public:
    void onClose(CCObject* sender)override{m_names.close();Popup::onClose(sender);}
    static FontPopup* create(EditorUI* ui,std::optional<CapturedGlyph> glyph={},CustomizeObjectLayer* parent=nullptr,TextGameObject* anchor=nullptr){
        auto* p=new FontPopup;
        if(p->init(ui,std::move(glyph),parent,anchor)){p->autorelease();return p;}
        delete p;return nullptr;
    }
};
}
namespace {
constexpr char kFontButtonId[]="lenzip.custom-font/font-button";
constexpr char kCustomTabId[]="lenzip.custom-font/custom-tab";
constexpr char kCustomPanelId[]="lenzip.custom-font/custom-panel";

CCPoint worldPosition(CCNode* node){
    return node->getParent()->convertToWorldSpace(node->getPosition());
}

// Use the existing ButtonSprite geometry, with the game's own nine-slice textures.
ButtonSprite* matchingButton(CCMenuItemSpriteExtra* reference,char const* caption,
                             char const* font,char const* texture,float labelScale){
    if(!reference)return nullptr;
    auto* image=reference->getNormalImage();
    if(!image)return nullptr;
    auto size=image->getContentSize();
    if(size.width<=0.f||size.height<=0.f)return nullptr;
    auto* sprite=ButtonSprite::create(caption,static_cast<int>(std::round(size.width)),0,
                                     labelScale,true,font,texture,size.height);
    if(!sprite)return nullptr;
    sprite->setContentSize(size);
    if(sprite->m_bgSprite){
        sprite->m_bgSprite->setContentSize(size);
        sprite->m_bgSprite->setPosition(size/2.f);
    }
    if(sprite->m_label){
        sprite->m_label->setScale(labelScale);
        sprite->m_label->setPosition(size/2.f);
    }
    sprite->setScaleX(image->getScaleX());
    sprite->setScaleY(image->getScaleY());
    return sprite;
}

void hideNodes(CCArray* nodes){
    if(!nodes)return;
    for(auto* n:CCArrayExt<CCNode*>(nodes))if(n)n->setVisible(false);
}
}
class BatchAssignPopup : public Popup {
    std::vector<BatchGlyph> m_batch;
    GlyphPreviewPane* m_preview=nullptr;
    TextInput* m_font=nullptr;
    FontNameController m_names;
    CCLabelBMFont* m_status=nullptr;
    CCLabelBMFont* m_letter=nullptr;
    CCLabelBMFont* m_index=nullptr;
    size_t m_current=0;
    bool m_lower=false;
    char letter(size_t i) const{return char((m_lower?'a':'A')+i);}
    void arrow(bool next,CCPoint pos,SEL_MenuHandler handler){
        auto* sprite=CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        if(!sprite)return;
        sprite->setFlipX(next);
        auto* button=CCMenuItemSpriteExtra::create(sprite,this,handler);
        if(!button)return;
        button->setScale(.65f);button->m_baseScale=.65f;
        button->setPosition(pos);m_buttonMenu->addChild(button);
    }
    void refreshFont(){
        auto fonts=loadFonts();auto it=fonts.find(m_names.name());
        auto status=it==fonts.end()?std::string("0 characters"):characterCount(glyphCount(it->second));
        m_status->setString(status.c_str());m_status->limitLabelWidth(220,.36f,.27f);
    }
    void cycleFont(int delta){m_names.cycle(delta);}
    void prevFont(CCObject*){cycleFont(-1);}
    void nextFont(CCObject*){cycleFont(1);}
    void updateBatchReference(){
        auto fonts=loadFonts();auto it=fonts.find(m_names.name());
        FontReference ref=it==fonts.end()?FontReference{}:fontReference(it->second);
        bool fromBatch=false;
        if(!m_lower||!ref.character){
            ref={letter(0),m_batch.front().glyph.height,m_batch.front().glyph.vertical};fromBatch=true;
        }else if(it!=fonts.end()&&!it->second.caseSensitive&&it->second.contains('a')&&!it->second.contains('A')){
            auto const& A=it->second.at('a');ref={'A',A.height,A.vertical};
        }else if(ref.character>='a'&&size_t(ref.character-'a')<m_batch.size()){
            auto const& g=m_batch[size_t(ref.character-'a')].glyph;
            ref={ref.character,g.height,g.vertical};fromBatch=true;
        }
        m_preview->setReference(ref,fromBatch&&ref.character==letter(m_current));
    }
    void showGlyph(){
        auto& g=m_batch[m_current];
        m_letter->setString(std::string(1,letter(m_current)).c_str());
        m_index->setString(fmt::format("{} / {}  ({}-{})",m_current+1,m_batch.size(),letter(0),letter(m_batch.size()-1)).c_str());
        updateBatchReference();
        m_preview->setRaster(g.raster,g.glyph.vertical,g.glyph.leftMargin,g.glyph.rightMargin);
    }
    void prevGlyph(CCObject*){m_current=(m_current+m_batch.size()-1)%m_batch.size();showGlyph();}
    void nextGlyph(CCObject*){m_current=(m_current+1)%m_batch.size();showGlyph();}
    void commit(std::string const& name){
        auto fonts=loadFonts();
        auto& font=fonts[name];
        std::vector<Glyph> glyphs;
        for(auto const& g:m_batch)glyphs.push_back(g.glyph);
        auto result=applyBatch(font,glyphs,m_lower);
        if(!result){message("Invalid batch. No characters saved.");return;}
        font=std::move(*result);
        saveFonts(fonts);Mod::get()->setSavedValue("last-font",name);
        Notification::create(fmt::format("{} characters saved",m_batch.size()),NotificationIcon::Success)->show();
        m_font->unfocus();onClose(nullptr);
    }
    void save(CCObject*){
        if(!m_names.ready()){if(m_names.name().empty())message("Select New Font and enter a name.");return;}
        auto name=m_names.name();
        if(name.find_first_not_of(" ")==std::string::npos){message("Enter a font name.");return;}
        m_font->unfocus();
        auto fonts=loadFonts();auto it=fonts.find(name);
        size_t replacements=0;bool enableCase=false;
        if(it!=fonts.end()){
            auto const& font=it->second;enableCase=m_lower&&!font.caseSensitive;
            for(size_t i=0;i<m_batch.size();++i){
                char ch=letter(i);
                if(enableCase?font.contains(ch):findGlyph(font,ch)!=font.end())++replacements;
            }
        }
        if(replacements||enableCase){
            std::string warning;
            if(enableCase)warning="Enable case sensitivity for this font? Uppercase and lowercase will become separate characters.";
            if(replacements){
                if(!warning.empty())warning+="\n\n";
                warning+=fmt::format("Replace {} existing character(s)?",replacements);
            }
            Ref<BatchAssignPopup> self=this;
            createQuickPopup("Save Batch",warning,"Cancel","Save",[self,name](auto*,bool yes){if(yes)self->commit(name);});
            return;
        }
        commit(name);
    }
    bool init(std::vector<BatchGlyph> batch,bool lower){
        if(batch.size()<2||batch.size()>26||!Popup::init(250,194))return false;
        m_batch=std::move(batch);m_lower=lower;
        setTitle(lower?"Assign Lowercase":"Assign Uppercase");
        m_font=TextInput::create(140,"Font name");
        if(!m_font)return false;
        m_font->setMaxCharCount(40);m_font->setPosition({125,132});m_mainLayer->addChild(m_font);
        auto fonts=loadFonts();auto last=Mod::get()->getSavedValue<std::string>("last-font");
        if(fonts.contains(last))m_font->setString(last);
        else if(!fonts.empty())m_font->setString(fonts.begin()->first);
        arrow(false,{33,132},menu_selector(BatchAssignPopup::prevFont));
        arrow(true,{217,132},menu_selector(BatchAssignPopup::nextFont));
        m_status=CCLabelBMFont::create("","bigFont.fnt");
        m_status->setPosition({125,156});knobFontFillOnly(m_status);m_status->setColor({119,59,30});m_mainLayer->addChild(m_status);
        m_index=CCLabelBMFont::create("","bigFont.fnt");
        m_index->setScale(.40f);m_index->setPosition({125,57});m_mainLayer->addChild(m_index);
        m_letter=CCLabelBMFont::create("A","bigFont.fnt");
        m_letter->setScale(.9f);m_letter->setPosition({125,90});m_mainLayer->addChild(m_letter);
        arrow(false,{70,90},menu_selector(BatchAssignPopup::prevGlyph));
        arrow(true,{180,90},menu_selector(BatchAssignPopup::nextGlyph));
        auto* sprite=ButtonSprite::create("Save All");
        auto* button=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(BatchAssignPopup::save));
        button->setScale(.75f);button->m_baseScale=.75f;button->setPosition({125,25});m_buttonMenu->addChild(button);
        m_preview=GlyphPreviewPane::create();
        if(!m_preview)return false;
        auto win=CCDirector::get()->getWinSize();
        auto scale=std::min({1.f,(win.width-24.f)/460.f,(win.height-24.f)/194.f});
        m_mainLayer->setScale(scale);m_mainLayer->setPosition({win.width*.5f+105.f*scale,win.height*.5f});
        m_preview->setPosition({-210,0});m_mainLayer->addChild(m_preview);m_mainLayer->setLayout(nullptr);
        m_bgSprite->setContentSize({460,194});m_bgSprite->setPosition({20,97});
        m_closeBtn->setPosition({-207,191});
        m_preview->setAdjustmentCallback([this](double v,double l,double r){
            auto& glyph=m_batch[m_current].glyph;glyph.vertical=v;glyph.leftMargin=l;glyph.rightMargin=r;
        });
        m_names.bind(this,m_font,[this]{refreshFont();showGlyph();});
        refreshFont();showGlyph();return true;
    }
public:
    void onClose(CCObject* sender)override{m_names.close();Popup::onClose(sender);}
    static BatchAssignPopup* create(std::vector<BatchGlyph> batch,bool lower){
        auto* p=new BatchAssignPopup;
        if(p->init(std::move(batch),lower)){p->autorelease();return p;}
        delete p;return nullptr;
    }
};
class BatchChoicePopup : public Popup {
    EditorUI* m_ui=nullptr;
    void addChoice(char const* text,CCPoint pos,SEL_MenuHandler handler){
        auto* sprite=ButtonSprite::create(text);
        auto* button=CCMenuItemSpriteExtra::create(sprite,this,handler);
        button->setScale(.72f);button->m_baseScale=.72f;button->setPosition(pos);m_buttonMenu->addChild(button);
    }
    void batch(bool lower){
        std::string error;
        auto glyphs=captureBatch(m_ui,error);
        if(!glyphs){message(error);return;}
        if(glyphs->size()<2){message("Select at least two characters.");return;}
        auto* p=BatchAssignPopup::create(std::move(*glyphs),lower);
        if(!p){message("Could not open batch assignment.");return;}
        onClose(nullptr);p->show();
    }
    void upper(CCObject*){batch(false);}
    void lower(CCObject*){batch(true);}
    void single(CCObject*){
        auto captured=capture(m_ui);
        if(!captured){message("Select ordinary editor objects to save a character.");return;}
        auto* p=FontPopup::create(m_ui,std::move(captured));
        if(!p)return;
        onClose(nullptr);p->show();
    }
    bool init(EditorUI* ui,size_t count,bool allLinked){
        if(!Popup::init(270,150))return false;
        m_ui=ui;setTitle("Assign Characters");
        auto* label=CCLabelBMFont::create(fmt::format("{} characters detected",count).c_str(),"bigFont.fnt");
        label->setScale(.43f);label->setPosition({135,106});m_mainLayer->addChild(label);
        if(!allLinked){
            label->setString("Link each character separately\nbefore batch assigning.");label->setScale(.40f);label->setPosition({135,91});
        }else{
            addChoice("Uppercase",{72,69},menu_selector(BatchChoicePopup::upper));
            addChoice("Lowercase",{198,69},menu_selector(BatchChoicePopup::lower));
        }
        addChoice("Single Character",{135,28},menu_selector(BatchChoicePopup::single));
        return true;
    }
public:
    static BatchChoicePopup* create(EditorUI* ui,size_t count,bool allLinked){
        auto* p=new BatchChoicePopup;
        if(p->init(ui,count,allLinked)){p->autorelease();return p;}
        delete p;return nullptr;
    }
};
class $modify(CustomFontEditor,EditorUI){
    CCArray* createCustomItems(){
        auto* items=EditorUI::createCustomItems();
        auto index=lenziptools::insertAfterMinus(this,items,false);
        if(index==UINT_MAX||lenziptools::hasSelector(items,lenziptools::fontSelector))return items;
        auto* minus=typeinfo_cast<CCMenuItemSpriteExtra*>(m_customTabControls->objectAtIndex(3));
        auto* sprite=lenziptools::squareSprite(minus,"CUST","FONT");
        if(!sprite)return items;
        auto* button=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(CustomFontEditor::selectFont));
        if(!button)return items;
        button->setID(lenziptools::fontSelector);
        lenziptools::matchButton(button,minus);

        items->insertObject(button,index);
        return items;
    }
    void selectFont(CCObject*){lenziptools::select(this,true);}
    void addFontToolbar(){
        auto* warp=lenziptools::warpButton(this);
        if(!warp||!warp->getParent())return;
        auto* parent=warp->getParent();
        if(parent->getChildByID(lenziptools::fontToolbar)){lenziptools::sync(this);return;}
        // Use exactly the same bounds, background and slot as Parallen.
        auto* frame=CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName("edit_warpBtn_001.png");
        if(!frame)return;
        auto size=warp->getContentSize();
        auto* sprite=CCNode::create();
        sprite->setContentSize(size);
        auto* background=NineSlice::create("GJ_button_01.png");
        if(!background)return;
        background->setContentSize(size);
        background->setPosition(size/2.f);
        sprite->addChild(background);
        // Identical pre-rendered image path to Parallen's 106x80 toolbar.
        auto* text=makeToolbarArtwork();
        if(!text)return;
        text->setScale(frame->getOriginalSize().width/text->getContentSize().width);
        text->setPosition(size/2.f);text->setID(lenziptools::fontArtworkId);sprite->addChild(text);
        // Keep the legacy label IDs as invisible compatibility nodes:
        // older Parallen builds check that these exist to enable Font Manager.
        auto* top=CCLabelBMFont::create("CUST","bigFont.fnt");
        auto* bottom=CCLabelBMFont::create("FONT","bigFont.fnt");
        if(!top||!bottom)return;
        top->setID(lenziptools::fontLabelTopId);bottom->setID(lenziptools::fontLabelBottomId);
        top->setVisible(false);bottom->setVisible(false);
        sprite->addChild(top);sprite->addChild(bottom);
        auto* item=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(CustomFontEditor::assign));
        if(!item)return;
        item->setID(lenziptools::fontToolbar);
        background->setID(lenziptools::fontBackgroundId);
        lenziptools::matchButton(item,warp);
        item->setPosition(lenziptools::toolbarSlot(warp));
        parent->addChild(item);

        lenziptools::sync(this);
    }
    bool init(LevelEditorLayer* layer){
        if(!EditorUI::init(layer))return false;
        addFontToolbar();
        return true;
    }
    void createMoveMenu(){EditorUI::createMoveMenu();addFontToolbar();}
    void toggleMode(CCObject* sender){EditorUI::toggleMode(sender);if(isRunning())lenziptools::sync(this);}
    void updateButtons(){EditorUI::updateButtons();if(isRunning())lenziptools::sync(this);}
    void selectObject(GameObject* object,bool ignoreFilter){
        EditorUI::selectObject(object,ignoreFilter);
        if(isRunning())lenziptools::syncFontAction(this,lenziptools::fontSelected(this));
    }
    void selectObjects(CCArray* objects,bool ignoreFilter){
        EditorUI::selectObjects(objects,ignoreFilter);
        if(isRunning())lenziptools::syncFontAction(this,lenziptools::fontSelected(this));
    }
    void deselectAll(){
        EditorUI::deselectAll();
        if(isRunning())lenziptools::syncFontAction(this,lenziptools::fontSelected(this));
    }
    void deselectObject(GameObject* object){
        EditorUI::deselectObject(object);
        if(isRunning())lenziptools::syncFontAction(this,lenziptools::fontSelected(this));
    }
    void assign(CCObject*){
        if(!lenziptools::fontSelected(this))return;
        if(!lenziptools::hasSelectedObjects(this)){if(auto* popup=FontPopup::create(this))popup->show();return;}
        auto* selected=getSelectedObjects();
        if(!selected || !selected->count())return;
        std::vector<int> links;
        for(auto* obj:CCArrayExt<GameObject*>(selected)){
            if(!obj||typeinfo_cast<TextGameObject*>(obj)){message("Select ordinary editor objects to save a character.");return;}
            links.push_back(obj->m_linkedGroup);
        }
        auto clusters=clusterSelection(links);
        if(clusters.size()>1){
            if(auto* popup=BatchChoicePopup::create(this,clusters.size(),batchLinksValid(links)))popup->show();
            return;
        }
        auto g=capture(this);
        if(!g){message("Select ordinary editor objects to save a character.");return;}
        if(auto* popup=FontPopup::create(this,std::move(g)))popup->show();
    }
};
class $modify(CustomFontText,CustomizeObjectLayer){
    struct Fields{
        bool active=false;
        std::vector<std::pair<Ref<CCNode>,bool>> nativeVisibility;

        CCMenuItemSpriteExtra* tab=nullptr;
        CCNode* panel=nullptr;
        TextInput* font=nullptr;
        TextInput* text=nullptr;
        int gap=5;
        CCSize tabSize{};
        float tabLabelScale=.8f,tabLabelYOffset=0;
        float nativeKerningValue=0;
        std::string nativeKerningCaption;
        bool kerningBorrowed=false,settingKerning=false;
        Fonts fonts;
    };
    TextGameObject* anchor(){
        auto* obj=typeinfo_cast<TextGameObject*>(m_targetObject);
        if(!obj&&m_targetObjects&&m_targetObjects->count()==1)
            obj=typeinfo_cast<TextGameObject*>(m_targetObjects->objectAtIndex(0));
        return obj;
    }
    bool init(GameObject* target,CCArray* targets){
        if(!CustomizeObjectLayer::init(target,targets))return false;
        if(!anchor()||!m_buttonMenu||!m_mainLayer||!m_detailButton||!m_textButton||!m_titleLabel||!m_kerningSlider||!m_kerningLabel)return true;
        auto* reference=typeinfo_cast<ButtonSprite*>(m_detailButton->getNormalImage());
        auto labelScale=reference&&reference->m_label?reference->m_label->getScale():.8f;
        auto* sprite=matchingButton(m_detailButton,"Custom","bigFont.fnt","GJ_button_04.png",labelScale);
        if(!sprite)return true;
        // Capture the selected tab's larger natural width before creating the menu item.
        // Keep that same geometry for both backgrounds, including the hit area.
        auto compact=sprite->getContentSize();
        sprite->updateBGImage("GJ_button_03.png");
        auto large=sprite->getContentSize();
        if(sprite->m_bgSprite)large.width=std::max(large.width,sprite->m_bgSprite->getContentSize().width);
        large.width=std::max(large.width,compact.width*1.18f);
        large.height=compact.height;
        m_fields->tabSize=large;m_fields->tabLabelScale=labelScale;
        if(reference&&reference->m_label)m_fields->tabLabelYOffset=reference->m_label->getPositionY()-reference->getContentHeight()/2.f;
        sprite->updateBGImage("GJ_button_04.png");
        sizeCustomTab(sprite);
        auto* tab=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(CustomFontText::selectCustom));
        if(!tab)return true;
        tab->setID(kCustomTabId);
        lenziptools::matchButton(tab,m_detailButton);
        auto left=worldPosition(m_detailButton),right=worldPosition(m_textButton);
        tab->setPosition(m_buttonMenu->convertToNodeSpace((left+right)/2.f));
        m_buttonMenu->addChild(tab);
        m_fields->tab=tab;
        createPanel();
        return true;
    }
    void sizeCustomTab(ButtonSprite* sprite){
        auto size=m_fields->tabSize;
        sprite->setContentSize(size);
        if(sprite->m_bgSprite){sprite->m_bgSprite->setContentSize(size);sprite->m_bgSprite->setPosition(size/2.f);}
        if(sprite->m_label){sprite->m_label->setScale(m_fields->tabLabelScale);sprite->m_label->setPosition(size/2.f+CCPoint{0,m_fields->tabLabelYOffset});}
    }
    void createPanel(){
        auto& f=*m_fields.operator->();
        f.fonts=loadFonts();
        f.panel=CCNode::create();
        if(!f.panel)return;
        f.panel->setID(kCustomPanelId);
        // Reuse the native title as an anchor; the native OK button remains at the bottom.
        auto titlePos=m_mainLayer->convertToNodeSpace(worldPosition(m_titleLabel));
        f.panel->setPosition(titlePos);
        m_mainLayer->addChild(f.panel,5);
        auto* arrows=CCMenu::create();
        arrows->setPosition({0,0});
        f.panel->addChild(arrows);
        auto addArrow=[&](bool next,float x,SEL_MenuHandler handler){
            auto* sprite=CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
            if(!sprite)return;
            sprite->setFlipX(next);
            auto* btn=CCMenuItemSpriteExtra::create(sprite,this,handler);
            if(!btn)return;
            btn->setScale(.65f);btn->m_baseScale=.65f;btn->m_animationEnabled=true;
            btn->setPosition({x,-41.f});arrows->addChild(btn);
        };
        addArrow(false,-92.f,menu_selector(CustomFontText::previousFont));
        addArrow(true,92.f,menu_selector(CustomFontText::nextFont));
        f.font=TextInput::create(140.f,"Select font");
        f.font->setEnabled(false);
        f.font->setPosition({0,-41.f});
        f.panel->addChild(f.font);
        auto last=Mod::get()->getSavedValue<std::string>("last-font");
        if(f.fonts.contains(last))f.font->setString(last);
        else if(!f.fonts.empty())f.font->setString(f.fonts.begin()->first);
        f.text=TextInput::create(245.f,"Text");
        auto ink=m_textInput?m_textInput->m_placeholderColor:ccColor3B{100,160,255};
        f.text->setPlaceholderColor({ink.r,ink.g,ink.b,255});
        if(m_textInput&&m_textInput->m_placeholderScale>0.f)f.text->setPlaceholderScale(m_textInput->m_placeholderScale);
        std::string allowed;for(char c=32;c<127;++c)allowed+=c;
        f.text->setFilter(allowed);
        f.text->setMaxCharCount(150);
        if(auto* a=anchor())f.text->setString(customTextOrDefault(a->m_text));
        f.text->setPosition({0,-83.f});
        f.panel->addChild(f.text);
        // Native GD clears the exact single-letter A whenever the input gains focus.
        // Geode's TextInput hides its placeholder while focused and displays the caret.
        f.text->setFocusCallback([this](TextInput::FocusState state){
            auto& f=*m_fields.operator->();
            if(state==TextInput::FocusState::Focused&&f.active&&f.text->getString()=="A"){
                f.text->setString("");f.text->setCursorPos(0);
            }
        });
        auto* binFrame=CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName("GJ_trashBtn_001.png");
        if(binFrame){
            auto* icon=CCSprite::createWithSpriteFrame(binFrame);
            auto* clear=CCMenuItemSpriteExtra::create(icon,this,menu_selector(CustomFontText::clearCustomText));
            if(clear){
                float scale=.6f;
                if(auto* nativeIcon=lenziptools::findFrame(m_mainLayer,binFrame)){
                    auto* item=nativeIcon;
                    while(item&&!typeinfo_cast<CCMenuItemSpriteExtra*>(item))item=item->getParent();
                    if(auto* native=typeinfo_cast<CCMenuItemSpriteExtra*>(item)){
                        auto nativeWidth=native->getScaledContentSize().width;
                        if(nativeWidth>0&&icon->getContentWidth()>0)scale=nativeWidth/icon->getContentWidth();
                    }
                }
                clear->setScale(scale);clear->m_baseScale=scale;clear->m_animationEnabled=true;
                clear->setPosition({f.text->getContentWidth()/2.f+25.f,-83.f});arrows->addChild(clear);
            }
        }
        f.gap=clampKerning(Mod::get()->getSavedValue<double>("kerning",5.));
        setPanelVisible(false);
    }
    void clearCustomText(CCObject*){
        auto& f=*m_fields.operator->();
        if(f.active&&f.text){f.text->unfocus();f.text->setString("");}
    }
    void cycleFont(int delta){
        auto& f=*m_fields.operator->();
        if(f.fonts.empty()||!f.font)return;
        std::vector<std::string> names;
        for(auto const& [name,font]:f.fonts)names.push_back(name);
        auto it=std::find(names.begin(),names.end(),f.font->getString());
        int idx=it==names.end()?(delta>0?-1:0):int(it-names.begin());
        idx=(idx+delta+int(names.size()))%int(names.size());
        f.font->setString(names[idx]);
    }
    void previousFont(CCObject*){cycleFont(-1);}
    void nextFont(CCObject*){cycleFont(1);}
    void setPanelVisible(bool visible){
        auto& f=*m_fields.operator->();
        if(f.panel)f.panel->setVisible(visible);
        if(f.text){if(!visible)f.text->unfocus();f.text->setEnabled(visible);}

    }
    void setTabTexture(CCMenuItemSpriteExtra* button,bool selected){
        if(!button)return;
        if(auto* sprite=typeinfo_cast<ButtonSprite*>(button->getNormalImage())){
            sprite->updateBGImage(selected?"GJ_button_03.png":"GJ_button_04.png");
            if(button==m_fields->tab)sizeCustomTab(sprite);
        }
    }
    void updateCustomKerningLabel(){
        if(m_kerningLabel)m_kerningLabel->setString(fmt::format("Kerning: {}",m_fields->gap).c_str());
    }
    void borrowNativeKerning(){
        auto& f=*m_fields.operator->();
        if(f.kerningBorrowed||!m_kerningSlider||!m_kerningLabel)return;
        f.nativeKerningValue=m_kerningSlider->getValue();
        f.nativeKerningCaption=m_kerningLabel->getString();
        f.kerningBorrowed=true;f.settingKerning=true;
        m_kerningSlider->setValue(kerningSliderValue(f.gap));
        f.settingKerning=false;
        m_kerningLabel->setVisible(true);m_kerningSlider->setVisible(true);
        updateCustomKerningLabel();
    }
    void restoreNativeKerning(){
        auto& f=*m_fields.operator->();
        if(!f.kerningBorrowed)return;
        f.settingKerning=true;
        m_kerningSlider->setValue(f.nativeKerningValue);
        m_kerningLabel->setString(f.nativeKerningCaption.c_str());
        f.settingKerning=false;f.kerningBorrowed=false;
    }
    void sliderChanged(CCObject* sender){
        auto& f=*m_fields.operator->();
        if(f.settingKerning)return;
        if(f.active&&f.kerningBorrowed){
            f.gap=kerningFromSlider(m_kerningSlider->getValue());
            updateCustomKerningLabel();
            return;
        }
        CustomizeObjectLayer::sliderChanged(sender);
    }
    void selectCustom(CCObject*){
        auto& f=*m_fields.operator->();
        if(f.active||!f.panel||!m_textButton)return;
        // Keep the native mode in a valid state: activate Text, then hide its body.
        CustomizeObjectLayer::onSelectMode(m_textButton);
        f.active=true;
        if(m_textInput)m_textInput->onClickTrackNode(false);
        f.nativeVisibility.clear();
        auto rememberAndHide=[&](CCNode* n){
            if(!n||n==m_kerningSlider||n==m_kerningLabel)return;
            for(auto const& entry:f.nativeVisibility)if(entry.first==n)return;
            f.nativeVisibility.emplace_back(n,n->isVisible());
            n->setVisible(false);
        };
        for(auto* list:{m_colorTabNodes,m_detailTabNodes,m_textTabNodes})
            if(list)for(auto* node:CCArrayExt<CCNode*>(list))rememberAndHide(node);
        if(m_textInput){
            rememberAndHide(m_textInput);
            rememberAndHide(m_textInput->m_textLabel);
            rememberAndHide(m_textInput->m_textField);
            rememberAndHide(m_textInput->m_cursor);
            rememberAndHide(m_textInput->m_textArea);
        }
        if(m_titleLabel){m_titleLabel->setVisible(true);m_titleLabel->setString("Custom Text");}
        if(m_detailButton)m_detailButton->setVisible(true);
        if(m_textButton)m_textButton->setVisible(true);
        if(f.tab)f.tab->setVisible(true);
        setTabTexture(m_detailButton,false);
        setTabTexture(m_textButton,false);
        setTabTexture(f.tab,true);
        borrowNativeKerning();
        setPanelVisible(true);
    }
    void onSelectMode(CCObject* sender){
        auto& f=*m_fields.operator->();
        if(f.active){
            restoreNativeKerning();f.active=false;setPanelVisible(false);setTabTexture(f.tab,false);
            for(auto const& [node,visible]:f.nativeVisibility)node->setVisible(visible);
            f.nativeVisibility.clear();
            if(m_titleLabel)m_titleLabel->setString("Insert Text");
            setTabTexture(m_textButton,true);
        }
        CustomizeObjectLayer::onSelectMode(sender);
    }
    void keyBackClicked(){
        if(m_fields->active){restoreNativeKerning();m_fields->active=false;setPanelVisible(false);}
        CustomizeObjectLayer::keyBackClicked();
    }
    void onClose(CCObject* sender){
        if(!m_fields->active||!sender){restoreNativeKerning();CustomizeObjectLayer::onClose(sender);return;}
        generate(sender);
    }
    void generate(CCObject* sender){
        auto& f=*m_fields.operator->();
        auto* a=anchor();
        auto* editor=LevelEditorLayer::get();
        auto* ui=editor?editor->m_editorUI:nullptr;
        if(!a||!editor||!ui||!f.font||!f.text)return;
        f.fonts=loadFonts();
        auto name=f.font->getString();
        auto it=f.fonts.find(name);
        if(it==f.fonts.end()){message("Create a custom font first.");return;}
        double gap=f.gap;
        std::string error;
        auto text=customTextOrDefault(f.text->getString());
        if(f.text->getString()!=text)f.text->setString(text);
        auto plan=layout(it->second,text,gap,error);
        if(!plan){message(error);return;}
        auto* made=generateAnchored(ui,a,*plan,gap,error);
        if(!made){message(error);return;}
        Mod::get()->setSavedValue("last-font",name);
        Mod::get()->setSavedValue("kerning",gap);
        Ref<TextGameObject> original=a;
        Ref<CCArray> objects=made;
        Ref<CustomizeObjectLayer> keepAlive=this;
        restoreNativeKerning();f.active=false;
        setPanelVisible(false);
        CustomizeObjectLayer::onClose(sender);
        ui->deselectAll();
        ui->deleteObject(original,false);
        ui->selectObjects(objects,true);
        ui->updateButtons();
    }
};







