// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card THREE-RENDER (docs/commands/render_window.md): see RenderScene.h.
#include "core/RenderScene.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cmath>

#include "core/Document.h"
#include "core/LiveExport.h"
#include "core/NamedItems.h"
#include "core/Shadows.h"
#include "core/nodes/Json.h"

namespace dn::render {

const std::vector<std::string>& builtinScenes()
{
    // Card ENV: Coast, Island and Inland are environment scenes (Tidewater's WebGPU engine: env/env.html).
    static const std::vector<std::string> names{"Studio", "Daylight", "Waterfront", "Night", "Coast", "Island", "Inland"};
    return names;
}

std::string builtinScene(const std::string& text)
{
    size_t a = 0, b = text.size();
    while (a < b && std::isspace(static_cast<unsigned char>(text[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1]))) --b;
    const std::string t = text.substr(a, b - a);
    for (const std::string& n : builtinScenes()) {
        if (n.size() != t.size()) continue;
        bool same = true;
        for (size_t i = 0; i < n.size() && same; ++i)
            same = std::tolower(static_cast<unsigned char>(n[i])) == std::tolower(static_cast<unsigned char>(t[i]));
        if (same) return n;
    }
    return {};
}

std::string documentScene(const Document& doc)
{
    bool found = false;
    const std::string v = documentTextValue(doc, kSceneKey, &found);
    return found && !v.empty() ? v : std::string("Studio");
}

namespace {
struct OwnState {
    int shownId = 0;  // 0: not said (a file from before, or a built-in scene shown)
    std::string shownFrom;
    std::vector<OwnScene> kept;
};

int nextId(const OwnState& s)
{
    int top = 0;
    for (const OwnScene& k : s.kept) top = std::max(top, k.id);
    return top + 1;
}

OwnState readOwn(const Document& doc)
{
    OwnState s;
    if (const auto v = json::parse(documentTextValue(doc, kOwnScenesKey)); v && v->isObject()) {
        if (const json::Value* kept = v->get("kept"); kept && kept->isArray())
            for (const json::Value& e : kept->items) {
                OwnScene o{int(e.num("id", 0)), e.str("from"), e.str("code"), false};
                if (o.id > 0 && !o.code.empty()) s.kept.push_back(std::move(o));
            }
        if (const json::Value* shown = v->get("shown"); shown && shown->isObject()) {
            s.shownId = int(shown->num("id", 0));
            s.shownFrom = shown->str("from");
        }
    }
    if (!builtinScene(documentScene(doc)).empty()) {
        s.shownId = 0;
        s.shownFrom.clear();
    } else if (s.shownId <= 0) {
        s.shownId = nextId(s);
    }
    return s;
}

std::string ownText(const OwnState& s)
{
    if (s.kept.empty() && s.shownId <= 1 && s.shownFrom.empty()) return {};
    json::Value root = json::Value::object();
    if (s.shownId > 0) {
        json::Value o = json::Value::object();
        o.set("id", json::Value::number(s.shownId));
        o.set("from", json::Value::string(s.shownFrom));
        root.set("shown", std::move(o));
    }
    json::Value kept = json::Value::array();
    for (const OwnScene& k : s.kept) {
        json::Value o = json::Value::object();
        o.set("id", json::Value::number(k.id));
        o.set("from", json::Value::string(k.from));
        o.set("code", json::Value::string(k.code));
        kept.push(std::move(o));
    }
    root.set("kept", std::move(kept));
    return json::write(root);
}

void store(Document& doc, const std::string& value, const OwnState& s, const std::string& step)
{
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    doc.changeDocumentText(kOwnScenesKey, ownText(s), step);
    doc.changeDocumentText(kSceneKey, value, step);
    if (own) doc.endUndo();
}
}  // namespace

std::vector<OwnScene> ownScenes(const Document& doc)
{
    OwnState s = readOwn(doc);
    if (s.shownId > 0) s.kept.push_back({s.shownId, s.shownFrom, documentScene(doc), true});
    std::sort(s.kept.begin(), s.kept.end(), [](const OwnScene& a, const OwnScene& b) { return a.id < b.id; });
    return s.kept;
}

bool changeScene(Document& doc, const std::string& value, const std::string& step, const std::string& from)
{
    const std::string was = documentScene(doc);
    if (was == value) return false;
    OwnState s = readOwn(doc);
    const bool builtin = !builtinScene(value).empty();
    OwnScene back;
    for (size_t i = 0; !builtin && i < s.kept.size(); ++i)
        if (s.kept[i].code == value) {
            back = s.kept[i];
            back.shown = true;
            s.kept.erase(s.kept.begin() + std::ptrdiff_t(i));
            break;
        }
    const int fresh = std::max(nextId(s), s.shownId + 1);
    // An environment scene (the site, its plants) and a three.js scene are never each other's next version.
    const auto environment = [](const std::string& code) { return code.find("renderer = 'environment'") != std::string::npos; };
    if (s.shownId > 0 && (builtin || back.shown || environment(was) != environment(value))) {
        s.kept.push_back({s.shownId, s.shownFrom, was, false});
        s.shownId = 0;
        s.shownFrom.clear();
    }
    if (back.shown) {
        s.shownId = back.id;
        s.shownFrom = back.from;
    } else if (!builtin && s.shownId == 0) {
        s.shownId = fresh;
        s.shownFrom = from;
    }
    store(doc, value, s, step);
    return true;
}

bool removeOwnScene(Document& doc, const std::string& step)
{
    OwnState s = readOwn(doc);
    if (s.shownId == 0) return false;
    s.shownId = 0;
    s.shownFrom.clear();
    store(doc, "Studio", s, step);
    return true;
}

std::array<double, 3> pointToPage(const ON_3dPoint& p, double s) { return {p.x * s, p.z * s, -p.y * s}; }

std::array<double, 3> vectorToPage(const ON_3dVector& v)
{
    ON_3dVector u = v;
    if (!u.Unitize()) u = ON_3dVector(0, 0, 1);
    return {u.x, u.z, -u.y};
}

Camera pageCamera(const ON_3dPoint& eye, const ON_3dPoint& target, const ON_3dVector& up, bool parallel, double lens,
                  double parallelHeight, int width, int height, double s)
{
    Camera c;
    c.eye = pointToPage(eye, s);
    c.target = pointToPage(target, s);
    c.up = vectorToPage(up);
    c.parallel = parallel;
    if (parallel) {
        c.height = std::max(parallelHeight * s, 1e-6);
    } else {
        // The shorter side of the picture is the film's 24 mm: the vertical angle in a landscape view; in a portrait one
        // the vertical side is longer by height / width.
        const double l = lens > 1e-6 ? lens : 50.0;
        double half = 12.0 / l;
        if (width > 0 && height > width) half *= double(height) / double(width);
        c.fov = 2 * std::atan(half) * 180.0 / ON_PI;
    }
    return c;
}

Camera pageCamera(const ON_3dmView& view, double s)
{
    const ON_Viewport& vp = view.m_vp;
    double l = 0, r = 0, b = 0, t = 0, n = 0, f = 0;
    vp.GetFrustum(&l, &r, &b, &t, &n, &f);
    ON_3dPoint target = view.TargetPoint();
    if (!target.IsValid()) target = vp.CameraLocation() + vp.CameraDirection();
    Camera c;
    c.eye = pointToPage(vp.CameraLocation(), s);
    c.target = pointToPage(target, s);
    c.up = vectorToPage(vp.CameraUp());
    c.parallel = vp.IsParallelProjection();
    if (c.parallel) c.height = std::max((t - b) * s, 1e-6);
    else if (n > 0 && t > b) c.fov = 2 * std::atan(0.5 * (t - b) / n) * 180.0 / ON_PI;
    return c;
}

namespace {
json::Value triple(const std::array<double, 3>& a)
{
    json::Value v = json::Value::array();
    for (double x : a) v.push(json::Value::number(std::abs(x) < 1e-12 ? 0.0 : x));
    return v;
}
}  // namespace

std::string cameraJson(const Camera& c)
{
    json::Value o = json::Value::object();
    o.set("eye", triple(c.eye));
    o.set("target", triple(c.target));
    o.set("up", triple(c.up));
    o.set("fov", json::Value::number(c.fov));
    o.set("parallel", json::Value::boolean(c.parallel));
    o.set("height", json::Value::number(c.height));
    return json::write(o);
}

std::array<double, 3> pageSun()
{
    if (const auto d = sunDirection(shadowSettings())) return vectorToPage(*d);
    return vectorToPage(ON_3dVector(-0.45, -0.48, 0.75));  // an afternoon sun from the south west
}

void LiveVersions::noteWritten(const std::vector<std::string>& files)
{
    for (const std::string& f : files) ++m_versions[f];
}

int LiveVersions::version(const std::string& file) const
{
    const auto it = m_versions.find(file);
    return it == m_versions.end() ? 0 : it->second;
}

std::string LiveVersions::stateJson(const Document& doc, const LiveExport& live) const
{
    std::string folder = live.settings().folder;
    while (!folder.empty() && (folder.back() == '/' || folder.back() == '\\')) folder.pop_back();
    json::Value list = json::Value::array();
    for (const Object& o : doc.objects()) {
        const std::string whole = live.objectFile(o.id);
        if (whole.empty()) continue;
        if (whole.size() <= folder.size() + 1 || whole.compare(0, folder.size(), folder) != 0) continue;
        std::string rel = whole.substr(folder.size() + 1);
        for (char& c : rel)
            if (c == '\\') c = '/';
        json::Value e = json::Value::object();
        e.set("id", json::Value::number(double(o.id)));
        e.set("file", json::Value::string(rel));
        e.set("version", json::Value::number(version(rel)));
        e.set("name", json::Value::string(o.name));
        // its outermost group (the one a click picks): the environment's Building tool moves that group by itself
        if (!o.groups.empty()) {
            e.set("group", json::Value::number(double(o.groups.back().id)));
            e.set("groupName", json::Value::string(o.groups.back().name));
        }
        list.push(std::move(e));
    }
    json::Value root = json::Value::object();
    root.set("objects", std::move(list));
    return json::write(root);
}

std::string materialLine(const std::vector<int>& ids, const std::string& material)
{
    std::string list;
    for (int id : ids) list += (list.empty() ? "" : ", ") + std::to_string(id);
    std::string m = material;
    while (!m.empty() && std::isspace(static_cast<unsigned char>(m.back()))) m.pop_back();
    while (!m.empty() && std::isspace(static_cast<unsigned char>(m.front()))) m.erase(m.begin());
    while (!m.empty() && m.back() == ';') m.pop_back();
    bool name = !m.empty();
    for (char c : m) name = name && (std::isalpha(static_cast<unsigned char>(c)) || c == ' ' || c == '-');
    return "    sf.material({ ids: [" + list + "] }, " + (name ? "sf.preset('" + m + "')" : m) + ");";
}

std::string addMaterialLine(const std::string& code, const std::string& line)
{
    const size_t end = code.rfind(kMaterialsEnd);
    if (code.find(kMaterialsBegin) != std::string::npos && end != std::string::npos)
        return code.substr(0, end) + line + "\n" + code.substr(end);
    std::string out = code;
    if (!out.empty() && out.back() != '\n') out += "\n";
    return out + "\n" + kMaterialsBegin + "\nexport function materials(sf) {\n" + line + "\n" + kMaterialsEnd + "\n";
}

std::string environmentLine(const std::string& path, double intensity, double rotationDegrees, bool background)
{
    std::string q;
    for (char c : path) {
        if (c == '\\' || c == '\'') q += '\\';
        if (c == '\n' || c == '\r') continue;
        q += c;
    }
    char tail[160];
    std::snprintf(tail, sizeof tail, "', { intensity: %g, rotation: %g, background: %s });", intensity, rotationDegrees, background ? "true" : "false");
    return "    sf.environment('" + q + tail;
}

std::string setEnvironmentLine(const std::string& code, const std::string& line)
{
    std::string out = code;
    // An environment line in the materials block before: taken out.
    const size_t begin = out.find(kMaterialsBegin);
    if (begin != std::string::npos) {
        size_t at = out.find("    sf.environment(", begin);
        const size_t end = out.rfind(kMaterialsEnd);
        if (at != std::string::npos && end != std::string::npos && at < end) {
            const size_t eol = out.find('\n', at);
            out.erase(at, eol == std::string::npos ? std::string::npos : eol - at + 1);
        }
    }
    return line.empty() ? out : addMaterialLine(out, line);
}

}  // namespace dn::render
