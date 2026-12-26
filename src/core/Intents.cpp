// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 33A (docs/commands/ai_native_intents.md): the intent tool's ops, expanded into calls of the existing MCP tools.
#include "Intents.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/BrepWhere.h"
#include "core/Features.h"
#include "core/Hole.h"
#include "core/IntentChecks.h"
#include "core/ModelCheck.h"
#include "core/ObjectInfo.h"
#include "core/PartNames.h"
#include "core/SurfaceTools.h"

namespace dn {

// ------------------------------------------------------------------------------------------------ the ops' table
namespace {

const IntentArg kOn{"on", "object",
                    "Where: {\"id\": 3, \"face\": 5}: the middle of face 5 of object 3 (list_faces). id may be the object's "
                    "name, face a face's name (name_object). With at or offset the face may be left out (at: the face nearest it)."};
const IntentArg kAt{"at", "array", "A point [x, y, z] on the face (world coordinates), instead of the face's middle."};
const IntentArg kOffset{"offset", "array",
                        "[dx, dy] from the face's middle along the face's own x and y: x is world x laid onto the face (world y "
                        "when x runs along its normal), y is the normal crossed with x."};
const IntentArg kId{"id", "integer", "The solid: its id (get_scene) or its name."};
// Card 39J3: edges by where they are, not by index (core/BrepWhere.h).
const IntentArg kWhere{"where", "object",
                       "Edges by a condition instead of indices: {\"z\": \"max\"} (the edges along the top), {\"face\": {\"normal\": [0, 0, 1]}} "
                       "(the edges round the faces facing up), {\"near\": [x, y, z]} (the edge nearest the point; with \"within\": d every "
                       "edge that near), {\"type\": \"circle\", \"radius\": 4} ... (list_edges' where= keys)."};
const IntentArg kEdgePlane{"plane", "object", "Edges lying in a plane: {\"z\": 30} (or x, y; \"max\" / \"min\": the solid's top / bottom), or {\"origin\", \"normal\"}."};
const IntentArg kLoop{"loop", "object",
                      "The edges in a loop with edge e: {\"edge\": e} (the boundary loop of its planar face), {\"edge\": e, \"face\": f}, "
                      "{\"edge\": e, \"tangent\": true}."};

}  // namespace

const std::vector<IntentOp>& intentOps()
{
    static const std::vector<IntentOp> ops = {
        {"hole",
         "A round hole into a face, square to it (RoundHole): plain, counterbored or countersunk.",
         {kOn, kAt, kOffset,
          {"diameter", "number", "The hole's diameter."},
          {"depth", "number", "How deep (from the face); or through."},
          {"through", "boolean", "Right through the solid."},
          {"counterbore", "object", "{\"diameter\": 11, \"depth\": 5}: a wider, flat-bottomed step at the mouth."},
          {"countersink", "object", "{\"diameter\": 12, \"angle\": 90}: a cone at the mouth (angle: the cone's full angle, default 90)."}},
         {"on", "diameter", "depth or through"},
         R"({"op": "hole", "on": {"id": 1, "face": 1}, "diameter": 6, "through": true, "counterbore": {"diameter": 11, "depth": 5}})",
         "A D6 hole through the middle of face 1 of solid 1 (the top of a box from 'Box 0,0,0 40,30,0 10'), counterbored D11 x 5."},
        {"fillet",
         "Rounds edges of a solid (FilletEdge): the edges listed, a feature's edges (a hole's rim), every edge of a face, or the edges "
         "where= (plane=, loop=) finds by where they are, with no index needed.",
         {kId,
          {"edges", "array", "Edge indices (list_edges), or \"all\" (every edge)."},
          {"feature", "integer", "A feature's number (list_features): its edges (a hole's rim, a boss's foot ...)."},
          {"face", "integer", "A face's index (or name): all its edges."},
          {"radius", "number", "The fillet's radius."},
          kWhere,
          kEdgePlane,
          kLoop},
         {"id", "edges, feature, face or where / plane / loop", "radius"},
         R"({"op": "fillet", "id": 1, "where": {"z": "max"}, "radius": 2})",
         "The four edges along the top of solid 1 (a box) rounded with radius 2, found by where they are (no list_edges first)."},
        {"chamfer",
         "Bevels edges of a solid (ChamferEdge): the edges listed, a feature's edges, every edge of a face, or the edges where= "
         "(plane=, loop=) finds.",
         {kId,
          {"edges", "array", "Edge indices (list_edges), or \"all\" (every edge)."},
          {"feature", "integer", "A feature's number (list_features): its edges."},
          {"face", "integer", "A face's index (or name): all its edges."},
          {"distance", "number", "How far the bevel goes along each face from the edge."},
          kWhere,
          kEdgePlane,
          kLoop},
         {"id", "edges, feature, face or where / plane / loop", "distance"},
         R"({"op": "chamfer", "id": 1, "edges": [0, 1], "distance": 1})",
         "Edges 0 and 1 of solid 1 chamfered by 1."},
        {"boss",
         "A boss standing on a face (Cylinder or Box, then BooleanUnion): round or rectangular.",
         {kOn, kAt, kOffset,
          {"shape", "string", "round (the default) or rect."},
          {"diameter", "number", "A round boss's diameter."},
          {"size", "array", "A rectangular boss's [width, length] along the face's x and y (see offset)."},
          {"height", "number", "How far it stands out of the face."}},
         {"on", "diameter (round) or size (rect)", "height"},
         R"({"op": "boss", "on": {"id": 1, "face": 1}, "diameter": 12, "height": 6})",
         "A round boss D12, 6 high, on the middle of face 1 of solid 1."},
        {"pocket",
         "A pocket cut into a face (Cylinder or Box, then BooleanDifference): round or rectangular, flat-bottomed.",
         {kOn, kAt, kOffset,
          {"shape", "string", "round (the default) or rect."},
          {"diameter", "number", "A round pocket's diameter."},
          {"size", "array", "A rectangular pocket's [width, length] along the face's x and y (see offset)."},
          {"depth", "number", "How deep, from the face."}},
         {"on", "diameter (round) or size (rect)", "depth"},
         R"({"op": "pocket", "on": {"id": 1, "face": 1}, "shape": "rect", "size": [20, 10], "depth": 4})",
         "A 20 x 10 pocket, 4 deep, in the middle of face 1 of solid 1."},
        {"shell",
         "Hollows a solid to a wall thickness, leaving the listed faces open (Shell).",
         {kId,
          {"open_faces", "array", "Face indices (or names) left open; none: a closed hollow."},
          {"thickness", "number", "The wall's thickness (inwards: the outside stays)."}},
         {"id", "thickness"},
         R"({"op": "shell", "id": 1, "open_faces": [1], "thickness": 2})",
         "Solid 1 hollowed to walls 2 thick, open at face 1 (the top): a box with an open top."},
        {"cut_plane",
         "Cuts a solid with a plane (Plane, BooleanSplit); the cuts are capped, so every piece kept is a closed solid.",
         {kId,
          {"plane", "object", "{\"origin\": [x, y, z], \"normal\": [nx, ny, nz]}: the plane; above is the side the normal points to."},
          {"face", "integer", "Instead of plane: a planar face's index (or name); above is outside the solid."},
          {"keep", "string", "both (the default), above or below."}},
         {"id", "plane or face"},
         R"({"op": "cut_plane", "id": 1, "plane": {"origin": [0, 0, 5], "normal": [0, 0, 1]}, "keep": "above"})",
         "Solid 1 cut at z 5; the top half kept (a closed solid), the rest deleted."},
    };
    return ops;
}

const IntentOp* intentOp(const std::string& op)
{
    for (const IntentOp& o : intentOps())
        if (op == o.op) return &o;
    return nullptr;
}

std::vector<const IntentOp*> intentOpsForQuery(const std::string& query)
{
    // Words that mean each op (whole words of the query, any case; a word ending in s or es counts as without).
    static const std::vector<std::pair<const char*, std::vector<const char*>>> words = {
        {"hole", {"hole", "drill", "bore", "counterbore", "counterbored", "countersink", "countersunk", "roundhole", "tapped", "screw"}},
        {"fillet", {"fillet", "round", "rounded", "radius"}},
        {"chamfer", {"chamfer", "bevel", "chamfered", "bevelled", "beveled"}},
        {"boss", {"boss", "stud", "post", "standoff", "pin", "protrusion"}},
        {"pocket", {"pocket", "recess", "cavity", "slot"}},
        {"shell", {"shell", "hollow", "wall", "thickness", "container"}},
        {"cut_plane", {"cut", "half", "halves", "split", "slice", "section", "plane", "trim"}},
    };
    std::vector<std::string> q;
    std::string w;
    for (char c : query + " ") {
        if (std::isalnum(static_cast<unsigned char>(c))) w += char(std::tolower(static_cast<unsigned char>(c)));
        else if (!w.empty()) q.push_back(w), w.clear();
    }
    auto same = [](const std::string& a, const std::string& b) {
        return a == b || (a.size() == b.size() + 1 && a.back() == 's' && a.compare(0, b.size(), b) == 0) ||
               (a.size() == b.size() + 2 && a.compare(a.size() - 2, 2, "es") == 0 && a.compare(0, b.size(), b) == 0);
    };
    std::vector<std::pair<int, const IntentOp*>> scored;
    for (const auto& [op, list] : words) {
        int n = 0;
        for (const std::string& t : q)
            for (const char* k : list)
                if (same(t, k)) ++n;
        if (n) scored.push_back({n, intentOp(op)});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<const IntentOp*> out;
    for (const auto& [n, o] : scored) out.push_back(o);
    return out;
}

std::vector<IntentArg> intentAllArguments()
{
    std::string opNames;
    for (const IntentOp& o : intentOps()) opNames += (opNames.empty() ? "" : ", ") + std::string(o.op);
    static std::string opWhat;
    opWhat = "The intent: " + opNames + " (describe_tool intent lists each with its arguments; describe_tool name=intent op=NAME gives one in full with an example).";
    std::vector<IntentArg> all = {{"op", "string", opWhat.c_str()},
                                  {"dry_run", "boolean", "Work it out on a copy and say what it would do; the model is left as it was."}};
    for (const IntentOp& o : intentOps())
        for (const IntentArg& a : o.args)
            if (std::none_of(all.begin(), all.end(), [&](const IntentArg& b) { return std::string(a.name) == b.name; })) all.push_back(a);
    return all;
}

std::string intentArgumentError(const json::Value& args)
{
    std::string names;
    for (const IntentOp& o : intentOps()) names += (names.empty() ? "" : ", ") + std::string(o.op);
    const std::string op = args.str("op");
    const IntentOp* o = intentOp(op);
    if (!o)
        return op.empty() ? "error: intent needs op: one of " + names + " (describe_tool intent lists them). Nothing was done."
                          : "error: intent has no op '" + op + "' (its ops: " + names + "; describe_tool intent lists them). Nothing was done.";
    std::vector<std::string> unknown;
    for (const auto& [k, v] : args.fields) {
        if (k == "op" || k == "dry_run") continue;
        if (std::none_of(o->args.begin(), o->args.end(), [&](const IntentArg& a) { return k == a.name; })) unknown.push_back(k);
    }
    if (unknown.empty()) return {};
    std::string list, own = "op, dry_run";
    for (const std::string& u : unknown) list += (list.empty() ? "" : ", ") + u;
    for (const IntentArg& a : o->args) own += std::string(", ") + a.name;
    return "error: intent op=" + op + " does not take " + list + " (its arguments: " + own +
           "; describe_tool name=intent op=" + op + " shows them with an example). Nothing was done.";
}

// ------------------------------------------------------------------------------------------------ helpers
namespace {

std::string num(double v)
{
    if (std::abs(v) < 5e-7) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.6f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

// A point typed on the command line: x,y,z in the construction plane's coordinates.
std::string typed(const ON_3dPoint& p, const ON_Plane& cplane)
{
    const ON_3dVector d = p - cplane.origin;
    return num(d * cplane.xaxis) + "," + num(d * cplane.yaxis) + "," + num(d * cplane.zaxis);
}

json::Value pointJson(const ON_3dPoint& p)
{
    json::Value a = json::Value::array();
    for (double c : {p.x, p.y, p.z}) a.push(json::Value::number(std::stod(num(c))));
    return a;
}

json::Value idsJson(const std::vector<json::Value>& ids)
{
    json::Value a = json::Value::array();
    for (const json::Value& v : ids) a.push(v);
    return a;
}

IntentStep runStep(const std::string& line)
{
    json::Value a = json::Value::object();
    a.set("command", json::Value::string(line));
    return {"run_command", a};
}
IntentStep keyStep(const char* key)
{
    json::Value a = json::Value::object();
    a.set("key", json::Value::string(key));
    return {"send_input", a};
}
IntentStep selectStep(const std::vector<json::Value>& ids)
{
    json::Value a = json::Value::object();
    a.set("ids", idsJson(ids));
    a.set("mode", json::Value::string("set"));
    return {"select", a};
}

std::optional<ON_3dPoint> pointOf(const json::Value* v)
{
    if (!v || !v->isArray() || v->items.size() != 3) return std::nullopt;
    for (const json::Value& c : v->items)
        if (!c.isNumber() || !std::isfinite(c.n)) return std::nullopt;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items[2].n);
}

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

struct Target {
    const Object* object = nullptr;
    const ON_Brep* brep = nullptr;
    const Document* doc = nullptr;  // card 58G: for the faces' lasting names (list_faces)
};

// The object an id or a name gives: a closed polysurface for every op here.
Target targetOf(const Document& doc, const json::Value* v, const char* what, std::string& why)
{
    Target t;
    t.doc = &doc;
    if (!v || v->isNull()) {
        why = std::string("give ") + what + ": the solid's id (get_scene) or its name.";
        return t;
    }
    if (v->isNumber()) {
        t.object = doc.find(ObjectId(v->n));
        if (!t.object) why = "no object with id " + num(v->n) + " (get_scene lists them).";
    } else if (v->isString()) {
        std::vector<const Object*> exact, partial;
        const std::string want = lower(v->s);
        for (const Object& o : doc.objects()) {
            if (o.name.empty()) continue;
            if (lower(o.name) == want) exact.push_back(&o);
            else if (lower(o.name).find(want) != std::string::npos) partial.push_back(&o);
        }
        const auto& found = exact.empty() ? partial : exact;
        if (found.size() == 1) t.object = found.front();
        else if (found.empty()) why = "no object named '" + v->s + "' (find_objects finds them by name).";
        else why = "several objects are named like '" + v->s + "': give the id (find_objects lists them).";
    } else {
        why = std::string(what) + " is an object's id (a number) or its name.";
    }
    if (!t.object) return t;
    t.brep = ON_Brep::Cast(t.object->geometry.get());
    if (!t.brep) {
        why = "object " + std::to_string(t.object->id) + " is not a polysurface (a solid); intents work on solids.";
        t.object = nullptr;
    } else if (!t.brep->IsSolid()) {
        why = "object " + std::to_string(t.object->id) + " is not a closed solid (get_object says closed: false); intents work on closed solids.";
        t.object = nullptr;
        t.brep = nullptr;
    }
    return t;
}

// A face by index or by name (name_object's face names); -1 with why when there is none.
int faceOf(const Target& t, const json::Value* v, std::string& why)
{
    const int count = t.brep->m_F.Count();
    if (v && v->isNumber()) {
        const int i = int(v->n);
        if (double(i) != v->n || i < 0 || i >= count) {
            why = "object " + std::to_string(t.object->id) + " has faces 0 to " + std::to_string(count - 1) + " (list_faces); " +
                  num(v->n) + " is not one.";
            return -1;
        }
        return i;
    }
    if (v && v->isString()) {
        for (const auto& [i, label] : t.object->faceLabels)
            if (lower(label.name) == lower(v->s) && i >= 0 && i < count) return i;
        // Card 58G (item 19): the lasting names list_faces gives ("top", "hole1.wall"), as select_parts takes them.
        if (t.doc) {
            std::string w;
            const std::vector<int> got = resolveParts(*t.doc, *t.object, true, {PartRef(v->s)}, w);
            if (w.empty() && got.size() == 1 && got[0] >= 0 && got[0] < count) return got[0];
            if (!w.empty()) return why = "object " + std::to_string(t.object->id) + ": " + w, -1;
        }
        why = "object " + std::to_string(t.object->id) + " has no face named '" + v->s + "' (list_faces names them).";
        return -1;
    }
    why = "a face is its index (list_faces) or its name.";
    return -1;
}

// The face's outward normal at p (nearest point on it).
ON_3dVector outwardAt(const ON_Brep& b, int face, const ON_3dPoint& p) { return -inwardAt(b, face, p); }

// p moved onto the face's surface.
ON_3dPoint ontoFace(const ON_Brep& b, int face, const ON_3dPoint& p)
{
    const ON_Surface* s = b.m_F[face].SurfaceOf();
    if (!s) return p;
    double u = 0, v = 0;
    nearestOnSurface(*s, p, u, v);
    return s->PointAt(u, v);
}

// The face nearest p.
int nearestFace(const ON_Brep& b, const ON_3dPoint& p, double* dist)
{
    int best = -1;
    double bestD = 1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const double d = ontoFace(b, i, p).DistanceTo(p);
        if (d < bestD) bestD = d, best = i;
    }
    if (dist) *dist = bestD;
    return best;
}

// The middle of a face for an intent: a planar face's middle is the centroid of its outer outline (the holes in it do not
// move it: a second hole "in the middle of the top" goes where the first did); other faces' the point list_faces gives.
ON_3dPoint faceCentre(const ON_Brep& b, int face)
{
    const ON_BrepFace& f = b.m_F[face];
    const ON_Surface* s = f.SurfaceOf();
    ON_Plane pl;
    const ON_BrepLoop* outer = f.OuterLoop();
    if (!s || !outer || !s->IsPlanar(&pl, 1e-6 * std::max(1.0, b.BoundingBox().Diagonal().Length())))
        return faceMiddlePoint(b, face);
    std::vector<ON_2dPoint> poly;
    for (int ti = 0; ti < outer->TrimCount(); ++ti) {
        const ON_BrepTrim* t = outer->Trim(ti);
        if (!t) continue;
        const ON_Interval d = t->Domain();
        for (int k = 0; k < 32; ++k) {
            const ON_2dPoint uv = t->PointAt(d.ParameterAt(k / 32.0));
            double x = 0, y = 0;
            pl.ClosestPointTo(s->PointAt(uv.x, uv.y), &x, &y);
            poly.push_back(ON_2dPoint(x, y));
        }
    }
    double a = 0, cx = 0, cy = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const ON_2dPoint& p = poly[i];
        const ON_2dPoint& q = poly[(i + 1) % poly.size()];
        const double c = p.x * q.y - q.x * p.y;
        a += c, cx += (p.x + q.x) * c, cy += (p.y + q.y) * c;
    }
    if (std::abs(a) < 1e-12) return faceMiddlePoint(b, face);
    return pl.PointAt(cx / (3 * a), cy / (3 * a));
}

// The face's own frame at p: z out of the solid, x world x laid onto it (world y when x runs along the normal).
ON_Plane faceFrame(const ON_3dPoint& p, ON_3dVector n)
{
    n.Unitize();
    ON_3dVector x = ON_3dVector::XAxis - (ON_3dVector::XAxis * n) * n;
    if (x.Length() < 1e-6) x = ON_3dVector::YAxis - (ON_3dVector::YAxis * n) * n;
    x.Unitize();
    ON_Plane f;
    f.origin = p;
    f.zaxis = n;
    f.xaxis = x;
    f.yaxis = ON_CrossProduct(n, x);
    f.UpdateEquation();
    return f;
}

// Where on a face an intent goes (hole, boss, pocket): from on / at / offset.
struct Spot {
    Target t;
    int face = -1;
    ON_3dPoint point = ON_3dPoint::UnsetPoint;
    ON_Plane frame;
};
std::optional<Spot> spotOf(const Document& doc, const json::Value& args, std::string& why)
{
    const json::Value* on = args.get("on");
    if (!on || !on->isObject()) {
        why = "give on={\"id\": ID, \"face\": F}: the solid and its face (list_faces), or on={\"id\": ID} with at=[x, y, z].";
        return std::nullopt;
    }
    Spot s;
    s.t = targetOf(doc, on->get("id"), "on.id", why);
    if (!s.t.object) return std::nullopt;
    const std::optional<ON_3dPoint> at = pointOf(args.get("at"));
    if (args.get("at") && !at) {
        why = "at is a point [x, y, z].";
        return std::nullopt;
    }
    const json::Value* off = args.get("offset");
    if (off && (!off->isArray() || off->items.size() != 2 || !off->items[0].isNumber() || !off->items[1].isNumber())) {
        why = "offset is [dx, dy] along the face's x and y.";
        return std::nullopt;
    }
    if (at && off) {
        why = "give at or offset, not both.";
        return std::nullopt;
    }
    const double tol = doc.absoluteTolerance();
    if (on->get("face")) {
        s.face = faceOf(s.t, on->get("face"), why);
        if (s.face < 0) return std::nullopt;
    } else if (at) {
        double d = 0;
        s.face = nearestFace(*s.t.brep, *at, &d);
        if (s.face < 0) {
            why = "the solid has no faces.";
            return std::nullopt;
        }
    } else {
        why = "on needs a face: {\"id\": " + std::to_string(s.t.object->id) + ", \"face\": F} (list_faces), or give at=[x, y, z].";
        return std::nullopt;
    }
    if (at) {
        s.point = ontoFace(*s.t.brep, s.face, *at);
        const double d = s.point.DistanceTo(*at);
        if (d > std::max(1e3 * tol, 1e-3 * s.t.brep->BoundingBox().Diagonal().Length()))
            return why = "at " + typed(*at, ON_Plane::World_xy) + " is " + num(d) + " off face " + std::to_string(s.face) +
                         " of object " + std::to_string(s.t.object->id) + ": give a point on the face (list_faces gives each face's point).",
                   std::nullopt;
    } else {
        s.point = faceCentre(*s.t.brep, s.face);
        if (!s.point.IsValid()) {
            why = "face " + std::to_string(s.face) + " has no middle point.";
            return std::nullopt;
        }
    }
    s.frame = faceFrame(s.point, outwardAt(*s.t.brep, s.face, s.point));
    if (off) {
        const ON_3dPoint p = s.point + off->items[0].n * s.frame.xaxis + off->items[1].n * s.frame.yaxis;
        s.point = ontoFace(*s.t.brep, s.face, p);
        s.frame = faceFrame(s.point, outwardAt(*s.t.brep, s.face, s.point));
    }
    return s;
}

std::optional<double> positive(const json::Value& args, const char* key, std::string& why, bool needed = true)
{
    const json::Value* v = args.get(key);
    if (!v) {
        if (needed) why = std::string("give ") + key + " (a number more than 0).";
        return std::nullopt;
    }
    if (!v->isNumber() || !(v->n > 0) || !std::isfinite(v->n)) {
        why = std::string(key) + " is a number more than 0.";
        return std::nullopt;
    }
    return v->n;
}

std::string faceWord(const Spot& s)
{
    return "face " + std::to_string(s.face) + " of " + std::to_string(s.t.object->id);
}

// ------------------------------------------------------------------------------------------------ the ops
IntentExpansion hole(const Document& doc, const json::Value& args)
{
    IntentExpansion e;
    auto s = spotOf(doc, args, e.why);
    if (!s) return e;
    const auto d = positive(args, "diameter", e.why);
    if (!d) return e;
    const bool through = args.flag("through");
    std::optional<double> depth;
    if (args.get("depth")) {
        depth = positive(args, "depth", e.why);
        if (!depth) return e;
    }
    if (through == bool(depth)) {
        e.why = through ? "give depth or through=true, not both." : "give depth (from the face) or through=true.";
        return e;
    }
    std::string line = "RoundHole Diameter=" + num(*d) + " Depth=" + (through ? "Through" : num(*depth)) + " Direction=Normal";
    std::string what = "hole D" + num(*d) + (through ? " through" : " x " + num(*depth));
    const json::Value* cb = args.get("counterbore");
    const json::Value* cs = args.get("countersink");
    if (cb && cs) {
        e.why = "give counterbore or countersink, not both.";
        return e;
    }
    if (cb) {
        if (!cb->isObject()) return e.why = "counterbore is {\"diameter\": D, \"depth\": H}.", e;
        const auto hd = positive(*cb, "diameter", e.why);
        if (!hd) return e.why = "counterbore: " + e.why, e;
        const auto hh = positive(*cb, "depth", e.why);
        if (!hh) return e.why = "counterbore: " + e.why, e;
        if (*hd <= *d) return e.why = "the counterbore's diameter must be more than the hole's (" + num(*d) + ").", e;
        if (depth && *hh >= *depth) return e.why = "the counterbore must be less deep than the hole.", e;
        line += " Head=Counterbore HeadDiameter=" + num(*hd) + " HeadDepth=" + num(*hh);
        what += ", counterbore D" + num(*hd) + " x " + num(*hh);
    } else if (cs) {
        if (!cs->isObject()) return e.why = "countersink is {\"diameter\": D, \"angle\": 90}.", e;
        const auto hd = positive(*cs, "diameter", e.why);
        if (!hd) return e.why = "countersink: " + e.why, e;
        double angle = 90;
        if (cs->get("angle")) {
            const auto a = positive(*cs, "angle", e.why);
            if (!a || *a >= 180) return e.why = "countersink: angle is the cone's full angle in degrees, more than 0 and less than 180.", e;
            angle = *a;
        }
        if (*hd <= *d) return e.why = "the countersink's diameter must be more than the hole's (" + num(*d) + ").", e;
        line += " Head=Countersink HeadDiameter=" + num(*hd) + " HeadAngle=" + num(angle);
        what += ", countersink D" + num(*hd) + " " + num(angle) + "°";
    } else {
        line += " Head=None";
    }
    // Card 35L-B: what clearly cannot work is refused before anything is done, with a value that works.
    {
        double mouth = *d;
        if (const json::Value* head = cb ? cb : cs) mouth = head->get("diameter") ? head->get("diameter")->n : mouth;
        e.why = checkFootprint(*s->t.brep, s->face, s->frame, true, mouth, mouth, "the hole");
        if (e.why.empty() && depth) e.why = checkDepth(*s->t.brep, s->face, s->point, *depth, "a hole", "through=true");
        if (!e.why.empty()) return e;
    }
    e.steps.push_back(runStep(line));
    json::Value part = json::Value::object();
    part.set("id", json::Value::number(double(s->t.object->id)));
    part.set("face", json::Value::number(s->face));
    part.set("at", pointJson(s->point));
    json::Value give = json::Value::object();
    give.set("part", part);
    e.steps.push_back({"send_input", give});
    e.steps.push_back(keyStep("Enter"));
    e.summary = what + ", " + faceWord(*s);
    e.notes.push_back("the hole's centre: " + typed(s->point, ON_Plane::World_xy) + " (world), going in along " +
                      typed(ON_3dPoint(-s->frame.zaxis), ON_Plane::World_xy));
    return e;
}

// Whether an edge's two faces meet at an angle somewhere along it (not a seam, not a smooth join). An edge of one face only
// counts: the command says what is wrong with it.
bool hasCorner(const ON_Brep& b, int e)
{
    const ON_BrepEdge& E = b.m_E[e];
    if (E.m_ti.Count() != 2) return true;
    const int f = b.m_T[E.m_ti[0]].FaceIndexOf(), g = b.m_T[E.m_ti[1]].FaceIndexOf();
    if (f < 0 || g < 0) return true;
    for (double x : {0.13, 0.5, 0.87}) {
        const ON_3dPoint p = E.PointAt(E.Domain().ParameterAt(x));
        ON_3dVector n = inwardAt(b, f, p), m = inwardAt(b, g, p);
        if (!n.Unitize() || !m.Unitize()) return true;
        if (f != g && n * m < std::cos(0.5 * ON_PI / 180)) return true;
    }
    return false;
}

IntentExpansion edges(const Document& doc, const json::Value& args, bool chamfer)
{
    IntentExpansion e;
    const Target t = targetOf(doc, args.get("id"), "id", e.why);
    if (!t.object) return e;
    const bool byWhere = args.get("where") || args.get("plane") || args.get("loop");  // card 39J3
    const int given = int(bool(args.get("edges"))) + int(bool(args.get("feature"))) + int(bool(args.get("face"))) + int(byWhere);
    if (given != 1) {
        e.why = "give one of edges=[...] (list_edges) or edges=\"all\", feature=N (list_features), face=F (all its edges) or where= / plane= / loop= "
                "(the edges by where they are: where={\"z\": \"max\"} the edges along the top).";
        return e;
    }
    std::set<int> list;
    std::string from;
    if (const json::Value* v = args.get("edges"); v && v->isString() && (v->s == "all" || v->s == "All" || v->s == "ALL")) {
        // Card 58G (item 20): edges="all", every edge of the solid (no counting with get_object first).
        // Card 77L (A2): a round face's seam and edges its faces meet smoothly at are no corners, and one of them made the
        // command refuse them all: left out, and said.
        int smooth = 0;
        for (int k = 0; k < t.brep->m_E.Count(); ++k) {
            if (hasCorner(*t.brep, k)) list.insert(k);
            else ++smooth;
        }
        if (list.empty()) return e.why = "object " + std::to_string(t.object->id) + " has no sharp edges to " + (chamfer ? "chamfer." : "round."), e;
        from = "all " + std::to_string(list.size()) + (smooth ? " sharp edges" : " edges");
        if (smooth) e.notes.push_back(std::to_string(smooth) + (smooth == 1 ? " edge" : " edges") + " left out: seams, or where the faces already meet smoothly");
    } else if (const json::Value* v = args.get("edges")) {
        if (!v->isArray() || v->items.empty()) return e.why = "edges is a list of edge indices (list_edges), or \"all\".", e;
        for (const json::Value& i : v->items) {
            const int k = i.isNumber() ? int(i.n) : -1;
            if (!i.isNumber() || double(k) != i.n || k < 0 || k >= t.brep->m_E.Count())
                return e.why = "object " + std::to_string(t.object->id) + " has edges 0 to " + std::to_string(t.brep->m_E.Count() - 1) +
                               " (list_edges); " + (i.isNumber() ? num(i.n) : std::string("that")) + " is not one.",
                       e;
            list.insert(k);
        }
        from = "edges";
    } else if (byWhere) {
        // Card 39J3: plane= and loop= are where='s own keys.
        json::Value w = json::Value::object();
        if (const json::Value* v = args.get("where")) {
            if (!v->isObject()) return e.why = "where is a condition: {\"z\": \"max\"}, {\"face\": {\"normal\": [0, 0, 1]}}, {\"near\": [x, y, z]} ...", e;
            w = *v;
        }
        if (const json::Value* v = args.get("plane")) w.set("plane", *v);
        if (const json::Value* v = args.get("loop")) w.set("loop", *v);
        std::string why;
        const auto found = brepPartsWhere(*t.brep, false, w, doc.absoluteTolerance(), &why);
        if (!found) return e.why = why, e;
        if (found->empty())
            return e.why = "no edge of object " + std::to_string(t.object->id) + " meets " + json::write(w) +
                           " (list_edges with the same where= shows what each edge is).",
                   e;
        list.insert(found->begin(), found->end());
        from = std::to_string(found->size()) + (found->size() == 1 ? " edge where " : " edges where ") + json::write(w);
    } else if (const json::Value* v = args.get("feature")) {
        const FeatureSet fs = recognizeFeatures(*t.brep, doc.absoluteTolerance());
        const int k = v->isNumber() ? int(v->n) : -1;
        if (!v->isNumber() || k < 0 || k >= int(fs.features.size()))
            return e.why = "object " + std::to_string(t.object->id) + " has " + std::to_string(fs.features.size()) +
                           " features (list_features numbers them from 0).",
                   e;
        const Feature& f = fs.features[k];
        if (f.edges.empty()) return e.why = "feature " + std::to_string(k) + " (" + f.type + ") has no edges to round.", e;
        list.insert(f.edges.begin(), f.edges.end());
        from = "feature " + std::to_string(k) + " (" + f.type + ")";
    } else {
        const int f = faceOf(t, args.get("face"), e.why);
        if (f < 0) return e;
        const ON_BrepFace& face = t.brep->m_F[f];
        for (int li = 0; li < face.LoopCount(); ++li) {
            const ON_BrepLoop* loop = face.Loop(li);
            for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
                const ON_BrepTrim* tr = loop->Trim(ti);
                if (tr && tr->m_ei >= 0) list.insert(tr->m_ei);
            }
        }
        if (list.empty()) return e.why = "face " + std::to_string(f) + " has no edges.", e;
        from = "the edges of face " + std::to_string(f);
    }
    const char* key = chamfer ? "distance" : "radius";
    const auto size = positive(args, key, e.why);
    if (!size) return e;
    e.why = checkEdgeRounding(*t.brep, std::vector<int>(list.begin(), list.end()), *size, chamfer);  // card 35L-B
    if (!e.why.empty()) return e;
    json::Value sel = json::Value::object();
    sel.set("id", json::Value::number(double(t.object->id)));
    json::Value arr = json::Value::array();
    for (int i : list) arr.push(json::Value::number(i));
    sel.set("edges", arr);
    sel.set("mode", json::Value::string("set"));
    e.steps.push_back({"select_parts", sel});
    // Card 39H3: on the picked edges with the size given, the command finishes at once (no Enter after it).
    e.steps.push_back(runStep(std::string(chamfer ? "ChamferEdge Distance=" : "FilletEdge Radius=") + num(*size)));
    e.summary = std::string(chamfer ? "chamfer " : "fillet R") + num(*size) + ", " + from + " of " + std::to_string(t.object->id);
    std::string listed;
    for (int i : list) listed += (listed.empty() ? "" : ", ") + std::to_string(i);
    e.notes.push_back("edges " + listed);
    if (byWhere) {
        // Card 39J3: which edges where= picked, each said (a line, an arc of radius 4 at z 10 ...).
        const auto cache = brepWhereCache(*t.brep, false, doc.absoluteTolerance());
        std::string each;
        int shown = 0;
        for (int i : list) {
            if (++shown > 8) {
                each += "; ...";
                break;
            }
            each += (each.empty() ? "" : "; ") + std::to_string(i) + ": " + brepFindAgain(*t.brep, false, i, cache).says;
        }
        e.notes.push_back("picked by where they are: " + each);
    }
    return e;
}

