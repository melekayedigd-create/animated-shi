#pragma once
#include <Geode/Geode.hpp>
#include <random>
#include "Blueprint.hpp"
#include "Colors.hpp"

using namespace geode::prelude;

// One finished build, kept so it can be undone.
struct BuildRecord {
    std::string name;
    Ref<CCArray> objects;
    std::vector<colors::Backup> channels;
};

// Undo history for the editor that is open right now.
struct History {
    static std::vector<BuildRecord>& builds();
    static void clear();
    static bool undoLast(std::string& message);
};

// The ghost preview + control panel shown in the editor while placing a blueprint.
class BuildSession : public CCNode {
public:
    static BuildSession* current();
    static bool start(bp::Blueprint&& blueprint);

    ~BuildSession() override;

private:
    struct Inst {
        int id = 1;
        float x = 0, y = 0, sx = 1, sy = 1, rot = 0;
        bool fx = false, fy = false;
        int mainKey = -1, detailKey = -1;
        int fixedMain = 0, fixedDetail = 0;
        int zl = 0;
        bool hasZ = false;
        int z = 0;
        float bright = 0;
        bp::ObjSpec const* spec = nullptr;
    };

    bool init(bp::Blueprint&& blueprint);
    void buildPanel();
    void refreshLabels();
    std::vector<Inst> instantiate() const;
    void rebuildGhost();
    void tick(float dt);
    std::string objectString(Inst const& in, std::vector<int> const& channelOf, std::vector<int> const& groupOf) const;
    void finishBuild();
    void close();

    // buttons
    void onMove(CCObject* sender);
    void onStep(CCObject*);
    void onHere(CCObject*);
    void onFlip(CCObject*);
    void onScale(CCObject* sender);
    void onVarSlider(CCObject*);
    void onReroll(CCObject*);
    void onRef(CCObject*);
    void onPart(CCObject* sender);
    void onSpeed(CCObject*);
    void onCollapse(CCObject*);
    void onBuild(CCObject*);
    void onCancel(CCObject*);
    void onFinishNow(CCObject*);
    void onNothing(CCObject*) {}

    LevelEditorLayer* m_layer = nullptr;
    bp::Blueprint m_bp;

    CCPoint m_origin;
    float m_scale = 1.f;
    bool m_flip = false;
    float m_var = 0.f;
    uint32_t m_seed = 1;
    std::vector<bool> m_partOn;
    int m_stepIdx = 1;
    int m_speedIdx = 2;
    bool m_showRef = true;
    bool m_collapsed = false;
    bool m_ghostDirty = false;
    float m_ghostTimer = 0.f;

    Ref<CCNode> m_ghost;
    CCNode* m_panel = nullptr;
    CCNode* m_body = nullptr;
    CCLabelBMFont* m_title = nullptr;
    CCLabelBMFont* m_info = nullptr;
    CCLabelBMFont* m_varLabel = nullptr;
    ButtonSprite* m_stepSpr = nullptr;
    ButtonSprite* m_speedSpr = nullptr;
    ButtonSprite* m_refSpr = nullptr;
    ButtonSprite* m_collapseSpr = nullptr;
    Slider* m_slider = nullptr;
    std::vector<ButtonSprite*> m_partSprites;
    CCMenu* m_buildMenu = nullptr;
    CCMenu* m_progressMenu = nullptr;
    CCLabelBMFont* m_progress = nullptr;

    // building
    bool m_building = false;
    std::vector<std::string> m_pending;
    size_t m_pos = 0;
    BuildRecord m_record;
};
