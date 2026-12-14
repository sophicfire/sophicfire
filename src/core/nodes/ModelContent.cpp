// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N: object attributes on geometry values, model content, and baking them (ModelContent.h).
#include "core/nodes/ModelContent.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/AnnotationStyles.h"
#include "core/Blocks.h"
#include "core/DocSettings.h"
#include "core/Tr.h"

namespace dn::nodes::model {

ON_OBJECT_IMPLEMENT(ContentObject, ON_Geometry, "9E3A6B70-21C4-4B88-A0D5-4C6F2E9B1D37");

namespace {

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}
ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The user strings the attributes travel as.
const wchar_t* const kLayer = L"dnurbs.layer";
const wchar_t* const kName = L"dnurbs.name";
const wchar_t* const kColour = L"dnurbs.display_colour";  // the clustering nodes' key (batch 23 card C): drawn in it
const wchar_t* const kLinetype = L"dnurbs.linetype";
const wchar_t* const kPrintColour = L"dnurbs.print_colour";
const wchar_t* const kPrintWidth = L"dnurbs.print_width";
const wchar_t* const kHidden = L"dnurbs.hidden";
const wchar_t* const kLocked = L"dnurbs.locked";
const wchar_t* const kDisplayMode = L"dnurbs.display_mode";
const wchar_t* const kStyle = L"dnurbs.style";
const wchar_t* const kUuid = L"dnurbs.uuid";
const wchar_t* const kUserText = L"dnurbs.user_text";  // key=value lines
const wchar_t* const kHatch = L"dnurbs.hatch_pattern";

std::optional<std::string> getString(const ON_Geometry& g, const wchar_t* key)
{
    ON_wString s;
    if (!g.GetUserString(key, s)) return std::nullopt;
    return utf8(s);
}
void setString(ON_Geometry& g, const wchar_t* key, const std::optional<std::string>& v)
{
    if (v) g.SetUserString(key, wide(*v));
}

std::string escapeLine(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '=') o += "\\e";
        else o += c;
    }
    return o;
}
std::string unescapeLine(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char n = s[++i];
            o += n == 'n' ? '\n' : n == 'e' ? '=' : n;
        } else o += s[i];
    }
    return o;
}

std::string numberText(double d)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.12g", d);
    return b;
}

}  // namespace

// ---- colours

std::optional<ON_Color> readColour(const std::string& raw)
{
    std::string t;
    for (char c : raw)
        if (!std::isspace(static_cast<unsigned char>(c))) t += c;
    if (t.empty()) return std::nullopt;
    if (t[0] == '#') {
        std::string h = t.substr(1);
        if (h.size() == 3) h = std::string{h[0], h[0], h[1], h[1], h[2], h[2]};
        if (h.size() != 6 && h.size() != 8) return std::nullopt;
        unsigned v = 0;
        for (char c : h) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return std::nullopt;
            v = v * 16 + unsigned(std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10);
        }
        if (h.size() == 8) return ON_Color(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255), 255 - int(v >> 24));  // #aarrggbb
        return ON_Color(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255));
    }
    if (std::isdigit(static_cast<unsigned char>(t[0]))) {
        std::vector<int> parts;
        size_t at = 0;
        while (at <= t.size()) {
            const size_t comma = t.find(',', at);
            const std::string piece = t.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
            char* end = nullptr;
            const double d = std::strtod(piece.c_str(), &end);
            if (piece.empty() || !end || *end) return std::nullopt;
            parts.push_back(std::clamp(int(d + 0.5), 0, 255));
            if (comma == std::string::npos) break;
            at = comma + 1;
        }
        if (parts.size() == 3) return ON_Color(parts[0], parts[1], parts[2]);
        if (parts.size() == 4) return ON_Color(parts[0], parts[1], parts[2], 255 - parts[3]);
        return std::nullopt;
    }
    static const std::map<std::string, unsigned> names = {
        {"black", 0x000000}, {"white", 0xffffff}, {"red", 0xff0000},   {"green", 0x00a000}, {"blue", 0x0000ff},
        {"yellow", 0xffff00}, {"cyan", 0x00ffff}, {"magenta", 0xff00ff}, {"grey", 0x808080}, {"gray", 0x808080},
        {"orange", 0xff8000}, {"purple", 0x800080}, {"brown", 0x8b4513}, {"pink", 0xffc0cb}};
    const auto it = names.find(lower(t));
    if (it == names.end()) return std::nullopt;
    return ON_Color(int((it->second >> 16) & 255), int((it->second >> 8) & 255), int(it->second & 255));
}

