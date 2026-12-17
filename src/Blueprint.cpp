#include "Blueprint.hpp"

#include <matjson.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <sstream>

namespace bp {

namespace {

constexpr int SUPPORTED_VERSION = 1;
constexpr float PI = 3.14159265358979f;

using matjson::Value;

// ---------- small JSON helpers ----------

float num(Value const& v, std::string_view key, float def) {
    if (!v.isObject() || !v.contains(key)) return def;
    auto const& x = v[key];
    if (x.isNumber()) return static_cast<float>(x.asDouble().unwrapOr(def));
    return def;
}

int integer(Value const& v, std::string_view key, int def) {
    if (!v.isObject() || !v.contains(key)) return def;
    auto const& x = v[key];
    if (x.isNumber()) return static_cast<int>(std::lround(x.asDouble().unwrapOr(def)));
    return def;
}

bool boolean(Value const& v, std::string_view key, bool def) {
    if (!v.isObject() || !v.contains(key)) return def;
    auto const& x = v[key];
    if (x.isBool()) return x.asBool().unwrapOr(def);
    if (x.isNumber()) return x.asDouble().unwrapOr(0) != 0;
    return def;
}

std::string str(Value const& v, std::string_view key, std::string const& def) {
    if (!v.isObject() || !v.contains(key)) return def;
    auto const& x = v[key];
    if (x.isString()) return x.asString().unwrapOr(def);
    return def;
}

// a number or a [min, max] pair
std::pair<float, float> range(Value const& v, std::string_view key, float a, float b) {
    if (!v.isObject() || !v.contains(key)) return {a, b};
    auto const& x = v[key];
    if (x.isNumber()) {
        float f = static_cast<float>(x.asDouble().unwrapOr(a));
        return {f, f};
    }
    if (x.isArray() && x.size() >= 2) {
        return {
            static_cast<float>(x[0].asDouble().unwrapOr(a)),
            static_cast<float>(x[1].asDouble().unwrapOr(b)),
        };
    }
    return {a, b};
}

std::vector<int> idList(Value const& v, std::string_view key, int def) {
    std::vector<int> out;
    if (v.isObject() && v.contains(key)) {
        auto const& x = v[key];
        if (x.isNumber()) out.push_back(static_cast<int>(x.asInt().unwrapOr(def)));
        else if (x.isArray()) {
            for (auto const& e : x) {
                if (e.isNumber()) out.push_back(static_cast<int>(e.asInt().unwrapOr(def)));
            }
        }
    }
    if (out.empty()) out.push_back(def);
    return out;
}

bool parseHex(std::string s, uint8_t& r, uint8_t& g, uint8_t& b) {
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.size() != 6) return false;
    try {
        unsigned long v = std::stoul(s, nullptr, 16);
        r = (v >> 16) & 0xFF;
        g = (v >> 8) & 0xFF;
        b = v & 0xFF;
        return true;
    } catch (...) {
        return false;
    }
}

int zLayerFrom(Value const& x) {
    if (x.isNumber()) return static_cast<int>(x.asInt().unwrapOr(0));
    if (!x.isString()) return 0;
    auto s = x.asString().unwrapOr("");
    std::transform(s.begin(), s.end(), s.begin(), ::toupper);
    if (s == "B5") return -5;
    if (s == "B4") return -3;
    if (s == "B3") return -1;
    if (s == "B2") return 1;
    if (s == "B1") return 3;
    if (s == "T1") return 5;
    if (s == "T2") return 7;
    if (s == "T3") return 9;
    if (s == "T4") return 11;
    return 0;
}

// ---------- compiler ----------

// Style inherited from part -> group -> item.
struct Ctx {
    float ox = 0, oy = 0; // offset in GD units
    int main = -1, detail = -1;
    int fixedMain = 0, fixedDetail = 0;
    int zl = 0;
    bool hasZ = false;
    int z = 0;
    int part = 0;
    bool vary = true;
    std::vector<int> groups;
};

class Compiler {
public:
    Blueprint& bp;
    std::map<std::string, std::string> rawColorMap; // "5" -> "wall"
    std::map<std::string, std::string> rawGroupMap; // "3" -> "armA"
    int depth = 0;

