// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39X2: the storyboard kept with the model. See Storyboard.h.
#include "core/Storyboard.h"
#include "core/Boolean.h"

#include "core/Document.h"
#include "core/NamedItems.h"
#include "core/NamedViews.h"
#include "core/ObjectDesign.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace dn::board {

namespace {

json::Value str(const std::string& s) { return json::Value::string(s); }

json::Value pointsJson(const std::vector<Pt>& p)
{
    json::Value a = json::Value::array();
    for (const Pt& q : p) a.push(json::Value::array({json::Value::number(std::round(q.x * 10) / 10), json::Value::number(std::round(q.y * 10) / 10)}));
    return a;
}

double dist(const Pt& a, const Pt& b) { return std::hypot(a.x - b.x, a.y - b.y); }

Line* lineByIdMut(Board& b, const std::string& id)
{
    for (Line& l : b.lines)
        if (l.id == id) return &l;
    return nullptr;
}

}  // namespace

const std::vector<std::string>& states()
{
    static const std::vector<std::string> s{"empty", "draft", "confirmed", "review", "handed_over", "run_to", "building", "done"};
    return s;
}

json::Value boardJson(const Board& b, bool results)
{
    json::Value o = json::Value::object();
    o.set("kind", str(b.kind));
    o.set("symmetry", str(b.symmetry));
    o.set("strategy", strategyJson(b));
    o.set("state", str(b.state));
    if (b.state == "run_to") o.set("run_to", json::Value::number(b.runTo));
    if (b.rewoundTo != Board::kNotRewound) {
        o.set("rewound_to", json::Value::number(b.rewoundTo));
        o.set("rewound_objects", json::Value::number(b.rewoundObjects));
        if (b.rewoundLayers) o.set("rewound_layers", json::Value::boolean(true));  // card 39X4
        if (b.rewoundViews) o.set("rewound_views", json::Value::boolean(true));
    }
    o.set("build_without_confirm", json::Value::boolean(b.buildWithoutConfirm));
    o.set("revision", json::Value::number(b.revision));
    o.set("user_changed", json::Value::boolean(b.userChanged));
    if (!b.userChanges.empty()) {
        json::Value a = json::Value::array();
        for (const std::string& s : b.userChanges) a.push(str(s));
        o.set("user_changes", a);
    }
    json::Value images = json::Value::array();
    for (const std::string& s : b.images) images.push(str(s));
    o.set("images", images);
    json::Value frames = json::Value::array();
    for (const Frame& f : b.frames) {
        json::Value fo = json::Value::object();
        fo.set("title", str(f.title));
        fo.set("does", str(f.does));
        fo.set("method", str(f.method));
        fo.set("targets", str(f.targets));
        fo.set("source", str(f.source));
        if (!f.note.empty()) fo.set("note", str(f.note));
        fo.set("built", json::Value::boolean(f.built));
        if (f.stale) fo.set("stale", json::Value::boolean(true));
        if (!f.result.empty()) fo.set("result", results ? str(f.result) : json::Value::boolean(true));
        frames.push(fo);
    }
    o.set("frames", frames);
    json::Value lines = json::Value::array();
    for (const Line& l : b.lines) {
        json::Value lo = json::Value::object();
        lo.set("id", str(l.id));
        lo.set("frame", json::Value::number(l.frame));
        if (l.image) lo.set("image", json::Value::number(l.image));
        lo.set("closed", json::Value::boolean(l.closed));
        lo.set("curve", json::Value::boolean(l.curve));
        lo.set("points", pointsJson(l.points));
        lo.set("source", str(l.source));
        if (!l.kind.empty()) lo.set("kind", str(l.kind));
        lines.push(lo);
    }
    o.set("lines", lines);
    json::Value joins = json::Value::array();
    for (const Join& j : b.joins) {
        json::Value jo = json::Value::object();
        jo.set("a", str(j.a));
        jo.set("a_end", str(j.aEnd ? "last" : "first"));
        jo.set("b", str(j.b));
        jo.set("b_end", str(j.bEnd ? "last" : "first"));
        if (auto p = joinPoint(b, j)) jo.set("at", pointsJson({*p}).items.front());
        joins.push(jo);
    }
    o.set("joins", joins);
    if (b.camera.isObject()) o.set("camera", b.camera);
    return o;
}

json::Value strategyJson(const Board& b)
{
    json::Value s = json::Value::object();
    s.set("approach", str(b.approach));
    s.set("why", str(b.why));
    json::Value steps = json::Value::array();
    for (const Frame& f : b.frames) steps.push(str(f.title));
    s.set("steps", steps);
    s.set("source", str(b.source));
    return s;
}