std::string colourText(const ON_Color& c)
{
    char b[16];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return b;
}

// ---- attributes

Attrs attrsOf(const ON_Geometry& g)
{
    Attrs a;
    a.layer = getString(g, kLayer);
    a.name = getString(g, kName);
    a.linetype = getString(g, kLinetype);
    a.displayMode = getString(g, kDisplayMode);
    a.style = getString(g, kStyle);
    a.uuid = getString(g, kUuid);
    a.hatchPattern = getString(g, kHatch);
    if (auto c = getString(g, kColour)) a.colour = readColour(*c);
    if (auto c = getString(g, kPrintColour)) a.printColour = readColour(*c);
    if (auto w = getString(g, kPrintWidth)) a.printWidth = std::strtod(w->c_str(), nullptr);
    if (auto h = getString(g, kHidden)) a.hidden = *h == "1";
    if (auto l = getString(g, kLocked)) a.locked = *l == "1";
    if (auto t = getString(g, kUserText)) {
        std::vector<std::pair<std::string, std::string>> kv;
        size_t at = 0;
        while (at < t->size()) {
            size_t nl = t->find('\n', at);
            if (nl == std::string::npos) nl = t->size();
            const std::string line = t->substr(at, nl - at);
            const size_t eq = line.find('=');
            if (eq != std::string::npos) kv.emplace_back(unescapeLine(line.substr(0, eq)), unescapeLine(line.substr(eq + 1)));
            at = nl + 1;
        }
        a.userText = std::move(kv);
    }
    return a;
}

void putAttrs(ON_Geometry& g, const Attrs& a)
{
    setString(g, kLayer, a.layer);
    setString(g, kName, a.name);
    setString(g, kLinetype, a.linetype);
    setString(g, kDisplayMode, a.displayMode);
    setString(g, kStyle, a.style);
    setString(g, kUuid, a.uuid);
    setString(g, kHatch, a.hatchPattern);
    if (a.colour) g.SetUserString(kColour, wide(colourText(*a.colour)));
    if (a.printColour) g.SetUserString(kPrintColour, wide(colourText(*a.printColour)));
    if (a.printWidth) g.SetUserString(kPrintWidth, wide(numberText(*a.printWidth)));
    if (a.hidden) g.SetUserString(kHidden, *a.hidden ? L"1" : L"0");
    if (a.locked) g.SetUserString(kLocked, *a.locked ? L"1" : L"0");
    if (a.userText) {
        std::string t;
        for (const auto& [k, v] : *a.userText) t += escapeLine(k) + "=" + escapeLine(v) + "\n";
        g.SetUserString(kUserText, wide(t));
    }
}

void stripAttrs(ON_Geometry& g)
{
    for (const wchar_t* k : {kLayer, kName, kColour, kLinetype, kPrintColour, kPrintWidth, kHidden, kLocked, kDisplayMode, kStyle, kUuid, kUserText, kHatch})
        g.SetUserString(k, nullptr);
}

std::shared_ptr<ON_Geometry> withAttrs(const ON_Geometry& g, const Attrs& a)
{
    std::shared_ptr<ON_Geometry> copy(static_cast<ON_Geometry*>(g.Duplicate()));
    if (copy) putAttrs(*copy, a);
    return copy;
}

std::string layerPath(const Document& doc, int index)
{
    const auto& layers = doc.layers();
    std::string path;
    for (int i = index, guard = 0; i >= 0 && i < int(layers.size()) && guard < 64; i = layers[size_t(i)].parent, ++guard)
        path = path.empty() ? layers[size_t(i)].name : layers[size_t(i)].name + "::" + path;
    return path;
}

int findLayer(const Document& doc, const std::string& path)
{
    const std::string want = lower(path);
    if (want.empty()) return -1;
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (lower(layerPath(doc, i)) == want) return i;
    int found = -1, count = 0;
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (lower(doc.layers()[size_t(i)].name) == want) {
            found = i;
            ++count;
        }
    return count == 1 ? found : -1;
}

int ensureLayer(Document& doc, const std::string& path)
{
    if (path.empty()) return -1;
    if (const int i = findLayer(doc, path); i >= 0) return i;
    int parent = -1;
    size_t at = 0;
    std::string sofar;
    while (true) {
        const size_t sep = path.find("::", at);
        const std::string part = path.substr(at, sep == std::string::npos ? std::string::npos : sep - at);
        sofar = sofar.empty() ? part : sofar + "::" + part;
        int i = -1;
        for (int k = 0; k < int(doc.layers().size()); ++k)
            if (lower(layerPath(doc, k)) == lower(sofar)) i = k;
        if (i < 0) {
            Layer l = doc.newLayer();
            l.name = part.empty() ? "Layer" : part;
            l.parent = parent;
            i = doc.addLayer(l);
        }
        parent = i;
        if (sep == std::string::npos) break;
        at = sep + 2;
    }
    return parent;
}