    explicit Compiler(Blueprint& b) : bp(b) {}

    int groupIndex(std::string const& name) {
        for (size_t i = 0; i < bp.groups.size(); i++) if (bp.groups[i] == name) return static_cast<int>(i);
        bp.groups.push_back(name);
        return static_cast<int>(bp.groups.size() - 1);
    }

    int colorIndex(std::string const& key) {
        for (size_t i = 0; i < bp.colors.size(); i++) {
            if (bp.colors[i].key == key) return static_cast<int>(i);
        }
        return -1;
    }

    // reads "col"/"col2" (string key or channel number) into ctx
    void readColor(Value const& v, std::string_view key, int& idx, int& fixed) {
        if (!v.isObject() || !v.contains(key)) return;
        auto const& x = v[key];
        if (x.isString()) {
            auto k = x.asString().unwrapOr("");
            int i = colorIndex(k);
            if (i < 0) bp.warnings.push_back("Unknown color '" + k + "'");
            idx = i;
            fixed = 0;
        } else if (x.isNumber()) {
            idx = -1;
            fixed = static_cast<int>(x.asInt().unwrapOr(0));
        }
    }

    Ctx style(Value const& v, Ctx ctx) {
        readColor(v, "col", ctx.main, ctx.fixedMain);
        readColor(v, "col2", ctx.detail, ctx.fixedDetail);
        if (v.isObject() && v.contains("zl")) ctx.zl = zLayerFrom(v["zl"]);
        if (v.isObject() && v.contains("layer")) ctx.zl = zLayerFrom(v["layer"]);
        if (v.isObject() && v.contains("z")) {
            ctx.hasZ = true;
            ctx.z = integer(v, "z", 0);
        }
        ctx.vary = boolean(v, "vary", ctx.vary);
        if (v.isObject() && v.contains("groups") && v["groups"].isArray()) {
            for (auto const& g : v["groups"]) {
                if (g.isString()) ctx.groups.push_back(groupIndex(g.asString().unwrapOr("")));
            }
        }
        return ctx;
    }

    ObjSpec base(Ctx const& c) {
        ObjSpec o;
        o.mainColor = c.main;
        o.detailColor = c.detail;
        o.fixedMain = c.fixedMain;
        o.fixedDetail = c.fixedDetail;
        o.zLayer = c.zl;
        o.hasZ = c.hasZ;
        o.zOrder = c.z;
        o.part = c.part;
        o.vary = c.vary;
        o.groups = c.groups;
        return o;
    }

    // a stretched object covering the rect (GD units, bottom-left corner)
    void stretched(Ctx const& c, std::vector<int> const& ids, float sizeU,
                   float x, float y, float w, float h) {
        if (w <= 0.01f || h <= 0.01f) return;
        auto o = base(c);
        o.ids = ids;
        o.x = c.ox + x + w / 2;
        o.y = c.oy + y + h / 2;
        o.sx = w / sizeU;
        o.sy = h / sizeU;
        bp.objects.push_back(std::move(o));
    }

    void items(Value const& list, Ctx const& ctx) {
        if (!list.isArray()) return;
        for (auto const& it : list) item(it, ctx);
    }

    void item(Value const& v, Ctx const& parent) {
        if (!v.isObject()) return;
        if (++depth > 32) {
            bp.warnings.push_back("Too much nesting, some items skipped");
            --depth;
            return;
        }
        auto t = str(v, "t", "obj");
        Ctx c = style(v, parent);

        if (t == "obj") obj(v, c);
        else if (t == "rect") rect(v, c);
        else if (t == "line") line(v, c);
        else if (t == "circle") circle(v, c);
        else if (t == "pixels") pixels(v, c);
        else if (t == "scatter") scatter(v, c);
        else if (t == "raw") raw(v, c);
        else if (t == "group") group(v, c);
        else if (t == "repeat") repeat(v, c);
        else bp.warnings.push_back("Unknown item type '" + t + "'");
        --depth;
    }

