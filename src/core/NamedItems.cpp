// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/NamedItems.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/LayerNames.h"

namespace dn {

namespace {

std::string folded(const std::string& s)
{
    std::string o;
    for (char c : s) o += c == '_' ? ' ' : char(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

template <class T>
int indexByName(const std::vector<T>& list, const std::string& name)
{
    const std::string f = folded(name);
    for (size_t i = 0; i < list.size(); ++i)
        if (folded(list[i].name) == f) return int(i);
    return -1;
}

bool fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
    return false;
}

std::string trimmed(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

ON_wString wide(const std::string& utf8)
{
    return ON_wString(utf8.c_str());  // openNURBS converts UTF-8 to wchar_t
}

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return std::string(static_cast<const char*>(s));
}

// Text fields of the encodings: tabs, line ends and backslashes escaped.
std::string escape(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\t') o += "\\t";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else o += c;
    }
    return o;
}

std::string unescape(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char n = s[++i];
            o += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
        } else {
            o += s[i];
        }
    }
    return o;
}

std::vector<std::string> fields(const std::string& line)
{
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t tab = line.find('\t', start);
        out.push_back(unescape(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start)));
        if (tab == std::string::npos) break;
        start = tab + 1;
    }
    return out;
}

std::string num(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.17g", v);
    return buf;
}

double toNum(const std::string& s)
{
    return std::strtod(s.c_str(), nullptr);
}

std::string idText(const ON_UUID& id)
{
    char buf[64];
    ON_UuidToString(id, buf);
    return buf;
}

ON_UUID idFrom(const std::string& s)
{
    return ON_UuidFromString(s.c_str());
}

// A plane as nine numbers: origin, x axis, y axis.
std::string planeText(const ON_Plane& p)
{
    std::string o;
    for (const double v : {p.origin.x, p.origin.y, p.origin.z, p.xaxis.x, p.xaxis.y, p.xaxis.z, p.yaxis.x, p.yaxis.y, p.yaxis.z}) {
        if (!o.empty()) o += ' ';
        o += num(v);
    }
    return o;
}

ON_Plane planeFrom(const std::string& text)
{
    std::istringstream in(text);
    double v[9] = {};
    for (double& x : v) in >> x;
    ON_Plane p(ON_3dPoint(v[0], v[1], v[2]), ON_3dVector(v[3], v[4], v[5]), ON_3dVector(v[6], v[7], v[8]));
    return p.IsValid() ? p : ON_Plane::World_xy;
}

// A view as numbers: projection, camera place, direction and up, frustum, target, up lock and symmetries, construction
// plane (origin, x, y).
std::string viewText(const ON_3dmView& v)
{
    const ON_Viewport& vp = v.m_vp;
    double l = 0, r = 0, b = 0, t = 0, n = 0, f = 0;
    vp.GetFrustum(&l, &r, &b, &t, &n, &f);
    const ON_3dPoint eye = vp.CameraLocation(), target = vp.TargetPoint();
    const ON_3dVector dir = vp.CameraDirection(), up = vp.CameraUp();
    std::string o = vp.IsPerspectiveProjection() ? "1" : "0";
    for (const double x : {eye.x, eye.y, eye.z, dir.x, dir.y, dir.z, up.x, up.y, up.z, l, r, b, t, n, f})
        o += ' ' + num(x);
    const ON_3dPoint tp = target.IsValid() ? target : vp.FrustumCenterPoint(ON_UNSET_VALUE);
    for (const double x : {tp.x, tp.y, tp.z}) o += ' ' + num(x);
    o += vp.CameraUpIsLocked() ? " 1" : " 0";
    o += vp.FrustumIsLeftRightSymmetric() ? " 1" : " 0";
    o += vp.FrustumIsTopBottomSymmetric() ? " 1" : " 0";
    o += ' ' + planeText(v.m_cplane.m_plane);
    return o;
}