std::optional<Board> readBoard(const json::Value& v, std::string* why)
{
    auto fail = [&](const std::string& w) -> std::optional<Board> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (!v.isObject()) return fail("a storyboard is an object");
    Board b;
    b.kind = v.str("kind");
    b.symmetry = v.str("symmetry");
    if (const json::Value* s = v.get("strategy"); s && s->isObject()) {
        b.approach = s->str("approach");
        b.why = s->str("why");
        b.source = s->str("source", "ai");
    }
    b.approach = v.str("approach", b.approach);
    b.why = v.str("why", b.why);
    b.state = v.str("state", "empty");
    if (std::find(states().begin(), states().end(), b.state) == states().end()) return fail("state is one of empty, draft, confirmed, handed_over, run_to, building, done");
    b.runTo = int(v.num("run_to", -1));
    b.rewoundTo = int(v.num("rewound_to", Board::kNotRewound));
    b.rewoundObjects = int(v.num("rewound_objects", 0));
    b.rewoundLayers = v.flag("rewound_layers");
    b.rewoundViews = v.flag("rewound_views");
    b.buildWithoutConfirm = v.flag("build_without_confirm");
    b.revision = int(v.num("revision", 0));
    b.userChanged = v.flag("user_changed");
    if (const json::Value* a = v.get("user_changes"); a && a->isArray())
        for (const json::Value& s : a->items) b.userChanges.push_back(s.s);
    if (const json::Value* a = v.get("images"); a && a->isArray())
        for (const json::Value& s : a->items)
            if (s.isString()) b.images.push_back(s.s);
    if (const json::Value* a = v.get("frames"); a && a->isArray()) {
        for (const json::Value& fo : a->items) {
            if (!fo.isObject()) return fail("each frame is an object {title, does, method, targets}");
            Frame f;
            f.title = fo.str("title");
            f.does = fo.str("does");
            f.method = fo.str("method");
            f.targets = fo.str("targets");
            f.source = fo.str("source", "ai");
            f.note = fo.str("note");
            f.built = fo.flag("built");
            f.stale = fo.flag("stale");
            if (const json::Value* r = fo.get("result"); r && r->isString()) f.result = r->s;
            if (f.source != "ai" && f.source != "user") return fail("a frame's source is ai or user");
            b.frames.push_back(f);
        }
    }
    std::set<std::string> ids;
    if (const json::Value* a = v.get("lines"); a && a->isArray()) {
        for (const json::Value& lo : a->items) {
            if (!lo.isObject()) return fail("each line is an object {frame, points, closed, curve}");
            Line l;
            l.id = lo.str("id");
            l.frame = int(lo.num("frame", 0));
            l.image = int(lo.num("image", 0));
            l.closed = lo.flag("closed");
            l.curve = lo.flag("curve", true);
            l.source = lo.str("source", "ai");
            l.kind = lo.str("kind");
            if (const json::Value* p = lo.get("points"); p && p->isArray())
                for (const json::Value& q : p->items) {
                    if (!q.isArray() || q.items.size() != 2 || !q.items[0].isNumber() || !q.items[1].isNumber())
                        return fail("a line's points are [[x, y], ...] in the image's pixels");
                    l.points.push_back({q.items[0].n, q.items[1].n});
                }
            const size_t need = l.closed ? 3 : 2;
            if (l.points.size() < need) return fail(l.closed ? "a closed line (a face) needs 3 points or more" : "a line needs 2 points or more");
            if (l.frame < 0 || (!b.frames.empty() && l.frame >= int(b.frames.size()))) return fail("a line's frame is the index of one of the frames (from 0)");
            if (l.image < 0 || (!b.images.empty() && l.image >= int(b.images.size()))) return fail("a line's image is the index of one of the images (from 0)");
            if (l.id.empty() || ids.count(l.id)) {
                int n = 1;
                while (ids.count("l" + std::to_string(n))) ++n;
                l.id = "l" + std::to_string(n);
            }
            ids.insert(l.id);
            b.lines.push_back(l);
        }
    }
    if (const json::Value* a = v.get("joins"); a && a->isArray()) {
        for (const json::Value& jo : a->items) {
            Join j;
            j.a = jo.str("a");
            j.b = jo.str("b");
            j.aEnd = jo.str("a_end", "last") == "first" ? 0 : 1;
            j.bEnd = jo.str("b_end", "last") == "first" ? 0 : 1;
            if (!ids.count(j.a) || !ids.count(j.b) || j.a == j.b) return fail("a join names two lines by id: {a, a_end: first | last, b, b_end}");
            b.joins.push_back(j);
        }
    }
    if (const json::Value* c = v.get("camera"); c && c->isObject()) b.camera = *c;
    return b;
}

const Line* lineById(const Board& b, const std::string& id)
{
    for (const Line& l : b.lines)
        if (l.id == id) return &l;
    return nullptr;
}

std::string newLineId(const Board& b)
{
    int n = 1;
    while (lineById(b, "l" + std::to_string(n))) ++n;
    return "l" + std::to_string(n);
}

std::optional<Pt> joinPoint(const Board& b, const Join& j)
{
    const Line* l = lineById(b, j.a);
    if (!l || l->points.empty()) return std::nullopt;
    return j.aEnd ? l->points.back() : l->points.front();
}

bool closeIfBack(Line& l, double tolerance)
{
    if (l.points.size() < 4) return false;  // three corners and the click back
    if (dist(l.points.front(), l.points.back()) > tolerance) return false;
    l.points.pop_back();
    l.closed = true;
    return true;
}

bool snapEnd(Board& b, const std::string& id, int end, double tolerance)
{
    Line* l = lineByIdMut(b, id);
    if (!l || l->closed || l->points.empty()) return false;
    Pt& p = end ? l->points.back() : l->points.front();
    double best = tolerance;
    const Line* to = nullptr;
    int toEnd = 0;
    for (const Line& o : b.lines) {
        if (o.id == id || o.closed || o.points.empty() || o.image != l->image) continue;
        for (int e = 0; e < 2; ++e) {
            const double d = dist(p, e ? o.points.back() : o.points.front());
            if (d <= best) best = d, to = &o, toEnd = e;
        }
    }
    if (!to) return false;
    p = toEnd ? to->points.back() : to->points.front();
    for (const Join& j : b.joins)
        if ((j.a == id && j.aEnd == end && j.b == to->id && j.bEnd == toEnd) || (j.b == id && j.bEnd == end && j.a == to->id && j.aEnd == toEnd)) return true;
    b.joins.push_back({to->id, id, toEnd, end});
    return true;
}

