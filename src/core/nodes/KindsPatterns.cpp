// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-C of docs/commands/node_editor_gh.md (补节点): Cell Corners (each cell's corners, middle and normal on a surface,
// quads or diamonds), Surface Structure (a pattern's lines on a surface, each once), Random Quad Panels (a seed decides
// which cells join), Attractor (distance, nearest point, a wave and a range in one), Points to Unit Square, Image
// Preview, the TPMS and Expression SDFs (an iso-surface of a formula: SDF To Mesh meshes it), Mesh from Lines, Bevel
// Points and Bevel Edges. Our own code; added with addKindSource.
#include <algorithm>
#include "core/SameRandom.h"
#include <cmath>
#include <map>
#include <cctype>
#include <optional>
#include <random>
#include <set>

#include "core/CurveMath.h"
#include "core/MeshNets.h"
#include "core/PolyMesh.h"
#include "core/Sdf.h"
#include "core/Tr.h"
#include "core/VoxelField.h"
#include "core/nodes/Expression.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/PanelShapes.h"
#include "core/nodes/SpecialInputs.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

void say(const char* key, const char* text) { addKindDescription(key, text); }

const ON_BrepFace* faceIn(RunArgs& a, size_t input, std::shared_ptr<const ON_Brep>& keep, std::string& error)
{
    const ON_Brep* b = brepOf(a.in[input], keep);
    if (!b || b->m_F.Count() == 0) {
        error = tr("Surface takes a surface.");
        return nullptr;
    }
    if (b->m_F.Count() > 1 && a.item == 0) a.warnings.push_back(tr("A polysurface: its first face is used."));
    return &b->m_F[0];
}

ON_3dPoint at(const ON_BrepFace& f, const ON_2dPoint& uv) { return f.PointAt(f.Domain(0).ParameterAt(uv.x), f.Domain(1).ParameterAt(uv.y)); }

ON_3dVector normalAt(const ON_BrepFace& f, const ON_2dPoint& uv)
{
    ON_3dVector n = f.NormalAt(f.Domain(0).ParameterAt(uv.x), f.Domain(1).ParameterAt(uv.y));
    if (f.m_bRev) n = -n;
    n.Unitize();
    return n;
}

bool gridCounts(RunArgs& a, size_t first, int& nu, int& nv, std::string& error)
{
    const long long u = integerOf(a.in[first]), v = integerOf(a.in[first + 1]);
    if (u < 1 || v < 1 || u > 2000 || v > 2000 || u * v > 250000) {
        error = tr("U Count and V Count must be 1 or more, at most %1 cells in all.", std::string("250000"));
        return false;
    }
    nu = int(u), nv = int(v);
    return true;
}

Value polylineValue(const std::vector<ON_3dPoint>& pts, bool close)
{
    ON_3dPointArray arr;
    for (const ON_3dPoint& p : pts) arr.Append(p);
    if (close && !pts.empty()) arr.Append(pts.front());
    return geometry(new ON_PolylineCurve(arr));
}

std::optional<psl::Pattern> patternNamed(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (s == "quad" || s == "grid") return psl::Pattern::Quad;
    if (s == "diamond") return psl::Pattern::Diamond;
    if (s == "triangle" || s == "triangles") return psl::Pattern::TriangleA;
    if (s == "hexagon" || s == "hex") return psl::Pattern::Hexagon;
    if (s == "staggered" || s == "brick") return psl::Pattern::Staggered;
    return std::nullopt;
}

// ---- meshes
bool polyIn(const Data& d, PolyMesh& pm, std::string& error)
{
    const ON_Mesh* m = ON_Mesh::Cast(geometryOf(d));
    if (!m || m->m_F.Count() == 0) return error = tr("Needs a mesh."), false;
    pm = polyFromMesh(*m);
    return true;
}

Value meshValue(const PolyMesh& pm) { return geometry(new ON_Mesh(meshFromPoly(pm))); }

// ---- SDF fields carried as values (as the SDF nodes pass them)
Value carryField(std::shared_ptr<const ScalarGrid> grid, const ON_Plane& plane)
{
    SdfNode part;
    part.shape = SdfShape::Field;
    part.name = "Field";
    part.field = std::move(grid);
    part.xform.ChangeBasis(plane, ON_xy_plane);
    SdfTree t;
    t.root.children.push_back(std::move(part));
    t.root.name = "SDF";
    return Value::geometry(std::make_shared<const ON_Mesh>(sdfCarrier(t)));
}

