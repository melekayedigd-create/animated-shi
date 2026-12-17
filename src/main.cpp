// Blueprint Builder: load a .gdbp blueprint and build it in the editor.
#include <Geode/Geode.hpp>
#include <Geode/modify/EditorPauseLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/ui/NineSlice.hpp>
#include <Geode/ui/Notification.hpp>
#include <matjson.hpp>

#include <cmath>
#include <ctime>
#include <set>

#include "Blueprint.hpp"
#include "Colors.hpp"
#include "Session.hpp"

using namespace geode::prelude;

namespace {

std::string fnum2(float f) {
    auto s = fmt::format("{:.2f}", f);
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    return s;
}

std::string hex(bp::ColorDef const& c) {
    return fmt::format("#{:02X}{:02X}{:02X}", c.r, c.g, c.b);
}

void alert(std::string const& title, std::string const& text) {
    FLAlertLayer::create(title.c_str(), text, "OK")->show();
}

// Turns the selected objects into a blueprint file that can be sent back
// to Claude (and also loaded again in this mod).
std::optional<std::string> exportSelection(std::string& error, size_t& count) {
    auto layer = LevelEditorLayer::get();
    if (!layer || !layer->m_editorUI) {
        error = "Open a level in the editor first.";
        return std::nullopt;
    }
    std::vector<GameObject*> objs;
    if (auto arr = layer->m_editorUI->getSelectedObjects()) {
        for (auto o : CCArrayExt<GameObject*>(arr)) objs.push_back(o);
    }
    if (objs.empty() && layer->m_editorUI->m_selectedObject) objs.push_back(layer->m_editorUI->m_selectedObject);
    if (objs.empty()) {
        error = "Select the objects you want to export first (resume, select them, then come back here).";
        return std::nullopt;
    }

    // center of the selection, snapped to the grid
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (auto o : objs) {
        auto p = o->getPosition();
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
    }
    float cx = std::round((minX + maxX) / 2 / bp::UNIT) * bp::UNIT;
    float cy = std::round((minY + maxY) / 2 / bp::UNIT) * bp::UNIT;

    std::set<int> channels;
    std::vector<matjson::Value> list;
    for (auto o : objs) {
        auto kv = bp::splitObjectString(o->getSaveString(layer));
        std::string out;
        for (auto& [k, v] : kv) {
            if (k == 57) continue; // no group IDs
            std::string val = v;
            if (k == 2) {
                try { val = fnum2(std::stof(v) - cx); } catch (...) {}
            } else if (k == 3) {
                try { val = fnum2(std::stof(v) - cy); } catch (...) {}
            } else if (k == 21 || k == 22) {
                try {
                    int ch = std::stoi(v);
                    if (ch > 0 && ch < 1000) channels.insert(ch);
                } catch (...) {}
            }
            if (!out.empty()) out += ",";
            out += fmt::format("{},{}", k, val);
        }
        list.push_back(matjson::Value(out));
    }

    matjson::Value colorsJson = matjson::Value::object();
    matjson::Value rawColors = matjson::Value::object();
    for (int ch : channels) {
        bp::ColorDef def;
        if (!colors::read(layer, ch, def)) continue;
        auto key = fmt::format("c{}", ch);
        matjson::Value c = matjson::Value::object();
        c["rgb"] = hex(def);
        c["opacity"] = static_cast<double>(def.opacity);
        c["blending"] = def.blending;
        colorsJson[key] = c;
        rawColors[std::to_string(ch)] = key;
    }

    matjson::Value item = matjson::Value::object();
    item["t"] = "raw";
    item["list"] = matjson::Value(std::move(list));

    matjson::Value part = matjson::Value::object();
    part["name"] = "exported";
    part["items"] = matjson::Value(std::vector<matjson::Value>{item});

    matjson::Value root = matjson::Value::object();
    root["format"] = "GDBP";
    root["version"] = 1;
    root["kind"] = "export";
    std::string levelName = layer->m_level ? std::string(layer->m_level->m_levelName) : "";
    root["name"] = levelName.empty() ? std::string("My build") : "From " + levelName;
    root["count"] = static_cast<int>(objs.size());
    root["size_blocks"] = matjson::Value(std::vector<matjson::Value>{
        matjson::Value(static_cast<double>((maxX - minX) / bp::UNIT + 1)),
        matjson::Value(static_cast<double>((maxY - minY) / bp::UNIT + 1)),
    });
    root["colors"] = colorsJson;
    root["rawColors"] = rawColors;
    root["parts"] = matjson::Value(std::vector<matjson::Value>{part});

    count = objs.size();
    return root.dump(2);
}

void loadBlueprintFromPicker() {
    async::spawn(
        file::pick(file::PickMode::OpenFile, file::FilePickOptions{
            .filters = {file::FilePickOptions::Filter{
                .description = "Blueprints",
                .files = {"*.gdbp", "*.json", "*.txt"},
            }},
        }),
        [](file::PickResult result) {
            if (!result.isOk()) {
                alert("Blueprint Builder", "Could not open the file picker: " + result.unwrapErr());
                return;
            }
            auto picked = std::move(result).unwrap();
            if (!picked.has_value()) return; // cancelled

            auto text = file::readString(picked.value());
            if (!text) {
                alert("Blueprint Builder", "Could not read that file: " + text.unwrapErr().toString());
                return;
            }
            std::string error;
            auto blueprint = bp::parse(text.unwrap(), error);
            if (!blueprint) {
                alert("Blueprint Builder", error);
                return;
            }
            auto warnings = blueprint->warnings;

            // close the pause menu so the preview can be placed
            if (auto scene = CCDirector::get()->getRunningScene()) {
                if (auto pause = scene->getChildByType<EditorPauseLayer>(0)) pause->onResume(nullptr);
            }
            if (!BuildSession::start(std::move(*blueprint))) {
                alert("Blueprint Builder", "Open a level in the editor first.");
                return;
            }
            if (!warnings.empty()) {
                std::string msg;
                for (size_t i = 0; i < warnings.size() && i < 6; i++) msg += "- " + warnings[i] + "\n";
                alert("Blueprint loaded with warnings", msg);
            }
        }
    );
}

void exportFlow() {
    std::string error;
    size_t count = 0;
    auto json = exportSelection(error, count);
    if (!json) {
        alert("Export", error);
        return;
    }

    // always keep a copy in the mod's save folder + the clipboard
    auto dir = Mod::get()->getSaveDir() / "exports";
    (void)file::createDirectoryAll(dir);
    auto stamp = static_cast<long long>(std::time(nullptr));
    auto backup = dir / fmt::format("export-{}.gdbp", stamp);
    (void)file::writeString(backup, *json);
    clipboard::write(*json);

    auto content = *json;
    async::spawn(
        file::pick(file::PickMode::SaveFile, file::FilePickOptions{
            .defaultPath = asp::fs::Path(fmt::format("my-build-{}.gdbp", stamp).c_str()),
            .filters = {file::FilePickOptions::Filter{
                .description = "Blueprints",
                .files = {"*.gdbp"},
            }},
        }),
        [content, count](file::PickResult result) {
            std::string where = "It was also copied to your clipboard.";
            if (result.isOk() && result.unwrap().has_value()) {
                auto path = result.unwrap().value();
                if (file::writeString(path, content)) {
                    where = "Saved where you chose. It was also copied to your clipboard.";
                }
            }
            alert("Exported " + std::to_string(count) + " objects",
                  where + "\n\nSend this file to Claude so the next blueprints match your style.");
        }
    );
}

} // namespace