// A boss (added) or a pocket (taken away): a cylinder or a box on the face, then the boolean.
IntentExpansion bossOrPocket(const Document& doc, const json::Value& args, const ON_Plane& cplane, bool pocket)
{
    IntentExpansion e;
    auto s = spotOf(doc, args, e.why);
    if (!s) return e;
    const std::string shape = lower(args.str("shape", "round"));
    if (shape != "round" && shape != "rect" && shape != "rectangle" && shape != "rectangular") {
        e.why = "shape is round or rect.";
        return e;
    }
    const bool round = shape == "round";
    const auto h = positive(args, pocket ? "depth" : "height", e.why);
    if (!h) return e;
    double w = 0, l = 0;
    if (round) {
        if (args.get("size")) return e.why = "a round " + std::string(pocket ? "pocket" : "boss") + " takes diameter (size is for shape=rect).", e;
        const auto d = positive(args, "diameter", e.why);
        if (!d) return e;
        w = l = *d;
    } else {
        if (args.get("diameter")) return e.why = "shape=rect takes size=[width, length] (diameter is for a round one).", e;
        const json::Value* sz = args.get("size");
        if (!sz || !sz->isArray() || sz->items.size() != 2 || !sz->items[0].isNumber() || !sz->items[1].isNumber() ||
            !(sz->items[0].n > 0) || !(sz->items[1].n > 0))
            return e.why = "give size=[width, length] (more than 0), along the face's x and y.", e;
        w = sz->items[0].n, l = sz->items[1].n;
    }
    const ON_Plane& f = s->frame;
    // Card 35L-B: a footprint off the face, or a pocket through the wall, refused before anything is made.
    e.why = checkFootprint(*s->t.brep, s->face, f, round, w, l, pocket ? "the pocket" : "the boss");
    if (e.why.empty() && pocket) e.why = checkDepth(*s->t.brep, s->face, s->point, *h, "a pocket", "op=hole through=true for a hole right through");
    if (!e.why.empty()) return e;
    // A boss stands on the face; a pocket's cutter reaches from its floor to a little outside the face.
    const double out = pocket ? std::max(1.0, 0.5 * *h) : 0.0;
    const ON_3dPoint base = f.origin + (pocket ? -*h : 0.0) * f.zaxis;
    const ON_3dPoint top = f.origin + (pocket ? out : *h) * f.zaxis;
    std::string line;
    if (round) {
        const double r = 0.5 * w;
        const ON_3dPoint a = base + r * f.xaxis, b = base + r * f.yaxis, c = base - r * f.xaxis;
        line = "Cylinder 3Point " + typed(a, cplane) + " " + typed(b, cplane) + " " + typed(c, cplane) + " " + typed(top, cplane);
    } else {
        const ON_3dPoint c0 = base - 0.5 * w * f.xaxis - 0.5 * l * f.yaxis;
        const ON_3dPoint c1 = c0 + w * f.xaxis, c2 = c1 + l * f.yaxis;
        line = "Box 3Point " + typed(c0, cplane) + " " + typed(c1, cplane) + " " + typed(c2, cplane) + " " + typed(top, cplane);
    }
    const json::Value solid = json::Value::number(double(s->t.object->id));
    e.steps.push_back(runStep(line));
    if (pocket) {
        e.steps.push_back(selectStep({solid}));
        e.steps.push_back(runStep("BooleanDifference"));
        e.steps.push_back(selectStep({json::Value::string("$1")}));
        e.steps.push_back(keyStep("Enter"));
    } else {
        e.steps.push_back(selectStep({solid, json::Value::string("$1")}));
        e.steps.push_back(runStep("BooleanUnion"));
    }
    const std::string size = round ? "D" + num(w) : num(w) + " x " + num(l);
    e.summary = std::string(pocket ? "pocket " : "boss ") + (round ? "" : "rect ") + size + (pocket ? " x " : " h ") + num(*h) + ", " + faceWord(*s);
    e.notes.push_back(std::string(pocket ? "the pocket's" : "the boss's") + " centre on the face: " + typed(f.origin, ON_Plane::World_xy) +
                      " (world); the face's x: " + typed(ON_3dPoint(f.xaxis), ON_Plane::World_xy) + ", out of the face: " +
                      typed(ON_3dPoint(f.zaxis), ON_Plane::World_xy));
    return e;
}