ON_3dmView viewFrom(const std::string& text)
{
    std::istringstream in(text);
    int persp = 0;
    in >> persp;
    double v[18] = {};
    for (double& x : v) in >> x;
    int lock = 0, lr = 1, tb = 1;
    in >> lock >> lr >> tb;
    double p[9] = {};
    for (double& x : p) in >> x;
    ON_3dmView view;
    ON_Viewport& vp = view.m_vp;
    vp.SetProjection(persp ? ON::perspective_view : ON::parallel_view);
    vp.SetCameraLocation(ON_3dPoint(v[0], v[1], v[2]));
    vp.SetCameraDirection(ON_3dVector(v[3], v[4], v[5]));
    vp.SetCameraUp(ON_3dVector(v[6], v[7], v[8]));
    vp.UnlockFrustumSymmetry();
    vp.SetFrustum(v[9], v[10], v[11], v[12], v[13], v[14]);
    vp.SetCameraUpLock(lock != 0);
    vp.SetFrustumLeftRightSymmetry(lr != 0);
    vp.SetFrustumTopBottomSymmetry(tb != 0);
    vp.SetTargetPoint(ON_3dPoint(v[15], v[16], v[17]));
    ON_Plane plane(ON_3dPoint(p[0], p[1], p[2]), ON_3dVector(p[3], p[4], p[5]), ON_3dVector(p[6], p[7], p[8]));
    if (plane.IsValid()) view.m_cplane.m_plane = plane;
    return view;
}

std::vector<std::string> lines(const std::string& text, const char* header)
{
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.rfind(header, 0) != 0) return out;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
    }
    return out;
}

std::vector<ObjectPlace> placesOf(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::vector<ObjectPlace> out;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && ON_UuidIsNotNil(o->uuid)) out.push_back({o->uuid, o->frame});
    return out;
}

bool samePlane(const ON_Plane& a, const ON_Plane& b)
{
    const double tol = 1e-9;
    return a.origin.DistanceTo(b.origin) < tol && (a.xaxis - b.xaxis).Length() < tol && (a.yaxis - b.yaxis).Length() < tol;
}

// The places put back, each object moved and turned from its frame now to the saved one. Returns how many moved.
int putBack(Document& doc, const std::vector<ObjectPlace>& places, int* missing)
{
    int moved = 0, gone = 0;
    for (const ObjectPlace& p : places) {
        const Object* o = doc.findUuid(p.object);
        if (!o) {
            ++gone;
            continue;
        }
        if (o->locked || samePlane(o->frame, p.frame)) continue;
        ON_Xform xf;
        xf.Rotation(o->frame, p.frame);
        std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
        if (!g || !g->Transform(xf)) continue;
        if (doc.replace(o->id, *g, &xf)) ++moved;
    }
    if (missing) *missing = gone;
    return moved;
}

struct Step {
    Document& doc;
    bool own;
    Step(Document& d, const char* name) : doc(d), own(!d.recording())
    {
        if (own) doc.beginUndo(name);
    }
    ~Step()
    {
        if (own) doc.endUndo();
    }
};

}  // namespace

int namedSelectionIndex(const Document& doc, const std::string& name) { return indexByName(doc.named().selections, name); }
int namedPositionIndex(const Document& doc, const std::string& name) { return indexByName(doc.named().positions, name); }
int snapshotIndex(const Document& doc, const std::string& name) { return indexByName(doc.named().snapshots, name); }

std::string nextFreeName(const std::vector<std::string>& used, const std::string& stem)
{
    for (int i = 1;; ++i) {
        char buf[16];
        std::snprintf(buf, sizeof buf, " %02d", i);
        const std::string n = stem + buf;
        if (std::none_of(used.begin(), used.end(), [&](const std::string& u) { return folded(u) == folded(n); })) return n;
    }
}

// ---------------------------------------------------------------- named selections

bool saveNamedSelection(Document& doc, const std::string& name, const std::vector<ObjectId>& ids, std::string* why)
{
    const std::string n = trimmed(name);
    if (n.empty()) return fail(why, "A named selection needs a name.");
    NamedSelection s{n, {}};
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && ON_UuidIsNotNil(o->uuid)) s.objects.push_back(o->uuid);
    if (s.objects.empty()) return fail(why, "Select the objects to name first.");
    auto& list = doc.named().selections;
    if (const int i = namedSelectionIndex(doc, n); i >= 0) list[size_t(i)] = std::move(s);
    else list.push_back(std::move(s));
    return true;
}