    void obj(Value const& v, Ctx const& c) {
        auto o = base(c);
        o.ids = idList(v, "id", 1);
        o.x = c.ox + num(v, "x", 0) * UNIT;
        o.y = c.oy + num(v, "y", 0) * UNIT;
        float s = num(v, "s", 1);
        o.sx = num(v, "sx", s);
        o.sy = num(v, "sy", s);
        o.rot = num(v, "rot", 0);
        o.fx = boolean(v, "fx", false);
        o.fy = boolean(v, "fy", false);
        bp.objects.push_back(std::move(o));
    }

    void rect(Value const& v, Ctx const& c) {
        auto ids = idList(v, "id", 211);
        float sizeU = num(v, "size", 1) * UNIT;
        float x = num(v, "x", 0) * UNIT, y = num(v, "y", 0) * UNIT;
        float w = num(v, "w", 1) * UNIT, h = num(v, "h", 1) * UNIT;
        auto mode = str(v, "mode", "stretch");
        if (mode == "tile") {
            int nx = std::max(1, static_cast<int>(std::ceil(w / sizeU - 0.01f)));
            int ny = std::max(1, static_cast<int>(std::ceil(h / sizeU - 0.01f)));
            for (int j = 0; j < ny; j++) {
                for (int i = 0; i < nx; i++) {
                    auto o = base(c);
                    o.ids = ids;
                    o.x = c.ox + x + (i + 0.5f) * sizeU;
                    o.y = c.oy + y + (j + 0.5f) * sizeU;
                    bp.objects.push_back(std::move(o));
                }
            }
        } else if (mode == "outline") {
            float t = num(v, "thick", 0.2f) * UNIT;
            stretched(c, ids, sizeU, x, y, w, t);
            stretched(c, ids, sizeU, x, y + h - t, w, t);
            stretched(c, ids, sizeU, x, y + t, t, h - 2 * t);
            stretched(c, ids, sizeU, x + w - t, y + t, t, h - 2 * t);
        } else {
            float maxS = std::max(1.f, num(v, "maxStretch", 64)) * UNIT;
            int nx = std::max(1, static_cast<int>(std::ceil(w / maxS)));
            int ny = std::max(1, static_cast<int>(std::ceil(h / maxS)));
            float pw = w / nx, ph = h / ny;
            for (int j = 0; j < ny; j++)
                for (int i = 0; i < nx; i++)
                    stretched(c, ids, sizeU, x + i * pw, y + j * ph, pw, ph);
        }
    }

    void line(Value const& v, Ctx const& c) {
        auto ids = idList(v, "id", 211);
        float sizeU = num(v, "size", 1) * UNIT;
        float x1 = num(v, "x1", 0) * UNIT, y1 = num(v, "y1", 0) * UNIT;
        float x2 = num(v, "x2", 1) * UNIT, y2 = num(v, "y2", 0) * UNIT;
        float t = num(v, "thick", 0.15f) * UNIT;
        float dx = x2 - x1, dy = y2 - y1;
        float len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.01f) return;
        float ang = std::atan2(dy, dx) * 180.f / PI;
        if (str(v, "mode", "stretch") == "dots") {
            float step = std::max(0.05f, num(v, "step", 1)) * UNIT;
            int n = static_cast<int>(len / step);
            for (int i = 0; i <= n; i++) {
                auto o = base(c);
                o.ids = ids;
                o.x = c.ox + x1 + dx * (i * step / len);
                o.y = c.oy + y1 + dy * (i * step / len);
                float s = num(v, "s", 1);
                o.sx = o.sy = s;
                o.rot = -ang;
                bp.objects.push_back(std::move(o));
            }
            return;
        }
        auto o = base(c);
        o.ids = ids;
        o.x = c.ox + (x1 + x2) / 2;
        o.y = c.oy + (y1 + y2) / 2;
        o.sx = len / sizeU;
        o.sy = t / sizeU;
        o.rot = -ang; // GD rotates clockwise
        bp.objects.push_back(std::move(o));
    }

