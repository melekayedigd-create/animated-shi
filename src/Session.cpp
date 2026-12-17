#include "Session.hpp"

#include <Geode/ui/NineSlice.hpp>
#include <Geode/ui/Notification.hpp>
#include <Geode/utils/base64.hpp>

#include <algorithm>
#include <cmath>

namespace {

BuildSession* s_current = nullptr;
LevelEditorLayer* s_historyOwner = nullptr;

constexpr float STEPS[] = {0.5f, 1.f, 5.f};
constexpr char const* STEP_NAMES[] = {"Step 1/2", "Step 1", "Step 5"};
constexpr int SPEED_PER_TICK[] = {0, 150, 30, 5};
constexpr char const* SPEED_NAMES[] = {"Instant", "Fast", "Slow", "Cinematic"};
constexpr size_t GHOST_LIMIT = 3000;
constexpr float PANEL_W = 330.f;
constexpr float BODY_H = 128.f;
constexpr float BAR_H = 30.f;

CCMenuItemSpriteExtra* button(char const* text, CCObject* target, SEL_MenuHandler sel,
                              float scale = 0.45f, char const* tex = "GJ_button_04.png",
                              ButtonSprite** outSpr = nullptr) {
    auto spr = ButtonSprite::create(text, "bigFont.fnt", tex, scale);
    if (outSpr) *outSpr = spr;
    return CCMenuItemSpriteExtra::create(spr, target, sel);
}

std::string fnum(float f) {
    auto s = fmt::format("{:.3f}", f);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

// a menu with one invisible item covering `size`, so taps on the panel
// background don't fall through and place objects in the editor
CCMenu* blocker(CCObject* target, SEL_MenuHandler sel, CCSize size, CCPoint center) {
    auto item = CCMenuItem::create(target, sel);
    item->setContentSize(size);
    item->setAnchorPoint({0.5f, 0.5f});
    item->setPosition(center);
    auto menu = CCMenu::create();
    menu->setPosition({0, 0});
    menu->addChild(item);
    return menu;
}

} // namespace

// ------------------------------------------------------------------ history

std::vector<BuildRecord>& History::builds() {
    static std::vector<BuildRecord> s;
    auto layer = LevelEditorLayer::get();
    if (layer != s_historyOwner) {
        s.clear();
        s_historyOwner = layer;
    }
    return s;
}

void History::clear() {
    builds().clear();
    s_historyOwner = LevelEditorLayer::get();
}

bool History::undoLast(std::string& message) {
    auto layer = LevelEditorLayer::get();
    auto& list = builds();
    if (!layer || list.empty()) {
        message = "Nothing to undo.";
        return false;
    }
    auto rec = std::move(list.back());
    list.pop_back();

    if (layer->m_editorUI) layer->m_editorUI->deselectAll();
    int removed = 0;
    if (rec.objects) {
        for (auto obj : CCArrayExt<GameObject*>(rec.objects.data())) {
            if (layer->m_objects && layer->m_objects->containsObject(obj)) {
                layer->removeObject(obj, true);
                removed++;
            }
        }
    }
    for (auto it = rec.channels.rbegin(); it != rec.channels.rend(); ++it) {
        colors::restore(layer, *it);
    }
    if (layer->m_editorUI) layer->m_editorUI->updateObjectInfoLabel();
    message = fmt::format("Undid \"{}\": removed {} objects.", rec.name, removed);
    return true;
}

// ------------------------------------------------------------------ session

BuildSession* BuildSession::current() {
    return s_current;
}

bool BuildSession::start(bp::Blueprint&& blueprint) {
    auto layer = LevelEditorLayer::get();
    if (!layer || !layer->m_editorUI) return false;
    if (s_current) s_current->close();
    auto s = new BuildSession();
    if (s->init(std::move(blueprint))) {
        s->autorelease();
        layer->m_editorUI->addChild(s, 1000);
        s_current = s;
        return true;
    }
    delete s;
    return false;
}

BuildSession::~BuildSession() {
    if (s_current == this) s_current = nullptr;
    if (m_ghost) m_ghost->removeFromParent();
}

bool BuildSession::init(bp::Blueprint&& blueprint) {
    if (!CCNode::init()) return false;
    m_layer = LevelEditorLayer::get();
    m_bp = std::move(blueprint);
    m_var = m_bp.variation.amount;
    m_seed = static_cast<uint32_t>(std::random_device{}());
    m_partOn.clear();
    for (auto const& p : m_bp.parts) m_partOn.push_back(p.on);

    // start in the middle of what the editor is showing
    auto win = CCDirector::get()->getWinSize();
    CCPoint view = m_layer->m_objectLayer->convertToNodeSpace(CCPoint{win.width / 2, win.height / 2});
    float cx = (m_bp.minX + m_bp.maxX) / 2, cy = (m_bp.minY + m_bp.maxY) / 2;
    m_origin.x = std::round((view.x - cx) / bp::UNIT) * bp::UNIT;
    m_origin.y = std::round((view.y - cy) / bp::UNIT) * bp::UNIT;
    if (m_bp.anchor == "ground") m_origin.y = 90.f;

    m_ghost = CCNode::create();
    m_layer->m_objectLayer->addChild(m_ghost, 99999);

    buildPanel();
    rebuildGhost();
    this->schedule(schedule_selector(BuildSession::tick));
    return true;
}

void BuildSession::buildPanel() {
    auto win = CCDirector::get()->getWinSize();
    m_panel = CCNode::create();
    m_panel->setPosition({win.width / 2 - PANEL_W / 2, win.height - BODY_H - BAR_H - 8});
    this->addChild(m_panel);

    // ---- bottom bar (always visible)
    auto barBg = NineSlice::create("square02_small.png");
    barBg->setContentSize({PANEL_W, BAR_H});
    barBg->setOpacity(190);
    barBg->setAnchorPoint({0, 0});
    m_panel->addChild(barBg);

    m_buildMenu = CCMenu::create();
    m_buildMenu->setPosition({0, 0});
    auto speed = button(SPEED_NAMES[m_speedIdx], this, menu_selector(BuildSession::onSpeed), 0.4f,
                        "GJ_button_05.png", &m_speedSpr);
    speed->setPosition({55, BAR_H / 2});
    auto build = button("BUILD", this, menu_selector(BuildSession::onBuild), 0.5f, "GJ_button_01.png");
    build->setPosition({150, BAR_H / 2});
    auto cancel = button("Cancel", this, menu_selector(BuildSession::onCancel), 0.4f, "GJ_button_06.png");
    cancel->setPosition({235, BAR_H / 2});
    auto collapse = button("Hide", this, menu_selector(BuildSession::onCollapse), 0.35f,
                           "GJ_button_04.png", &m_collapseSpr);
    collapse->setPosition({298, BAR_H / 2});
    m_buildMenu->addChild(speed);
    m_buildMenu->addChild(build);
    m_buildMenu->addChild(cancel);
    m_buildMenu->addChild(collapse);
    m_panel->addChild(m_buildMenu, 2);

    // progress shown while building
    m_progressMenu = CCMenu::create();
    m_progressMenu->setPosition({0, 0});
    m_progress = CCLabelBMFont::create("Building...", "bigFont.fnt");
    m_progress->setScale(0.35f);
    m_progress->setPosition({110, BAR_H / 2});
    m_panel->addChild(m_progress, 2);
    auto finish = button("Finish now", this, menu_selector(BuildSession::onFinishNow), 0.4f, "GJ_button_01.png");
    finish->setPosition({260, BAR_H / 2});
    m_progressMenu->addChild(finish);
    m_panel->addChild(m_progressMenu, 2);
    m_progress->setVisible(false);
    m_progressMenu->setVisible(false);
    m_progressMenu->setEnabled(false);

    // ---- body
    m_body = CCNode::create();
    m_body->setPosition({0, BAR_H});
    m_panel->addChild(m_body);

    auto bg = NineSlice::create("square02_small.png");
    bg->setContentSize({PANEL_W, BODY_H});
    bg->setOpacity(170);
    bg->setAnchorPoint({0, 0});
    m_body->addChild(bg);

    m_title = CCLabelBMFont::create("", "goldFont.fnt");
    m_title->setPosition({PANEL_W / 2, BODY_H - 12});
    m_body->addChild(m_title, 2);
    m_info = CCLabelBMFont::create("", "chatFont.fnt");
    m_info->setPosition({PANEL_W / 2, BODY_H - 28});
    m_info->setScale(0.55f);
    m_body->addChild(m_info, 2);

    auto menu = CCMenu::create();
    menu->setPosition({0, 0});
    m_body->addChild(menu, 2);

    // move row
    float y = BODY_H - 50;
    struct Dir { char const* t; int tag; };
    Dir dirs[] = {{"<", 0}, {"^", 1}, {"v", 2}, {">", 3}};
    float x = 22;
    for (auto& d : dirs) {
        auto b = button(d.t, this, menu_selector(BuildSession::onMove), 0.5f);
        b->setTag(d.tag);
        b->setPosition({x, y});
        menu->addChild(b);
        x += 30;
    }
    auto step = button(STEP_NAMES[m_stepIdx], this, menu_selector(BuildSession::onStep), 0.35f,
                       "GJ_button_05.png", &m_stepSpr);
    step->setPosition({x + 22, y});
    menu->addChild(step);
    auto here = button("Here", this, menu_selector(BuildSession::onHere), 0.35f);
    here->setPosition({x + 82, y});
    menu->addChild(here);
    auto flip = button("Flip", this, menu_selector(BuildSession::onFlip), 0.35f);
    flip->setPosition({x + 128, y});
    menu->addChild(flip);
    auto minus = button("-", this, menu_selector(BuildSession::onScale), 0.5f);
    minus->setTag(-1);
    minus->setPosition({x + 168, y});
    menu->addChild(minus);
    auto plus = button("+", this, menu_selector(BuildSession::onScale), 0.5f);
    plus->setTag(1);
    plus->setPosition({x + 196, y});
    menu->addChild(plus);

    // variation row
    y = BODY_H - 78;
    m_varLabel = CCLabelBMFont::create("", "bigFont.fnt");
    m_varLabel->setScale(0.3f);
    m_varLabel->setPosition({48, y});
    m_body->addChild(m_varLabel, 2);
    m_slider = Slider::create(this, menu_selector(BuildSession::onVarSlider), 0.55f);
    m_slider->setPosition({158, y});
    m_slider->setValue(m_var);
    m_body->addChild(m_slider, 2);
    auto reroll = button("Reroll", this, menu_selector(BuildSession::onReroll), 0.32f);
    reroll->setPosition({258, y});
    menu->addChild(reroll);
    auto ref = button(m_bp.reference ? "Ref ON" : "No ref", this, menu_selector(BuildSession::onRef), 0.32f,
                      "GJ_button_05.png", &m_refSpr);
    ref->setPosition({303, y});
    menu->addChild(ref);

    // parts row
    y = BODY_H - 106;
    size_t shown = std::min<size_t>(m_bp.parts.size(), 5);
    float slot = PANEL_W / std::max<size_t>(shown, 1);
    for (size_t i = 0; i < shown; i++) {
        auto name = m_bp.parts[i].name.substr(0, 10);
        ButtonSprite* spr = nullptr;
        auto b = button(name.c_str(), this, menu_selector(BuildSession::onPart), 0.3f,
                        m_partOn[i] ? "GJ_button_01.png" : "GJ_button_04.png", &spr);
        b->setTag(static_cast<int>(i));
        b->setPosition({slot * (i + 0.5f), y});
        menu->addChild(b);
        m_partSprites.push_back(spr);
    }

    // blockers last, so the buttons get touches first
    m_body->addChild(blocker(this, menu_selector(BuildSession::onNothing), {PANEL_W, BODY_H},
                             {PANEL_W / 2, BODY_H / 2}), 1);
    m_panel->addChild(blocker(this, menu_selector(BuildSession::onNothing), {PANEL_W, BAR_H},
                              {PANEL_W / 2, BAR_H / 2}), 1);

    refreshLabels();
}

void BuildSession::refreshLabels() {
    size_t count = 0;
    std::set<int> keys;
    for (auto const& o : m_bp.objects) {
        if (o.part < 0 || static_cast<size_t>(o.part) >= m_partOn.size() || !m_partOn[o.part]) continue;
        count++;
        if (o.mainColor >= 0) keys.insert(o.mainColor);
        if (o.detailColor >= 0) keys.insert(o.detailColor);
    }
    m_title->setString(fmt::format("{} ({} objects)", m_bp.name.substr(0, 28), count).c_str());
    m_title->limitLabelWidth(PANEL_W - 20, 0.5f, 0.2f);

    std::string info = fmt::format("{} colors   {} groups   size x{}   {}", keys.size(), m_bp.groups.size(),
                                   fnum(m_scale), m_flip ? "flipped" : "");
    if (!m_bp.warnings.empty()) info += fmt::format("   {} warning(s)", m_bp.warnings.size());
    if (!m_bp.notes.empty()) info = m_bp.notes.substr(0, 60) + "  |  " + info;
    m_info->setString(info.c_str());
    m_info->limitLabelWidth(PANEL_W - 16, 0.55f, 0.2f);

    m_varLabel->setString(fmt::format("Variation {}%", static_cast<int>(std::round(m_var * 100))).c_str());
}

std::vector<BuildSession::Inst> BuildSession::instantiate() const {
    std::vector<Inst> out;
    out.reserve(m_bp.objects.size());
    auto const& V = m_bp.variation;
    for (size_t i = 0; i < m_bp.objects.size(); i++) {
        auto const& o = m_bp.objects[i];
        if (o.part < 0 || static_cast<size_t>(o.part) >= m_partOn.size() || !m_partOn[o.part]) continue;

        // one generator per object: toggling parts doesn't reshuffle the rest
        std::mt19937 rng(m_seed * 2654435761u + static_cast<uint32_t>(i) * 40503u + 17u);
        std::uniform_real_distribution<float> U(-1.f, 1.f);

        Inst in;
        in.spec = &o;
        in.id = o.ids.size() > 1 ? o.ids[rng() % o.ids.size()] : o.ids[0];
        in.x = o.x; in.y = o.y; in.sx = o.sx; in.sy = o.sy; in.rot = o.rot;
        in.fx = o.fx; in.fy = o.fy;
        in.mainKey = o.mainColor; in.detailKey = o.detailColor;
        in.fixedMain = o.fixedMain; in.fixedDetail = o.fixedDetail;
        in.zl = o.zLayer; in.hasZ = o.hasZ; in.z = o.zOrder;

        float r1 = U(rng), r2 = U(rng), r3 = U(rng), r4 = U(rng), r5 = U(rng);
        if (o.vary && m_var > 0.f) {
            in.rot += r1 * m_var * V.rotate;
            float k = 1.f + r2 * m_var * V.scale;
            in.sx *= k;
            in.sy *= k;
            in.x += r3 * m_var * V.shift * bp::UNIT;
            in.y += r4 * m_var * V.shift * bp::UNIT;
            in.bright = r5 * m_var * V.bright;
        }

        // whole-build transform
        if (m_flip) {
            in.x = -in.x;
            in.rot = -in.rot;
            in.fx = !in.fx;
        }
        in.x = in.x * m_scale + m_origin.x;
        in.y = in.y * m_scale + m_origin.y;
        in.sx *= m_scale;
        in.sy *= m_scale;
        out.push_back(in);
    }
    return out;
}

void BuildSession::rebuildGhost() {
    if (!m_ghost) return;
    m_ghost->removeAllChildren();
    auto insts = instantiate();

    auto colorOf = [&](int key) -> ccColor3B {
        if (key < 0 || static_cast<size_t>(key) >= m_bp.colors.size()) return {255, 255, 255};
        auto const& c = m_bp.colors[key];
        return {c.r, c.g, c.b};
    };

    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    size_t drawn = 0;
    for (auto const& in : insts) {
        float hw = std::fabs(in.sx) * bp::UNIT / 2, hh = std::fabs(in.sy) * bp::UNIT / 2;
        minX = std::min(minX, in.x - hw);
        maxX = std::max(maxX, in.x + hw);
        minY = std::min(minY, in.y - hh);
        maxY = std::max(maxY, in.y + hh);
        if (drawn >= GHOST_LIMIT) continue;
        auto obj = GameObject::createWithKey(in.id);
        if (!obj) continue;
        obj->setPosition({in.x, in.y});
        obj->setRotation(in.rot);
        obj->setScaleX(in.sx * (in.fx ? -1.f : 1.f));
        obj->setScaleY(in.sy * (in.fy ? -1.f : 1.f));
        obj->setColor(colorOf(in.mainKey));
        if (obj->m_colorSprite) obj->m_colorSprite->setColor(colorOf(in.detailKey));
        obj->setOpacity(150);
        int z = in.zl * 200 + std::clamp(in.hasZ ? in.z : 0, -99, 99);
        m_ghost->addChild(obj, z);
        drawn++;
    }

    // outline of the whole build + origin cross
    if (!insts.empty()) {
        auto box = CCDrawNode::create();
        CCPoint pts[4] = {{minX, minY}, {maxX, minY}, {maxX, maxY}, {minX, maxY}};
        box->drawPolygon(pts, 4, {1.f, 0.f, 1.f, 0.06f}, 1.5f, {1.f, 0.3f, 1.f, 0.9f});
        box->drawSegment({m_origin.x - 10, m_origin.y}, {m_origin.x + 10, m_origin.y}, 1.f, {0.f, 1.f, 1.f, 1.f});
        box->drawSegment({m_origin.x, m_origin.y - 10}, {m_origin.x, m_origin.y + 10}, 1.f, {0.f, 1.f, 1.f, 1.f});
        m_ghost->addChild(box, 100000);
    }

    // reference image from the blueprint, drawn behind the ghost
    if (m_bp.reference && m_showRef) {
        auto const& r = *m_bp.reference;
        auto data = base64::decode(r.pngBase64, base64::Base64Variant::Normal);
        if (data && !data.unwrap().empty()) {
            auto bytes = std::move(data).unwrap();
            auto img = new CCImage();
            if (img->initWithImageData(bytes.data(), static_cast<int>(bytes.size()))) {
                auto tex = new CCTexture2D();
                if (tex->initWithImage(img)) {
                    auto spr = CCSprite::createWithTexture(tex);
                    auto size = spr->getContentSize();
                    float w = r.w * bp::UNIT * m_scale, h = r.h * bp::UNIT * m_scale;
                    float cx = (r.x + r.w / 2) * bp::UNIT, cy = (r.y + r.h / 2) * bp::UNIT;
                    if (m_flip) cx = -cx;
                    spr->setPosition({cx * m_scale + m_origin.x, cy * m_scale + m_origin.y});
                    spr->setScaleX(w / std::max(1.f, size.width));
                    spr->setScaleY(h / std::max(1.f, size.height));
                    spr->setFlipX(m_flip);
                    spr->setOpacity(static_cast<GLubyte>(r.opacity * 255));
                    m_ghost->addChild(spr, -100000);
                }
                tex->release();
            }
            img->release();
        }
    }

    if (insts.size() > GHOST_LIMIT) {
        m_info->setString(fmt::format("Preview shows {} of {} objects (all will be built)",
                                      GHOST_LIMIT, insts.size()).c_str());
        m_info->limitLabelWidth(PANEL_W - 16, 0.55f, 0.2f);
    }
}

void BuildSession::tick(float dt) {
    if (m_ghostDirty) {
        m_ghostTimer -= dt;
        if (m_ghostTimer <= 0) {
            m_ghostDirty = false;
            rebuildGhost();
        }
    }
    if (!m_building) return;

    size_t per = SPEED_PER_TICK[m_speedIdx];
    size_t end = per == 0 ? m_pending.size() : std::min(m_pending.size(), m_pos + per);
    if (m_pos < end) {
        std::string chunk;
        for (size_t i = m_pos; i < end; i++) chunk += m_pending[i];
        m_pos = end;
        if (auto arr = m_layer->createObjectsFromString(chunk, true, true)) {
            m_record.objects->addObjectsFromArray(arr);
        }
        m_progress->setString(fmt::format("Building {}/{}", m_pos, m_pending.size()).c_str());
    }
    if (m_pos >= m_pending.size()) finishBuild();
}

std::string BuildSession::objectString(Inst const& in, std::vector<int> const& channelOf, std::vector<int> const& groupOf) const {
    std::string s = fmt::format("1,{},2,{},3,{}", in.id, fnum(in.x), fnum(in.y));
    if (in.fx) s += ",4,1";
    if (in.fy) s += ",5,1";
    if (std::fabs(in.rot) > 0.001f) s += ",6," + fnum(in.rot);
    if (std::fabs(in.sx - 1.f) > 0.0005f) s += ",128," + fnum(in.sx);
    if (std::fabs(in.sy - 1.f) > 0.0005f) s += ",129," + fnum(in.sy);
    int main = in.mainKey >= 0 ? channelOf[in.mainKey] : in.fixedMain;
    int detail = in.detailKey >= 0 ? channelOf[in.detailKey] : in.fixedDetail;
    if (main > 0) s += fmt::format(",21,{}", main);
    if (detail > 0) s += fmt::format(",22,{}", detail);
    if (in.zl != 0) s += fmt::format(",24,{}", in.zl);
    if (in.hasZ) s += fmt::format(",25,{}", in.z);
    if (std::fabs(in.bright) > 0.004f) s += ",41,1,43,0a1a" + fnum(in.bright) + "a0a1";
    if (in.spec) {
        for (auto const& [k, v] : in.spec->extra) {
            if (k == 41 || k == 43) continue; // our brightness wins
            // trigger values that follow the build's size and flip
            if (k == 28 || k == 29 || k == 68) {
                float f = 0;
                try { f = std::stof(v); } catch (...) {}
                if (k == 28) f *= m_scale * (m_flip ? -1.f : 1.f);
                else if (k == 29) f *= m_scale;
                else if (m_flip) f = -f;
                s += fmt::format(",{},{}", k, k == 68 ? fnum(f) : fmt::format("{}", static_cast<int>(std::lround(f))));
                continue;
            }
            s += fmt::format(",{},{}", k, v);
        }
        if (!in.spec->groups.empty()) {
            std::string g;
            for (int gi : in.spec->groups) {
                if (gi < 0 || static_cast<size_t>(gi) >= groupOf.size() || groupOf[gi] <= 0) continue;
                if (!g.empty()) g += ".";
                g += std::to_string(groupOf[gi]);
            }
            if (!g.empty()) s += ",57," + g;
        }
        for (auto const& [k, gi] : in.spec->groupRefs) {
            if (gi >= 0 && static_cast<size_t>(gi) < groupOf.size()) s += fmt::format(",{},{}", k, groupOf[gi]);
        }
        for (auto const& [k, ci] : in.spec->colorRefs) {
            if (ci >= 0 && static_cast<size_t>(ci) < channelOf.size()) s += fmt::format(",{},{}", k, channelOf[ci]);
        }
    }
    s += ";";
    return s;
}

// ------------------------------------------------------------------ buttons

void BuildSession::onMove(CCObject* sender) {
    float d = STEPS[m_stepIdx] * bp::UNIT;
    switch (sender->getTag()) {
        case 0: m_origin.x -= d; break;
        case 1: m_origin.y += d; break;
        case 2: m_origin.y -= d; break;
        case 3: m_origin.x += d; break;
    }
    rebuildGhost();
}

void BuildSession::onStep(CCObject*) {
    m_stepIdx = (m_stepIdx + 1) % 3;
    m_stepSpr->setString(STEP_NAMES[m_stepIdx]);
}

void BuildSession::onHere(CCObject*) {
    auto win = CCDirector::get()->getWinSize();
    CCPoint view = m_layer->m_objectLayer->convertToNodeSpace(CCPoint{win.width / 2, win.height / 2});
    float cx = (m_bp.minX + m_bp.maxX) / 2 * m_scale * (m_flip ? -1.f : 1.f);
    float cy = (m_bp.minY + m_bp.maxY) / 2 * m_scale;
    m_origin.x = std::round((view.x - cx) / bp::UNIT) * bp::UNIT;
    m_origin.y = std::round((view.y - cy) / bp::UNIT) * bp::UNIT;
    rebuildGhost();
}

void BuildSession::onFlip(CCObject*) {
    m_flip = !m_flip;
    refreshLabels();
    rebuildGhost();
}

void BuildSession::onScale(CCObject* sender) {
    float s = m_scale + sender->getTag() * 0.25f;
    m_scale = std::clamp(s, 0.25f, 8.f);
    refreshLabels();
    rebuildGhost();
}

void BuildSession::onVarSlider(CCObject*) {
    m_var = std::clamp(m_slider->getValue(), 0.f, 1.f);
    refreshLabels();
    m_ghostDirty = true;
    m_ghostTimer = 0.12f;
}

void BuildSession::onReroll(CCObject*) {
    m_seed = static_cast<uint32_t>(std::random_device{}());
    rebuildGhost();
}

void BuildSession::onRef(CCObject*) {
    if (!m_bp.reference) return;
    m_showRef = !m_showRef;
    m_refSpr->setString(m_showRef ? "Ref ON" : "Ref OFF");
    rebuildGhost();
}

void BuildSession::onPart(CCObject* sender) {
    size_t i = static_cast<size_t>(sender->getTag());
    if (i >= m_partOn.size() || i >= m_partSprites.size()) return;
    m_partOn[i] = !m_partOn[i];
    m_partSprites[i]->updateBGImage(m_partOn[i] ? "GJ_button_01.png" : "GJ_button_04.png");
    refreshLabels();
    rebuildGhost();
}

void BuildSession::onSpeed(CCObject*) {
    m_speedIdx = (m_speedIdx + 1) % 4;
    m_speedSpr->setString(SPEED_NAMES[m_speedIdx]);
}

void BuildSession::onCollapse(CCObject*) {
    m_collapsed = !m_collapsed;
    m_body->setVisible(!m_collapsed);
    // hidden menus must not take touches
    for (auto child : CCArrayExt<CCNode*>(m_body->getChildren())) {
        if (auto menu = typeinfo_cast<CCMenu*>(child)) menu->setEnabled(!m_collapsed);
    }
    if (m_slider && m_slider->m_touchLogic) m_slider->m_touchLogic->setEnabled(!m_collapsed);
    m_collapseSpr->setString(m_collapsed ? "Show" : "Hide");
}

void BuildSession::onCancel(CCObject*) {
    close();
}

void BuildSession::onFinishNow(CCObject*) {
    m_speedIdx = 0;
}

void BuildSession::onBuild(CCObject*) {
    if (m_building) return;
    auto insts = instantiate();
    if (insts.empty()) {
        FLAlertLayer::create("Blueprint Builder", "All parts are turned off, nothing to build.", "OK")->show();
        return;
    }

    // which color keys are really used
    std::vector<bool> needed(m_bp.colors.size(), false);
    for (auto const& in : insts) {
        if (in.mainKey >= 0) needed[in.mainKey] = true;
        if (in.detailKey >= 0) needed[in.detailKey] = true;
        if (in.spec) for (auto const& [k, ci] : in.spec->colorRefs) if (ci >= 0 && static_cast<size_t>(ci) < needed.size()) needed[ci] = true;
    }

    // pick channels: reuse an identical one, otherwise a free one
    auto used = colors::usedChannels(m_layer);
    std::vector<int> channelOf(m_bp.colors.size(), 0);
    std::vector<std::pair<int, int>> toApply; // (key, channel)
    for (size_t k = 0; k < m_bp.colors.size(); k++) {
        if (!needed[k]) continue;
        int ch = m_bp.reuseColors ? colors::findMatching(m_layer, m_bp.colors[k], used) : 0;
        if (ch == 0) {
            ch = colors::findFree(used);
            if (ch == 0) {
                FLAlertLayer::create("Blueprint Builder",
                    "There are no free color channels left (1-999).", "OK")->show();
                return;
            }
            used.insert(ch);
            toApply.emplace_back(static_cast<int>(k), ch);
        }
        channelOf[k] = ch;
    }

    // give every named group a group ID that nothing in the level uses yet
    std::vector<int> groupOf(m_bp.groups.size(), 0);
    if (!m_bp.groups.empty()) {
        auto usedG = colors::usedGroups(m_layer);
        int next = 1;
        for (size_t g = 0; g < m_bp.groups.size(); g++) {
            while (next <= 9999 && usedG.contains(next)) next++;
            if (next > 9999) {
                FLAlertLayer::create("Blueprint Builder", "There are no free group IDs left (1-9999).", "OK")->show();
                return;
            }
            groupOf[g] = next;
            usedG.insert(next);
        }
    }

    m_record = BuildRecord{};
    m_record.name = m_bp.name;
    m_record.objects = CCArray::create();
    for (auto [k, ch] : toApply) {
        m_record.channels.push_back(colors::apply(m_layer, ch, m_bp.colors[k]));
    }

    m_pending.clear();
    m_pending.reserve(insts.size());
    for (auto const& in : insts) m_pending.push_back(objectString(in, channelOf, groupOf));
    m_pos = 0;
    m_building = true;

    if (m_layer->m_editorUI) m_layer->m_editorUI->deselectAll();
    if (m_ghost) m_ghost->removeAllChildren();

    // switch the panel to progress mode
    m_body->setVisible(false);
    for (auto child : CCArrayExt<CCNode*>(m_body->getChildren())) {
        if (auto menu = typeinfo_cast<CCMenu*>(child)) menu->setEnabled(false);
    }
    if (m_slider && m_slider->m_touchLogic) m_slider->m_touchLogic->setEnabled(false);
    m_buildMenu->setVisible(false);
    m_buildMenu->setEnabled(false);
    m_progress->setVisible(true);
    m_progressMenu->setVisible(true);
    m_progressMenu->setEnabled(true);
}

void BuildSession::finishBuild() {
    m_building = false;
    size_t count = m_record.objects ? m_record.objects->count() : 0;
    size_t newColors = m_record.channels.size();
    History::builds().push_back(std::move(m_record));
    if (m_layer->m_editorUI) m_layer->m_editorUI->updateObjectInfoLabel();
    Notification::create(
        fmt::format("Built {} objects, {} new colors. Undo: pause menu > Blueprint", count, newColors),
        NotificationIcon::Success, 3.f)->show();
    close();
}

void BuildSession::close() {
    if (m_ghost) {
        m_ghost->removeFromParent();
        m_ghost = nullptr;
    }
    if (s_current == this) s_current = nullptr;
    this->unscheduleAllSelectors();
    // keep this node alive until the end of the frame: close() can be called
    // from one of our own buttons or from our own scheduled tick
    this->retain();
    this->removeFromParent();
    this->autorelease();
}