std::vector<ObjectId> namedSelectionObjects(const Document& doc, int index, int* missing, int* unavailable)
{
    std::vector<ObjectId> out;
    int gone = 0, off = 0;
    if (index >= 0 && index < int(doc.named().selections.size()))
        for (const ON_UUID& u : doc.named().selections[size_t(index)].objects) {
            const Object* o = doc.findUuid(u);
            if (!o) ++gone;
            else if (!doc.isSelectable(*o)) ++off;
            else out.push_back(o->id);
        }
    if (missing) *missing = gone;
    if (unavailable) *unavailable = off;
    return out;
}

int selectNamedSelection(Document& doc, int index, bool add, int* missing)
{
    std::vector<ObjectId> ids = namedSelectionObjects(doc, index, missing);
    if (add)
        for (ObjectId id : doc.selected())
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.insert(ids.begin(), id);
    doc.setSelection(ids);
    return int(doc.selected().size());
}

// ---------------------------------------------------------------- named positions

bool saveNamedPosition(Document& doc, const std::string& name, const std::vector<ObjectId>& ids, std::string* why)
{
    const std::string n = trimmed(name);
    if (n.empty()) return fail(why, "A named position needs a name.");
    NamedPosition p{n, placesOf(doc, ids)};
    if (p.places.empty()) return fail(why, "Select the objects whose position to save first.");
    auto& list = doc.named().positions;
    if (const int i = namedPositionIndex(doc, n); i >= 0) list[size_t(i)] = std::move(p);
    else list.push_back(std::move(p));
    return true;
}

int restoreNamedPosition(Document& doc, int index, int* missing)
{
    if (index < 0 || index >= int(doc.named().positions.size())) {
        if (missing) *missing = 0;
        return 0;
    }
    const std::vector<ObjectPlace> places = doc.named().positions[size_t(index)].places;
    Step step(doc, "NamedPosition");
    return putBack(doc, places, missing);
}

// ---------------------------------------------------------------- snapshots

Snapshot captureSnapshot(const Document& doc, const std::string& name, const SnapshotParts& parts)
{
    Snapshot s;
    s.name = trimmed(name);
    s.parts = parts;
    if (parts.layers)
        for (int i = 0; i < int(doc.layers().size()); ++i)
            s.layers.push_back({layerFullName(doc, i), doc.layers()[size_t(i)].visible, doc.layers()[size_t(i)].locked});
    if (parts.positions) {
        std::vector<ObjectId> all;
        for (const Object& o : doc.objects()) all.push_back(o.id);
        s.places = placesOf(doc, all);
    }
    if (parts.selection)
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id)) s.selection.push_back(o->uuid);
    return s;
}

bool restoreSnapshotModel(Document& doc, const Snapshot& s, int* missing)
{
    Step step(doc, "Snapshot");
    int gone = 0;
    if (s.parts.layers && !s.layers.empty()) {
        std::map<std::string, SnapshotLayer> byName;
        for (const auto& e : s.layers) byName[e.layer] = e;
        std::vector<Layer> want = doc.layers();
        for (int i = 0; i < int(want.size()); ++i)
            if (auto e = byName.find(layerFullName(doc, i)); e != byName.end()) {
                want[size_t(i)].visible = e->second.visible;
                want[size_t(i)].locked = e->second.locked;
            }
        auto shownIn = [&](int layer) {
            for (int i = layer, guard = 0; i >= 0 && i < int(want.size()) && guard < 1000; i = want[size_t(i)].parent, ++guard)
                if (!want[size_t(i)].visible) return false;
            return true;
        };
        if (!shownIn(doc.currentLayer()))
            for (int i = 0; i < int(want.size()); ++i)
                if (shownIn(i)) {
                    doc.setCurrentLayer(i);
                    break;
                }
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < int(want.size()); ++i) {
                if ((pass == 0) != want[size_t(i)].visible) continue;
                Layer l = doc.layers()[size_t(i)];
                l.visible = want[size_t(i)].visible;
                l.locked = want[size_t(i)].locked;
                doc.setLayer(i, l);
            }
    }
    if (s.parts.positions) {
        int g = 0;
        putBack(doc, s.places, &g);
        gone += g;
    }
    if (s.parts.selection) {
        std::vector<ObjectId> ids;
        for (const ON_UUID& u : s.selection) {
            if (const Object* o = doc.findUuid(u)) ids.push_back(o->id);
            else if (!s.parts.positions) ++gone;
        }
        doc.setSelection(ids);
    }
    if (missing) *missing = gone;
    return true;
}

