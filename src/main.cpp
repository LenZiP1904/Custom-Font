#include <Geode/Geode.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/CustomizeObjectLayer.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/TextInput.hpp>
#include "font.hpp"
#include "EditorToolSelection.hpp"

using namespace geode::prelude;
using namespace customfont;
namespace {
Fonts loadFonts(){
    auto data=Mod::get()->getSavedValue<std::string>("fonts");
    std::istringstream in(data);
    return read(in).value_or(Fonts{});
}
void saveFonts(Fonts const& fonts){
    std::ostringstream out;
    write(out,fonts);
    Mod::get()->setSavedValue("fonts",out.str());
}
void message(std::string const& msg){
    createQuickPopup("Custom Font",msg,"OK");
}
std::optional<Glyph> capture(EditorUI* ui){
    auto* selected=ui->getSelectedObjects();
    if(!selected||selected->count()==0||selected->count()>10000) return {};
    double left=0,bottom=0,right=0,top=0;bool first=true;
    for(auto* o:CCArrayExt<GameObject*>(selected)){
        if(!o||typeinfo_cast<TextGameObject*>(o)) return {};
        auto r=o->getObjectRect();
        double l=r.getMinX(),b=r.getMinY(),rr=r.getMaxX(),t=r.getMaxY();
        if(first){left=l;bottom=b;right=rr;top=t;first=false;}
        else{left=std::min(left,l);bottom=std::min(bottom,b);right=std::max(right,rr);top=std::max(top,t);}
    }
    Glyph g;
    g.width=std::max(1.,right-left);g.height=std::max(1.,top-bottom);
    for(auto* o:CCArrayExt<GameObject*>(selected)){
        auto raw=o->getSaveString(ui->m_editorLayer);
        auto normalized=shift(raw,-left,-bottom);
        if(!normalized)return {};
        g.objects.push_back(std::move(*normalized));
    }
    return g;
}
class FontPopup : public Popup {
    Fonts m_fonts;
    std::optional<Glyph> m_glyph;
    EditorUI* m_ui=nullptr;
    CustomizeObjectLayer* m_parent=nullptr;
    TextGameObject* m_anchor=nullptr;
    TextInput* m_font=nullptr;
    TextInput* m_text=nullptr;
    TextInput* m_gap=nullptr;
    CCLabelBMFont* m_status=nullptr;
    bool m_assign=false;
    void refresh(){
        auto it=m_fonts.find(m_font->getString());
        std::string status;
        if(it==m_fonts.end())status=m_assign?"New font":"Select a saved font";
        else {
            status=fmt::format("{} characters: ",it->second.size());
            for(auto const& [c,g]:it->second){if(status.size()>55){status+="...";break;}status+=c;}
        }
        m_status->setString(status.c_str());
        m_status->limitLabelWidth(284.f,.42f,.30f);
    }
    void cycle(int delta){
        if(m_fonts.empty())return;
        std::vector<std::string> names;
        for(auto const& [name,font]:m_fonts)names.push_back(name);
        auto it=std::find(names.begin(),names.end(),m_font->getString());
        int idx=it==names.end()?(delta>0?-1:0):int(it-names.begin());
        idx=(idx+delta+int(names.size()))%int(names.size());
        m_font->setString(names[idx]);refresh();
    }
    void prev(CCObject*){cycle(-1);}
    void next(CCObject*){cycle(1);}
    void addButton(char const* caption,CCPoint p,SEL_MenuHandler handler,float scale=.75f){
        auto* item=CCMenuItemSpriteExtra::create(ButtonSprite::create(caption),this,handler);
        item->setScale(scale);item->setPosition(p);m_buttonMenu->addChild(item);
    }
    bool init(EditorUI* ui,std::optional<Glyph> glyph,CustomizeObjectLayer* parent,TextGameObject* anchor){
        if(!Popup::init(310.f,190.f))return false;
        m_ui=ui;m_parent=parent;m_anchor=anchor;m_glyph=std::move(glyph);m_assign=parent==nullptr;
        m_fonts=loadFonts();
        setTitle(m_assign?(m_glyph?"Assign Character":"Manage Fonts"):"Custom Text");
        m_font=TextInput::create(190.f,m_assign?"Font name":"Select font");
        m_font->setMaxCharCount(40);m_font->setEnabled(m_assign);
        m_font->setPosition({155,145});m_mainLayer->addChild(m_font);
        auto last=Mod::get()->getSavedValue<std::string>("last-font");
        if(m_fonts.contains(last))m_font->setString(last);
        else if(!m_fonts.empty())m_font->setString(m_fonts.begin()->first);
        addButton("<",{35,145},menu_selector(FontPopup::prev));
        addButton(">",{275,145},menu_selector(FontPopup::next));
        m_status=CCLabelBMFont::create("","bigFont.fnt");m_status->setPosition({155,120});m_mainLayer->addChild(m_status);
        m_text=TextInput::create(250.f,m_assign?"Character (e.g. A)":"Enter text");
        std::string allowed; for(char c=32;c<127;++c)allowed+=c; m_text->setFilter(allowed);
        m_text->setMaxCharCount(m_assign?1:150);
        m_text->setPosition({155,88});m_mainLayer->addChild(m_text);
        if(m_assign){
            if(m_glyph)addButton("Save",{98,36},menu_selector(FontPopup::saveGlyph));
            addButton("Delete",{212,36},menu_selector(FontPopup::deleteGlyph));
        } else {
            if(anchor)m_text->setString(anchor->m_text);
            m_gap=TextInput::create(66.f,"Kerning");
            m_gap->setCommonFilter(CommonFilter::Float);
            m_gap->setString(fmt::format("{}",Mod::get()->getSavedValue<double>("kerning",5.)));
            m_gap->setPosition({113,40});m_mainLayer->addChild(m_gap);
            auto* label=CCLabelBMFont::create("Kerning","bigFont.fnt");label->setScale(.42f);label->setPosition({48,40});m_mainLayer->addChild(label);
            addButton("Generate",{232,40},menu_selector(FontPopup::generate));
        }
        m_font->setCallback([this](std::string const&) { refresh(); });
        refresh();
        return true;
    }
    void saveGlyph(CCObject*){
        if(!m_glyph)return;
        auto name=m_font->getString(), str=m_text->getString();
        if(name.empty()||str.size()!=1||str[0]<33||str[0]>126){message("Enter a font name and one printable character.");return;}
        m_fonts[name][str[0]]=*m_glyph;
        saveFonts(m_fonts);Mod::get()->setSavedValue("last-font",name);
        refresh();Notification::create("Character saved",NotificationIcon::Success)->show();
    }
    void deleteGlyph(CCObject*){
        auto name=m_font->getString(),str=m_text->getString();
        auto it=m_fonts.find(name);
        if(it==m_fonts.end()||str.size()!=1||!it->second.erase(str[0])){message("That character is not saved.");return;}
        if(it->second.empty())m_fonts.erase(it);
        saveFonts(m_fonts);refresh();
        Notification::create("Character deleted",NotificationIcon::Success)->show();
    }
    void generate(CCObject*){
        if(!m_ui||!m_parent||!m_anchor)return;
        auto name=m_font->getString();
        auto it=m_fonts.find(name);
        if(it==m_fonts.end()){message("Create a custom font first.");return;}
        double gap=0;
        auto value=m_gap->getString();
        try{size_t pos=0;gap=std::stod(value,&pos);if(pos!=value.size())throw 1;}catch(...){message("Enter a valid kerning value.");return;}
        std::string error;
        auto plan=layout(it->second,m_text->getString(),gap,error);
        if(!plan){message(error);return;}
        auto position=m_anchor->getPosition();
        double start=position.x-plan->width*.5;
        double baseline=position.y-plan->height*.5;
        std::string data;
        for(auto const& placed:plan->placements)for(auto const& object:placed.glyph->objects){
            auto converted=shift(object,start+placed.x,baseline);
            if(!converted){message("A saved object could not be read.");return;}
            data+=*converted;data+=';';
        }
        auto* editor=m_ui->m_editorLayer;
        auto* made=editor->createObjectsFromString(data,false,false);
        if(!made||made->count()!=plan->count){
            if(made)for(auto* obj:CCArrayExt<GameObject*>(made))editor->removeObject(obj,true);
            message("Could not generate every object. Original text was kept.");return;
        }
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
    static FontPopup* create(EditorUI* ui,std::optional<Glyph> glyph={},CustomizeObjectLayer* parent=nullptr,TextGameObject* anchor=nullptr){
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
class $modify(CustomFontEditor,EditorUI){
    CCArray* createCustomItems(){
        auto* items=EditorUI::createCustomItems();
        auto index=lenziptools::insertAfterMinus(this,items,false);
        if(index==UINT_MAX||lenziptools::hasSelector(items,lenziptools::fontSelector))return items;
        auto* minus=typeinfo_cast<CCMenuItemSpriteExtra*>(m_customTabControls->objectAtIndex(3));
        auto* sprite=lenziptools::squareSprite(minus,"F");
        if(!sprite)return items;
        auto* button=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(CustomFontEditor::selectFont));
        if(!button)return items;
        button->setID(lenziptools::fontSelector);
        lenziptools::matchButton(button,minus);
        lenziptools::registerSelector(this,lenziptools::fontSelector,sprite);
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
        auto* top=CCLabelBMFont::create("CUST","bigFont.fnt");
        auto* bottom=CCLabelBMFont::create("FONT","bigFont.fnt");
        if(!top||!bottom)return;
        float width=frame->getOriginalSize().width;
        // Parallen's lettering occupies a 106x80 canvas at this width.
        // Match its glyph width, line height and spacing.
        float scale=std::min(width*1.08f/std::max(top->getContentWidth(),bottom->getContentWidth()),
                             width*.38f/std::max(top->getContentHeight(),bottom->getContentHeight()));
        top->setScale(scale);bottom->setScale(scale);
        top->setPosition({size.width*.5f,size.height*.5f+width*.18f});
        bottom->setPosition({size.width*.5f,size.height*.5f-width*.18f});
        sprite->addChild(top);sprite->addChild(bottom);
        auto* item=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(CustomFontEditor::assign));
        if(!item)return;
        item->setID(lenziptools::fontToolbar);
        item->setUserObject(lenziptools::fontBackgroundRef,background);
        lenziptools::matchButton(item,warp);
        item->setPosition(lenziptools::toolbarSlot(warp));
        parent->addChild(item);
        setUserObject(lenziptools::fontToolbarRef,item);
        lenziptools::sync(this);
    }
    bool init(LevelEditorLayer* layer){
        if(!EditorUI::init(layer))return false;
        addFontToolbar();
        return true;
    }
    void createMoveMenu(){EditorUI::createMoveMenu();addFontToolbar();}
    void toggleMode(CCObject* sender){EditorUI::toggleMode(sender);lenziptools::sync(this);}
    void updateButtons(){EditorUI::updateButtons();lenziptools::sync(this);}
    void selectObject(GameObject* object,bool ignoreFilter){
        EditorUI::selectObject(object,ignoreFilter);
        lenziptools::syncFontAction(this,lenziptools::fontSelected(this));
    }
    void selectObjects(CCArray* objects,bool ignoreFilter){
        EditorUI::selectObjects(objects,ignoreFilter);
        lenziptools::syncFontAction(this,lenziptools::fontSelected(this));
    }
    void deselectAll(){
        EditorUI::deselectAll();
        lenziptools::syncFontAction(this,lenziptools::fontSelected(this));
    }
    void deselectObject(GameObject* object){
        EditorUI::deselectObject(object);
        lenziptools::syncFontAction(this,lenziptools::fontSelected(this));
    }
    void assign(CCObject*){
        if(!lenziptools::fontSelected(this) || !lenziptools::hasSelectedObjects(this))return;
        auto g=capture(this);
        auto* selected=getSelectedObjects();
        if(!selected || !selected->count())return;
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
        TextInput* gap=nullptr;
        CCLabelBMFont* status=nullptr;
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
        if(!anchor()||!m_buttonMenu||!m_mainLayer||!m_detailButton||!m_textButton||!m_titleLabel)return true;
        auto* reference=typeinfo_cast<ButtonSprite*>(m_detailButton->getNormalImage());
        auto labelScale=reference&&reference->m_label?reference->m_label->getScale():.8f;
        auto* sprite=matchingButton(m_detailButton,"Custom","bigFont.fnt","GJ_button_04.png",labelScale);
        if(!sprite)return true;
        auto* tab=CCMenuItemSpriteExtra::create(sprite,this,menu_selector(CustomFontText::selectCustom));
        if(!tab)return true;
        tab->setID(kCustomTabId);
        tab->setScale(m_detailButton->getScale());
        auto left=worldPosition(m_detailButton),right=worldPosition(m_textButton);
        tab->setPosition(m_buttonMenu->convertToNodeSpace((left+right)/2.f));
        m_buttonMenu->addChild(tab);
        m_fields->tab=tab;
        createPanel();
        return true;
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
        auto addArrow=[&](char const* caption,float x,SEL_MenuHandler handler){
            auto* sprite=ButtonSprite::create(caption,.6f);
            if(!sprite)return;
            auto* btn=CCMenuItemSpriteExtra::create(sprite,this,handler);
            if(!btn)return;
            btn->setPosition({x,-36.f});arrows->addChild(btn);
        };
        addArrow("<",-113.f,menu_selector(CustomFontText::previousFont));
        addArrow(">",113.f,menu_selector(CustomFontText::nextFont));
        f.font=TextInput::create(184.f,"Select font");
        f.font->setEnabled(false);
        f.font->setPosition({0,-36.f});
        f.panel->addChild(f.font);
        auto last=Mod::get()->getSavedValue<std::string>("last-font");
        if(f.fonts.contains(last))f.font->setString(last);
        else if(!f.fonts.empty())f.font->setString(f.fonts.begin()->first);
        f.status=CCLabelBMFont::create("","bigFont.fnt");
        f.status->setPosition({0,-57.f});
        f.panel->addChild(f.status);
        f.text=TextInput::create(245.f,"Enter text");
        std::string allowed;for(char c=32;c<127;++c)allowed+=c;
        f.text->setFilter(allowed);
        f.text->setMaxCharCount(150);
        if(auto* a=anchor())f.text->setString(a->m_text);
        f.text->setPosition({0,-83.f});
        f.panel->addChild(f.text);
        auto* kerning=CCLabelBMFont::create("Kerning","goldFont.fnt");
        kerning->setScale(.65f);
        kerning->setPosition({-47,-118.f});
        f.panel->addChild(kerning);
        f.gap=TextInput::create(85.f,"Kerning");
        f.gap->setCommonFilter(CommonFilter::Float);
        f.gap->setString(fmt::format("{}",Mod::get()->getSavedValue<double>("kerning",5.)));
        f.gap->setPosition({48,-118.f});
        f.panel->addChild(f.gap);
        refreshStatus();
        setPanelVisible(false);
    }
    void refreshStatus(){
        auto& f=*m_fields.operator->();
        if(!f.status||!f.font)return;
        auto it=f.fonts.find(f.font->getString());
        auto text=it==f.fonts.end()?std::string("Create a custom font first"):fmt::format("{} characters",it->second.size());
        f.status->setString(text.c_str());
        f.status->limitLabelWidth(245.f,.42f,.30f);
    }
    void cycleFont(int delta){
        auto& f=*m_fields.operator->();
        if(f.fonts.empty()||!f.font)return;
        std::vector<std::string> names;
        for(auto const& [name,font]:f.fonts)names.push_back(name);
        auto it=std::find(names.begin(),names.end(),f.font->getString());
        int idx=it==names.end()?(delta>0?-1:0):int(it-names.begin());
        idx=(idx+delta+int(names.size()))%int(names.size());
        f.font->setString(names[idx]);refreshStatus();
    }
    void previousFont(CCObject*){cycleFont(-1);}
    void nextFont(CCObject*){cycleFont(1);}
    void setPanelVisible(bool visible){
        auto& f=*m_fields.operator->();
        if(f.panel)f.panel->setVisible(visible);
        if(f.text){if(!visible)f.text->unfocus();f.text->setEnabled(visible);}
        if(f.gap){if(!visible)f.gap->unfocus();f.gap->setEnabled(visible);}
    }
    void setTabTexture(CCMenuItemSpriteExtra* button,bool selected){
        if(!button)return;
        if(auto* sprite=typeinfo_cast<ButtonSprite*>(button->getNormalImage()))
            sprite->updateBGImage(selected?"GJ_button_03.png":"GJ_button_04.png");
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
            if(!n)return;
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
        setPanelVisible(true);
    }
    void onSelectMode(CCObject* sender){
        auto& f=*m_fields.operator->();
        if(f.active){
            f.active=false;setPanelVisible(false);setTabTexture(f.tab,false);
            for(auto const& [node,visible]:f.nativeVisibility)node->setVisible(visible);
            f.nativeVisibility.clear();
            if(m_titleLabel)m_titleLabel->setString("Insert Text");
            setTabTexture(m_textButton,true);
        }
        CustomizeObjectLayer::onSelectMode(sender);
    }
    void keyBackClicked(){
        if(m_fields->active){m_fields->active=false;setPanelVisible(false);}
        CustomizeObjectLayer::keyBackClicked();
    }
    void onClose(CCObject* sender){
        if(!m_fields->active||!sender){CustomizeObjectLayer::onClose(sender);return;}
        generate(sender);
    }
    void generate(CCObject* sender){
        auto& f=*m_fields.operator->();
        auto* a=anchor();
        auto* editor=LevelEditorLayer::get();
        auto* ui=editor?editor->m_editorUI:nullptr;
        if(!a||!editor||!ui||!f.font||!f.text||!f.gap)return;
        auto name=f.font->getString();
        auto it=f.fonts.find(name);
        if(it==f.fonts.end()){message("Create a custom font first.");return;}
        double gap=0;
        auto value=f.gap->getString();
        try{size_t pos=0;gap=std::stod(value,&pos);if(pos!=value.size())throw 1;}
        catch(...){message("Enter a valid kerning value.");return;}
        std::string error;
        auto plan=layout(it->second,f.text->getString(),gap,error);
        if(!plan){message(error);return;}
        auto position=a->getPosition();
        double start=position.x-plan->width*.5;
        double baseline=position.y-plan->height*.5;
        std::string data;
        for(auto const& placed:plan->placements)for(auto const& object:placed.glyph->objects){
            auto converted=shift(object,start+placed.x,baseline);
            if(!converted){message("A saved object could not be read.");return;}
            data+=*converted;data+=';';
        }
        auto* made=editor->createObjectsFromString(data,false,false);
        if(!made||made->count()!=plan->count){
            if(made)for(auto* obj:CCArrayExt<GameObject*>(made))editor->removeObject(obj,true);
            message("Could not generate every object. Original text was kept.");return;
        }
        Mod::get()->setSavedValue("last-font",name);
        Mod::get()->setSavedValue("kerning",gap);
        Ref<TextGameObject> original=a;
        Ref<CCArray> objects=made;
        Ref<CustomizeObjectLayer> keepAlive=this;
        f.active=false;
        setPanelVisible(false);
        CustomizeObjectLayer::onClose(sender);
        ui->deselectAll();
        ui->deleteObject(original,false);
        ui->selectObjects(objects,true);
        ui->updateButtons();
    }
};