IntentExpansion shell(const Document& doc, const json::Value& args)
{
    IntentExpansion e;
    const Target t = targetOf(doc, args.get("id"), "id", e.why);
    if (!t.object) return e;
    const auto th = positive(args, "thickness", e.why);
    if (!th) return e;
    std::vector<int> faces;
    if (const json::Value* v = args.get("open_faces")) {
        if (!v->isArray()) return e.why = "open_faces is a list of face indices (list_faces) or names.", e;
        for (const json::Value& i : v->items) {
            const int f = faceOf(t, &i, e.why);
            if (f < 0) return e;
            if (std::find(faces.begin(), faces.end(), f) == faces.end()) faces.push_back(f);
        }
    }
    {  // card 35L-B: a wall too thick for the solid's thinnest part is refused
        const WallResult w = thinnestWall(t.object->geometry, 0);
        if (w.measured) e.why = checkShell(*th, w.thinnest, w.at, !faces.empty());
        if (!e.why.empty()) return e;
    }
    e.steps.push_back(runStep("Shell Thickness=" + num(*th)));
    for (int f : faces) {
        json::Value part = json::Value::object();
        part.set("id", json::Value::number(double(t.object->id)));
        part.set("face", json::Value::number(f));
        json::Value give = json::Value::object();
        give.set("part", part);
        e.steps.push_back({"send_input", give});
    }
    e.steps.push_back(keyStep("Enter"));
    std::string listed;
    for (int f : faces) listed += (listed.empty() ? "" : ", ") + std::to_string(f);
    e.summary = "shell " + num(*th) + " of " + std::to_string(t.object->id) + (faces.empty() ? ", closed" : ", open at face " + listed);
    return e;
}