// ------------------------------------------------------------------ hooks

class $modify(BPEditorLayer, LevelEditorLayer) {
    bool init(GJGameLevel* level, bool noUI) {
        History::clear();
        if (!LevelEditorLayer::init(level, noUI)) return false;
        History::clear();
        return true;
    }
};

class $modify(BPPauseLayer, EditorPauseLayer) {
    struct Fields {
        CCNode* overlay = nullptr;
        std::vector<CCMenu*> disabled;
        CCLabelBMFont* undoLabel = nullptr;
    };

    void customSetup() {
        EditorPauseLayer::customSetup();

        auto spr = ButtonSprite::create("Blueprint", "goldFont.fnt", "GJ_button_02.png", 0.8f);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(BPPauseLayer::onBlueprint));
        btn->setID("blueprint-button"_spr);

        // 1) node IDs mod present: add to the resume menu
        if (auto menu = typeinfo_cast<CCMenu*>(this->getChildByIDRecursive("resume-menu"))) {
            menu->addChild(btn);
            menu->updateLayout();
            return;
        }

        // 2) find the middle column (Resume / Save and Play / Save and Exit / ...)
        auto win = CCDirector::get()->getWinSize();
        CCMenu* best = nullptr;
        int bestCount = 0;
        float lowestY = 0, step = 0, colX = 0;
        for (auto child : CCArrayExt<CCNode*>(this->getChildren())) {
            auto menu = typeinfo_cast<CCMenu*>(child);
            if (!menu) continue;
            std::vector<CCNode*> centered;
            for (auto item : CCArrayExt<CCNode*>(menu->getChildren())) {
                auto wp = menu->convertToWorldSpace(item->getPosition());
                if (std::fabs(wp.x - win.width / 2) < 40) centered.push_back(item);
            }
            if (static_cast<int>(centered.size()) > bestCount) {
                bestCount = static_cast<int>(centered.size());
                best = menu;
                float lo = 1e9f, hi = -1e9f;
                for (auto n : centered) {
                    lo = std::min(lo, n->getPositionY());
                    hi = std::max(hi, n->getPositionY());
                    colX = n->getPositionX();
                }
                lowestY = lo;
                step = centered.size() > 1 ? (hi - lo) / (centered.size() - 1) : 40;
            }
        }
        if (best && bestCount >= 3) {
            float y = lowestY - step;
            if (best->convertToWorldSpace({colX, y}).y > 18) {
                btn->setPosition({colX, y});
                best->addChild(btn);
                return;
            }
        }