void dropBrokenJoins(Board& b, double tolerance)
{
    b.joins.erase(std::remove_if(b.joins.begin(), b.joins.end(),
                                 [&](const Join& j) {
                                     const Line* a = lineById(b, j.a);
                                     const Line* c = lineById(b, j.b);
                                     if (!a || !c || a->points.empty() || c->points.empty()) return true;
                                     const Pt pa = j.aEnd ? a->points.back() : a->points.front();
                                     const Pt pc = j.bEnd ? c->points.back() : c->points.front();
                                     return dist(pa, pc) > tolerance;
                                 }),
                  b.joins.end());
}

void markChanged(Board& b, int frame, const std::string& what)
{
    ++b.revision;
    b.userChanged = true;
    if (!what.empty() && std::find(b.userChanges.begin(), b.userChanges.end(), what) == b.userChanges.end()) b.userChanges.push_back(what);
    for (int i = std::max(0, frame); i < int(b.frames.size()); ++i)
        if (b.frames[i].built) b.frames[i].stale = true;
}

int firstToRun(const Board& b, int target)
{
    target = std::min(target, int(b.frames.size()) - 1);
    for (int i = 0; i <= target; ++i)
        if (!b.frames[i].built || b.frames[i].stale) return i;
    return -1;
}

Board mergeAiWrite(const Board& current, const Board& incoming, std::vector<std::string>* kept)
{
    Board out = incoming;
    out.revision = current.revision + 1;
    out.userChanged = false;
    out.userChanges.clear();
    out.buildWithoutConfirm = current.buildWithoutConfirm;
    if (!current.camera.isNull() && out.camera.isNull()) out.camera = current.camera;
    if (out.images.empty()) out.images = current.images;
    if (current.source == "user" && incoming.source != "user") out.source = "user";  // the user's strategy, completed
    for (Frame& f : out.frames) f.source = "ai";
    for (Line& l : out.lines) l.source = "ai";
    std::set<int> userFrames;
    for (size_t i = 0; i < current.frames.size(); ++i) {
        const Frame& c = current.frames[i];
        if (i >= out.frames.size()) {
            if (c.source == "user") {
                out.frames.push_back(c);
                userFrames.insert(int(i));
                if (kept) kept->push_back("frame " + std::to_string(i + 1) + " (yours, after the AI's) kept");
            }
            continue;
        }
        Frame& f = out.frames[i];
        if (c.source == "user") {
            Frame m = c;
            if (m.method.empty()) m.method = f.method;
            if (m.targets.empty()) m.targets = f.targets;
            if (m.title.empty()) m.title = f.title;
            m.note = f.note;
            f = m;
            userFrames.insert(int(i));
            if (kept) kept->push_back("frame " + std::to_string(i + 1) + " is the user's: its title, sentence and lines kept" +
                                      (m.note.empty() ? std::string() : "; the remark went to its note"));
        } else if (c.built && c.title == f.title) {
            f.built = c.built, f.stale = c.stale, f.result = c.result;
        }
    }
    // the user's lines stay; the AI's own on a user's frame are added beside them
    for (const Line& l : current.lines) {
        if (l.source != "user") continue;
        Line u = l;
        if (lineById(out, u.id)) u.id = newLineId(out);
        out.lines.push_back(u);
    }
    for (const Join& j : current.joins) {
        const Line* a = lineById(current, j.a);
        const Line* c = lineById(current, j.b);
        if (a && c && a->source == "user" && c->source == "user") out.joins.push_back(j);
    }
    if (kept && std::count_if(current.lines.begin(), current.lines.end(), [](const Line& l) { return l.source == "user"; }))
        kept->push_back(std::to_string(std::count_if(current.lines.begin(), current.lines.end(), [](const Line& l) { return l.source == "user"; })) +
                        " line(s) the user drew kept");
    out.state = out.buildWithoutConfirm ? "confirmed" : "draft";
    out.runTo = -1;
    return out;
}

int rewindFrame(const Board& b, int target)
{
    if (b.frames.empty()) return Board::kNotRewound;
    const int from = firstToRun(b, target < 0 ? int(b.frames.size()) - 1 : target);
    if (from < 0) return Board::kNotRewound;
    for (size_t i = size_t(from); i < b.frames.size(); ++i)
        if (b.frames[i].built) return from - 1;  // its result is in the model
    return Board::kNotRewound;
}

bool sameObject(const Object& a, const Object& b)
{
    // Card 42D: the user text too (a diagram role set in a later frame is part of that frame).
    return a.id == b.id && a.geometry == b.geometry && a.layer == b.layer && a.hidden == b.hidden && a.locked == b.locked &&
           a.name == b.name && a.color == b.color && a.linetype == b.linetype && a.groups.size() == b.groups.size() &&
           a.userStrings == b.userStrings;
}

// ---- Card 42D: a frame's change, and playing it again.