    void circle(Value const& v, Ctx const& c) {
        auto ids = idList(v, "id", 211);
        float sizeU = num(v, "size", 1) * UNIT;
        float cx = num(v, "x", 0) * UNIT, cy = num(v, "y", 0) * UNIT;
        float r = num(v, "r", 1) * UNIT;
        if (r <= 0.5f) return;
        if (boolean(v, "fill", true)) {
            float res = num(v, "res", 0) * UNIT;
            if (res <= 0.5f) res = std::max(UNIT / 8, r / 12);
            int rows = std::max(1, static_cast<int>(std::ceil(2 * r / res)));
            res = 2 * r / rows;
            for (int i = 0; i < rows; i++) {
                float yb = -r + i * res;
                float ym = yb + res / 2;
                float hw = std::sqrt(std::max(0.f, r * r - ym * ym));
                stretched(c, ids, sizeU, cx - hw, cy + yb, 2 * hw, res * 1.02f);
            }
        } else {
            float t = num(v, "thick", 0.2f) * UNIT;
            float rr = r - t / 2;
            int seg = integer(v, "segments", 0);
            if (seg <= 0) seg = std::clamp(static_cast<int>(2 * PI * rr / (UNIT * 0.5f)), 12, 256);
            float chord = 2 * rr * std::sin(PI / seg) * 1.08f;
            for (int i = 0; i < seg; i++) {
                float a = (i + 0.5f) * 2 * PI / seg;
                auto o = base(c);
                o.ids = ids;
                o.x = c.ox + cx + rr * std::cos(a);
                o.y = c.oy + cy + rr * std::sin(a);
                o.sx = chord / sizeU;
                o.sy = t / sizeU;
                o.rot = -(a * 180.f / PI + 90.f);
                bp.objects.push_back(std::move(o));
            }
        }
    }

    void pixels(Value const& v, Ctx const& c) {
        auto ids = idList(v, "id", 211);
        float sizeU = num(v, "size", 1) * UNIT;
        float px = num(v, "px", 0.25f) * UNIT;
        float x0 = num(v, "x", 0) * UNIT, y0 = num(v, "y", 0) * UNIT;
        bool merge = boolean(v, "merge", true);

        std::vector<std::string> rows;
        if (v.contains("rows") && v["rows"].isArray()) {
            for (auto const& r : v["rows"]) rows.push_back(r.asString().unwrapOr(""));
        }
        if (rows.empty()) return;
        size_t W = 0;
        for (auto& r : rows) W = std::max(W, r.size());
        size_t H = rows.size();
        for (auto& r : rows) r.resize(W, '.');

        // palette: char -> ctx with that color
        std::map<char, Ctx> pal;
        if (v.contains("pal") && v["pal"].isObject()) {
            for (auto const& [k, val] : v["pal"]) {
                if (k.empty()) continue;
                Ctx pc = c;
                if (val.isString()) {
                    auto key = val.asString().unwrapOr("");
                    pc.main = colorIndex(key);
                    pc.fixedMain = 0;
                    if (pc.main < 0) bp.warnings.push_back("Unknown color '" + key + "' in pixels");
                } else if (val.isNumber()) {
                    pc.main = -1;
                    pc.fixedMain = static_cast<int>(val.asInt().unwrapOr(0));
                } else if (val.isObject()) {
                    pc = style(val, pc);
                }
                pal[k[0]] = pc;
            }
        }

        std::vector<uint8_t> used(W * H, 0);
        auto at = [&](size_t i, size_t j) { return rows[j][i]; }; // j = row from top
        for (size_t j = 0; j < H; j++) {
            for (size_t i = 0; i < W; i++) {
                char ch = at(i, j);
                if (used[j * W + i] || ch == '.' || ch == ' ') continue;
                auto pit = pal.find(ch);
                if (pit == pal.end()) continue;
                size_t w = 1, h = 1;
                if (merge) {
                    while (i + w < W && !used[j * W + i + w] && at(i + w, j) == ch) w++;
                    bool ok = true;
                    while (ok && j + h < H) {
                        for (size_t k = 0; k < w; k++) {
                            if (used[(j + h) * W + i + k] || at(i + k, j + h) != ch) { ok = false; break; }
                        }
                        if (ok) h++;
                    }
                }
                for (size_t jj = j; jj < j + h; jj++)
                    for (size_t ii = i; ii < i + w; ii++) used[jj * W + ii] = 1;
                // row 0 is the top row
                float bx = x0 + i * px;
                float by = y0 + (H - (j + h)) * px;
                stretched(pit->second, ids, sizeU, bx, by, w * px, h * px);
            }
        }
    }