// The signed distances of a piece's points from the plane: which side it lies on (+1 above, -1 below).
int sideOf(const ON_Brep& b, const ON_Plane& pl)
{
    double lo = 0, hi = 0;
    auto see = [&](const ON_3dPoint& p) {
        const double d = pl.DistanceTo(p);
        lo = std::min(lo, d), hi = std::max(hi, d);
    };
    for (int i = 0; i < b.m_V.Count(); ++i) see(b.m_V[i].point);
    for (int i = 0; i < b.m_E.Count(); ++i) see(b.m_E[i].PointAt(b.m_E[i].Domain().Mid()));
    for (int i = 0; i < b.m_F.Count(); ++i) see(faceMiddlePoint(b, i));
    return hi >= -lo ? 1 : -1;
}

struct CutPlane {
    ON_Plane plane;
    std::string said;
};
std::optional<CutPlane> cutPlaneOf(const Target& t, const json::Value& args, std::string& why)
{
    CutPlane c;
    if (args.get("plane") && args.get("face")) {
        why = "give plane or face, not both.";
        return std::nullopt;
    }
    if (const json::Value* pl = args.get("plane")) {
        const auto o = pl->isObject() ? pointOf(pl->get("origin")) : std::nullopt;
        const auto n = pl->isObject() ? pointOf(pl->get("normal")) : std::nullopt;
        ON_3dVector nv = n ? ON_3dVector(*n) : ON_3dVector::ZeroVector;
        if (!o || !n || !nv.Unitize()) {
            why = "plane is {\"origin\": [x, y, z], \"normal\": [nx, ny, nz]} (the normal not zero).";
            return std::nullopt;
        }
        c.plane = ON_Plane(*o, nv);
        c.said = "the plane through " + typed(*o, ON_Plane::World_xy) + " square to " + typed(ON_3dPoint(nv), ON_Plane::World_xy);
        return c;
    }
    if (args.get("face")) {
        const int f = faceOf(t, args.get("face"), why);
        if (f < 0) return std::nullopt;
        ON_Plane pl;
        const ON_Surface* s = t.brep->m_F[f].SurfaceOf();
        if (!s || !s->IsPlanar(&pl, 1e-6 * std::max(1.0, t.brep->BoundingBox().Diagonal().Length()))) {
            why = "face " + std::to_string(f) + " is not planar: give plane={\"origin\", \"normal\"} instead.";
            return std::nullopt;
        }
        const ON_3dPoint p = faceMiddlePoint(*t.brep, f);
        c.plane = ON_Plane(p, outwardAt(*t.brep, f, p));
        c.said = "the plane of face " + std::to_string(f);
        return c;
    }
    why = "give plane={\"origin\": [x, y, z], \"normal\": [nx, ny, nz]} or face=F (a planar face).";
    return std::nullopt;
}