namespace {
std::unique_ptr<ON_Brep> solidOf(const Object& o)
{
    if (!o.geometry) return nullptr;
    if (const ON_Brep* b = ON_Brep::Cast(o.geometry.get())) return b->IsSolid() ? std::make_unique<ON_Brep>(*b) : nullptr;
    if (const ON_Extrusion* e = ON_Extrusion::Cast(o.geometry.get())) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        return b && b->IsSolid() ? std::move(b) : nullptr;
    }
    return nullptr;
}

std::string kindText(const Object& o)
{
    if (!o.geometry) return "object";
    switch (o.geometry->ObjectType()) {
    case ON::point_object: return "point";
    case ON::curve_object: return "curve";
    case ON::surface_object: return "surface";
    case ON::brep_object:
    case ON::extrusion_object: {
        const ON_Brep* b = ON_Brep::Cast(o.geometry.get());
        const ON_Extrusion* e = ON_Extrusion::Cast(o.geometry.get());
        return (b && b->IsSolid()) || (e && e->IsCapped()) ? "solid" : "surface";
    }
    case ON::mesh_object: return "mesh";
    case ON::subd_object: return "SubD";
    default: return "object";
    }
}

std::string sizeText(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, std::abs(v) >= 1000 ? "%.0f" : "%.4g", v);
    return buf;
}
}  // namespace

FrameChange frameChange(const Objects& before, const Objects& after, double tol)
{
    FrameChange c;
    std::map<ObjectId, const Object*> was, now;
    for (const Object& o : before) was[o.id] = &o;
    for (const Object& o : after) now[o.id] = &o;
    for (const Object& o : after) {
        const auto it = was.find(o.id);
        if (it == was.end()) c.added.push_back(o.id);
        else if (!sameObject(o, *it->second)) c.changed.push_back(o.id);
    }
    for (const Object& o : before)
        if (!now.count(o.id)) c.removed.push_back(o.id);
    // A solid this frame added that overlaps another solid still there: most often the cutter of a Boolean that did not
    // work (or was not run), which would be drawn as this step's new mass.
    std::vector<std::pair<ObjectId, std::unique_ptr<ON_Brep>>> solids;
    for (const Object& o : after)
        if (auto b = solidOf(o)) solids.emplace_back(o.id, std::move(b));
    for (ObjectId id : c.added) {
        const auto me = std::find_if(solids.begin(), solids.end(), [&](const auto& s) { return s.first == id; });
        if (me == solids.end()) continue;
        const ON_BoundingBox mb = me->second->BoundingBox();
        for (const auto& s : solids) {
            if (s.first == id) continue;
            const ON_BoundingBox ob = s.second->BoundingBox();
            ON_BoundingBox both;
            if (!both.Intersection(mb, ob)) continue;
            const ON_3dVector d = both.Diagonal();
            if (d.x <= 10 * tol || d.y <= 10 * tol || d.z <= 10 * tol) continue;  // touching only
            // The middle of where the boxes overlap lies inside both solids: they overlap.
            const ON_3dPoint m = both.Center();
            if (!insideSolid(*me->second, m) || !insideSolid(*s.second, m)) continue;
            c.warnings.push_back("solid " + std::to_string(id) + ", added in this step, overlaps solid " + std::to_string(s.first) +
                                 ": if it is a cutter whose Boolean failed or was not run, it is drawn as this step's new mass. Do the "
                                 "Boolean (or delete it), then step_done this frame again.");
            break;
        }
    }
    return c;
}

std::string frameChangeText(const FrameChange& c, const Objects& after)
{
    std::map<ObjectId, const Object*> now;
    for (const Object& o : after) now[o.id] = &o;
    auto list = [&](const std::vector<ObjectId>& ids, bool detail) {
        std::string s;
        const size_t shown = std::min<size_t>(ids.size(), 8);
        for (size_t i = 0; i < shown; ++i) {
            if (i) s += ", ";
            s += std::to_string(ids[i]);
            const auto it = now.find(ids[i]);
            if (!detail || it == now.end()) continue;
            const Object& o = *it->second;
            s += " " + kindText(o);
            if (o.geometry && o.geometry->ObjectType() != ON::point_object) {
                ON_BoundingBox b;
                if (const ON_Brep* br = ON_Brep::Cast(o.geometry.get()); br && br->m_E.Count() > 0) {  // tight: its edges
                    for (int ei = 0; ei < br->m_E.Count(); ++ei) {
                        const ON_Interval d = br->m_E[ei].Domain();
                        for (int k = 0; k <= 8; ++k) b.Set(br->m_E[ei].PointAt(d.ParameterAt(k / 8.0)), true);
                    }
                } else {
                    b = o.geometry->BoundingBox();
                }
                if (b.IsValid()) s += " " + sizeText(b.m_max.x - b.m_min.x) + " x " + sizeText(b.m_max.y - b.m_min.y) + " x " + sizeText(b.m_max.z - b.m_min.z);
            }
            for (const auto& kv : o.userStrings)
                if (kv.first == "Diagram.Role" && !kv.second.empty()) s += " (" + kv.second + ")";
        }
        if (ids.size() > shown) s += ", and " + std::to_string(ids.size() - shown) + " more";
        return s;
    };
    if (c.added.empty() && c.changed.empty() && c.removed.empty()) return "nothing changed since the frame before";
    std::string out;
    auto part = [&](const char* what, const std::vector<ObjectId>& ids, bool detail) {
        if (ids.empty()) return;
        if (!out.empty()) out += "; ";
        out += std::string(what) + " " + std::to_string(ids.size()) + " (" + list(ids, detail) + ")";
    };
    part("added", c.added, true);
    part("changed", c.changed, true);
    part("removed", c.removed, false);
    return out;
}