    void scatter(Value const& v, Ctx const& c) {
        auto ids = idList(v, "id", 1764);
        float x = num(v, "x", 0) * UNIT, y = num(v, "y", 0) * UNIT;
        float w = num(v, "w", 5) * UNIT, h = num(v, "h", 5) * UNIT;
        int count = std::max(0, integer(v, "count", 10));
        auto [smin, smax] = range(v, "s", 1, 1);
        auto [rmin, rmax] = range(v, "rot", 0, 0);
        std::mt19937 rng(static_cast<uint32_t>(integer(v, "seed", 1234)));
        std::uniform_real_distribution<float> u(0.f, 1.f);
        for (int i = 0; i < count; i++) {
            auto o = base(c);
            o.ids = {ids[static_cast<size_t>(u(rng) * ids.size()) % ids.size()]};
            o.x = c.ox + x + u(rng) * w;
            o.y = c.oy + y + u(rng) * h;
            float s = smin + (smax - smin) * u(rng);
            o.sx = o.sy = s;
            o.rot = rmin + (rmax - rmin) * u(rng);
            bp.objects.push_back(std::move(o));
        }
    }

    void rawOne(std::string const& s, Ctx const& c, float sx0, float sy0) {
        auto kv = splitObjectString(s);
        if (kv.empty()) return;
        auto o = base(c);
        o.ids.clear();
        float scale = 1;
        bool hasSX = false, hasSY = false;
        for (auto& [k, val] : kv) {
            float f = 0;
            try { f = std::stof(val); } catch (...) { f = 0; }
            switch (k) {
                case 1: o.ids = {static_cast<int>(f)}; break;
                case 2: o.x = c.ox + f * sx0; break;
                case 3: o.y = c.oy + f * sy0; break;
                case 4: o.fx = f != 0; break;
                case 5: o.fy = f != 0; break;
                case 6: o.rot = f; break;
                case 32: scale = f; break;
                case 128: o.sx = f; hasSX = true; break;
                case 129: o.sy = f; hasSY = true; break;
                case 21:
                case 22: {
                    int ch = static_cast<int>(f);
                    int idx = -1, fixed = ch;
                    auto it = rawColorMap.find(val);
                    if (it != rawColorMap.end()) {
                        idx = colorIndex(it->second);
                        if (idx >= 0) fixed = 0;
                    }
                    if (k == 21) { o.mainColor = idx; o.fixedMain = fixed; }
                    else { o.detailColor = idx; o.fixedDetail = fixed; }
                    break;
                }
                case 24: o.zLayer = static_cast<int>(f); break;
                case 25: o.hasZ = true; o.zOrder = static_cast<int>(f); break;
                case 57: {  // groups: only named ones (rawGroups) are kept, as names
                    std::stringstream gs(val);
                    std::string tok;
                    while (std::getline(gs, tok, '.')) {
                        auto it = rawGroupMap.find(tok);
                        if (it != rawGroupMap.end()) o.groups.push_back(groupIndex(it->second));
                    }
                    break;
                }
                case 51:
                case 71: {  // trigger -> group
                    auto it = rawGroupMap.find(val);
                    if (it != rawGroupMap.end()) o.groupRefs.emplace_back(k, groupIndex(it->second));
                    else o.extra.emplace_back(k, val);
                    break;
                }
                case 23:
                case 50: {  // trigger -> color channel
                    auto it = rawColorMap.find(val);
                    int idx = it != rawColorMap.end() ? colorIndex(it->second) : -1;
                    if (idx >= 0) o.colorRefs.emplace_back(k, idx);
                    else o.extra.emplace_back(k, val);
                    break;
                }
                case 108: // linked group
                case 131: case 132: // rotation X/Y (we use 6)
                    break;
                default: o.extra.emplace_back(k, val); break;
            }
        }
        if (!hasSX) o.sx = scale;
        if (!hasSY) o.sy = scale;
        if (o.ids.empty()) return;
        bp.objects.push_back(std::move(o));
    }

