// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/RenderShow.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "core/Document.h"
#include "core/LayerNames.h"
#include "core/LayerTools.h"
#include "core/NamedItems.h"
#include "core/nodes/Json.h"

namespace dn::render {

bool validTransition(const std::string& t) { return t == "glide" || t == "cut" || t == "fade"; }
bool validAnimate(const std::string& a) { return a.empty() || a == "spin" || a == "dolly" || a == "sun"; }

namespace {

bool fail(std::string* why, const std::string& text)
{
    if (why) *why = text;
    return false;
}

json::Value stopValue(const ShowStop& s)
{
    json::Value o = json::Value::object();
    o.set("view", json::Value::string(s.view));
    if (!s.title.empty()) o.set("title", json::Value::string(s.title));
    if (!s.caption.empty()) o.set("caption", json::Value::string(s.caption));
    o.set("hold", json::Value::number(s.hold));
    o.set("transition", json::Value::string(s.transition));
    o.set("glide", json::Value::number(s.glide));
    if (!s.scene.empty()) o.set("scene", json::Value::string(s.scene));
    if (s.sun) o.set("sun", json::Value::number(*s.sun));
    if (s.sunTo) o.set("sun_to", json::Value::number(*s.sunTo));
    if (!s.layerState.empty()) o.set("layer_state", json::Value::string(s.layerState));
    if (!s.materials.empty()) {
        json::Value m = json::Value::object();
        for (const auto& [what, material] : s.materials) m.set(what, json::Value::string(material));
        o.set("materials", m);
    }
    if (!s.animate.empty()) o.set("animate", json::Value::string(s.animate));
    if (s.walk) o.set("walk", json::Value::boolean(true));
    return o;
}

bool applyFields(ShowStop& s, const json::Value& o, std::string* why)
{
    if (!o.isObject()) return fail(why, "A stop is a JSON object.");
    auto text = [&](const char* key, std::string& to) {
        const json::Value* v = o.get(key);
        if (!v) return true;
        if (v->isNull()) { to.clear(); return true; }
        if (!v->isString()) return fail(why, std::string("A stop's ") + key + " is text.");
        to = v->s;
        return true;
    };
    auto number = [&](const char* key, double& to, double lo, double hi) {
        const json::Value* v = o.get(key);
        if (!v) return true;
        if (!v->isNumber() || !std::isfinite(v->n)) return fail(why, std::string("A stop's ") + key + " is a number.");
        to = std::clamp(v->n, lo, hi);
        return true;
    };
    auto hour = [&](const char* key, std::optional<double>& to) {
        const json::Value* v = o.get(key);
        if (!v) return true;
        if (v->isNull()) { to.reset(); return true; }
        if (!v->isNumber() || v->n < 0 || v->n > 24) return fail(why, std::string("A stop's ") + key + " is an hour, 0 to 24 (14.5 is 14:30), or null.");
        to = v->n;
        return true;
    };
    if (!text("view", s.view) || !text("title", s.title) || !text("caption", s.caption) || !text("scene", s.scene) ||
        !text("layer_state", s.layerState) || !number("hold", s.hold, 0, 3600) || !number("glide", s.glide, 0, 60) ||
        !hour("sun", s.sun) || !hour("sun_to", s.sunTo))
        return false;
    std::string t = s.transition;
    if (!text("transition", t)) return false;
    if (t.empty()) t = "glide";
    if (!validTransition(t)) return fail(why, "A stop's transition is glide, cut or fade, not " + t + ".");
    s.transition = t;
    std::string a = s.animate;
    if (!text("animate", a)) return false;
    if (a == "none") a.clear();
    if (!validAnimate(a)) return fail(why, "A stop's animate is spin, dolly, sun or none, not " + a + ".");
    s.animate = a;
    if (const json::Value* v = o.get("walk")) {
        if (!v->isBool()) return fail(why, "A stop's walk is true or false.");
        s.walk = v->b;
    }
    if (const json::Value* v = o.get("materials")) {
        std::vector<std::pair<std::string, std::string>> list;
        if (v->isObject()) {
            for (const auto& [k, m] : v->fields) {
                if (!m.isString()) return fail(why, "A stop's materials: each value is a ready material's name.");
                list.emplace_back(k, m.s);
            }
        } else if (v->isArray()) {
            for (const json::Value& p : v->items) {
                if (!p.isArray() || p.items.size() != 2 || !p.items[0].isString() || !p.items[1].isString())
                    return fail(why, "A stop's materials: [[what, material], ...] or {what: material}.");
                list.emplace_back(p.items[0].s, p.items[1].s);
            }
        } else if (!v->isNull()) {
            return fail(why, "A stop's materials: {what: material} (what: a layer, an object's name or a word; material: a ready one).");
        }
        s.materials = std::move(list);
    }
    return true;
}

}  // namespace

std::string showJson(const Show& s)
{
    json::Value o = json::Value::object();
    o.set("version", json::Value::number(1));
    o.set("autoplay", json::Value::boolean(s.autoplay));
    o.set("loop", json::Value::boolean(s.loop));
    json::Value list = json::Value::array();
    for (const ShowStop& st : s.stops) list.push(stopValue(st));
    o.set("stops", list);
    return json::write(o, 1);
}

std::string stopJson(const ShowStop& stop) { return json::write(stopValue(stop)); }

std::optional<Show> parseShow(const std::string& text, std::string* why)
{
    Show s;
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) return s;
    std::string w;
    const auto v = json::parse(text, &w);
    if (!v || !v->isObject()) {
        if (why) *why = "The show is not JSON: " + w;
        return std::nullopt;
    }
    s.autoplay = v->flag("autoplay", true);
    s.loop = v->flag("loop", false);
    if (const json::Value* list = v->get("stops"); list && list->isArray())
        for (const json::Value& item : list->items) {
            ShowStop st;
            if (!applyFields(st, item, why)) return std::nullopt;
            s.stops.push_back(std::move(st));
        }
    return s;
}

Show documentShow(const Document& doc)
{
    bool found = false;
    const std::string text = documentTextValue(doc, kShowKey, &found);
    if (!found) return {};
    return parseShow(text).value_or(Show{});
}

bool applyStopFields(ShowStop& stop, const std::string& fieldsJson, std::string* why)
{
    std::string w;
    const auto v = json::parse(fieldsJson, &w);
    if (!v) return fail(why, "Not JSON: " + w);
    ShowStop copy = stop;
    if (!applyFields(copy, *v, why)) return false;
    stop = std::move(copy);
    return true;
}

std::vector<std::string> layersHiddenBy(const Document& doc, const std::string& layerState, bool* found)
{
    std::vector<std::string> out;
    const int at = findLayerState(doc, layerState);
    if (found) *found = at >= 0;
    if (at < 0) return out;
    for (const LayerState::Entry& e : doc.layerStates()[size_t(at)].layers)
        if (!e.visible) out.push_back(e.layer);
    return out;
}

}  // namespace dn::render