Value objectValue(const Document& doc, const Object& o)
{
    Attrs a;
    a.layer = layerPath(doc, o.layer);
    if (!o.name.empty()) a.name = o.name;
    if (o.color != ON_Color::UnsetColor) a.colour = o.color;
    if (o.linetype >= 0 && o.linetype < int(doc.linetypes().size())) a.linetype = utf8(doc.linetypes()[size_t(o.linetype)].Name());
    if (o.printColor != ON_Color::UnsetColor) a.printColour = o.printColor;
    if (o.printWidth != 0) a.printWidth = o.printWidth;
    if (o.hidden) a.hidden = true;
    if (o.locked) a.locked = true;
    if (!o.displayMode.empty()) a.displayMode = o.displayMode;
    if (!o.userStrings.empty()) a.userText = o.userStrings;
    char id[64] = {};
    ON_UuidToString(o.uuid, id);
    a.uuid = std::string("{") + id + "}";
    return Value::geometry(withAttrs(*o.geometry, a));
}

const Object* sourceObject(const Document& doc, const ON_Geometry& g)
{
    const auto id = getString(g, kUuid);
    if (!id) return nullptr;
    const ON_UUID u = ON_UuidFromString(id->c_str());
    return ON_UuidIsNil(u) ? nullptr : doc.findUuid(u);
}

bool wildcard(const std::string& pattern, const std::string& text)
{
    if (pattern.empty() || pattern == "*") return true;
    const std::string p = lower(pattern), t = lower(text);
    // Iterative match with backtracking to the last '*'.
    size_t pi = 0, ti = 0, star = std::string::npos, mark = 0;
    while (ti < t.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == t[ti])) {
            ++pi;
            ++ti;
        } else if (pi < p.size() && p[pi] == '*') {
            star = pi++;
            mark = ti;
        } else if (star != std::string::npos) {
            pi = star + 1;
            ti = ++mark;
        } else return false;
    }
    while (pi < p.size() && p[pi] == '*') ++pi;
    return pi == p.size();
}

// ---- content

Value content(std::shared_ptr<ContentObject> c) { return Value::geometry(std::move(c)); }

const ContentObject* contentOf(const Value& v)
{
    const auto* g = v.asGeometry();
    return g && *g ? ContentObject::Cast(g->get()) : nullptr;
}

std::string contentText(const ContentObject& c)
{
    static const std::map<std::string, const char*> words = {
        {"layer", "Layer"}, {"block", "Block definition"}, {"linetype", "Linetype"}, {"hatchpattern", "Hatch pattern"},
        {"style", "Annotation style"}, {"view", "Named view"}, {"location", "Earth location"}, {"drafting", "Drafting scale"}};
    const auto it = words.find(c.kind);
    const std::string what = it == words.end() ? c.kind : it->second;
    const std::string name = c.field("name");
    return name.empty() ? what : what + " " + name;
}

namespace {

bool fieldBool(const ContentObject& c, const char* k, bool& out)
{
    const auto it = c.fields.find(k);
    if (it == c.fields.end() || it->second.empty()) return false;
    out = it->second == "1" || lower(it->second) == "yes" || lower(it->second) == "true";
    return true;
}
bool fieldNumber(const ContentObject& c, const char* k, double& out)
{
    const auto it = c.fields.find(k);
    if (it == c.fields.end() || it->second.empty()) return false;
    char* end = nullptr;
    const double d = std::strtod(it->second.c_str(), &end);
    if (!end || *end) return false;
    out = d;
    return true;
}
ON_3dPoint fieldPoint(const ContentObject& c, const char* k, const ON_3dPoint& fallback)
{
    const std::string t = c.field(k);
    double x = 0, y = 0, z = 0;
    if (std::sscanf(t.c_str(), "%lf,%lf,%lf", &x, &y, &z) >= 2) return ON_3dPoint(x, y, z);
    return fallback;
}

Object memberObject(Document& doc, const ON_Geometry& g, const ON_Xform& toBase)
{
    Object o;
    std::unique_ptr<ON_Geometry> copy(static_cast<ON_Geometry*>(g.Duplicate()));
    const Attrs a = attrsOf(*copy);
    stripAttrs(*copy);
    copy->Transform(toBase);
    o.geometry = std::shared_ptr<const ON_Geometry>(copy.release());
    o.layer = a.layer ? std::max(0, ensureLayer(doc, *a.layer)) : std::max(0, doc.currentLayer());
    if (a.name) o.name = *a.name;
    if (a.colour) o.color = *a.colour;
    if (a.linetype) o.linetype = doc.linetypeIndex(std::wstring(wide(*a.linetype).Array()));
    return o;
}

}  // namespace