bool replayFrame(Document& doc, const Objects& before, const Objects& after, std::string* why, int* changed)
{
    const FrameChange c = frameChange(before, after, doc.absoluteTolerance());
    std::map<ObjectId, const Object*> was, now;
    for (const Object& o : before) was[o.id] = &o;
    for (const Object& o : after) now[o.id] = &o;
    // What the frame changed or removed must be in the model as the frame found it.
    for (const auto* ids : {&c.changed, &c.removed}) {
        for (ObjectId id : *ids) {
            const Object* cur = doc.find(id);
            if (!cur || !sameObject(*cur, *was[id])) {
                if (why) *why = "object " + std::to_string(id) + ", which this frame " + (ids == &c.changed ? "changed" : "removed") +
                                ", is no longer as the frame found it";
                return false;
            }
        }
    }
    for (ObjectId id : c.added)
        if (doc.find(id)) {
            if (why) *why = "object " + std::to_string(id) + ", which this frame added, is already in the model";
            return false;
        }
    int n = 0;
    for (ObjectId id : c.removed) doc.remove(id), ++n;
    for (ObjectId id : c.changed) {
        doc.remove(id);
        doc.restore(*now[id]);
        ++n;
    }
    for (ObjectId id : c.added) doc.restore(*now[id]), ++n;
    if (changed) *changed = n;
    return true;
}

int rewindObjects(Document& doc, const Objects& snapshot)
{
    std::map<ObjectId, const Object*> want;
    for (const Object& o : snapshot) want[o.id] = &o;
    int changed = 0;
    std::vector<ObjectId> drop;
    for (const Object& o : doc.objects()) {
        const auto it = want.find(o.id);
        if (it == want.end() || !sameObject(o, *it->second)) drop.push_back(o.id);
    }
    std::set<ObjectId> dropped(drop.begin(), drop.end());
    for (ObjectId id : drop) doc.remove(id), ++changed;
    for (const Object& o : snapshot) {
        if (doc.find(o.id)) continue;
        doc.restore(o);
        if (!dropped.count(o.id)) ++changed;
    }
    return changed;
}

// ---- Card 39X4: checkpoints in the file and with undo.

FrameCheckpoint checkpointNow(const Document& doc)
{
    FrameCheckpoint cp;
    cp.objects = doc.objects();
    cp.layers = doc.layers();
    cp.currentLayer = doc.currentLayer();
    cp.namedViews = doc.namedViews();
    return cp;
}

void keepCheckpoint(Document& doc, int frame)
{
    FrameCheckpoints all = doc.frameCheckpoints();
    all[frame] = std::make_shared<const FrameCheckpoint>(checkpointNow(doc));
    doc.setFrameCheckpoints(std::move(all));
}