// ---------------------------------------------------------------- renaming and deleting

bool renameNamedItem(Document& doc, int kind, int index, const std::string& name, std::string* why)
{
    const std::string n = trimmed(name);
    if (n.empty()) return fail(why, "A name cannot be empty.");
    NamedItems& items = doc.named();
    auto apply = [&](auto& list) {
        if (index < 0 || index >= int(list.size())) return fail(why, "No such item.");
        const int other = indexByName(list, n);
        if (other >= 0 && other != index) return fail(why, "Another one is named \"" + n + "\".");
        list[size_t(index)].name = n;
        return true;
    };
    if (kind == 0) return apply(items.selections);
    if (kind == 1) return apply(items.positions);
    return apply(items.snapshots);
}

bool deleteNamedItem(Document& doc, int kind, int index)
{
    NamedItems& items = doc.named();
    auto apply = [&](auto& list) {
        if (index < 0 || index >= int(list.size())) return false;
        list.erase(list.begin() + index);
        return true;
    };
    if (kind == 0) return apply(items.selections);
    if (kind == 1) return apply(items.positions);
    return apply(items.snapshots);
}

// ---------------------------------------------------------------- document text

std::string documentTextValue(const Document& doc, const std::string& key, bool* found)
{
    for (const auto& [k, v] : doc.named().documentText)
        if (k == key) {
            if (found) *found = true;
            return v;
        }
    if (found) *found = false;
    return {};
}

void setDocumentText(Document& doc, const std::string& key, const std::string& value)
{
    auto& list = doc.named().documentText;
    auto it = std::find_if(list.begin(), list.end(), [&](const auto& kv) { return kv.first == key; });
    if (value.empty()) {
        if (it != list.end()) list.erase(it);
        return;
    }
    if (it != list.end()) it->second = value;
    else list.emplace_back(key, value);
}

std::string expandDocumentText(const Document& doc, const std::string& text)
{
    std::string out;
    size_t at = 0;
    for (;;) {
        const size_t open = text.find("%<", at);
        if (open == std::string::npos) break;
        const size_t close = text.find(">%", open + 2);
        if (close == std::string::npos) break;
        const std::string inner = text.substr(open + 2, close - open - 2);
        // DocumentText("key") (any case for the function's name).
        const size_t paren = inner.find('(');
        std::string fn = folded(trimmed(inner.substr(0, paren)));
        if (paren != std::string::npos && fn == "documenttext" && inner.back() == ')') {
            std::string arg = trimmed(inner.substr(paren + 1, inner.size() - paren - 2));
            if (arg.size() >= 2 && arg.front() == '"' && arg.back() == '"') arg = arg.substr(1, arg.size() - 2);
            bool found = false;
            const std::string v = documentTextValue(doc, arg, &found);
            out += text.substr(at, open - at) + (found ? v : std::string("####"));
        } else {
            out += text.substr(at, close + 2 - at);  // another field: left as it is
        }
        at = close + 2;
    }
    return out + text.substr(at);
}

// ---------------------------------------------------------------- linetypes

bool parseLinetypeSegments(const std::string& text, std::vector<double>& out)
{
    out.clear();
    std::string t = text;
    for (char& c : t)
        if (c == ',' || c == ';') c = ' ';
    std::istringstream in(t);
    std::string word;
    while (in >> word) {
        char* end = nullptr;
        const double v = std::strtod(word.c_str(), &end);
        if (!end || *end != 0 || !std::isfinite(v) || std::abs(v) <= 0) return false;
        out.push_back(std::abs(v));
    }
    return !out.empty();
}

std::string linetypeSegmentsText(const ON_Linetype& lt)
{
    std::string o;
    bool gaps = false;  // without a gap it is a solid line: no pattern
    for (int i = 0; i < lt.SegmentCount(); ++i) gaps = gaps || lt.Segment(i).m_seg_type == ON_LinetypeSegment::eSegType::stSpace;
    if (!gaps) return o;
    for (int i = 0; i < lt.SegmentCount(); ++i) {
        const ON_LinetypeSegment s = lt.Segment(i);
        char buf[40];
        std::snprintf(buf, sizeof buf, "%g", std::abs(s.m_length));
        if (!o.empty()) o += ' ';
        if (s.m_seg_type == ON_LinetypeSegment::eSegType::stSpace) o += '-';
        o += buf;
    }
    return o;
}