bool applyContent(Document& doc, const ContentObject& c, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    const std::string name = c.field("name");
    if (c.kind == "layer") {
        if (name.empty()) return fail(tr("A layer needs a name."));
        const int i = ensureLayer(doc, name);
        if (i < 0) return fail(tr("A layer needs a name."));
        Layer l = doc.layers()[size_t(i)];
        bool b = false;
        if (fieldBool(c, "hidden", b)) l.visible = !b;
        if (fieldBool(c, "locked", b)) l.locked = b;
        if (auto col = readColour(c.field("colour"))) l.color = *col;
        if (auto col = readColour(c.field("printcolour"))) l.printColor = *col;
        double w = 0;
        if (fieldNumber(c, "printwidth", w)) l.printWidth = w;
        if (const std::string lt = c.field("linetype"); !lt.empty())
            l.linetype = lower(lt) == "continuous" ? -1 : doc.linetypeIndex(std::wstring(wide(lt).Array()));
        if (!(l == doc.layers()[size_t(i)])) {
            std::string w2;
            if (!doc.setLayer(i, l, &w2)) return fail(w2);
        }
        return true;
    }
    if (c.kind == "block") {
        if (name.empty()) return fail(tr("A block definition needs a name."));
        BlockDefinition def;
        const BlockDefinition* old = doc.blockNamed(name);
        def.id = old ? old->id : ON_UuidFromString(c.field("id").c_str());
        if (ON_UuidIsNil(def.id)) ON_CreateUuid(def.id);
        def.name = name;
        def.description = c.field("description");
        def.linked = c.field("linked") == "yes";  // card 72H: Import Block Definition's Link
        def.linkedFile = c.field("linkedFile");
        const ON_3dPoint base = fieldPoint(c, "base", ON_3dPoint::Origin);
        const ON_Xform toBase = ON_Xform::TranslationTransformation(ON_3dPoint::Origin - base);
        for (const auto& m : c.members)
            if (m) def.members.push_back({memberObject(doc, *m, toBase), false, false});
        if (def.members.empty()) return fail(tr("Block definition %1 has no objects.", name));
        doc.setBlock(def);
        return true;
    }
    if (c.kind == "linetype") {
        const auto* lt = ON_Linetype::Cast(c.payload.get());
        if (!lt || name.empty()) return fail(tr("A linetype needs a name and segments."));
        std::vector<ON_Linetype> list = doc.linetypes();
        ON_Linetype put(*lt);
        put.SetName(wide(name));
        bool found = false;
        for (ON_Linetype& l : list)
            if (ON_wString::EqualOrdinal(l.Name(), put.Name(), true)) {
                put.SetId(l.Id());
                l = put;
                found = true;
            }
        if (!found) {
            ON_UUID id;
            ON_CreateUuid(id);
            put.SetId(id);
            list.push_back(put);
        }
        doc.changeLinetypes(std::move(list));
        return true;
    }
    if (c.kind == "hatchpattern") {
        const auto* hp = ON_HatchPattern::Cast(c.payload.get());
        if (!hp || name.empty()) return fail(tr("A hatch pattern needs a name."));
        std::vector<ON_HatchPattern> list = doc.hatchPatterns();
        ON_HatchPattern put(*hp);
        put.SetName(wide(name));
        bool found = false;
        for (ON_HatchPattern& p : list)
            if (ON_wString::EqualOrdinal(p.Name(), put.Name(), true)) {
                put.SetId(p.Id());
                p = put;
                found = true;
            }
        if (!found) {
            ON_UUID id;
            ON_CreateUuid(id);
            put.SetId(id);
            list.push_back(put);
        }
        doc.setHatchPatterns(std::move(list));  // the hatch pattern table keeps no undo of its own (as the Hatch command)
        return true;
    }
    if (c.kind == "style") {
        const auto* ds = ON_DimStyle::Cast(c.payload.get());
        if (!ds || name.empty()) return fail(tr("An annotation style needs a name."));
        ON_DimStyle put(*ds);
        put.SetName(wide(name));
        if (auto old = annotationStyleNamed(doc, name)) put.SetId(old->Id());
        else {
            ON_UUID id;
            ON_CreateUuid(id);
            put.SetId(id);
        }
        putAnnotationStyle(doc, put);
        return true;
    }
    if (c.kind == "view") {
        if (name.empty()) return fail(tr("A named view needs a name."));
        NamedView v;
        v.name = name;
        const ON_3dPoint eye = fieldPoint(c, "location", ON_3dPoint(0, -100, 50)), target = fieldPoint(c, "target", ON_3dPoint::Origin);
        bool persp = true;
        fieldBool(c, "perspective", persp);
        double lens = 50;
        fieldNumber(c, "lens", lens);
        ON_Viewport vp;
        if (persp) vp.SetProjection(ON::perspective_view);
        else vp.SetProjection(ON::parallel_view);
        ON_3dVector dir = target - eye;
        if (!dir.Unitize()) return fail(tr("The view's location and target must differ."));
        ON_3dVector up = ON_3dVector::ZAxis;
        if (std::abs(dir * up) > 0.999) up = ON_3dVector::YAxis;
        vp.SetCameraLocation(eye);
        vp.SetCameraDirection(dir);
        vp.SetCameraUp(up);
        vp.SetTargetPoint(target);
        if (persp) vp.SetCamera35mmLensLength(lens);
        v.view.m_vp = vp;
        v.view.m_name = wide(name);
        doc.setNamedViews(withNamedView(doc.namedViews(), v));
        return true;
    }
    if (c.kind == "location" || c.kind == "drafting") {
        DocSettings s = doc.settings();
        double d = 0;
        bool b = false;
        if (c.kind == "location") {
            EarthLocation& e = s.extras.location;
            e.set = true;
            if (fieldNumber(c, "latitude", d)) e.latitude = d;
            if (fieldNumber(c, "longitude", d)) e.longitude = d;
            if (fieldNumber(c, "elevation", d)) e.elevation = d;
            if (fieldNumber(c, "north", d)) e.north = d;
            e.modelPoint = fieldPoint(c, "anchor", e.modelPoint);
        } else {
            if (fieldBool(c, "modelscaling", b)) s.modelSpaceScaling = b;
            if (fieldBool(c, "layoutscaling", b)) s.extras.layoutSpaceScaling = b;
            if (fieldNumber(c, "linetypescale", d) && d > 0) s.linetypeScale = d;
            if (fieldBool(c, "hatchbyview", b)) doc.setHatchScaledByView(b);
        }
        doc.changeSettings(s);
        return true;
    }
    return fail(tr("Unknown content: %1", c.kind));
}