// A grid over the box of `size` centred on the origin (a cell or two more each side), `cells` along its longest side,
// valued by f (a distance, negative inside), cut to the box.
template <class F>
std::shared_ptr<ScalarGrid> boxField(const ON_3dVector& size, int cells, F f, const std::function<bool(double)>& goOn)
{
    const ON_BoundingBox box(ON_3dPoint(-size.x / 2, -size.y / 2, -size.z / 2), ON_3dPoint(size.x / 2, size.y / 2, size.z / 2));
    const double h = std::max({size.x, size.y, size.z}) / double(cells);
    auto g = std::make_shared<ScalarGrid>();
    const double pad = 2 * h;
    g->origin = box.m_min - ON_3dVector(pad, pad, pad);
    g->h = h;
    g->nx = size_t(std::ceil((size.x + 2 * pad) / h)) + 1;
    g->ny = size_t(std::ceil((size.y + 2 * pad) / h)) + 1;
    g->nz = size_t(std::ceil((size.z + 2 * pad) / h)) + 1;
    g->v.resize(g->count());
    for (size_t k = 0; k < g->nz; ++k) {
        if (goOn && !goOn(double(k) / double(g->nz))) return nullptr;
        for (size_t j = 0; j < g->ny; ++j)
            for (size_t i = 0; i < g->nx; ++i) {
                const ON_3dPoint p = g->node(i, j, k);
                // Inside the box: the shape's own distance; the box's faces close it.
                const ON_3dVector q(std::abs(p.x) - size.x / 2, std::abs(p.y) - size.y / 2, std::abs(p.z) - size.z / 2);
                const ON_3dVector qo(std::max(q.x, 0.0), std::max(q.y, 0.0), std::max(q.z, 0.0));
                const double boxD = qo.Length() + std::min(std::max({q.x, q.y, q.z}), 0.0);
                g->v[g->at(i, j, k)] = float(std::max(f(p), boxD));
            }
    }
    return g;
}

bool sizeIn(const Data& d, ON_3dVector& s, std::string& error)
{
    s = vectorOf(d);
    if (!(s.x > 0 && s.y > 0 && s.z > 0) || !s.IsValid()) return error = tr("Size takes three sizes more than zero (x,y,z)."), false;
    return true;
}

bool cellsIn(const Data& d, int& cells, std::string& error)
{
    const long long c = integerOf(d);
    if (c < 8 || c > 160) return error = tr("Resolution must be 8 to 160 cells."), false;
    cells = int(c);
    return true;
}

// ---------------------------------------------------------------- the kinds