namespace {
// A linetype of its own (a copy of a standard one may have its name locked): same id, name and segments as asked.
ON_Linetype madeLinetype(const ON_UUID& id, const std::string& name, const std::vector<double>& segments)
{
    ON_Linetype lt;
    lt.SetId(ON_UuidIsNil(id) ? ON_CreateId() : id);
    lt.SetName(wide(name));
    for (size_t i = 0; i < segments.size(); ++i)
        lt.AppendSegment(ON_LinetypeSegment(segments[i], i % 2 == 0 ? ON_LinetypeSegment::eSegType::stLine : ON_LinetypeSegment::eSegType::stSpace));
    return lt;
}

std::vector<double> segmentsOf(const ON_Linetype& lt)
{
    std::vector<double> v;
    for (int i = 0; i < lt.SegmentCount(); ++i) v.push_back(std::abs(lt.Segment(i).m_length));
    return v;
}

bool nameTaken(const Document& doc, const std::string& name, int except)
{
    for (int i = 0; i < int(doc.linetypes().size()); ++i)
        if (i != except && folded(utf8(doc.linetypes()[size_t(i)].Name())) == folded(name)) return true;
    return folded(name) == "continuous" || folded(name) == "bylayer" || folded(name) == "byparent";
}
}  // namespace

int addLinetype(Document& doc, const std::string& name, const std::vector<double>& segments, std::string* why)
{
    const std::string n = trimmed(name);
    if (n.empty()) return fail(why, "A linetype needs a name."), -1;
    if (nameTaken(doc, n, -1)) return fail(why, "There is a linetype named \"" + n + "\" already."), -1;
    if (segments.empty()) return fail(why, "Give the dash and gap lengths, e.g. 5 2."), -1;
    std::vector<double> segs = segments;
    if (segs.size() % 2) segs.push_back(segs.back());  // a dash without its gap: as long a gap
    auto table = doc.linetypes();
    table.push_back(madeLinetype(ON_nil_uuid, n, segs));
    Step step(doc, "Linetypes");
    doc.changeLinetypes(std::move(table));
    return int(doc.linetypes().size()) - 1;
}

bool renameLinetype(Document& doc, int index, const std::string& name, std::string* why)
{
    const std::string n = trimmed(name);
    if (index < 0 || index >= int(doc.linetypes().size())) return fail(why, "No such linetype.");
    if (n.empty()) return fail(why, "A linetype needs a name.");
    if (nameTaken(doc, n, index)) return fail(why, "There is a linetype named \"" + n + "\" already.");
    auto table = doc.linetypes();
    const ON_Linetype& old = table[size_t(index)];
    table[size_t(index)] = madeLinetype(old.Id(), n, segmentsOf(old));
    Step step(doc, "Linetypes");
    doc.changeLinetypes(std::move(table));
    return true;
}

bool setLinetypeSegments(Document& doc, int index, const std::vector<double>& segments, std::string* why)
{
    if (index < 0 || index >= int(doc.linetypes().size())) return fail(why, "No such linetype.");
    if (segments.empty()) return fail(why, "Give the dash and gap lengths, e.g. 5 2.");
    std::vector<double> segs = segments;
    if (segs.size() % 2) segs.push_back(segs.back());
    auto table = doc.linetypes();
    const ON_Linetype& old = table[size_t(index)];
    table[size_t(index)] = madeLinetype(old.Id(), utf8(old.Name()), segs);
    Step step(doc, "Linetypes");
    doc.changeLinetypes(std::move(table));
    return true;
}

int linetypeUses(const Document& doc, int index)
{
    int n = 0;
    for (const Object& o : doc.objects()) n += o.linetype == index;
    for (const Layer& l : doc.layers()) n += l.linetype == index;
    for (const BlockDefinition& b : doc.blocks())
        for (const BlockMember& m : b.members) n += m.object.linetype == index;
    return n;
}