namespace {

std::string uuidText(const ON_UUID& u)
{
    char b[64] = {};
    ON_UuidToString(u, b);
    return b;
}

std::vector<unsigned char> viewBytes(const ON_3dmView& v)
{
    ON_Write3dmBufferArchive a(0, 0, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    if (!v.Write(a)) return {};
    const auto* p = static_cast<const unsigned char*>(a.Buffer());
    return std::vector<unsigned char>(p, p + a.SizeOfArchive());
}

bool sameView(const NamedView& a, const NamedView& b) { return a.name == b.name && viewBytes(a.view) == viewBytes(b.view); }

bool samePlane(const ON_Plane& a, const ON_Plane& b) { return a.origin == b.origin && a.xaxis == b.xaxis && a.yaxis == b.yaxis; }

// The same object in every way the file keeps (stricter than sameObject: an object kept by its id only must come back
// whole).
bool sameForFile(const Object& a, const Object& b)
{
    return sameObject(a, b) && a.uuid == b.uuid && samePlane(a.frame, b.frame) && a.groups == b.groups && a.drawOrder == b.drawOrder &&
           a.userStrings == b.userStrings && a.reference == b.reference && a.madeBy == b.madeBy && a.tags == b.tags &&
           a.faceLabels == b.faceLabels && a.url == b.url && a.urlTag == b.urlTag && a.displayMode == b.displayMode &&
           a.printWidth == b.printWidth && a.printColor == b.printColor && a.space == b.space && a.broken == b.broken;
}

json::Value num(double v) { return json::Value::number(v); }
json::Value colorJson(const ON_Color& c) { return num(double(unsigned(c))); }
ON_Color colorFrom(const json::Value* v, ON_Color fallback) { return v && v->isNumber() ? ON_Color(unsigned(v->n)) : fallback; }

json::Value layerJson(const Layer& l)
{
    json::Value o = json::Value::object();
    o.set("name", str(l.name));
    o.set("color", colorJson(l.color));
    if (!l.visible) o.set("off", json::Value::boolean(true));
    if (l.locked) o.set("locked", json::Value::boolean(true));
    if (l.parent >= 0) o.set("parent", num(l.parent));
    if (l.linetype >= 0) o.set("linetype", num(l.linetype));
    if (l.printWidth != 0) o.set("print_width", num(l.printWidth));
    if (l.printColor != ON_Color::UnsetColor) o.set("print_color", colorJson(l.printColor));
    return o;
}

Layer layerFrom(const json::Value& o)
{
    Layer l;
    l.name = o.str("name");
    l.color = colorFrom(o.get("color"), ON_Color::Black);
    l.visible = !o.flag("off");
    l.locked = o.flag("locked");
    l.parent = int(o.num("parent", -1));
    l.linetype = int(o.num("linetype", -1));
    l.printWidth = o.num("print_width", 0);
    l.printColor = colorFrom(o.get("print_color"), ON_Color::UnsetColor);
    return l;
}

// An object's own settings (not its geometry and design, which go in the binary part).
json::Value objectJson(const Object& o)
{
    json::Value j = json::Value::object();
    j.set("uuid", str(uuidText(o.uuid)));
    j.set("layer", num(o.layer));
    const ON_Plane& f = o.frame;
    j.set("frame", json::Value::array({num(f.origin.x), num(f.origin.y), num(f.origin.z), num(f.xaxis.x), num(f.xaxis.y), num(f.xaxis.z),
                                       num(f.yaxis.x), num(f.yaxis.y), num(f.yaxis.z)}));
    if (o.hidden) j.set("hidden", json::Value::boolean(true));
    if (o.locked) j.set("locked", json::Value::boolean(true));
    if (o.linetype >= 0) j.set("linetype", num(o.linetype));
    if (!o.name.empty()) j.set("name", str(o.name));
    if (o.color != ON_Color::UnsetColor) j.set("color", colorJson(o.color));
    if (!o.groups.empty()) {
        json::Value g = json::Value::array();
        for (const GroupRef& r : o.groups) g.push(json::Value::array({num(r.id), str(r.name)}));
        j.set("groups", g);
    }
    if (o.broken) j.set("broken", json::Value::boolean(true));
    if (o.drawOrder) j.set("draw_order", num(o.drawOrder));
    if (!o.userStrings.empty()) {
        json::Value u = json::Value::array();
        for (const auto& [k, v] : o.userStrings) u.push(json::Value::array({str(k), str(v)}));
        j.set("user_text", u);
    }
    if (ON_UuidIsNotNil(o.space)) j.set("space", str(uuidText(o.space)));
    if (!o.displayMode.empty()) j.set("display_mode", str(o.displayMode));
    if (o.printWidth != 0) j.set("print_width", num(o.printWidth));
    if (o.printColor != ON_Color::UnsetColor) j.set("print_color", colorJson(o.printColor));
    if (!o.url.empty()) j.set("url", str(o.url));
    if (!o.urlTag.empty()) j.set("url_tag", str(o.urlTag));
    if (o.reference) j.set("reference", json::Value::boolean(true));
    return j;
}

void objectFrom(const json::Value& j, Object& o)
{
    o.uuid = ON_UuidFromString(j.str("uuid").c_str());
    o.layer = std::max(0, int(j.num("layer", 0)));
    if (const json::Value* f = j.get("frame"); f && f->items.size() == 9) {
        const auto& i = f->items;
        o.frame = ON_Plane(ON_3dPoint(i[0].n, i[1].n, i[2].n), ON_3dVector(i[3].n, i[4].n, i[5].n), ON_3dVector(i[6].n, i[7].n, i[8].n));
    }
    o.hidden = j.flag("hidden");
    o.locked = j.flag("locked");
    o.linetype = int(j.num("linetype", -1));
    o.name = j.str("name");
    o.color = colorFrom(j.get("color"), ON_Color::UnsetColor);
    o.groups.clear();
    if (const json::Value* g = j.get("groups"))
        for (const json::Value& r : g->items)
            if (r.items.size() == 2) o.groups.push_back({int(r.items[0].n), r.items[1].s});
    o.broken = j.flag("broken");
    o.drawOrder = int(j.num("draw_order", 0));
    o.userStrings.clear();
    if (const json::Value* u = j.get("user_text"))
        for (const json::Value& r : u->items)
            if (r.items.size() == 2) o.userStrings.emplace_back(r.items[0].s, r.items[1].s);
    o.space = j.get("space") ? ON_UuidFromString(j.str("space").c_str()) : ON_nil_uuid;
    o.displayMode = j.str("display_mode");
    o.printWidth = j.num("print_width", 0);
    o.printColor = colorFrom(j.get("print_color"), ON_Color::UnsetColor);
    o.url = j.str("url");
    o.urlTag = j.str("url_tag");
    o.reference = j.flag("reference");
}

std::string narrow(const ON_wString& w)
{
    const ON_String s(w);
    return s.Array() ? std::string(s.Array()) : std::string();
}

}  // namespace

int rewindModel(Document& doc, const FrameCheckpoint& cp, bool* layers, bool* views)
{
    // Objects not in the checkpoint go first (they may be on layers the old table does not have), then the table, then
    // the checkpoint's objects come back onto it.
    std::map<ObjectId, const Object*> want;
    for (const Object& o : cp.objects) want[o.id] = &o;
    int changed = 0;
    std::vector<ObjectId> drop;
    for (const Object& o : doc.objects()) {
        const auto it = want.find(o.id);
        if (it == want.end() || !sameObject(o, *it->second)) drop.push_back(o.id);
    }
    std::set<ObjectId> dropped(drop.begin(), drop.end());
    for (ObjectId id : drop) doc.remove(id), ++changed;
    const bool tableChanged = !cp.layers.empty() && (cp.layers != doc.layers() || cp.currentLayer != doc.currentLayer());
    if (tableChanged) doc.changeLayerTable(cp.layers, cp.currentLayer);
    for (const Object& o : cp.objects) {
        if (doc.find(o.id)) continue;
        doc.restore(o);
        if (!dropped.count(o.id)) ++changed;
    }
    bool viewsChanged = cp.namedViews.size() != doc.namedViews().size();
    for (size_t i = 0; !viewsChanged && i < cp.namedViews.size(); ++i) viewsChanged = !sameView(cp.namedViews[i], doc.namedViews()[i]);
    if (viewsChanged) doc.setNamedViews(cp.namedViews);
    if (layers) *layers = tableChanged;
    if (views) *views = viewsChanged;
    return changed;
}

std::string encodeCheckpoints(const Document& doc, int* storedCount)
{
    if (storedCount) *storedCount = 0;
    const FrameCheckpoints& all = doc.frameCheckpoints();
    if (all.empty()) return {};
    // The objects stored in full: those the model no longer holds as they were, each once.
    std::vector<const Object*> stored;
    auto storedIndex = [&](const Object& o) {
        for (size_t i = 0; i < stored.size(); ++i)
            if (stored[i]->id == o.id && sameForFile(*stored[i], o)) return int(i);
        stored.push_back(&o);
        return int(stored.size()) - 1;
    };
    std::vector<const NamedView*> storedViews;
    std::map<ObjectId, const Object*> byId;  // the model now (a big model, several checkpoints: no search each time)
    for (const Object& o : doc.objects()) byId[o.id] = &o;
    json::Value index = json::Value::object();
    index.set("version", num(1));
    json::Value list = json::Value::array();
    for (const auto& [frame, cp] : all) {
        if (!cp) continue;
        json::Value c = json::Value::object();
        c.set("frame", num(frame));
        json::Value inModel = json::Value::array(), own = json::Value::array();
        for (const Object& o : cp->objects) {
            const auto found = byId.find(o.id);
            const Object* now = found == byId.end() ? nullptr : found->second;
            if (now && sameForFile(*now, o)) inModel.push(str(uuidText(o.uuid)));
            else own.push(num(storedIndex(o)));
        }
        c.set("model", inModel);
        c.set("stored", own);
        json::Value ls = json::Value::array();
        for (const Layer& l : cp->layers) ls.push(layerJson(l));
        c.set("layers", ls);
        c.set("current_layer", num(cp->currentLayer));
        json::Value vs = json::Value::array();
        for (const NamedView& v : cp->namedViews) {
            json::Value e = json::Value::object();
            const auto& mv = doc.namedViews();
            if (std::any_of(mv.begin(), mv.end(), [&](const NamedView& m) { return sameView(m, v); })) e.set("model", str(v.name));
            else {
                e.set("stored", num(int(storedViews.size())));
                storedViews.push_back(&v);
            }
            vs.push(e);
        }
        c.set("views", vs);
        list.push(c);
    }
    index.set("checkpoints", list);
    json::Value objs = json::Value::array();
    for (const Object* o : stored) objs.push(objectJson(*o));
    index.set("objects", objs);
    json::Value vnames = json::Value::array();
    for (const NamedView* v : storedViews) vnames.push(str(v->name));
    index.set("view_names", vnames);

    // The binary part: the index, each stored object's geometry and design (DNURBS's user data on attributes), each
    // stored view; compressed, then as text.
    ON_Write3dmBufferArchive in(0, 0, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    const std::string indexText = json::write(index);
    bool ok = in.WriteString(ON_String(indexText.c_str()));
    for (const Object* o : stored) {
        ok = ok && in.WriteObject(o->geometry.get());
        ON_3dmObjectAttributes attrs;
        designToAttributes(*o, attrs);
        ok = ok && in.WriteObject(attrs);
    }
    for (const NamedView* v : storedViews) ok = ok && v->view.Write(in);
    if (!ok) return {};
    ON_Write3dmBufferArchive out(0, 0, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    if (!out.WriteInt(1) || !out.WriteCompressedBuffer(in.SizeOfArchive(), in.Buffer())) return {};
    const auto* p = static_cast<const unsigned char*>(out.Buffer());
    if (storedCount) *storedCount = int(stored.size());
    return "1:" + toBase64(std::vector<unsigned char>(p, p + out.SizeOfArchive()));
}

bool decodeCheckpoints(Document& doc, const std::string& text, std::string* why, int* missing)
{
    auto fail = [&](const char* w) {
        if (why) *why = w;
        return false;
    };
    if (missing) *missing = 0;
    if (text.rfind("1:", 0) != 0) return fail("not storyboard checkpoints (version 1)");
    const std::vector<unsigned char> bytes = fromBase64(text.substr(2));
    ON_Read3dmBufferArchive outer(bytes.size(), bytes.data(), false, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    int version = 0;
    size_t size = 0;
    if (!outer.ReadInt(&version) || version != 1 || !outer.ReadCompressedBufferSize(&size) || size == 0 || size > (size_t(1) << 30)) return fail("damaged");  // a damaged size asks for no more than 1 GB
    std::vector<unsigned char> raw(size);
    bool badCrc = false;
    if (!outer.ReadCompressedBuffer(size, raw.data(), &badCrc) || badCrc) return fail("damaged (compressed part)");
    ON_Read3dmBufferArchive in(raw.size(), raw.data(), false, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    ON_String indexText;
    if (!in.ReadString(indexText)) return fail("damaged (index)");
    const auto index = json::parse(indexText.Array() ? std::string(indexText.Array()) : std::string());
    if (!index || !index->isObject()) return fail("damaged (index)");
    // The stored objects: each gets an id of its own (it is not in the model), the same in every checkpoint.
    const json::Value* objs = index->get("objects");
    Objects stored;
    std::map<std::string, ObjectId> goneIds;
    std::map<std::string, const Object*> byUuid;  // the model just read, by lasting id
    for (const Object& m : doc.objects()) byUuid[uuidText(m.uuid)] = &m;
    auto inModel = [&](const std::string& u) -> const Object* {
        const auto it = byUuid.find(u);
        return it == byUuid.end() ? nullptr : it->second;
    };
    Document scratch;  // to read the design back onto an object the way a file is read
    for (size_t i = 0; objs && i < objs->items.size(); ++i) {
        ON_Object* g = nullptr;
        ON_Object* a = nullptr;
        const bool read = in.ReadObject(&g) && in.ReadObject(&a);
        std::unique_ptr<ON_Object> gHold(g), aHold(a);
        if (!read) return fail("damaged (objects)");
        const ON_Geometry* geo = ON_Geometry::Cast(g);
        const ObjectId sid = geo ? scratch.add(*geo, 0, nullptr, true) : 0;
        if (!sid) return fail("damaged (geometry)");
        if (const auto* attrs = ON_3dmObjectAttributes::Cast(a)) designFromAttributes(scratch, sid, *attrs);
        Object o = *scratch.find(sid);
        objectFrom(objs->items[i], o);
        // As in the session the model was saved in: an earlier version of an object still in the model has its id (so the
        // object keeps its id when put back); one deleted since gets an id of its own, the same for all its versions.
        char key[64] = {};
        ON_UuidToString(o.uuid, key);
        if (const Object* now = inModel(key)) o.id = now->id;
        else if (const auto it = goneIds.find(key); it != goneIds.end()) o.id = it->second;
        else o.id = goneIds[key] = doc.reserveObjectId();
        stored.push_back(std::move(o));
    }
    std::vector<NamedView> views;
    if (const json::Value* names = index->get("view_names"))
        for (const json::Value& n : names->items) {
            NamedView v;
            v.name = n.s;
            if (!v.view.Read(in)) return fail("damaged (views)");
            views.push_back(std::move(v));
        }
    FrameCheckpoints all;
    int lost = 0;
    if (const json::Value* list = index->get("checkpoints"))
        for (const json::Value& c : list->items) {
            FrameCheckpoint cp;
            if (const json::Value* m = c.get("model"))
                for (const json::Value& u : m->items) {
                    if (const Object* o = inModel(uuidText(ON_UuidFromString(u.s.c_str())))) cp.objects.push_back(*o);
                    else ++lost;
                }
            if (const json::Value* s = c.get("stored"))
                for (const json::Value& k : s->items)
                    if (k.n >= 0 && k.n < double(stored.size())) cp.objects.push_back(stored[size_t(k.n)]);
            if (const json::Value* ls = c.get("layers"))
                for (const json::Value& l : ls->items) cp.layers.push_back(layerFrom(l));
            cp.currentLayer = int(c.num("current_layer", 0));
            if (const json::Value* vs = c.get("views"))
                for (const json::Value& v : vs->items) {
                    if (const json::Value* k = v.get("stored"); k && k->n >= 0 && k->n < double(views.size())) cp.namedViews.push_back(views[size_t(k->n)]);
                    else if (const int i = namedViewIndex(doc.namedViews(), v.str("model")); i >= 0) cp.namedViews.push_back(doc.namedViews()[size_t(i)]);
                }
            all[int(c.num("frame", -1))] = std::make_shared<const FrameCheckpoint>(std::move(cp));
        }
    if (missing) *missing = lost;
    doc.putFrameCheckpoints(std::move(all));
    return true;
}

// Card 39X4: the board itself too. Its key starts with "DNURBS." (DNURBS's own), which the file's document text leaves
// out (core/NamedItems), so until now it was not in the 3dm file at all: it is written and read back here.
void writeCheckpoints(const Document& doc, ONX_Model& model)
{
    bool found = false;
    const std::string board = documentTextValue(doc, kStoryboardKey, &found);
    if (found && !board.empty()) model.SetDocumentUserString(ON_wString(ON_String(kStoryboardKey)), ON_wString(ON_String(board.c_str())));
    const std::string text = encodeCheckpoints(doc);
    if (!text.empty()) model.SetDocumentUserString(ON_wString(ON_String(kCheckpointsKey)), ON_wString(ON_String(text.c_str())));
}

void readCheckpoints(Document& doc, const ONX_Model& model)
{
    ON_wString board;
    if (model.GetDocumentUserString(ON_wString(ON_String(kStoryboardKey)), board) && !board.IsEmpty()) setDocumentText(doc, kStoryboardKey, narrow(board));
    ON_wString text;
    if (!model.GetDocumentUserString(ON_wString(ON_String(kCheckpointsKey)), text) || text.IsEmpty()) return;
    decodeCheckpoints(doc, narrow(text));
}

}  // namespace dn::board