    void raw(Value const& v, Ctx const& c) {
        // raw object strings use GD units unless "blocks": true
        float k = boolean(v, "blocks", false) ? UNIT : 1.f;
        if (v.contains("cmap") && v["cmap"].isObject()) {
            for (auto const& [ch, key] : v["cmap"]) rawColorMap[ch] = key.asString().unwrapOr("");
        }
        if (v.contains("s") && v["s"].isString()) {
            // allow several objects separated by ';'
            std::stringstream ss(v["s"].asString().unwrapOr(""));
            std::string one;
            while (std::getline(ss, one, ';')) if (!one.empty()) rawOne(one, c, k, k);
        }
        if (v.contains("list") && v["list"].isArray()) {
            for (auto const& s : v["list"]) rawOne(s.asString().unwrapOr(""), c, k, k);
        }
    }

    void group(Value const& v, Ctx c) {
        c.ox += num(v, "x", 0) * UNIT;
        c.oy += num(v, "y", 0) * UNIT;
        if (v.contains("items")) items(v["items"], c);
    }

    void repeat(Value const& v, Ctx c) {
        int n = std::clamp(integer(v, "n", 1), 0, 10000);
        float dx = num(v, "dx", 0) * UNIT, dy = num(v, "dy", 0) * UNIT;
        c.ox += num(v, "x", 0) * UNIT;
        c.oy += num(v, "y", 0) * UNIT;
        if (!v.contains("items")) return;
        for (int i = 0; i < n; i++) {
            Ctx ci = c;
            ci.ox += dx * i;
            ci.oy += dy * i;
            items(v["items"], ci);
        }
    }
};

} // namespace

std::vector<std::pair<int, std::string>> splitObjectString(std::string const& s) {
    std::vector<std::pair<int, std::string>> out;
    std::vector<std::string> tok;
    std::string cur;
    for (char ch : s) {
        if (ch == ',') { tok.push_back(cur); cur.clear(); }
        else if (ch != ';' && ch != '\n' && ch != '\r') cur += ch;
    }
    tok.push_back(cur);
    for (size_t i = 0; i + 1 < tok.size(); i += 2) {
        try {
            out.emplace_back(std::stoi(tok[i]), tok[i + 1]);
        } catch (...) {}
    }
    return out;
}