NodeKind cellsKind()
{
    NodeKind k = kind("cells.corners", "Cell Corners", "Panels");
    k.inputs = {in("Surface", Type::Geometry), in("U Count", Type::Integer, integer(10)), in("V Count", Type::Integer, integer(10)),
                in("Diamond", Type::Boolean, boolean(false)), in("Edge Cells", Type::Boolean, boolean(false))};
    k.outputs = {out("A", Type::Point),   out("B", Type::Point),        out("C", Type::Point),       out("D", Type::Point),
                 out("Mid", Type::Point), out("Normal", Type::Vector),  out("Cells", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        std::shared_ptr<const ON_Brep> keep;
        const ON_BrepFace* f = faceIn(a, 0, keep, error);
        if (!f) return false;
        int nu, nv;
        if (!gridCounts(a, 1, nu, nv, error)) return false;
        const auto cells = psl::patternCells(yes(a.in[3]) ? psl::Pattern::Diamond : psl::Pattern::Quad, nu, nv, yes(a.in[4]));
        for (const psl::Polygon2& c : cells) {
            if (c.size() < 3) continue;
            std::vector<ON_3dPoint> pts;
            ON_2dPoint mid(0, 0);
            for (const ON_2dPoint& p : c) pts.push_back(at(*f, p)), mid += p;
            mid = mid / double(c.size());
            for (size_t i = 0; i < 4; ++i) a.out[i].push_back(Value::point(pts[std::min(i, pts.size() - 1)]));
            a.out[4].push_back(Value::point(at(*f, mid)));
            a.out[5].push_back(Value::vector(normalAt(*f, mid)));
            a.out[6].push_back(polylineValue(pts, true));
        }
        return true;
    };
    say("cells.corners", QT_TRANSLATE_NOOP("DNURBS", "A surface's grid cells, quads or diamonds: each cell's four corners A, B, C, D (anticlockwise), its middle, the normal there and its outline, one item per cell"));
    return k;
}

NodeKind structureKind()
{
    NodeKind k = kind("cells.structure", "Surface Structure", "Panels");
    k.inputs = {in("Surface", Type::Geometry), in("U Count", Type::Integer, integer(10)), in("V Count", Type::Integer, integer(10)),
                in("Pattern", Type::Text, text("quad"))};
    k.outputs = {out("Lines", Type::Geometry), out("Nodes", Type::Point)};
    k.run = [](RunArgs& a, std::string& error) {
        std::shared_ptr<const ON_Brep> keep;
        const ON_BrepFace* f = faceIn(a, 0, keep, error);
        if (!f) return false;
        int nu, nv;
        if (!gridCounts(a, 1, nu, nv, error)) return false;
        const auto pat = patternNamed(words(a.in[3]));
        if (!pat) return error = tr("Pattern: quad, diamond, triangle, hexagon or staggered."), false;
        // Each edge of every cell once (cells share edges), keyed by its ends' (u, v) rounded.
        auto key = [&](const ON_2dPoint& p) { return std::pair<long long, long long>(std::llround(p.x * 1e7), std::llround(p.y * 1e7)); };
        std::map<std::pair<long long, long long>, size_t> nodeIndex;
        std::vector<ON_2dPoint> nodes;
        auto node = [&](const ON_2dPoint& p) {
            const auto kk = key(p);
            const auto it = nodeIndex.find(kk);
            if (it != nodeIndex.end()) return it->second;
            nodes.push_back(p);
            return nodeIndex[kk] = nodes.size() - 1;
        };
        std::set<std::pair<size_t, size_t>> edges;
        std::vector<std::pair<size_t, size_t>> order;
        for (const psl::Polygon2& c : psl::patternCells(*pat, nu, nv, true))
            for (size_t i = 0; i < c.size(); ++i) {
                size_t p = node(c[i]), q = node(c[(i + 1) % c.size()]);
                if (p == q) continue;
                if (p > q) std::swap(p, q);
                if (edges.insert({p, q}).second) order.push_back({p, q});
            }
        std::vector<ON_3dPoint> pts;
        for (const ON_2dPoint& p : nodes) pts.push_back(at(*f, p));
        for (const auto& [p, q] : order) a.out[0].push_back(geometry(new ON_LineCurve(pts[p], pts[q])));
        for (const ON_3dPoint& p : pts) a.out[1].push_back(Value::point(p));
        return true;
    };
    say("cells.structure", QT_TRANSLATE_NOOP("DNURBS", "The members of a pattern on a surface as straight lines, each line once (cells share their edges), and the nodes where they meet: quad grid, diamond, triangle, hexagon or staggered"));
    return k;
}

NodeKind randomQuadsKind()
{
    NodeKind k = kind("cells.random_quads", "Random Quad Panels", "Panels");
    k.inputs = {in("Surface", Type::Geometry), in("U Count", Type::Integer, integer(10)), in("V Count", Type::Integer, integer(10)),
                in("Max Size", Type::Integer, integer(3)), in("Seed", Type::Integer, integer(1))};
    k.outputs = {out("Panels", Type::Geometry), out("Outlines", Type::Geometry), out("Sizes", Type::Text)};
    k.run = [](RunArgs& a, std::string& error) {
        std::shared_ptr<const ON_Brep> keep;
        const ON_BrepFace* f = faceIn(a, 0, keep, error);
        if (!f) return false;
        int nu, nv;
        if (!gridCounts(a, 1, nu, nv, error)) return false;
        const long long most = integerOf(a.in[3]);
        if (most < 1 || most > 100) return error = tr("Max Size must be 1 to 100 cells."), false;
        if (nu * nv > 20000) return error = tr("At most %1 cells for panels as surfaces.", std::string("20000")), false;
        std::mt19937 rng(std::uint32_t(integerOf(a.in[4])));
        std::vector<int> cells(size_t(nu * nv));
        for (int i = 0; i < nu * nv; ++i) cells[size_t(i)] = i;
        dn::sameShuffle(cells.begin(), cells.end(), rng);
        std::vector<char> taken(size_t(nu * nv), 0);
        auto free = [&](int i0, int j0, int w, int h) {
            if (i0 + w > nu || j0 + h > nv) return false;
            for (int j = j0; j < j0 + h; ++j)
                for (int i = i0; i < i0 + w; ++i)
                    if (taken[size_t(j * nu + i)]) return false;
            return true;
        };
        dn::UniformInt size(1, int(most));
        const ON_Interval du = f->Domain(0), dv = f->Domain(1);
        for (int c : cells) {
            const int i0 = c % nu, j0 = c / nu;
            if (taken[size_t(c)]) continue;
            int w = size(rng), h = size(rng);
            while (!free(i0, j0, w, h)) {
                if (w >= h && w > 1) --w;
                else if (h > 1) --h;
                else --w;
            }
            for (int j = j0; j < j0 + h; ++j)
                for (int i = i0; i < i0 + w; ++i) taken[size_t(j * nu + i)] = 1;
            const ON_Interval iu(du.ParameterAt(double(i0) / nu), du.ParameterAt(double(i0 + w) / nu));
            const ON_Interval iv(dv.ParameterAt(double(j0) / nv), dv.ParameterAt(double(j0 + h) / nv));
            std::unique_ptr<ON_Surface> s(f->DuplicateSurface());
            if (s && s->Trim(0, iu) && s->Trim(1, iv)) {
                if (f->m_bRev) s->Reverse(0);
                if (ON_Brep* b = s->BrepForm()) a.out[0].push_back(geometry(b));
            }
            a.out[1].push_back(polylineValue({f->PointAt(iu[0], iv[0]), f->PointAt(iu[1], iv[0]), f->PointAt(iu[1], iv[1]), f->PointAt(iu[0], iv[1])}, true));
            a.out[2].push_back(Value::text(std::to_string(w) + "x" + std::to_string(h)));
        }
        return true;
    };
    say("cells.random_quads", QT_TRANSLATE_NOOP("DNURBS", "A surface cut into rectangular panels of random sizes, each 1 to Max Size cells each way, filling the grid with no gaps; the same Seed gives the same panels"));
    return k;
}

NodeKind attractorKind()
{
    NodeKind k = kind("attractor.value", "Attractor", "Vector");
    k.inputs = {in("Point", Type::Point, point(0, 0, 0)),  whole("Attractors", Type::Geometry), in("Range", Type::Number, num(10)),
                in("Min", Type::Number, num(0)),           in("Max", Type::Number, num(1)),        in("Wave", Type::Number, num(0)),
                in("Phase", Type::Number, num(0)),         in("Invert", Type::Boolean, boolean(false))};
    k.outputs = {out("Value", Type::Number), out("Distance", Type::Number), out("Closest", Type::Point), out("Direction", Type::Vector)};
    k.outputs[2].aside = true;  // card 77H: the nearest attractor points are a by-product: not drawn over the field (still given downstream)
    k.run = [](RunArgs& a, std::string& error) {
        const ON_3dPoint p = pointOf(a.in[0]);
        double best = 1e300;
        ON_3dPoint closest = ON_3dPoint::UnsetPoint;
        for (const Value& v : a.in[1]) {
            ON_3dPoint q = ON_3dPoint::UnsetPoint;
            if (const ON_3dPoint* pp = v.asPoint()) q = *pp;
            else if (const ON_Geometry* g = geometryOf(v)) {
                if (const ON_Point* po = ON_Point::Cast(g)) q = po->point;
                else if (const ON_Curve* c = ON_Curve::Cast(g)) q = c->PointAt(closestParameter(*c, p));
                else if (const ON_Mesh* m = ON_Mesh::Cast(g)) {  // its nearest point (vertex)
                    double bd = 1e300;
                    for (int i = 0; i < m->m_V.Count(); ++i)
                        if (const double dd = p.DistanceTo(ON_3dPoint(m->m_V[i])); dd < bd) bd = dd, q = ON_3dPoint(m->m_V[i]);
                } else if (const ON_PointCloud* pc = ON_PointCloud::Cast(g)) {
                    double bd = 1e300;
                    for (int i = 0; i < pc->m_P.Count(); ++i)
                        if (const double dd = p.DistanceTo(pc->m_P[i]); dd < bd) bd = dd, q = pc->m_P[i];
                }
            }
            if (!q.IsValid()) continue;
            const double d = p.DistanceTo(q);
            if (d < best) best = d, closest = q;
        }
        if (!closest.IsValid()) return error = tr("Attractors takes points or curves."), false;
        const double range = number(a.in[2]), lo = number(a.in[3]), hi = number(a.in[4]), wave = number(a.in[5]), phase = number(a.in[6]);
        if (!(range > 0)) return error = tr("Range must be more than zero."), false;
        // 1 at an attractor, falling to 0 at Range (and past it); with a wave, a sine of the distance (wavelength Wave)
        // that fades out by Range.
        const double fall = 1 - std::clamp(best / range, 0.0, 1.0);
        double t = wave > 0 ? fall * (0.5 + 0.5 * std::cos(2 * ON_PI * best / wave + phase)) : fall;
        if (yes(a.in[7])) t = 1 - t;
        ON_3dVector dir = closest - p;
        dir.Unitize();
        a.out[0].push_back(Value::number(lo + (hi - lo) * t));
        a.out[1].push_back(Value::number(best));
        a.out[2].push_back(Value::point(closest));
        a.out[3].push_back(Value::vector(dir));
        return true;
    };
    say("attractor.value", QT_TRANSLATE_NOOP("DNURBS", "How near a point is to the nearest attractor (points, curves, or the points of meshes and point clouds), as a value from Max at the attractor to Min at Range; with Wave, ripples of that wavelength fading out by Range. Also the distance, the nearest attractor point and the direction to it"));
    return k;
}

NodeKind unitSquareKind()
{
    NodeKind k = kind("uv.unit_square", "Points to Unit Square", "Point");
    k.inputs = {whole("Points", Type::Point), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Keep Ratio", Type::Boolean, boolean(false))};
    k.outputs = {out("UV", Type::Point)};
    k.run = [](RunArgs& a, std::string& error) {
        if (a.in[0].empty()) return error = tr("Points takes points."), false;
        const ON_Plane pl = planeOf(a.in[1]);
        std::vector<ON_2dPoint> q;
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const Value& v : a.in[0]) {
            double x = 0, y = 0;
            pl.ClosestPointTo(pointOf(Data{v}), &x, &y);
            q.push_back(ON_2dPoint(x, y));
            x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
        }
        double sx = x1 - x0, sy = y1 - y0;
        if (yes(a.in[2])) sx = sy = std::max(sx, sy);
        for (const ON_2dPoint& p : q) a.out[0].push_back(Value::point(ON_3dPoint(sx > 0 ? (p.x - x0) / sx : 0, sy > 0 ? (p.y - y0) / sy : 0, 0)));
        return true;
    };
    say("uv.unit_square", QT_TRANSLATE_NOOP("DNURBS", "Points moved into the square 0..1 by 0..1 by their place on Plane (the smallest x and y at 0, the largest at 1), ready to sample a picture or a surface with; Keep Ratio scales both ways alike"));
    return k;
}

NodeKind imagePreviewKind()
{
    NodeKind k = kind("input.imagepreview", "Image Preview", "Input");
    k.mainThread = true;  // the picture is read by the window's picture reader
    k.inputs = {in("File", Type::Text, text("")), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Width", Type::Number, num(10)),
                in("Resolution", Type::Integer, integer(64))};
    k.outputs = {out("Mesh", Type::Geometry), out("Height", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const auto img = special::loadImage(words(a.in[0]), error);
        if (!img) return false;
        const double w = number(a.in[2]);
        if (!(w > 0)) return error = tr("Width must be more than zero."), false;
        const long long res = integerOf(a.in[3]);
        if (res < 2 || res > 512) return error = tr("Resolution must be 2 to 512."), false;
        const double h = w * double(img->height) / double(std::max(img->width, 1));
        const int nx = int(res), ny = std::max(2, int(std::lround(double(res) * h / w)));
        const ON_Plane pl = planeOf(a.in[1]);
        auto m = std::make_unique<ON_Mesh>((nx - 1) * (ny - 1), nx * ny, false, false);
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const double u = double(i) / (nx - 1), v = double(j) / (ny - 1);
                m->m_V.Append(ON_3fPoint(pl.PointAt(u * w, v * h)));
                const int px = std::clamp(int(u * img->width), 0, img->width - 1), py = std::clamp(int((1 - v) * img->height), 0, img->height - 1);
                const unsigned c = img->argb[size_t(py) * size_t(img->width) + size_t(px)];
                m->m_C.Append(ON_Color(int((c >> 16) & 255), int((c >> 8) & 255), int(c & 255)));
            }
        for (int j = 0; j + 1 < ny; ++j)
            for (int i = 0; i + 1 < nx; ++i) m->SetQuad(m->m_F.Count(), j * nx + i, j * nx + i + 1, (j + 1) * nx + i + 1, (j + 1) * nx + i);
        m->ComputeVertexNormals();
        a.out[0].push_back(geometry(std::move(m)));
        a.out[1].push_back(Value::number(h));
        return true;
    };
    say("input.imagepreview", QT_TRANSLATE_NOOP("DNURBS", "A picture shown on a plane as a coloured mesh, Width wide (its height keeps the picture's shape), so you can see where Image Sampler reads: (0,0) is the bottom left corner, (1,1) the top right"));
    return k;
}

double tpmsValue(int type, double x, double y, double z)
{
    using std::cos;
    using std::sin;
    switch (type) {
    case 1:  // Schwarz P
        return cos(x) + cos(y) + cos(z);
    case 2:  // Schwarz D (diamond)
        return sin(x) * sin(y) * sin(z) + sin(x) * cos(y) * cos(z) + cos(x) * sin(y) * cos(z) + cos(x) * cos(y) * sin(z);
    case 3:  // Neovius
        return 3 * (cos(x) + cos(y) + cos(z)) + 4 * cos(x) * cos(y) * cos(z);
    case 4:  // Lidinoid
        return 0.5 * (sin(2 * x) * cos(y) * sin(z) + sin(2 * y) * cos(z) * sin(x) + sin(2 * z) * cos(x) * sin(y)) -
               0.5 * (cos(2 * x) * cos(2 * y) + cos(2 * y) * cos(2 * z) + cos(2 * z) * cos(2 * x)) + 0.15;
    default:  // gyroid
        return sin(x) * cos(y) + sin(y) * cos(z) + sin(z) * cos(x);
    }
}

NodeKind tpmsKind()
{
    NodeKind k = kind("sdf.tpms", "SDF TPMS", "SDF");
    k.inputs = {in("Type", Type::Text, text("gyroid")),    in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Size", Type::Vector, vector(30, 30, 30)),
                in("Cell", Type::Number, num(10)),          in("Thickness", Type::Number, num(1)),               in("Resolution", Type::Integer, integer(64))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        std::string name = words(a.in[0]);
        for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
        static const std::map<std::string, int> types = {{"gyroid", 0}, {"schwarz p", 1}, {"schwarz_p", 1}, {"primitive", 1}, {"diamond", 2},
                                                         {"schwarz d", 2}, {"neovius", 3}, {"lidinoid", 4}};
        const auto it = types.find(name);
        if (it == types.end()) return error = tr("Type: gyroid, schwarz p, diamond, neovius or lidinoid."), false;
        ON_3dVector size;
        int cells = 0;
        if (!sizeIn(a.in[2], size, error) || !cellsIn(a.in[5], cells, error)) return false;
        const double cell = number(a.in[3]), thick = number(a.in[4]);
        if (!(cell > 0)) return error = tr("Cell must be more than zero."), false;
        if (thick < 0) return error = tr("Thickness must not be negative (0: the solid on one side)."), false;
        const int type = it->second;
        const double kk = 2 * ON_PI / cell, e = 1e-4 * cell;
        auto f = [&](const ON_3dPoint& p) {
            const double v = tpmsValue(type, kk * p.x, kk * p.y, kk * p.z);
            // About a distance: the value over its gradient's length.
            const double gx = tpmsValue(type, kk * (p.x + e), kk * p.y, kk * p.z) - tpmsValue(type, kk * (p.x - e), kk * p.y, kk * p.z);
            const double gy = tpmsValue(type, kk * p.x, kk * (p.y + e), kk * p.z) - tpmsValue(type, kk * p.x, kk * (p.y - e), kk * p.z);
            const double gz = tpmsValue(type, kk * p.x, kk * p.y, kk * (p.z + e)) - tpmsValue(type, kk * p.x, kk * p.y, kk * (p.z - e));
            const double g = std::sqrt(gx * gx + gy * gy + gz * gz) / (2 * e);
            const double d = v / std::max(g, 0.25 * kk);
            return thick > 0 ? std::abs(d) - thick / 2 : d;
        };
        auto g = boxField(size, cells, f, [&](double t) { return !a.ctx.progress || a.ctx.progress("TPMS", t); });
        if (!g) return error = tr("Stopped."), false;
        a.out[0].push_back(carryField(g, planeOf(a.in[1])));
        return true;
    };
    say("sdf.tpms", QT_TRANSLATE_NOOP("DNURBS", "A triply periodic minimal surface (gyroid, Schwarz P, diamond, neovius, lidinoid) filling a box of Size centred on Plane, repeating every Cell: a sheet Thickness thick, or with 0 the solid on one side. SDF To Mesh meshes it"));
    return k;
}

NodeKind expressionSdfKind()
{
    NodeKind k = kind("sdf.expression", "SDF Expression", "SDF");
    k.inputs = {in("Expression", Type::Text, text("x*x + y*y + z*z - 100")), in("Plane", Type::Plane, plane(ON_Plane::World_xy)),
                in("Size", Type::Vector, vector(30, 30, 30)), in("Resolution", Type::Integer, integer(48)), in("Level", Type::Number, num(0))};
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const std::string ex = words(a.in[0]);
        ON_3dVector size;
        int cells = 0;
        if (!sizeIn(a.in[2], size, error) || !cellsIn(a.in[3], cells, error)) return false;
        const double level = number(a.in[4]);
        std::string why;
        if (!evaluateExpression(ex, {{"x", 0.0}, {"y", 0.0}, {"z", 0.0}}, &why)) return error = tr("The expression cannot be worked out: %1", why), false;
        // First the formula's values, then each turned into about a distance by its gradient across the grid.
        bool bad = false;
        auto raw = boxField(size, cells, [&](const ON_3dPoint& p) {
            const auto v = evaluateExpression(ex, {{"x", p.x}, {"y", p.y}, {"z", p.z}});
            if (!v || !std::isfinite(*v)) {
                bad = true;
                return 1e6;
            }
            return *v - level;
        }, [&](double t) { return !a.ctx.progress || a.ctx.progress("Expression", t); });
        if (!raw) return error = tr("Stopped."), false;
        if (bad) a.warnings.push_back(tr("The expression is not a number at some points: taken as outside there."));
        // The box was cut in with max(): undo nothing, just scale the formula's part by its gradient where it decides.
        ScalarGrid& g = *raw;
        std::vector<float> d(g.v.size());
        for (size_t kz = 0; kz < g.nz; ++kz)
            for (size_t j = 0; j < g.ny; ++j)
                for (size_t i = 0; i < g.nx; ++i) {
                    auto val = [&](size_t ii, size_t jj, size_t kk2) { return double(g.v[g.at(ii, jj, kk2)]); };
                    const double gx = (val(std::min(i + 1, g.nx - 1), j, kz) - val(i ? i - 1 : 0, j, kz)) / (g.h * double(std::min(i + 1, g.nx - 1) - (i ? i - 1 : 0)));
                    const double gy = (val(i, std::min(j + 1, g.ny - 1), kz) - val(i, j ? j - 1 : 0, kz)) / (g.h * double(std::min(j + 1, g.ny - 1) - (j ? j - 1 : 0)));
                    const double gz = (val(i, j, std::min(kz + 1, g.nz - 1)) - val(i, j, kz ? kz - 1 : 0)) / (g.h * double(std::min(kz + 1, g.nz - 1) - (kz ? kz - 1 : 0)));
                    const double gl = std::sqrt(gx * gx + gy * gy + gz * gz);
                    d[g.at(i, j, kz)] = float(gl > 1e-12 ? val(i, j, kz) / gl : val(i, j, kz));
                }
        g.v = std::move(d);
        a.out[0].push_back(carryField(raw, planeOf(a.in[1])));
        return true;
    };
    say("sdf.expression", QT_TRANSLATE_NOOP("DNURBS", "The shape where a formula of x, y and z is below Level (an iso-surface), in a box of Size centred on Plane: sin(x)*cos(y) + sin(y)*cos(z) + sin(z)*cos(x) is a gyroid. SDF To Mesh meshes it"));
    return k;
}