IntentExpansion cutPlane(const Document& doc, const json::Value& args, const ON_Plane& cplane, int stage,
                         const std::vector<std::vector<long long>>& made, const json::Value& carry)
{
    IntentExpansion e;
    const std::string keep = lower(args.str("keep", "both"));
    if (keep != "both" && keep != "above" && keep != "below") {
        e.why = "keep is both (the default), above or below.";
        return e;
    }
    if (stage == 0) {
        const Target t = targetOf(doc, args.get("id"), "id", e.why);
        if (!t.object) return e;
        auto c = cutPlaneOf(t, args, e.why);
        if (!c) return e;
        // A square on the plane, larger than the solid all round, centred where the solid's middle lies on it.
        const ON_BoundingBox bb = t.brep->BoundingBox();
        const double half = bb.Diagonal().Length();
        const ON_Plane& pl = c->plane;
        bool hits = false;
        double lo = 0, hi = 0;
        for (int i = 0; i < 8; ++i) {
            const double d = pl.DistanceTo(bb.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
            lo = std::min(lo, d), hi = std::max(hi, d);
        }
        hits = lo < 0 && hi > 0;
        if (!hits) {
            e.why = c->said + " misses object " + std::to_string(t.object->id) + " (its box lies wholly on one side).";
            return e;
        }
        const ON_3dPoint mid = pl.ClosestPointTo(bb.Center());
        const ON_Plane f = faceFrame(mid, pl.zaxis);
        const ON_3dPoint a = mid - half * f.xaxis - half * f.yaxis, b = a + 2 * half * f.xaxis, cc = b + 2 * half * f.yaxis;
        e.steps.push_back(runStep("Plane 3Point " + typed(a, cplane) + " " + typed(b, cplane) + " " + typed(cc, cplane)));
        e.steps.push_back(selectStep({json::Value::number(double(t.object->id))}));
        e.steps.push_back(runStep("BooleanSplit"));
        e.steps.push_back(selectStep({json::Value::string("$1")}));
        e.steps.push_back(keyStep("Enter"));
        e.more = true;
        e.carry = json::Value::object();
        e.carry.set("origin", pointJson(pl.origin));
        e.carry.set("normal", pointJson(ON_3dPoint(pl.zaxis)));
        e.summary = "cut_plane " + std::to_string(t.object->id) + ", keep " + keep;
        e.notes.push_back("cut with " + c->said);
        return e;
    }
    // Stage 1: the pieces are what the split made; the cutting square goes, and the pieces on the side not kept.
    if (made.empty() || made.front().empty()) {
        e.why = "the cutting plane was not made.";
        return e;
    }
    const long long square = made.front().front();
    std::vector<long long> pieces;
    for (size_t i = 1; i < made.size(); ++i)
        for (long long id : made[i])
            if (doc.find(ObjectId(id))) pieces.push_back(id);
    // The plane as stage 0 worked it out (the solid may be gone: its face with it).
    const auto o = pointOf(carry.get("origin"));
    const auto n = pointOf(carry.get("normal"));
    if (!o || !n) {
        e.why = "the cutting plane was lost between the steps.";
        return e;
    }
    const ON_Plane pl(*o, ON_3dVector(*n));
    std::vector<json::Value> drop = {json::Value::number(double(square))};
    std::string keptSaid, droppedSaid;
    int kept = 0;
    for (long long id : pieces) {
        const Object* o = doc.find(ObjectId(id));
        const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        if (!b) continue;
        const int side = sideOf(*b, pl);
        const bool keepIt = keep == "both" || (keep == "above" ? side > 0 : side < 0);
        (keepIt ? keptSaid : droppedSaid) += (keepIt ? keptSaid : droppedSaid).empty() ? std::to_string(id) : ", " + std::to_string(id);
        if (keepIt) ++kept;
        else drop.push_back(json::Value::number(double(id)));
    }
    if (!kept) {
        e.why = "no piece lies " + keep + " the plane.";
        return e;
    }
    e.steps.push_back(selectStep(drop));
    e.steps.push_back(runStep("Delete"));
    e.notes.push_back("kept " + keptSaid + (droppedSaid.empty() ? std::string() : "; deleted " + droppedSaid + " (" + (keep == "above" ? "below" : "above") + " the plane)") +
                      " and the cutting plane " + std::to_string(square));
    return e;
}

}  // namespace

IntentExpansion expandIntent(const Document& doc, const json::Value& args, const ON_Plane& cplane, int stage,
                             const std::vector<std::vector<long long>>& made, const json::Value& carry)
{
    IntentExpansion e;
    if (std::string why = intentArgumentError(args); !why.empty()) {
        e.why = why.substr(7);
        return e;
    }
    const std::string op = args.str("op");
    if (op != "cut_plane" && stage > 0) return e;  // one stage
    if (op == "hole") e = hole(doc, args);
    else if (op == "fillet" || op == "chamfer") e = edges(doc, args, op == "chamfer");
    else if (op == "boss" || op == "pocket") e = bossOrPocket(doc, args, cplane, op == "pocket");
    else if (op == "shell") e = shell(doc, args);
    else if (op == "cut_plane") e = cutPlane(doc, args, cplane, stage, made, carry);
    if (!e.why.empty()) e.steps.clear(), e.more = false;
    return e;
}

}  // namespace dn