        // 3) fallback: its own menu on the right side
        auto menu = CCMenu::create();
        menu->setPosition({win.width - 70, win.height / 2});
        spr->setScale(0.7f);
        menu->addChild(btn);
        this->addChild(menu, 10);
    }

    void setOthersEnabled(bool enabled) {
        if (!enabled) {
            m_fields->disabled.clear();
            std::vector<CCNode*> stack{this};
            while (!stack.empty()) {
                auto n = stack.back();
                stack.pop_back();
                if (n == m_fields->overlay) continue;
                if (auto menu = typeinfo_cast<CCMenu*>(n)) {
                    if (menu->isEnabled()) {
                        menu->setEnabled(false);
                        m_fields->disabled.push_back(menu);
                    }
                }
                if (n->getChildren()) {
                    for (auto c : CCArrayExt<CCNode*>(n->getChildren())) stack.push_back(c);
                }
            }
        } else {
            for (auto m : m_fields->disabled) m->setEnabled(true);
            m_fields->disabled.clear();
        }
    }

    void onBlueprint(CCObject*) {
        if (m_fields->overlay) return;
        auto win = CCDirector::get()->getWinSize();
        setOthersEnabled(false);

        auto overlay = CCLayerColor::create({0, 0, 0, 160}, win.width, win.height);
        m_fields->overlay = overlay;
        this->addChild(overlay, 500);

        auto bg = NineSlice::create("GJ_square01.png");
        bg->setContentSize({300, 225});
        bg->setPosition(CCPoint{win.width / 2, win.height / 2});
        overlay->addChild(bg);

        auto title = CCLabelBMFont::create("Blueprint Builder", "goldFont.fnt");
        title->setScale(0.8f);
        title->setPosition({win.width / 2, win.height / 2 + 92});
        overlay->addChild(title);

        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        overlay->addChild(menu);

        auto add = [&](char const* text, char const* tex, SEL_MenuHandler sel, float y) {
            auto spr = ButtonSprite::create(text, "bigFont.fnt", tex, 0.6f);
            auto b = CCMenuItemSpriteExtra::create(spr, this, sel);
            b->setPosition({win.width / 2, win.height / 2 + y});
            menu->addChild(b);
        };
        add("Load blueprint", "GJ_button_01.png", menu_selector(BPPauseLayer::onLoad), 52);
        add("Undo last build", "GJ_button_02.png", menu_selector(BPPauseLayer::onUndo), 14);
        add("Export selection", "GJ_button_03.png", menu_selector(BPPauseLayer::onExport), -24);
        add("Close", "GJ_button_06.png", menu_selector(BPPauseLayer::onCloseOverlay), -86);

        auto undoLabel = CCLabelBMFont::create("", "chatFont.fnt");
        undoLabel->setScale(0.6f);
        undoLabel->setPosition({win.width / 2, win.height / 2 - 52});
        overlay->addChild(undoLabel);
        m_fields->undoLabel = undoLabel;
        updateUndoLabel();
    }

    void updateUndoLabel() {
        if (!m_fields->undoLabel) return;
        auto& list = History::builds();
        if (list.empty()) m_fields->undoLabel->setString("No builds to undo yet");
        else m_fields->undoLabel->setString(fmt::format("{} build(s) can be undone - last: {}",
            list.size(), list.back().name.substr(0, 24)).c_str());
    }

    void onCloseOverlay(CCObject*) {
        if (!m_fields->overlay) return;
        m_fields->overlay->removeFromParent();
        m_fields->overlay = nullptr;
        m_fields->undoLabel = nullptr;
        setOthersEnabled(true);
    }

    void onLoad(CCObject*) {
        loadBlueprintFromPicker();
    }

    void onUndo(CCObject*) {
        std::string msg;
        bool ok = History::undoLast(msg);
        updateUndoLabel();
        Notification::create(msg, ok ? NotificationIcon::Success : NotificationIcon::Info, 2.5f)->show();
    }

    void onExport(CCObject*) {
        exportFlow();
    }
};
