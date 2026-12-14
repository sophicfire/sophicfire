// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44D (docs/commands/nodes_handles.md): node handles in the viewports. See Handles.h.
#include "core/nodes/Handles.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include "core/nodes/NodeKinds.h"

namespace dn::nodes::handles {

namespace {

constexpr double kDeg = 180.0 / ON_PI;

std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

std::string num(double d)
{
    if (std::abs(d) < 5e-7) d = 0;
    char b[40];
    std::snprintf(b, sizeof b, "%.6g", d);
    return b;
}

const Port* inputPort(const NodeKind* k, const std::string& name)
{
    if (!k) return nullptr;
    for (const Port& p : k->inputs)
        if (p.name == name) return &p;
    return nullptr;
}

std::optional<Value> first(const Data& d, Type t)
{
    for (const Value& v : d)
        if (auto c = convert(v, t)) return c;
    return std::nullopt;
}

double numberOf(const Data& d, double fallback = 0)
{
    if (auto v = first(d, Type::Number))
        if (const double* x = v->asNumber()) return *x;
    return fallback;
}

std::optional<ON_3dPoint> pointIn(const Data& d)
{
    if (d.empty()) return std::nullopt;
    if (const ON_3dPoint* p = d[0].asPoint()) return *p;
    if (const ON_Plane* pl = d[0].asPlane()) return pl->origin;
    if (auto v = convert(d[0], Type::Point))
        if (const ON_3dPoint* p = v->asPoint()) return *p;
    return std::nullopt;
}

// The bounding box of the geometry and points in a list (unset when there is none).
ON_BoundingBox boxOf(const Data& d)
{
    ON_BoundingBox b;
    for (const Value& v : d) {
        if (const auto* g = v.asGeometry(); g && *g) (*g)->GetBoundingBox(b, true);
        else if (const ON_3dPoint* p = v.asPoint()) b.Set(*p, true);
    }
    return b;
}

// Whole numbers and decimals of a node a value is written into.
void roundingOf(const Node& n, Target& t)
{
    if (n.kind == "number") {
        if (n.prop("number.type") == "integer") t.integer = true;
        if (const std::string d = n.prop("number.decimals"); !d.empty()) t.decimals = std::clamp(std::atoi(d.c_str()), 0, 12);
    } else if (n.kind == "slider") {
        if (const std::string d = n.prop("slider.decimals"); !d.empty()) t.decimals = std::clamp(std::atoi(d.c_str()), 0, 12);
    } else if (n.kind == "integer") {
        t.integer = true;
    }
}

// The node an input's single link comes from, through reroute points; 0 and `why` when there are several or a loose end.
NodeId sourceOf(const Graph& g, NodeId id, const std::string& input, std::string& why)
{
    std::vector<Link> ls = g.linksInto(id, input);
    for (int guard = 0; guard < 64; ++guard) {
        if (ls.size() != 1) {
            why = ls.empty() ? "a reroute point with nothing linked into it" : "several links";
            return 0;
        }
        const Node* n = g.node(ls[0].from);
        if (!n) return 0;
        if (n->kind != "reroute") return n->id;
        ls = g.linksInto(n->id, "In");
    }
    return 0;
}

bool unlinked(const Graph& g, NodeId id, const std::vector<std::string>& inputs, std::string& why)
{
    for (const std::string& i : inputs)
        if (!g.linksInto(id, i).empty()) {
            why = "its " + i + " is linked";
            return false;
        }
    return true;
}

std::string kindName(const Node& n)
{
    const NodeKind* k = findKind(n.kind);
    return k ? k->name : n.kind;
}

// Where a drag on input `input` of node `id` writes, for a handle wanting `want` (Number, Point, Vector or Plane).
std::optional<Target> resolve(const Graph& g, NodeId id, const std::string& input, Type want, std::string& why, int depth = 0)
{
    const Node* n = g.node(id);
    const NodeKind* k = n ? findKind(n->kind) : nullptr;
    const Port* port = inputPort(k, input);
    if (!port || depth > 4) return std::nullopt;
    Target t;
    if (g.linksInto(id, input).empty()) {
        const auto it = n->values.find(input);
        const Data& own = it != n->values.end() ? it->second : port->defaults;
        if (own.size() > 1) {
            why = "it holds " + std::to_string(own.size()) + " values";
            return std::nullopt;
        }
        t.node = id;
        t.inputs = {input};
        if (want == Type::Number) {
            t.write = Target::Write::Number;
            t.integer = port->type == Type::Integer;
        } else if (want == Type::Point) {
            t.write = port->type == Type::Plane ? Target::Write::Plane : Target::Write::Point;
        } else if (want == Type::Vector) {
            t.write = Target::Write::Vector;
        } else if (want == Type::Plane) {
            t.write = port->type == Type::Plane ? Target::Write::Plane : Target::Write::Point;
        }
        if (t.write == Target::Write::Plane)
            if (auto v = first(own.empty() ? port->defaults : own, Type::Plane)) t.plane = *v->asPlane();
        return t;
    }
    const NodeId src = sourceOf(g, id, input, why);
    const Node* s = src ? g.node(src) : nullptr;
    if (!s) {
        if (why.empty()) why = "linked";
        return std::nullopt;
    }
    if (want == Type::Number && (s->kind == "number" || s->kind == "slider" || s->kind == "integer")) {
        if (!unlinked(g, src, {"Value"}, why)) return std::nullopt;
        if (const auto it = s->values.find("Value"); it != s->values.end() && it->second.size() > 1) {
            why = kindName(*s) + " holds several values";
            return std::nullopt;
        }
        t.node = src;
        t.inputs = {"Value"};
        t.write = Target::Write::Number;
        roundingOf(*s, t);
        if (s->kind == "slider") {
            double lo = numberOf(g.inputData(src, "Min"), 0), hi = numberOf(g.inputData(src, "Max"), 10);
            if (lo > hi) std::swap(lo, hi);
            t.min = lo, t.max = hi;
        }
        return t;
    }
    if ((want == Type::Point || want == Type::Vector || want == Type::Plane) && (s->kind == "point" || s->kind == "vector")) {
        if (!unlinked(g, src, {"X", "Y", "Z"}, why)) return std::nullopt;
        t.node = src;
        t.inputs = {"X", "Y", "Z"};
        t.write = Target::Write::XYZ;
        return t;
    }
    if ((want == Type::Plane || want == Type::Point) && s->kind == "plane") return resolve(g, src, "Origin", Type::Point, why, depth + 1);
    why = "linked from " + kindName(*s);
    return std::nullopt;
}

ON_3dVector axisOf(const ON_Plane& f, const std::string& a)
{
    const std::string w = lower(trim(a));
    const bool neg = !w.empty() && w[0] == '-';
    const std::string b = neg ? w.substr(1) : w;
    ON_3dVector v = b == "x" ? f.xaxis : b == "y" ? f.yaxis : f.zaxis;
    return neg ? -v : v;
}

std::map<std::string, std::vector<Decl>> makeDecls()
{
    using S = Shape;
    std::map<std::string, std::vector<Decl>> m;
    auto d = [](std::string input, S shape, std::string frame = {}, std::string axis = {}, std::string at = {}, bool byGeo = false) {
        return Decl{std::move(input), shape, std::move(frame), std::move(axis), std::move(at), byGeo, {}, false};
    };
    // Circles, spheres and cylinders: a ring for the radius in their plane (a point's: the world XY plane through it).
    m["crv.circle"] = {d("Radius", S::Ring, "Plane")};
    m["cmd:curve.circle"] = {d("Radius", S::Ring, "Center")};
    m["sf.sphere"] = {d("Radius", S::Ring, "Base")};
    m["cmd:solid.sphere"] = {d("Radius", S::Ring, "Center")};
    m["sf.cylinder"] = {d("Radius", S::Ring, "Base"), d("Length", S::Arrow, "Base", "z")};
    m["cmd:solid.cylinder"] = {d("Radius", S::Ring, "Center"), d("Height", S::Arrow, "Center", "z")};
    // Boxes: an arrow for each size along the box's axes.
    m["sf.center_box"] = {d("X", S::Arrow, "Base", "x"), d("Y", S::Arrow, "Base", "y"), d("Z", S::Arrow, "Base", "z")};
    m["sf.box_rect"] = {d("Height", S::Arrow, {}, "z", "Rectangle")};
    m["cmd:solid.box"] = {d("Height", S::Arrow, "Corner", "z")};
    // Extrusions: the height along Z from the profile's middle; a direction vector's tip.
    m["cmd:surface.extrude_crv"] = {d("Distance", S::Arrow, {}, "z", "Curve")};
    m["sf.extrude"] = {d("Direction", S::Vector, {}, {}, "Base")};
    // Transforms: the move's vector from the geometry's middle; the angle round the plane or axis; the scale factor as
    // an arrow as long as the geometry is big.
    m["xf.move"] = {d("Motion", S::Vector, {}, {}, "Geometry")};
    m["cmd:transform.move"] = {d("Motion", S::Vector, {}, {}, "Geometry")};
    m["xf.rotate"] = {d("Angle", S::Angle, "Plane", {}, "Geometry")};
    m["xf.rotate.axis"] = {d("Angle", S::Angle, "Center", "Axis", "Geometry")};
    m["cmd:transform.rotate"] = {d("Angle", S::Angle, "Center", {}, "Geometry")};
    m["xf.scale"] = {d("Factor", S::Arrow, "Center", "x", "Geometry", true)};
    m["cmd:transform.scale"] = {d("Factor", S::Arrow, "Origin", "x", "Geometry", true)};
    m["crv.line.dir"] = {d("Length", S::Arrow, "Start", "Direction")};
    // Card 45C: Building Rules: the storey count up from the masses' foot (one storey a step), the bay width and the
    // setback depth in metres along x and -y from their middle.
    {
        Decl storeys = d("Storeys", S::Arrow, {}, "z", "Masses"), bay = d("Bay Width", S::Arrow, {}, "x", "Masses"), back = d("Setback Depth", S::Arrow, {}, "-y", "Masses");
        storeys.scaleOutput = "Typical Height", storeys.fromBottom = true;
        bay.scaleOutput = back.scaleOutput = "Metre";
        m["arch.building"] = {storeys, bay, back};
    }
    return m;
}

const std::map<std::string, std::vector<Decl>>& decls()
{
    static const auto m = makeDecls();
    return m;
}

// The frame a declared handle sits in, from the node's inputs now.
ON_Plane frameFor(const Graph& g, NodeId id, const Decl& d, ON_BoundingBox& geoBox)
{
    ON_Plane f = ON_Plane::World_xy;
    geoBox = ON_BoundingBox();
    if (!d.at.empty()) geoBox = boxOf(g.inputData(id, d.at));
    if (!d.frame.empty()) {
        const Data in = g.inputData(id, d.frame);
        if (!in.empty()) {
            if (const ON_Plane* p = in[0].asPlane()) f = *p;
            else if (auto pt = pointIn(in)) f.origin = *pt;
            else if (auto v = convert(in[0], Type::Plane)) f = *v->asPlane();
        }
    } else if (geoBox.IsValid()) {
        f.origin = geoBox.Center();
    }
    f.UpdateEquation();
    return f;
}

Handle declared(const Graph& g, const Node& n, const Decl& d)
{
    Handle h;
    h.node = n.id;
    h.id = d.input;
    h.input = d.input;
    h.shape = d.shape;
    ON_BoundingBox box;
    ON_Plane f = frameFor(g, n.id, d, box);
    const double geoSize = box.IsValid() ? std::max(box.Diagonal().Length() * 0.5, 1e-6) : 0.0;
    switch (d.shape) {
    case Shape::Arrow: {
        ON_3dVector dir = f.zaxis;
        if (d.axis == "x" || d.axis == "y" || d.axis == "z" || (!d.axis.empty() && d.axis[0] == '-')) dir = axisOf(f, d.axis);
        else if (!d.axis.empty())
            if (auto v = first(g.inputData(n.id, d.axis), Type::Vector)) dir = *v->asVector();
        if (!dir.Unitize()) dir = ON_3dVector::ZAxis;
        if (!d.at.empty() && d.frame.empty() && box.IsValid()) f.origin = box.Center();
        if (d.fromBottom && box.IsValid()) f.origin.z = box.m_min.z;
        h.frame = ON_Plane(f.origin, dir);
        if (d.scaleByGeometry) h.scale = geoSize > 0 ? geoSize : 1.0;
        if (!d.scaleOutput.empty())
            if (const NodeState* st = g.state(n.id))
                if (const NodeKind* k = findKind(n.kind); k && k->outputIndex(d.scaleOutput) >= 0 && size_t(k->outputIndex(d.scaleOutput)) < st->outputs.size()) {
                    const double s = numberOf(st->outputs[size_t(k->outputIndex(d.scaleOutput))]);
                    if (s > 0 && std::isfinite(s)) h.scale = s;
                }
        h.value.number = numberOf(g.inputData(n.id, d.input));
        break;
    }
    case Shape::Ring:
        h.frame = f;
        h.value.number = numberOf(g.inputData(n.id, d.input));
        break;
    case Shape::Angle: {
        if (!d.axis.empty())
            if (auto v = first(g.inputData(n.id, d.axis), Type::Vector); v && !v->asVector()->IsZero()) f = ON_Plane(f.origin, *v->asVector());
        h.frame = f;
        // The arc reaches past the geometry's middle (or is as big as the geometry).
        double r = geoSize;
        if (box.IsValid()) r = std::max(r, f.origin.DistanceTo(box.Center()) * 1.1);
        h.size = r > 0 ? r : 5.0;
        h.value.number = numberOf(g.inputData(n.id, d.input));
        break;
    }
    case Shape::Vector: {
        h.frame = ON_Plane(box.IsValid() ? box.Center() : ON_3dPoint::Origin, ON_3dVector::ZAxis);
        if (auto v = first(g.inputData(n.id, d.input), Type::Vector)) h.value.point = ON_3dPoint(*v->asVector());
        break;
    }
    case Shape::Point:
    case Shape::Plane:
        if (auto p = pointIn(g.inputData(n.id, d.input))) h.value.point = *p;
        h.frame = ON_Plane(h.value.point, ON_3dVector::ZAxis);
        break;
    }
    const Type want = d.shape == Shape::Vector ? Type::Vector : d.shape == Shape::Point ? Type::Point : d.shape == Shape::Plane ? Type::Plane : Type::Number;
    if (auto t = resolve(g, n.id, d.input, want, h.why)) {
        h.target = *t;
        h.editable = true;
        h.why.clear();
    }
    return h;
}

}  // namespace

const char* shapeName(Shape s)
{
    switch (s) {
    case Shape::Arrow: return "arrow";
    case Shape::Ring: return "ring";
    case Shape::Angle: return "angle";
    case Shape::Point: return "point";
    case Shape::Vector: return "vector";
    case Shape::Plane: return "plane";
    }
    return "";
}

ON_3dPoint Handle::grip() const
{
    switch (shape) {
    case Shape::Arrow: return frame.origin + value.number * scale * frame.zaxis;
    case Shape::Ring: return frame.origin + value.number * frame.xaxis;
    case Shape::Angle: {
        const double a = value.number / kDeg;
        return frame.origin + size * (std::cos(a) * frame.xaxis + std::sin(a) * frame.yaxis);
    }
    case Shape::Vector: return frame.origin + ON_3dVector(value.point);
    case Shape::Point:
    case Shape::Plane: return value.point;
    }
    return frame.origin;
}

const std::vector<Decl>& handleDecls(const std::string& kind)
{
    static const std::vector<Decl> none;
    const auto it = decls().find(kind);
    return it == decls().end() ? none : it->second;
}

std::vector<std::string> kindsWithHandles()
{
    std::vector<std::string> out;
    for (const auto& [k, d] : decls()) out.push_back(k);
    out.push_back("point");
    out.push_back("vector");
    return out;
}

std::optional<ON_3dVector> readAxis(const std::string& text)
{
    const std::string w = lower(trim(text));
    if (w == "x" || w == "+x") return ON_3dVector::XAxis;
    if (w == "y" || w == "+y") return ON_3dVector::YAxis;
    if (w == "z" || w == "+z") return ON_3dVector::ZAxis;
    if (w == "-x") return -ON_3dVector::XAxis;
    if (w == "-y") return -ON_3dVector::YAxis;
    if (w == "-z") return -ON_3dVector::ZAxis;
    double x = 0, y = 0, z = 0;
    char c1 = 0, c2 = 0;
    std::istringstream is(w);
    if (is >> x >> c1 >> y >> c2 >> z && c1 == ',' && c2 == ',') {
        ON_3dVector v(x, y, z);
        if (v.Unitize()) return v;
    }
    return std::nullopt;
}

std::vector<ExtraArrow> readExtraArrows(const std::string& text)
{
    std::vector<ExtraArrow> out;
    std::string part;
    std::istringstream is(text);
    while (std::getline(is, part, ';')) {
        const size_t colon = part.rfind(':');
        const std::string input = trim(colon == std::string::npos ? part : part.substr(0, colon));
        if (input.empty()) continue;
        ExtraArrow a;
        a.input = input;
        if (colon != std::string::npos) {
            const auto ax = readAxis(part.substr(colon + 1));
            if (!ax) continue;
            a.axis = *ax;
        }
        out.push_back(a);
    }
    return out;
}

std::string writeExtraArrows(const std::vector<ExtraArrow>& arrows)
{
    std::string s;
    for (const ExtraArrow& a : arrows) {
        if (!s.empty()) s += "; ";
        const ON_3dVector v = a.axis;
        std::string ax;
        for (const auto& [w, u] : {std::pair{"x", ON_3dVector::XAxis}, {"y", ON_3dVector::YAxis}, {"z", ON_3dVector::ZAxis},
                                   {"-x", -ON_3dVector::XAxis}, {"-y", -ON_3dVector::YAxis}, {"-z", -ON_3dVector::ZAxis}})
            if ((v - u).Length() < 1e-9) ax = w;
        if (ax.empty()) ax = num(v.x) + "," + num(v.y) + "," + num(v.z);
        s += a.input + ":" + ax;
    }
    return s;
}

std::vector<Handle> handlesOf(const Graph& g, NodeId id)
{
    std::vector<Handle> out;
    const Node* n = g.node(id);
    const NodeKind* k = n ? findKind(n->kind) : nullptr;
    if (!k || n->bypass) return out;
    std::set<std::string> used;
    // A Point or Vector node: one dot for its X, Y, Z.
    if (n->kind == "point" || n->kind == "vector") {
        Handle h;
        h.node = id;
        h.id = n->kind == "point" ? "Point" : "Vector";
        h.input = "X,Y,Z";
        h.shape = n->kind == "point" ? Shape::Point : Shape::Vector;
        h.value.point = ON_3dPoint(numberOf(g.inputData(id, "X")), numberOf(g.inputData(id, "Y")), numberOf(g.inputData(id, "Z")));
        h.frame = ON_Plane(h.shape == Shape::Point ? h.value.point : ON_3dPoint::Origin, ON_3dVector::ZAxis);
        if (unlinked(g, id, {"X", "Y", "Z"}, h.why)) {
            h.editable = true;
            h.target.node = id;
            h.target.inputs = {"X", "Y", "Z"};
            h.target.write = Target::Write::XYZ;
        }
        out.push_back(h);
        return out;
    }
    for (const Decl& d : handleDecls(n->kind)) {
        if (!inputPort(k, d.input)) continue;
        out.push_back(declared(g, *n, d));
        used.insert(d.input);
    }
    // Extra arrows for number inputs the node names.
    const std::string extra = n->prop(kArrowsProp);
    if (!extra.empty()) {
        ON_BoundingBox box;
        for (const Port& p : k->inputs)
            if (p.type == Type::Geometry || p.type == Type::Any) box.Union(boxOf(g.inputData(id, p.name)));
        for (const ExtraArrow& a : readExtraArrows(extra)) {
            const Port* p = inputPort(k, a.input);
            if (!p || (p->type != Type::Number && p->type != Type::Integer && p->type != Type::Any)) continue;
            Handle h;
            h.node = id;
            h.id = "arrow:" + a.input;
            h.input = a.input;
            h.shape = Shape::Arrow;
            ON_3dVector dir = a.axis;
            dir.Unitize();
            h.frame = ON_Plane(box.IsValid() ? box.Center() : ON_3dPoint::Origin, dir);
            h.value.number = numberOf(g.inputData(id, a.input));
            if (auto t = resolve(g, id, a.input, Type::Number, h.why)) {
                h.target = *t;
                h.editable = true;
                h.why.clear();
            }
            out.push_back(h);
        }
    }
    // Every other point or plane input: a dot, when it can be dragged.
    for (const Port& p : k->inputs) {
        if (used.count(p.name) || (p.type != Type::Point && p.type != Type::Plane) || p.wholeList) continue;
        Decl d;
        d.input = p.name;
        d.shape = p.type == Type::Point ? Shape::Point : Shape::Plane;
        Handle h = declared(g, *n, d);
        if (h.editable) out.push_back(h);
    }
    return out;
}

std::vector<Handle> shownHandles(const Graph& g, const std::vector<NodeId>& selected)
{
    std::vector<Handle> out;
    std::set<std::pair<NodeId, std::string>> seen;
    std::set<std::pair<NodeId, std::vector<std::string>>> targets;
    auto add = [&](const Handle& h) {
        if (!seen.insert({h.node, h.id}).second) return;
        if (h.editable && !targets.insert({h.target.node, h.target.inputs}).second) return;  // one dot for one value
        out.push_back(h);
    };
    std::vector<NodeId> nodes = selected;
    for (const Node& n : g.nodes())
        if (n.prop(kPinProp) == "1" && std::find(nodes.begin(), nodes.end(), n.id) == nodes.end()) nodes.push_back(n.id);
    for (NodeId id : nodes) {
        const Node* n = g.node(id);
        if (!n) continue;
        for (const Handle& h : handlesOf(g, id)) add(h);
        // A value node selected: the handles it drives downstream.
        static const std::set<std::string> drivers{"number", "slider", "integer", "point", "vector", "plane"};
        if (!drivers.count(n->kind)) continue;
        std::vector<NodeId> front{id};
        std::set<NodeId> visited{id};
        std::set<NodeId> consumers;
        while (!front.empty()) {
            const NodeId at = front.back();
            front.pop_back();
            for (const Link& l : g.links()) {
                if (l.from != at || !visited.insert(l.to).second) continue;
                const Node* to = g.node(l.to);
                if (!to) continue;
                if (to->kind == "reroute") front.push_back(l.to);
                else consumers.insert(l.to);
            }
        }
        for (NodeId c : consumers)
            for (const Handle& h : handlesOf(g, c))
                if (h.editable && h.target.node == id) add(h);
    }
    return out;
}

// ---------------------------------------------------------------- dragging

Drag::Drag(Handle h, const ON_Line& startRay) : m_h(std::move(h)), m_start(startRay), m_value(m_h.value)
{
    if (m_h.shape == Shape::Angle) m_lastAngle = 0;
}

namespace {

// Arrow: the distance along the arrow's line of the point on it nearest the ray. Nothing when the ray runs along it.
std::optional<double> alongArrow(const Handle& h, const ON_Line& ray)
{
    ON_3dVector rd = ray.Direction();
    if (!rd.Unitize()) return std::nullopt;
    if (std::abs(rd * h.frame.zaxis) > std::cos(4.0 / kDeg)) return std::nullopt;
    const ON_Line line(h.frame.origin, h.frame.origin + h.frame.zaxis);
    double a = 0, b = 0;
    if (!ON_Intersect(ray, line, &a, &b)) return std::nullopt;
    return (line.PointAt(b) - h.frame.origin) * h.frame.zaxis;
}

// Where the ray meets a plane; when it runs (nearly) along the plane, the point on the ray nearest the plane's origin.
std::optional<ON_3dPoint> onPlane(const ON_Plane& p, const ON_Line& ray)
{
    ON_3dVector rd = ray.Direction();
    if (!rd.Unitize()) return std::nullopt;
    if (std::abs(rd * p.zaxis) < 0.02) {
        const double t = (p.origin - ray.from) * rd;
        return ray.from + t * rd;
    }
    double t = 0;
    if (!ON_Intersect(ray, p, &t)) return std::nullopt;
    return ray.PointAt(t);
}

double angleIn(const ON_Plane& p, const ON_3dPoint& q)
{
    const ON_3dVector v = q - p.origin;
    return std::atan2(v * p.yaxis, v * p.xaxis) * kDeg;
}

ON_3dPoint gridded(const ON_Plane& cp, const ON_3dPoint& q, double step)
{
    const ON_3dVector v = q - cp.origin;
    const double u = std::round((v * cp.xaxis) / step) * step, w = std::round((v * cp.yaxis) / step) * step, z = v * cp.zaxis;
    return cp.origin + u * cp.xaxis + w * cp.yaxis + z * cp.zaxis;
}

}  // namespace

std::optional<HandleValue> Drag::update(const ON_Line& ray, const DragOptions& o)
{
    HandleValue v = m_h.value;
    const HandleValue& s = m_h.value;
    switch (m_h.shape) {
    case Shape::Arrow: {
        if (o.snap) {
            v.number = ((*o.snap - m_h.frame.origin) * m_h.frame.zaxis) / m_h.scale;
        } else {
            if (!m_startMeasure) m_startMeasure = alongArrow(m_h, m_start);
            const auto t = alongArrow(m_h, ray);
            if (!t || !m_startMeasure) return std::nullopt;
            v.number = s.number + (*t - *m_startMeasure) / m_h.scale;
            if (o.gridStep > 0 && m_h.scale == 1) v.number = std::round(v.number / o.gridStep) * o.gridStep;
        }
        break;
    }
    case Shape::Ring: {
        auto radius = [&](const ON_3dPoint& q) {
            const ON_3dPoint c = m_h.frame.ClosestPointTo(q);
            return c.DistanceTo(m_h.frame.origin);
        };
        if (o.snap) {
            v.number = radius(*o.snap);
        } else {
            if (!m_startMeasure)
                if (auto q = onPlane(m_h.frame, m_start)) m_startMeasure = radius(*q);
            const auto q = onPlane(m_h.frame, ray);
            if (!q || !m_startMeasure) return std::nullopt;
            v.number = s.number + (radius(*q) - *m_startMeasure);
            if (o.gridStep > 0) v.number = std::round(v.number / o.gridStep) * o.gridStep;
        }
        v.number = std::max(0.0, v.number);
        break;
    }
    case Shape::Angle: {
        if (!m_startMeasure) {
            const auto q = onPlane(m_h.frame, m_start);
            if (!q) return std::nullopt;
            m_startMeasure = angleIn(m_h.frame, *q);
            m_lastAngle = *m_startMeasure;
        }
        const auto q = onPlane(m_h.frame, ray);
        if (!q) return std::nullopt;
        const double a = angleIn(m_h.frame, *q);
        double d = a - m_lastAngle;
        while (d > 180) d -= 360;
        while (d <= -180) d += 360;
        m_turned += d;
        m_lastAngle = a;
        v.number = s.number + m_turned;
        if (o.angleStep > 0) v.number = std::round(v.number / o.angleStep) * o.angleStep;
        break;
    }
    case Shape::Point:
    case Shape::Plane:
    case Shape::Vector: {
        // The dot moves: a point (a plane's origin), or a vector's tip.
        const ON_3dPoint from = m_h.shape == Shape::Vector ? m_h.frame.origin + ON_3dVector(s.point) : s.point;
        ON_3dPoint to = from;
        if (o.snap) {
            to = *o.snap;
        } else if (o.vertical) {
            Handle line = m_h;
            line.frame = ON_Plane(from, o.cplane.zaxis);
            line.scale = 1;
            if (!m_startMeasure) m_startMeasure = alongArrow(line, m_start);
            const auto t = alongArrow(line, ray);
            if (!t || !m_startMeasure) return std::nullopt;
            double dz = *t - *m_startMeasure;
            if (o.gridStep > 0) dz = std::round(dz / o.gridStep) * o.gridStep;
            to = from + dz * o.cplane.zaxis;
        } else {
            // A plane through the dot parallel to the construction plane (facing the view when that is edge-on).
            ON_3dVector rd = m_start.Direction();
            rd.Unitize();
            ON_Plane moving(from, o.cplane.zaxis);
            if (std::abs(rd * o.cplane.zaxis) < 0.1) moving = ON_Plane(from, rd);
            if (!m_startHit) m_startHit = onPlane(moving, m_start);
            const auto q = onPlane(moving, ray);
            if (!q || !m_startHit) return std::nullopt;
            to = from + (*q - *m_startHit);
            if (o.gridStep > 0) to = gridded(o.cplane, to, o.gridStep);
        }
        v.point = m_h.shape == Shape::Vector ? ON_3dPoint(to - m_h.frame.origin) : to;
        break;
    }
    }
    v = fitted(m_h, v);
    m_moved = m_moved || v.number != s.number || v.point != s.point;
    m_value = v;
    return v;
}

HandleValue fitted(const Handle& h, HandleValue v)
{
    if (h.shape == Shape::Arrow || h.shape == Shape::Ring || h.shape == Shape::Angle) {
        const Target& t = h.target;
        if (t.decimals >= 0) {
            const double f = std::pow(10.0, t.decimals);
            v.number = std::round(v.number * f) / f;
        }
        if (t.integer) v.number = std::round(v.number);
        if (t.min) v.number = std::max(*t.min, v.number);
        if (t.max) v.number = std::min(*t.max, v.number);
    }
    return v;
}

bool apply(Graph& g, const Handle& h, const HandleValue& v)
{
    if (!h.editable) return false;
    const Target& t = h.target;
    switch (t.write) {
    case Target::Write::Number: {
        const HandleValue f = fitted(h, v);
        const Port* p = inputPort(g.kindOf(t.node), t.inputs[0]);
        const Value val = p && p->type == Type::Integer ? Value::integer((long long)std::llround(f.number)) : Value::number(f.number);
        return g.setValue(t.node, t.inputs[0], {val});
    }
    case Target::Write::Point: return g.setValue(t.node, t.inputs[0], {Value::point(v.point)});
    case Target::Write::Vector: return g.setValue(t.node, t.inputs[0], {Value::vector(ON_3dVector(v.point))});
    case Target::Write::Plane: {
        ON_Plane p = t.plane;
        p.origin = v.point;
        p.UpdateEquation();
        return g.setValue(t.node, t.inputs[0], {Value::plane(p)});
    }
    case Target::Write::XYZ: {
        if (t.inputs.size() != 3) return false;
        bool ok = true;
        for (int i = 0; i < 3; ++i) ok = g.setValue(t.node, t.inputs[size_t(i)], {Value::number(v.point[i])}) && ok;
        return ok;
    }
    }
    return false;
}

std::optional<HandleValue> readTyped(const Handle& h, const std::string& text)
{
    HandleValue v = h.value;
    if (h.shape == Shape::Arrow || h.shape == Shape::Ring || h.shape == Shape::Angle) {
        const auto d = readNumber(trim(text));
        if (!d) return std::nullopt;
        v.number = *d;
        return fitted(h, v);
    }
    const auto val = convert(Value::text(trim(text)), Type::Point);
    if (!val || !val->asPoint()) return std::nullopt;
    v.point = *val->asPoint();
    return v;
}

std::string valueText(const Handle& h, const HandleValue& v)
{
    switch (h.shape) {
    case Shape::Arrow:
    case Shape::Ring: return num(v.number);
    case Shape::Angle: return num(v.number) + "\xC2\xB0";
    default: return num(v.point.x) + "," + num(v.point.y) + "," + num(v.point.z);
    }
}

std::string label(const Handle& h, const HandleValue& v) { return h.input + " " + valueText(h, v); }

std::vector<ON_3dPoint> outline(const Handle& h, const HandleValue& v, int segments)
{
    Handle at = h;
    at.value = v;
    std::vector<ON_3dPoint> pts;
    switch (h.shape) {
    case Shape::Arrow: pts = {h.frame.origin, at.grip()}; break;
    case Shape::Vector: pts = {h.frame.origin, at.grip()}; break;
    case Shape::Ring:
        for (int i = 0; i <= segments; ++i) {
            const double a = 2 * ON_PI * i / segments;
            pts.push_back(h.frame.origin + v.number * (std::cos(a) * h.frame.xaxis + std::sin(a) * h.frame.yaxis));
        }
        break;
    case Shape::Angle: {
        const int n = std::max(2, int(std::ceil(segments * std::min(1.0, std::abs(v.number) / 360.0))) + 1);
        for (int i = 0; i <= n; ++i) {
            const double a = v.number / kDeg * i / n;
            pts.push_back(h.frame.origin + h.size * (std::cos(a) * h.frame.xaxis + std::sin(a) * h.frame.yaxis));
        }
        break;
    }
    case Shape::Point:
    case Shape::Plane: pts = {v.point}; break;
    }
    return pts;
}

int pick(const std::vector<Handle>& hs, const Projector& project, const ON_2dPoint& cursor, double pixels)
{
    int best = -1;
    double bestDist = pixels, bestLine = pixels;
    bool onDot = false;
    auto ok = [](const ON_2dPoint& p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    for (size_t i = 0; i < hs.size(); ++i) {
        const ON_2dPoint g = project(hs[i].grip());
        if (ok(g)) {
            const double d = cursor.DistanceTo(g);
            if (d <= bestDist) bestDist = d, best = int(i), onDot = true;
        }
    }
    if (onDot) return best;
    for (size_t i = 0; i < hs.size(); ++i) {
        if (hs[i].shape == Shape::Point || hs[i].shape == Shape::Plane) continue;
        const std::vector<ON_3dPoint> pts = outline(hs[i], hs[i].value, 48);
        for (size_t j = 1; j < pts.size(); ++j) {
            const ON_2dPoint a = project(pts[j - 1]), b = project(pts[j]);
            if (!ok(a) || !ok(b)) continue;
            const ON_2dVector ab = b - a;
            const double len2 = ab.x * ab.x + ab.y * ab.y;
            double t = len2 > 1e-12 ? ((cursor - a).x * ab.x + (cursor - a).y * ab.y) / len2 : 0;
            t = std::clamp(t, 0.0, 1.0);
            const double d = cursor.DistanceTo(a + t * ab);
            if (d <= bestLine) bestLine = d, best = int(i);
        }
    }
    return best;
}

}  // namespace dn::nodes::handles
