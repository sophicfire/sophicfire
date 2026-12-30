// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/RenderShow.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>

#include "core/Document.h"
#include "core/LayerNames.h"
#include "core/LayerTools.h"
#include "core/NamedItems.h"
#include "core/NamedViews.h"
#include "core/RenderScene.h"
#include "core/Shadows.h"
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
    if (!s.section.empty()) o.set("section", json::Value::string(s.section));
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
        !text("layer_state", s.layerState) || !text("section", s.section) || !number("hold", s.hold, 0, 3600) || !number("glide", s.glide, 0, 60) ||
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

std::vector<ShowSection> showSections(const Show& show)
{
    std::vector<ShowSection> out;
    for (int i = 0; i < int(show.stops.size()); ++i) {
        const std::string& name = show.stops[size_t(i)].section;
        if (out.empty() || out.back().name != name) out.push_back({name, i, 0, 0});
        ++out.back().count;
        out.back().seconds += stopSeconds(show, i);
    }
    return out;
}

bool hasSections(const Show& show)
{
    return std::any_of(show.stops.begin(), show.stops.end(), [](const ShowStop& s) { return !s.section.empty(); });
}

double stopSeconds(const Show& show, int i)
{
    if (i < 0 || i >= int(show.stops.size())) return 0;
    const ShowStop& s = show.stops[size_t(i)];
    return std::max(0.5, (i == 0 || s.transition == "cut" ? 0.0 : s.glide) + s.hold);
}

double showSeconds(const Show& show)
{
    double t = 0;
    for (int i = 0; i < int(show.stops.size()); ++i) t += stopSeconds(show, i);
    return t;
}

bool moveStop(Show& show, int from, int before, const std::string& section, int* at)
{
    const int n = int(show.stops.size());
    if (from < 0 || from >= n) return false;
    before = std::clamp(before, 0, n);
    const int to = before > from ? before - 1 : before;
    if (at) *at = to;
    ShowStop s = show.stops[size_t(from)];
    if (to == from && s.section == section) return false;
    s.section = section;
    show.stops.erase(show.stops.begin() + from);
    show.stops.insert(show.stops.begin() + to, std::move(s));
    return true;
}

bool moveSection(Show& show, int which, int before)
{
    const auto list = showSections(show);
    if (which < 0 || which >= int(list.size())) return false;
    before = std::clamp(before, 0, int(list.size()));
    if (before == which || before == which + 1) return false;
    const auto b = show.stops.begin();
    const int first = list[size_t(which)].first, end = first + list[size_t(which)].count;
    const int to = before == int(list.size()) ? int(show.stops.size()) : list[size_t(before)].first;
    if (to < first) std::rotate(b + to, b + first, b + end);
    else std::rotate(b + first, b + end, b + to);
    return true;
}

bool renameSection(Show& show, int which, const std::string& name)
{
    const auto list = showSections(show);
    if (which < 0 || which >= int(list.size()) || list[size_t(which)].name == name) return false;
    for (int i = 0; i < list[size_t(which)].count; ++i) show.stops[size_t(list[size_t(which)].first + i)].section = name;
    return true;
}

bool startSection(Show& show, int at, const std::string& name)
{
    for (const ShowSection& s : showSections(show)) {
        if (at < s.first || at >= s.first + s.count) continue;
        if (s.name == name) return false;
        for (int i = at; i < s.first + s.count; ++i) show.stops[size_t(i)].section = name;
        return true;
    }
    return false;
}

namespace {
struct Hash {
    std::uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, size_t n)
    {
        for (const auto* c = static_cast<const unsigned char*>(p); n--; ++c) h = (h ^ *c) * 1099511628211ull;
    }
    template <class T> void value(const T& v) { bytes(&v, sizeof v); }
    void text(const std::string& s) { value(s.size()); bytes(s.data(), s.size()); }
    std::string str() const { return std::to_string(h); }
};
}  // namespace

std::string modelStamp(const Document& doc)
{
    Hash h;
    for (const Object& o : doc.objects()) {
        h.value(o.id);
        h.value(o.geometry.get());  // an edit replaces it
        h.value(o.layer);
        h.value(o.hidden);
        h.value(static_cast<unsigned int>(o.color));
        h.text(o.name);
        for (const auto& [k, v] : o.userStrings) { h.text(k); h.text(v); }
    }
    for (const Layer& l : doc.layers()) {
        h.text(l.name);
        h.value(static_cast<unsigned int>(l.color));
        h.value(l.visible);
        h.value(l.parent);
    }
    // the block definitions themselves: Document::blocksVersion also goes up on every undo
    for (const BlockDefinition& b : doc.blocks())
        for (const BlockMember& m : b.members) {
            h.value(m.object.geometry.get());
            h.value(m.object.layer);
            h.value(static_cast<unsigned int>(m.object.color));
        }
    return h.str();
}

StopSun stopSun(const ShowStop& stop, const ShadowSettings& settings)
{
    StopSun out;
    if (!stop.sun) return out;
    auto at = [&](double hours) -> std::optional<std::array<double, 3>> {
        ShadowSettings s = settings;
        s.hours = hours;
        if (const auto d = sunDirection(s)) return vectorToPage(*d);
        return std::nullopt;
    };
    const double a = *stop.sun, b = stop.animate == "sun" && stop.sunTo ? *stop.sunTo : a;
    const int steps = std::max(int(std::ceil(std::abs(b - a) * 10 - 1e-9)), a == b ? 0 : 1);  // six minutes: 1.5 degrees
    for (int i = 0; i <= steps; ++i) {
        const double h = steps ? a + (b - a) * i / steps : a;
        const auto d = at(h);
        if (!d) {
            out.cut = true;
            continue;
        }
        if (out.path.empty()) out.from = h;
        out.to = h;
        out.path.push_back(*d);
    }
    if (out.cut)
        for (int m = 0; m < 24 * 60; m += 5)
            if (at(m / 60.0)) out.up = std::array<double, 2>{out.up ? (*out.up)[0] : m / 60.0, m / 60.0};
    return out;
}

std::string sceneWithoutSun(const Document& doc, const ShowStop& stop)
{
    const std::string scene = builtinScene(stop.scene.empty() ? documentScene(doc) : stop.scene);
    return scene == "Studio" || scene == "Night" ? scene : std::string();
}

std::string stopPictureKey(const Document& doc, const Show& show, int i, const std::string& model)
{
    if (i < 0 || i >= int(show.stops.size())) return {};
    ShowStop s = show.stops[size_t(i)];
    s.title.clear();
    s.caption.clear();
    s.section.clear();
    s.hold = s.glide = 0;
    s.transition = "cut";
    s.walk = false;
    Hash h;
    h.text(stopJson(s));
    h.text(model);
    const int v = namedViewIndex(doc.namedViews(), s.view);
    if (v >= 0) h.text(cameraJson(pageCamera(doc.namedViews()[size_t(v)].view, ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters))));
    h.text(s.scene.empty() ? documentScene(doc) : s.scene);
    // the day and the place are the Sun settings', and so is the sun of a stop without an hour
    if (sceneWithoutSun(doc, s).empty()) {
        const StopSun sun = stopSun(s, shadowSettings());
        for (const double x : sun.path.empty() ? pageSun() : sun.path.front()) h.text(std::to_string(x));
    }
    for (const std::string& l : layersHiddenBy(doc, s.layerState)) h.text(l);
    return h.str();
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
