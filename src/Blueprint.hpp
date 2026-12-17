#pragma once
// Blueprint (.gdbp) model + parser. No GD / cocos code in here, so it can be
// tested on its own.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace bp {

constexpr float UNIT = 30.f; // GD units per block

struct ColorDef {
    std::string key;
    uint8_t r = 255, g = 255, b = 255;
    float opacity = 1.f;
    bool blending = false;
};

// One object, already compiled from a primitive.
// Positions are in GD units, relative to the blueprint origin (0,0).
struct ObjSpec {
    std::vector<int> ids;          // more than one = pick one at random
    float x = 0, y = 0;
    float sx = 1, sy = 1;
    float rot = 0;                 // degrees, clockwise (GD style)
    bool fx = false, fy = false;
    int mainColor = -1;            // index into Blueprint::colors, -1 = none
    int detailColor = -1;
    int fixedMain = 0;             // a fixed GD channel (1004 = Obj, ...) when no key
    int fixedDetail = 0;
    int zLayer = 0;                // raw GD value, 0 = keep object default
    bool hasZ = false;
    int zOrder = 0;
    int part = 0;
    bool vary = true;
    // extra raw "key,value" pairs (from raw/exported objects), without
    // position/flip/rotation/scale/colors, which are handled above
    std::vector<std::pair<int, std::string>> extra;
    // named groups (index into Blueprint::groups); the mod gives each name a free group ID
    std::vector<int> groups;
    // trigger fields that point at a named group (51 target, 71 center/secondary)
    std::vector<std::pair<int, int>> groupRefs;
    // trigger fields that point at a blueprint color (23 target color, 50 copied color)
    std::vector<std::pair<int, int>> colorRefs;
};

struct Part {
    std::string name;
    bool on = true;
};

struct Variation {
    float amount = 0.f;   // starting slider value 0..1
    float rotate = 8.f;   // max degrees at amount = 1
    float scale = 0.15f;  // max +-fraction at amount = 1
    float shift = 0.2f;   // max blocks at amount = 1
    float bright = 0.15f; // max +-brightness at amount = 1
};

struct Reference {
    std::string pngBase64;
    float x = 0, y = 0, w = 0, h = 0; // blocks, bottom-left corner
    float opacity = 0.35f;
};

struct Blueprint {
    int version = 1;
    std::string name = "Untitled";
    std::string notes;
    std::string anchor = "screen"; // "screen" or "ground"
    bool reuseColors = true;
    std::vector<ColorDef> colors;
    std::vector<Part> parts;
    std::vector<ObjSpec> objects;
    std::vector<std::string> groups;   // group names used by this blueprint
    Variation variation;
    std::optional<Reference> reference;
    std::vector<std::string> warnings;

    // bounding box of object centers (GD units)
    float minX = 0, minY = 0, maxX = 0, maxY = 0;
};

// Parses a .gdbp text. On error returns std::nullopt and fills `error`.
std::optional<Blueprint> parse(std::string const& text, std::string& error);

// Splits a GD object string "1,211,2,15,..." into key/value pairs.
std::vector<std::pair<int, std::string>> splitObjectString(std::string const& s);

} // namespace bp