std::optional<Blueprint> parse(std::string const& text, std::string& error) {
    auto res = matjson::parse(text);
    if (!res) {
        error = "This file is not a readable blueprint (" + std::string(res.unwrapErr()) + ")";
        return std::nullopt;
    }
    Value root = std::move(res).unwrap();
    if (!root.isObject() || str(root, "format", "") != "GDBP") {
        error = "This file is not a Blueprint Builder file (missing \"format\": \"GDBP\").";
        return std::nullopt;
    }

    Blueprint b;
    b.version = integer(root, "version", 1);
    if (b.version > SUPPORTED_VERSION) {
        b.warnings.push_back("Made for a newer mod version (v" + std::to_string(b.version) +
                             "): update the mod for best results");
    }
    b.name = str(root, "name", "Untitled");
    b.notes = str(root, "notes", "");
    b.anchor = str(root, "anchor", "screen");
    b.reuseColors = boolean(root, "reuseColors", true);

    if (root.contains("colors") && root["colors"].isObject()) {
        for (auto const& [key, c] : root["colors"]) {
            ColorDef d;
            d.key = key;
            Value const& rgb = c.isObject() ? c["rgb"] : c;
            if (rgb.isString()) {
                if (!parseHex(rgb.asString().unwrapOr(""), d.r, d.g, d.b))
                    b.warnings.push_back("Bad color for '" + key + "'");
            } else if (rgb.isArray() && rgb.size() >= 3) {
                d.r = static_cast<uint8_t>(std::clamp<int64_t>(rgb[0].asInt().unwrapOr(255), 0, 255));
                d.g = static_cast<uint8_t>(std::clamp<int64_t>(rgb[1].asInt().unwrapOr(255), 0, 255));
                d.b = static_cast<uint8_t>(std::clamp<int64_t>(rgb[2].asInt().unwrapOr(255), 0, 255));
            }
            d.opacity = std::clamp(num(c, "opacity", 1.f), 0.f, 1.f);
            d.blending = boolean(c, "blending", false);
            b.colors.push_back(d);
        }
    }

    if (root.contains("variation") && root["variation"].isObject()) {
        auto const& v = root["variation"];
        b.variation.amount = std::clamp(num(v, "default", 0), 0.f, 1.f);
        b.variation.rotate = num(v, "rotate", b.variation.rotate);
        b.variation.scale = num(v, "scale", b.variation.scale);
        b.variation.shift = num(v, "shift", b.variation.shift);
        b.variation.bright = num(v, "bright", b.variation.bright);
    }

    if (root.contains("reference") && root["reference"].isObject()) {
        auto const& r = root["reference"];
        Reference ref;
        ref.pngBase64 = str(r, "png", "");
        ref.x = num(r, "x", 0);
        ref.y = num(r, "y", 0);
        ref.w = num(r, "w", 0);
        ref.h = num(r, "h", 0);
        ref.opacity = std::clamp(num(r, "opacity", 0.35f), 0.f, 1.f);
        if (!ref.pngBase64.empty() && ref.w > 0 && ref.h > 0) b.reference = ref;
    }

    Compiler comp(b);
    if (root.contains("rawColors") && root["rawColors"].isObject()) {
        for (auto const& [ch, key] : root["rawColors"]) comp.rawColorMap[ch] = key.asString().unwrapOr("");
    }
    if (root.contains("rawGroups") && root["rawGroups"].isObject()) {
        for (auto const& [g, name] : root["rawGroups"]) comp.rawGroupMap[g] = name.asString().unwrapOr("");
    }

    if (root.contains("parts") && root["parts"].isArray()) {
        for (auto const& p : root["parts"]) {
            Part part;
            part.name = str(p, "name", "part " + std::to_string(b.parts.size() + 1));
            part.on = boolean(p, "on", true);
            b.parts.push_back(part);
            Ctx c;
            c.part = static_cast<int>(b.parts.size() - 1);
            c = comp.style(p, c);
            if (p.contains("items")) comp.items(p["items"], c);
        }
    }
    if (root.contains("items") && root["items"].isArray()) {
        b.parts.push_back({"main", true});
        Ctx c;
        c.part = static_cast<int>(b.parts.size() - 1);
        comp.items(root["items"], c);
    }

    if (b.objects.empty()) {
        error = "This blueprint has no objects to build.";
        return std::nullopt;
    }

    b.minX = b.maxX = b.objects[0].x;
    b.minY = b.maxY = b.objects[0].y;
    for (auto const& o : b.objects) {
        b.minX = std::min(b.minX, o.x);
        b.maxX = std::max(b.maxX, o.x);
        b.minY = std::min(b.minY, o.y);
        b.maxY = std::max(b.maxY, o.y);
    }
    return b;
}

} // namespace bp
