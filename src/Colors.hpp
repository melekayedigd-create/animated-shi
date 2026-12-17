#pragma once
#include <Geode/Geode.hpp>
#include <set>
#include "Blueprint.hpp"

// Color channel helpers. A channel counts as "used" (never touched by the mod) if:
//  - its color, opacity, blending, copy or player-color setting was changed
//    (so a channel with only a changed opacity is NOT free), or
//  - any object in the level uses it as main or detail color, or
//  - any trigger targets it or copies from it.
namespace colors {

struct Backup {
    int channel = 0;
    cocos2d::ccColor3B color{255, 255, 255};
    float opacity = 1.f;
    bool blending = false;
};

std::set<int> usedChannels(LevelEditorLayer* layer);

// Existing channel with exactly this color/opacity/blending, or 0.
int findMatching(LevelEditorLayer* layer, bp::ColorDef const& def, std::set<int> const& used);

// First channel 1..999 not in `used`, or 0 when everything is taken.
int findFree(std::set<int> const& used);

// Writes the color into the channel and returns what was there before.
Backup apply(LevelEditorLayer* layer, int channel, bp::ColorDef const& def);

void restore(LevelEditorLayer* layer, Backup const& b);

// Reads a channel (for exporting). Returns false if the channel is not set.
bool read(LevelEditorLayer* layer, int channel, bp::ColorDef& out);

// Group IDs already used in the level: on any object, or targeted by any trigger.
std::set<int> usedGroups(LevelEditorLayer* layer);

} // namespace colors