std::vector<int> linetypeUseCounts(const Document& doc)
{
    std::vector<int> n(doc.linetypes().size(), 0);
    auto count = [&](int lt) {
        if (lt >= 0 && lt < int(n.size())) ++n[size_t(lt)];
    };
    for (const Object& o : doc.objects()) count(o.linetype);
    for (const Layer& l : doc.layers()) count(l.linetype);
    for (const BlockDefinition& b : doc.blocks())
        for (const BlockMember& m : b.members) count(m.object.linetype);
    return n;
}

bool deleteLinetype(Document& doc, int index, std::string* why)
{
    if (index < 0 || index >= int(doc.linetypes().size())) return fail(why, "No such linetype.");
    if (const int uses = linetypeUses(doc, index); uses > 0)
        return fail(why, "\"" + utf8(doc.linetypes()[size_t(index)].Name()) + "\" is in use (" + std::to_string(uses) + ") and cannot be deleted.");
    Step step(doc, "Linetypes");
    // Those after it move up one: objects, layers and block members follow first, then the table shrinks.
    std::vector<std::pair<ObjectId, int>> moves;
    for (const Object& o : doc.objects())
        if (o.linetype > index) moves.emplace_back(o.id, o.linetype - 1);
    for (const auto& [id, lt] : moves) doc.setObjectLinetype(id, lt);
    for (size_t i = 0; i < doc.layers().size(); ++i) {
        Layer l = doc.layers()[i];
        if (l.linetype <= index) continue;
        --l.linetype;
        doc.setLayer(int(i), l);
    }
    auto blocks = doc.blocks();
    bool membersMoved = false;
    for (BlockDefinition& b : blocks)
        for (BlockMember& m : b.members)
            if (m.object.linetype > index) {
                --m.object.linetype;
                membersMoved = true;
            }
    if (membersMoved) doc.setBlocks(std::move(blocks));
    auto table = doc.linetypes();
    table.erase(table.begin() + index);
    doc.changeLinetypes(std::move(table));
    return true;
}

// ---------------------------------------------------------------- the file

bool isOwnDocumentKey(const std::string& key) { return key.rfind("DNURBS.", 0) == 0; }

std::string encodeNamedSelections(const std::vector<NamedSelection>& list)
{
    std::string out = "DNURBS named selections 1\n";
    for (const NamedSelection& s : list) {
        out += "S\t" + escape(s.name) + "\n";
        for (const ON_UUID& u : s.objects) out += "O\t" + idText(u) + "\n";
    }
    return out;
}

std::vector<NamedSelection> decodeNamedSelections(const std::string& text)
{
    std::vector<NamedSelection> out;
    for (const std::string& line : lines(text, "DNURBS named selections")) {
        const auto f = fields(line);
        if (f.size() >= 2 && f[0] == "S") out.push_back({f[1], {}});
        else if (f.size() >= 2 && f[0] == "O" && !out.empty()) out.back().objects.push_back(idFrom(f[1]));
    }
    return out;
}

std::string encodeNamedPositions(const std::vector<NamedPosition>& list)
{
    std::string out = "DNURBS named positions 1\n";
    for (const NamedPosition& p : list) {
        out += "P\t" + escape(p.name) + "\n";
        for (const ObjectPlace& o : p.places) out += "O\t" + idText(o.object) + "\t" + planeText(o.frame) + "\n";
    }
    return out;
}

std::vector<NamedPosition> decodeNamedPositions(const std::string& text)
{
    std::vector<NamedPosition> out;
    for (const std::string& line : lines(text, "DNURBS named positions")) {
        const auto f = fields(line);
        if (f.size() >= 2 && f[0] == "P") out.push_back({f[1], {}});
        else if (f.size() >= 3 && f[0] == "O" && !out.empty()) out.back().places.push_back({idFrom(f[1]), planeFrom(f[2])});
    }
    return out;
}

std::string encodeSnapshots(const std::vector<Snapshot>& list)
{
    std::string out = "DNURBS snapshots 1\n";
    for (const Snapshot& s : list) {
        const SnapshotParts& p = s.parts;
        out += "S\t" + escape(s.name) + "\t" + (p.layers ? "1" : "0") + (p.views ? "1" : "0") + (p.positions ? "1" : "0") +
               (p.display ? "1" : "0") + (p.selection ? "1" : "0") + "\n";
        for (const auto& l : s.layers) out += "L\t" + escape(l.layer) + "\t" + (l.visible ? "1" : "0") + "\t" + (l.locked ? "1" : "0") + "\n";
        for (size_t i = 0; i < s.views.size(); ++i) out += "V\t" + viewText(s.views[i]) + "\n";
        for (const std::string& d : s.displayModes) out += "D\t" + escape(d) + "\n";
        for (const ObjectPlace& o : s.places) out += "O\t" + idText(o.object) + "\t" + planeText(o.frame) + "\n";
        for (const ON_UUID& u : s.selection) out += "C\t" + idText(u) + "\n";
    }
    return out;
}

