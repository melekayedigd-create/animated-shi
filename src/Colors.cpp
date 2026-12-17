#include "Colors.hpp"
#include <cmath>

using namespace geode::prelude;

namespace colors {

namespace {

constexpr int MAX_USER_CHANNEL = 999;

bool isWhite(ccColor3B const& c) {
    return c.r == 255 && c.g == 255 && c.b == 255;
}

bool near1(float f) {
    return std::fabs(f - 1.f) < 0.001f;
}

GJEffectManager* settingsManager(LevelEditorLayer* layer) {
    if (!layer || !layer->m_levelSettings) return nullptr;
    return layer->m_levelSettings->m_effectManager;
}

// Safe lookup that never creates a channel.
ColorAction* existing(GJEffectManager* em, int ch) {
    if (!em || ch < 0 || ch > 1101) return nullptr;
    if (static_cast<size_t>(ch) >= em->m_colorActionVector.size()) return nullptr;
    return em->m_colorActionVector[ch];
}

// Anything different from a brand-new channel means someone is using it.
bool changed(ColorAction* a) {
    if (!a) return false;
    return !isWhite(a->m_fromColor) || !isWhite(a->m_toColor) ||
        !near1(a->m_fromOpacity) || !near1(a->m_toOpacity) ||
        a->m_blending || a->m_copyID != 0 || a->m_copyOpacity ||
        a->m_playerColor > 0 ||
        std::fabs(a->m_copyHSV.h) > 0.001f || !near1(a->m_copyHSV.s) || !near1(a->m_copyHSV.v);
}

void writeAction(ColorAction* a, ccColor3B col, float opacity, bool blending) {
    if (!a) return;
    a->m_color = col;
    a->m_fromColor = col;
    a->m_toColor = col;
    a->m_currentOpacity = opacity;
    a->m_fromOpacity = opacity;
    a->m_toOpacity = opacity;
    a->m_blending = blending;
    a->m_playerColor = 0;
    a->m_copyID = 0;
    a->m_copyOpacity = false;
    if (a->m_colorSprite) {
        a->m_colorSprite->m_color = col;
        a->m_colorSprite->m_opacity = opacity * 255.f;
    }
}

void markObject(GameObject* obj, std::set<int>& used) {
    if (!obj) return;
    if (obj->m_baseColor && obj->m_baseColor->m_colorID > 0) used.insert(obj->m_baseColor->m_colorID);
    if (obj->m_detailColor && obj->m_detailColor->m_colorID > 0) used.insert(obj->m_detailColor->m_colorID);
    if (auto eff = typeinfo_cast<EffectGameObject*>(obj)) {
        int id = obj->m_objectID;
        // color triggers (new + legacy) and pulse triggers can target a channel
        bool colorish = id == 899 || id == 1006 || id == 29 || id == 30 || id == 104 ||
            id == 105 || id == 221 || id == 717 || id == 718 || id == 743 || id == 744 ||
            id == 900 || id == 915;
        if (colorish) {
            int t = eff->getTargetColorIndex();
            if (t > 0) used.insert(t);
        }
        if (eff->m_copyColorID > 0) used.insert(eff->m_copyColorID);
    }
}

} // namespace

std::set<int> usedChannels(LevelEditorLayer* layer) {
    std::set<int> used;
    used.insert(0);
    auto em = settingsManager(layer);
    for (int ch = 1; ch <= MAX_USER_CHANNEL; ch++) {
        if (auto a = existing(em, ch)) {
            if (changed(a)) used.insert(ch);
            if (a->m_copyID > 0) used.insert(a->m_copyID);
        }
    }
    // the live effect manager can hold changes too
    if (layer && layer->m_effectManager && layer->m_effectManager != em) {
        for (int ch = 1; ch <= MAX_USER_CHANNEL; ch++) {
            if (auto a = existing(layer->m_effectManager, ch)) {
                if (changed(a)) used.insert(ch);
            }
        }
    }
    if (layer && layer->m_objects) {
        for (auto obj : CCArrayExt<GameObject*>(layer->m_objects)) markObject(obj, used);
    }
    return used;
}

int findMatching(LevelEditorLayer* layer, bp::ColorDef const& def, std::set<int> const& used) {
    auto em = settingsManager(layer);
    if (!em) return 0;
    for (int ch = 1; ch <= MAX_USER_CHANNEL; ch++) {
        auto a = existing(em, ch);
        if (!a || !changed(a)) continue;
        if (a->m_copyID != 0 || a->m_playerColor > 0 || a->m_copyOpacity) continue;
        if (a->m_fromColor.r == def.r && a->m_fromColor.g == def.g && a->m_fromColor.b == def.b &&
            std::fabs(a->m_fromOpacity - def.opacity) < 0.01f && a->m_blending == def.blending) {
            return ch;
        }
    }
    return 0;
}

int findFree(std::set<int> const& used) {
    for (int ch = 1; ch <= MAX_USER_CHANNEL; ch++) {
        if (!used.contains(ch)) return ch;
    }
    return 0;
}

Backup apply(LevelEditorLayer* layer, int channel, bp::ColorDef const& def) {
    Backup b;
    b.channel = channel;
    auto em = settingsManager(layer);
    if (auto a = existing(em, channel)) {
        b.color = a->m_fromColor;
        b.opacity = a->m_fromOpacity;
        b.blending = a->m_blending;
    }
    ccColor3B col{def.r, def.g, def.b};
    if (em) writeAction(em->getColorAction(channel), col, def.opacity, def.blending);
    if (layer && layer->m_effectManager && layer->m_effectManager != em) {
        writeAction(layer->m_effectManager->getColorAction(channel), col, def.opacity, def.blending);
    }
    return b;
}

void restore(LevelEditorLayer* layer, Backup const& b) {
    auto em = settingsManager(layer);
    if (auto a = existing(em, b.channel)) writeAction(a, b.color, b.opacity, b.blending);
    if (layer && layer->m_effectManager && layer->m_effectManager != em) {
        if (auto a = existing(layer->m_effectManager, b.channel)) writeAction(a, b.color, b.opacity, b.blending);
    }
}

bool read(LevelEditorLayer* layer, int channel, bp::ColorDef& out) {
    auto a = existing(settingsManager(layer), channel);
    if (!a) return false;
    out.r = a->m_fromColor.r;
    out.g = a->m_fromColor.g;
    out.b = a->m_fromColor.b;
    out.opacity = a->m_fromOpacity;
    out.blending = a->m_blending;
    return true;
}

std::set<int> usedGroups(LevelEditorLayer* layer) {
    std::set<int> used;
    used.insert(0);
    if (!layer || !layer->m_objects) return used;
    for (auto obj : CCArrayExt<GameObject*>(layer->m_objects)) {
        if (!obj) continue;
        if (obj->m_groups) {
            int n = std::min<int>(obj->m_groupCount, 10);
            for (int i = 0; i < n; i++) if ((*obj->m_groups)[i] > 0) used.insert((*obj->m_groups)[i]);
        }
        if (auto eff = typeinfo_cast<EffectGameObject*>(obj)) {
            if (eff->m_targetGroupID > 0) used.insert(eff->m_targetGroupID);
            if (eff->m_centerGroupID > 0) used.insert(eff->m_centerGroupID);
        }
    }
    return used;
}

} // namespace colors