NodeKind fromLinesKind()
{
    NodeKind k = kind("mesh.from_lines", "Mesh from Lines", "Mesh");
    k.inputs = {whole("Lines", Type::Geometry), in("Max Sides", Type::Integer, integer(6)), in("Tolerance", Type::Number, num(0.001))};
    k.outputs = {out("Mesh", Type::Geometry), out("Loops", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<ON_Line> lines;
        for (const Value& v : a.in[0]) {
            const ON_Curve* c = curveOf(Data{v});
            if (!c) continue;
            ON_Polyline pl;
            if (c->IsPolyline(&pl) >= 2)
                for (int i = 0; i + 1 < pl.Count(); ++i) lines.push_back(ON_Line(pl[i], pl[i + 1]));
            else lines.push_back(ON_Line(c->PointAtStart(), c->PointAtEnd()));
        }
        if (lines.size() < 3) return error = tr("Lines takes at least three lines that close round."), false;
        const long long sides = integerOf(a.in[1]);
        if (sides < 3 || sides > 1000) return error = tr("Max Sides must be 3 to 1000."), false;
        const double tol = number(a.in[2]) > 0 ? number(a.in[2]) : tolerance(a.ctx);
        const LineMeshResult r = meshFromLines(lines, tol, int(sides));
        if (r.mesh.f.empty()) return error = tr("The lines close no loops of at most %1 sides.", int(sides)), false;
        if (r.dangling) a.warnings.push_back(tr("%1 lines hang loose (an end touches nothing): left out.", r.dangling));
        a.out[0].push_back(meshValue(r.mesh));
        for (const ON_Polyline& pl : r.loops) a.out[1].push_back(geometry(new ON_PolylineCurve(pl)));
        return true;
    };
    say("mesh.from_lines", QT_TRANSLATE_NOOP("DNURBS", "A mesh from a pile of lines (or polylines): ends within Tolerance are joined, and every closed loop of at most Max Sides lines becomes a face; the outside of the network is not one"));
    return k;
}

NodeKind bevelKind(const char* key, const char* name, bool edges)
{
    NodeKind k = kind(key, name, "Mesh");
    k.inputs = {in("Mesh", Type::Geometry), in("Amount", Type::Number, num(edges ? 0.2 : 0.25))};
    k.outputs = {out("Mesh", Type::Geometry), out("Parents", Type::Integer)};
    k.run = [edges](RunArgs& a, std::string& error) {
        PolyMesh pm;
        if (!polyIn(a.in[0], pm, error)) return false;
        const double t = number(a.in[1]);
        if (edges ? !(t > 0 && t < 1) : !(t > 0 && t < 0.5))
            return error = edges ? tr("Amount must be more than 0 and less than 1.") : tr("Amount must be more than 0 and less than 0.5."), false;
        pm.resetParents();
        const PolyMesh r = edges ? bevelEdges(pm, t) : bevelPoints(pm, t);
        a.out[0].push_back(meshValue(r));
        for (int p : r.parent) a.out[1].push_back(Value::integer(p));
        return true;
    };
    return k;
}

std::vector<NodeKind> patternKinds()
{
    std::vector<NodeKind> ks = {cellsKind(), structureKind(), randomQuadsKind(), attractorKind(), unitSquareKind(), imagePreviewKind(),
                                tpmsKind(),  expressionSdfKind(), fromLinesKind()};
    ks.push_back(bevelKind("mesh.bevel_points", "Bevel Points", false));
    say("mesh.bevel_points", QT_TRANSLATE_NOOP("DNURBS", "Cuts every point of a mesh off: faces keep their corners cut back Amount (0..0.5) along their edges, and each point gets a face of its own"));
    ks.push_back(bevelKind("mesh.bevel_edges", "Bevel Edges", true));
    say("mesh.bevel_edges", QT_TRANSLATE_NOOP("DNURBS", "Cuts every edge of a mesh off: faces shrink Amount (0..1) towards their centres, with a strip face along each edge and a face round each point"));
    return ks;
}

[[maybe_unused]] const bool kAdded = addKindSource(patternKinds);

}  // namespace