ObjectId addWithAttrs(Document& doc, const ON_Geometry& g)
{
    const Attrs a = attrsOf(g);
    std::unique_ptr<ON_Geometry> copy(static_cast<ON_Geometry*>(g.Duplicate()));
    if (!copy) return 0;
    stripAttrs(*copy);
    if (a.style)
        if (auto* an = ON_Annotation::Cast(copy.get()))
            if (auto s = annotationStyleNamed(doc, *a.style)) an->SetDimensionStyleId(s->Id());
    if (a.hatchPattern)
        if (auto* h = ON_Hatch::Cast(copy.get()))
            if (const int i = doc.hatchPatternIndex(std::wstring(wide(*a.hatchPattern).Array())); i >= 0) h->SetPatternIndex(i);
    const int layer = a.layer ? ensureLayer(doc, *a.layer) : -1;
    const ObjectId id = doc.add(*copy, layer);
    if (!id) return 0;
    if (a.name) doc.setObjectName(id, *a.name);
    if (a.colour) doc.setObjectColor(id, *a.colour);
    if (a.linetype) {
        const int lt = lower(*a.linetype) == "continuous" ? -1 : doc.linetypeIndex(std::wstring(wide(*a.linetype).Array()));
        doc.setObjectLinetype(id, lt);
    }
    if (a.printColour) doc.setObjectPrintColor(id, *a.printColour);
    if (a.printWidth) doc.setObjectPrintWidth(id, *a.printWidth);
    if (a.displayMode) doc.setObjectDisplayMode(id, *a.displayMode);
    if (a.userText) doc.setObjectUserStrings(id, *a.userText);
    if (a.hidden.value_or(false) || a.locked.value_or(false)) doc.setState(id, a.hidden.value_or(false), a.locked.value_or(false));
    return id;
}

ModelHooks& modelHooks()
{
    static ModelHooks h;
    return h;
}

}  // namespace dn::nodes::model