std::vector<Snapshot> decodeSnapshots(const std::string& text)
{
    std::vector<Snapshot> out;
    for (const std::string& line : lines(text, "DNURBS snapshots")) {
        const auto f = fields(line);
        if (f.empty()) continue;
        if (f[0] == "S" && f.size() >= 2) {
            Snapshot s;
            s.name = f[1];
            const std::string b = f.size() >= 3 ? f[2] : "11110";
            auto bit = [&](size_t i, bool def) { return i < b.size() ? b[i] == '1' : def; };
            s.parts = {bit(0, true), bit(1, true), bit(2, true), bit(3, true), bit(4, false)};
            out.push_back(std::move(s));
            continue;
        }
        if (out.empty()) continue;
        Snapshot& s = out.back();
        if (f[0] == "L" && f.size() >= 4) s.layers.push_back({f[1], f[2] == "1", f[3] == "1"});
        else if (f[0] == "V" && f.size() >= 2) s.views.push_back(viewFrom(f[1]));
        else if (f[0] == "D" && f.size() >= 2) s.displayModes.push_back(f[1]);
        else if (f[0] == "O" && f.size() >= 3) s.places.push_back({idFrom(f[1]), planeFrom(f[2])});
        else if (f[0] == "C" && f.size() >= 2) s.selection.push_back(idFrom(f[1]));
    }
    return out;
}

void writeNamedItems(const Document& doc, ONX_Model& model)
{
    const NamedItems& n = doc.named();
    // Notes: the file's own notes (Rhino's Notes panel).
    model.m_properties.m_Notes.m_notes = wide(n.notes.text);
    model.m_properties.m_Notes.m_bVisible = n.notes.showOnOpen;
    model.m_properties.m_Notes.m_bHTML = n.notes.html;
    // Document text: plain document user strings (Rhino's DocumentText).
    for (const auto& [k, v] : n.documentText)
        if (!k.empty() && !isOwnDocumentKey(k)) model.SetDocumentUserString(wide(k), wide(v));
    if (!n.selections.empty()) model.SetDocumentUserString(wide(kNamedSelectionsKey), wide(encodeNamedSelections(n.selections)));
    if (!n.positions.empty()) model.SetDocumentUserString(wide(kNamedPositionsKey), wide(encodeNamedPositions(n.positions)));
    if (!n.snapshots.empty()) model.SetDocumentUserString(wide(kSnapshotsKey), wide(encodeSnapshots(n.snapshots)));
    if (n.linetypeScale != 1.0) model.SetDocumentUserString(wide(kLinetypeScaleKey), wide(num(n.linetypeScale)));
}

void readNamedItems(Document& doc, const ONX_Model& model)
{
    NamedItems n;
    n.notes.text = utf8(model.m_properties.m_Notes.m_notes);
    n.notes.showOnOpen = model.m_properties.m_Notes.m_bVisible;
    n.notes.html = model.m_properties.m_Notes.m_bHTML;
    ON_ClassArray<ON_UserString> strings;
    model.GetDocumentUserStrings(strings);
    for (int i = 0; i < strings.Count(); ++i) {
        const std::string k = utf8(strings[i].m_key), v = utf8(strings[i].m_string_value);
        if (k == kNamedSelectionsKey) n.selections = decodeNamedSelections(v);
        else if (k == kNamedPositionsKey) n.positions = decodeNamedPositions(v);
        else if (k == kSnapshotsKey) n.snapshots = decodeSnapshots(v);
        else if (k == kLinetypeScaleKey) {
            const double s = toNum(v);
            if (s > 0 && std::isfinite(s)) n.linetypeScale = s;
        } else if (!isOwnDocumentKey(k) && !k.empty()) {
            n.documentText.emplace_back(k, v);
        }
    }
    doc.named() = std::move(n);
}

}  // namespace dn