const std::vector<std::string>& patternWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Cell Corners"),      QT_TRANSLATE_NOOP("DNURBS", "Surface Structure"), QT_TRANSLATE_NOOP("DNURBS", "Random Quad Panels"),
        QT_TRANSLATE_NOOP("DNURBS", "Attractor"),         QT_TRANSLATE_NOOP("DNURBS", "Points to Unit Square"), QT_TRANSLATE_NOOP("DNURBS", "Image Preview"),
        QT_TRANSLATE_NOOP("DNURBS", "SDF TPMS"),          QT_TRANSLATE_NOOP("DNURBS", "SDF Expression"),    QT_TRANSLATE_NOOP("DNURBS", "Mesh from Lines"),
        QT_TRANSLATE_NOOP("DNURBS", "Bevel Points"),      QT_TRANSLATE_NOOP("DNURBS", "Bevel Edges"),
        QT_TRANSLATE_NOOP("DNURBS", "Surface"),           QT_TRANSLATE_NOOP("DNURBS", "U Count"),           QT_TRANSLATE_NOOP("DNURBS", "V Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Diamond"),           QT_TRANSLATE_NOOP("DNURBS", "Edge Cells"),        QT_TRANSLATE_NOOP("DNURBS", "A"),
        QT_TRANSLATE_NOOP("DNURBS", "B"),                 QT_TRANSLATE_NOOP("DNURBS", "C"),                 QT_TRANSLATE_NOOP("DNURBS", "D"),
        QT_TRANSLATE_NOOP("DNURBS", "Mid"),               QT_TRANSLATE_NOOP("DNURBS", "Normal"),            QT_TRANSLATE_NOOP("DNURBS", "Cells"),
        QT_TRANSLATE_NOOP("DNURBS", "Pattern"),           QT_TRANSLATE_NOOP("DNURBS", "Lines"),             QT_TRANSLATE_NOOP("DNURBS", "Nodes"),
        QT_TRANSLATE_NOOP("DNURBS", "Max Size"),          QT_TRANSLATE_NOOP("DNURBS", "Seed"),              QT_TRANSLATE_NOOP("DNURBS", "Panels"),
        QT_TRANSLATE_NOOP("DNURBS", "Outlines"),          QT_TRANSLATE_NOOP("DNURBS", "Sizes"),             QT_TRANSLATE_NOOP("DNURBS", "Point"),
        QT_TRANSLATE_NOOP("DNURBS", "Attractors"),        QT_TRANSLATE_NOOP("DNURBS", "Range"),             QT_TRANSLATE_NOOP("DNURBS", "Min"),
        QT_TRANSLATE_NOOP("DNURBS", "Max"),               QT_TRANSLATE_NOOP("DNURBS", "Wave"),              QT_TRANSLATE_NOOP("DNURBS", "Phase"),
        QT_TRANSLATE_NOOP("DNURBS", "Invert"),            QT_TRANSLATE_NOOP("DNURBS", "Value"),             QT_TRANSLATE_NOOP("DNURBS", "Distance"),
        QT_TRANSLATE_NOOP("DNURBS", "Closest"),           QT_TRANSLATE_NOOP("DNURBS", "Direction"),         QT_TRANSLATE_NOOP("DNURBS", "Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Plane"),             QT_TRANSLATE_NOOP("DNURBS", "Keep Ratio"),        QT_TRANSLATE_NOOP("DNURBS", "UV"),
        QT_TRANSLATE_NOOP("DNURBS", "File"),              QT_TRANSLATE_NOOP("DNURBS", "Width"),             QT_TRANSLATE_NOOP("DNURBS", "Resolution"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh"),              QT_TRANSLATE_NOOP("DNURBS", "Height"),            QT_TRANSLATE_NOOP("DNURBS", "Type"),
        QT_TRANSLATE_NOOP("DNURBS", "Size"),              QT_TRANSLATE_NOOP("DNURBS", "Cell"),              QT_TRANSLATE_NOOP("DNURBS", "Thickness"),
        QT_TRANSLATE_NOOP("DNURBS", "SDF"),               QT_TRANSLATE_NOOP("DNURBS", "Expression"),        QT_TRANSLATE_NOOP("DNURBS", "Level"),
        QT_TRANSLATE_NOOP("DNURBS", "Max Sides"),         QT_TRANSLATE_NOOP("DNURBS", "Tolerance"),         QT_TRANSLATE_NOOP("DNURBS", "Loops"),
        QT_TRANSLATE_NOOP("DNURBS", "Amount"),            QT_TRANSLATE_NOOP("DNURBS", "Parents"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
