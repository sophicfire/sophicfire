// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Mesh nodes (docs/commands/mesh_nodes.md; batch 23 card A): subdivision (Catmull-Clark, Loop, Doo-Sabin and linear
// splits), changing faces (dual, frames, thicken, stellate, offset, join, weld, unweld, flip, triangulate,
// quadrangulate, smooth), and taking a mesh apart and building one. The geometry is in core/PolyMesh.h; weld, unweld
// and the offset directions are the commands' own (MeshWeld.h, MeshOffset.h), the box is MeshBox's (MeshPrimitives.h).
#include "core/nodes/KindsMesh.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <functional>
#include <map>
#include <memory>

#include "core/MeshPrimitives.h"
#include "core/ModelCheck.h"
#include "core/MeshWeld.h"
#include "core/PolyMesh.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Limits.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

using namespace kindlib;

namespace {

constexpr double kMaxFaces = 2.0e6;
constexpr int kMaxLevel = 8;

NodeKind meshKind(const char* key, const char* name) { return kind(key, name, "Mesh"); }

// A number in three significant figures, for a warning.
std::string shortNumber(double x)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", x);
    return b;
}

Port meshIn() { return in("Mesh", Type::Geometry); }

bool meshOf(const Data& d, PolyMesh& pm, std::string& error)
{
    const ON_Mesh* m = ON_Mesh::Cast(geometryOf(d));
    if (!m) {
        error = tr("Needs a mesh.");
        return false;
    }
    pm = polyFromMesh(*m);
    if (pm.f.empty()) {
        error = tr("The mesh has no faces.");
        return false;
    }
    return true;
}

Value meshValue(const PolyMesh& pm) { return geometry(new ON_Mesh(meshFromPoly(pm))); }

void parentsOut(Data& out, const PolyMesh& pm)
{
    for (int p : pm.parent) out.push_back(Value::integer(p));
}

// A subdivision node: Mesh, Level (and Keep Borders and Crease Angle for the smoothing schemes) -> Mesh, Parents.
NodeKind subdivider(const char* key, const char* name, const char* scheme, bool smoothing,
                    std::function<PolyMesh(const PolyMesh&, int, bool, double)> op)
{
    NodeKind k = meshKind(key, name);
    k.inputs = {meshIn(), in("Level", Type::Integer, integer(1))};
    if (smoothing) {
        k.inputs.push_back(in("Keep Borders", Type::Boolean, boolean(true)));
        k.inputs.push_back(in("Crease Angle", Type::Number, num(0)));  // card 39R: degrees, 0 = no creases
    }
    k.outputs = {out("Mesh", Type::Geometry), out("Parents", Type::Integer)};
    const std::string s = scheme;
    k.run = [s, smoothing, op](RunArgs& a, std::string& error) {
        PolyMesh pm;
        if (!meshOf(a.in[0], pm, error)) return false;
        double crease = 0;
        if (smoothing) {
            crease = number(a.in[3]);
            if (!finite(crease, error)) return false;
            if (crease < 0 || crease > 180) {
                error = tr("The crease angle must be 0 to 180 degrees (0: no creases).");
                return false;
            }
        }
        const long long level = integerOf(a.in[1]);
        if (level < 0 || level > kMaxLevel) {
            error = tr("Level must be 0 to %1.", kMaxLevel);
            return false;
        }
        const double faces = subdividedFaceCount(pm, int(level), s);
        if (faces > kMaxFaces) {
            error = tr("Level %1 would make about %2 faces (at most %3): use a lower level.", int(level), (long long)faces, (long long)kMaxFaces);
            return false;
        }
        // A flat face's long thin fans made Delaunay first: smoothed, they folded over each other (the user, 2026-12-07).
        // Card NPICK-2: then their inner points evened in the plane (the outline stays), and for Triangle Split too.
        if ((smoothing || s == "triangle") && level > 0) {
            flipFlatTriangles(pm);
            relaxFlatTriangles(pm);
        }
        const PolyMesh r = level == 0 ? pm : op(pm, int(level), smoothing ? yes(a.in[2]) : true, crease);
        a.out[0].push_back(meshValue(r));
        parentsOut(a.out[1], r);
        return true;
    };
    return k;
}

// A node that changes a mesh by itself: Mesh (and more) -> Mesh, Parents.
NodeKind changer(const char* key, const char* name, std::vector<Port> more, bool parents,
                 std::function<bool(RunArgs&, PolyMesh&, std::string&)> op)
{
    NodeKind k = meshKind(key, name);
    k.inputs = {meshIn()};
    for (Port& p : more) k.inputs.push_back(std::move(p));
    k.outputs = {out("Mesh", Type::Geometry)};
    if (parents) k.outputs.push_back(out("Parents", Type::Integer));
    k.run = [op, parents](RunArgs& a, std::string& error) {
        PolyMesh pm;
        if (!meshOf(a.in[0], pm, error)) return false;
        if (!op(a, pm, error)) return false;
        a.out[0].push_back(meshValue(pm));
        if (parents) parentsOut(a.out[1], pm);
        return true;
    };
    return k;
}

bool finiteIn(const Data& d, double& v, std::string& error)
{
    v = number(d);
    return finite(v, error);
}

// Card N-C (docs/commands/node_editor_gh.md): a value per face or per point, taken as a whole list in one run (so 768
// heights make one mesh, not 768), checked against how many there are; empty when not given.
bool perList(RunArgs& a, size_t input, size_t count, bool faces, std::vector<double>& out, std::string& error)
{
    out.clear();
    for (const Value& v : a.in[input]) {
        const double d = number(Data{v});
        if (!finite(d, error)) return false;
        out.push_back(d);
    }
    if (!out.empty() && out.size() != count && a.item == 0)
        a.warnings.push_back(faces ? tr("%1 values for %2 faces: the last value is used for the rest, extra values are left out.", (long long)out.size(), (long long)count)
                                   : tr("%1 values for %2 points: the last value is used for the rest, extra values are left out.", (long long)out.size(), (long long)count));
    return true;
}

std::vector<NodeKind> makeMeshKinds()
{
    std::vector<NodeKind> ks;

    // ---- making one
    // Card NODEGAP2 (5-1, gap 15): a pyramid mesh in one node (the course drew a polygon to a point, meshed and welded).
    {
        NodeKind k = meshKind("mesh.pyramid", "Mesh Pyramid");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Radius", Type::Number, num(5)), in("Height", Type::Number, num(8)),
                    in("Sides", Type::Integer, integer(4)), in("Base", Type::Boolean, boolean(true))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane p = planeOf(a.in[0]);
            const double r = number(a.in[1]), h = number(a.in[2]);
            if (!finite(r, error) || !finite(h, error)) return false;
            if (!(r > 0)) return error = tr("Radius must be more than zero."), false;
            if (std::abs(h) < ON_ZERO_TOLERANCE) return error = tr("A pyramid needs a height other than 0."), false;
            const long long n = integerOf(a.in[3]);
            if (n < 3 || n > 1000) return error = tr("Sides must be 3 to 1000."), false;
            PolyMesh pm;
            for (long long i = 0; i < n; ++i) {
                // The first corner on the plane's X axis, as Polygon puts it.
                const double t = 2 * ON_PI * double(i) / double(n);
                pm.v.push_back(p.PointAt(r * std::cos(t), r * std::sin(t), 0));
            }
            pm.v.push_back(p.PointAt(0, 0, h));
            const int apex = int(n);
            // Faces facing out: anticlockwise seen from outside (the base's normal away from the apex).
            const bool up = h > 0;
            for (int i = 0; i < int(n); ++i) {
                const int j = (i + 1) % int(n);
                pm.f.push_back(up ? std::vector<int>{i, j, apex} : std::vector<int>{j, i, apex});
            }
            if (yes(a.in[4])) {
                std::vector<int> base;
                for (int i = int(n) - 1; i >= 0; --i) base.push_back(i);
                if (!up) std::reverse(base.begin(), base.end());
                pm.f.push_back(base);
            }
            pm.resetParents();
            a.out[0].push_back(meshValue(pm));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.box", "Mesh Box");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("X", Type::Number, num(10)), in("Y", Type::Number, num(10)),
                    in("Z", Type::Number, num(10)),          in("X Count", Type::Integer, integer(1)),
                    in("Y Count", Type::Integer, integer(1)), in("Z Count", Type::Integer, integer(1))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane p = planeOf(a.in[0]);
            const double x = number(a.in[1]), y = number(a.in[2]), z = number(a.in[3]);
            if (!finite(x, error) || !finite(y, error) || !finite(z, error)) return false;
            if (std::abs(x) < ON_ZERO_TOLERANCE || std::abs(y) < ON_ZERO_TOLERANCE || std::abs(z) < ON_ZERO_TOLERANCE) {
                error = tr("A box needs a size other than 0 in X, Y and Z.");
                return false;
            }
            const long long nx = integerOf(a.in[4]), ny = integerOf(a.in[5]), nz = integerOf(a.in[6]);
            if (nx < 1 || ny < 1 || nz < 1 || nx > 500 || ny > 500 || nz > 500) {
                error = tr("Each count must be 1 to 500.");
                return false;
            }
            std::array<ON_3dPoint, 8> c;
            const double u[4] = {0, x, x, 0}, v[4] = {0, 0, y, y};
            for (int i = 0; i < 4; ++i) {
                c[size_t(i)] = p.PointAt(u[i], v[i], 0);
                c[size_t(i + 4)] = p.PointAt(u[i], v[i], z);
            }
            std::unique_ptr<ON_Mesh> m = meshBox(c, int(nx), int(ny), int(nz));
            if (!m) {
                error = tr("The box could not be made.");
                return false;
            }
            // Through the polygon mesh so its corners are shared (the box command keeps sharp edges apart).
            a.out[0].push_back(meshValue(polyFromMesh(*m)));
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- subdivision
    ks.push_back(subdivider("mesh.catmull_clark", "Catmull-Clark Subdivision", "cc", true,
                            [](const PolyMesh& m, int l, bool k, double c) { return catmullClark(m, l, k, c); }));
    ks.push_back(subdivider("mesh.loop", "Loop Subdivision", "loop", true,
                            [](const PolyMesh& m, int l, bool k, double c) { return loopSubdivide(m, l, k, c); }));
    ks.push_back(subdivider("mesh.doo_sabin", "Doo-Sabin Subdivision", "doosabin", true,
                            [](const PolyMesh& m, int l, bool k, double c) { return dooSabin(m, l, k, c); }));
    ks.push_back(subdivider("mesh.quad_split", "Quad Split", "quad", false, [](const PolyMesh& m, int l, bool, double) { return quadSplit(m, l); }));
    ks.push_back(subdivider("mesh.triangle_split", "Triangle Split", "triangle", false,
                            [](const PolyMesh& m, int l, bool, double) { return triangleSplit(m, l); }));
    ks.push_back(subdivider("mesh.sierpinski", "Sierpinski Triangles", "sierpinski", false,
                            [](const PolyMesh& m, int l, bool, double) { return sierpinski(m, l); }));

    // ---- changing faces
    ks.push_back(changer("mesh.dual", "Dual Mesh", {}, true, [](RunArgs& a, PolyMesh& pm, std::string& error) {
        pm = dualMesh(pm);
        if (pm.f.empty()) {
            error = tr("The mesh has no inner points, so its dual has no faces.");
            return false;
        }
        (void)a;
        return true;
    }));
    {
        NodeKind k = meshKind("mesh.frame", "Face Frames");
        k.inputs = {meshIn(), in("Width", Type::Number, num(0.2)), in("By Ratio", Type::Boolean, boolean(true)), maybe(whole("Widths", Type::Number)),
                    in("Joints", Type::Text, text("Point"))};  // card 39R: Point (as before) or Node
        k.outputs = {out("Mesh", Type::Geometry), out("Openings", Type::Geometry), out("Parents", Type::Integer)};
        k.outputs[1].aside = true;  // card 39P: the holes drawn with the frames filled them; not previewed or baked with them
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshOf(a.in[0], pm, error)) return false;
            double w = 0;
            if (!finiteIn(a.in[1], w, error)) return false;
            const bool ratio = yes(a.in[2]);
            std::vector<double> ws;
            if (!perList(a, 3, pm.f.size(), true, ws, error)) return false;
            if (ws.empty()) ws = {w};
            for (double x : ws)
                if (x <= 0 || (ratio && x >= 1)) {
                    error = ratio ? tr("By ratio the width must be more than 0 and less than 1.") : tr("The width must be more than 0.");
                    return false;
                }
            std::string joints = words(a.in[4]);
            for (char& c : joints) c = char(std::tolower(static_cast<unsigned char>(c)));
            if (!joints.empty() && joints != "point" && joints != "node") {
                error = tr("Joints must be Point (the frames meet in the mesh's points) or Node (they meet a small face round each point).");
                return false;
            }
            PolyMesh holes;
            int clamped = 0;
            const PolyMesh r = frameFaces(pm, ws, ratio, &holes, &clamped, joints == "node" ? FrameJoints::Node : FrameJoints::Point);
            if (clamped) a.warnings.push_back(tr("%1 corners would have passed their face's centre: they stop short of it.", clamped));
            a.out[0].push_back(meshValue(r));
            a.out[1].push_back(meshValue(holes));
            parentsOut(a.out[2], r);
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(changer("mesh.thicken", "Thicken Mesh",
                         {in("Distance", Type::Number, num(1)), in("Both Sides", Type::Boolean, boolean(false)), maybe(whole("Distances", Type::Number))},
                         true, [](RunArgs& a, PolyMesh& pm, std::string& error) {
                             double d = 0;
                             if (!finiteIn(a.in[1], d, error)) return false;
                             std::vector<double> ds;
                             if (!perList(a, 3, pm.v.size(), false, ds, error)) return false;
                             if (ds.empty()) ds = {d};
                             for (double x : ds)
                                 if (std::abs(x) < ON_ZERO_TOLERANCE) {
                                     error = tr("The distance must not be 0.");
                                     return false;
                                 }
                             ThickenReport r;
                             pm = thicken(pm, ds, yes(a.in[2]), &r);
                             // Card 39P: say what the solid could not be made clean for, and what was changed.
                             if (r.nonManifold)
                                 a.warnings.push_back(tr("%1 edges of the mesh have more than two faces (faces lying over each other?): the result is not a clean "
                                                         "solid there. Check the mesh it is given (Mesh from Lines: lines closing more faces than meant).",
                                                         r.nonManifold));
                             if (r.turned) a.warnings.push_back(tr("%1 faces faced the other way from their neighbours: turned to agree first.", r.turned));
                             // Card NODEGAP2: one line however many places (wd-3, 5-8: thousands at larger distances), with the
                             // distance that keeps the wall full where the geometry is what holds it back.
                             if (r.thinPlaces) {
                                 const std::string at = shortNumber(r.thinnestAt.x) + ", " + shortNumber(r.thinnestAt.y) + ", " + shortNumber(r.thinnestAt.z);
                                 const int held = r.thinPlaces - r.foldThin;
                                 std::string line = tr("%1 thin places of %2 points (wall under half the distance), the thinnest %3 at %4.", r.thinPlaces,
                                                       (long long)(pm.v.size() / 2), shortNumber(r.thinnestWall), at);
                                 if (held > 0 && r.suggestMax > 0)
                                     line += " " + tr("%1 of them where narrow members with sharp folds leave no room: a distance of at most %2 keeps them full.",
                                                      held, shortNumber(r.suggestMax));
                                 if (r.foldThin > 0)
                                     line += " " + tr("%1 at sharp folds stay thin at any distance (Face Frames with Joints Node, or wider frames).", r.foldThin);
                                 a.warnings.push_back(line);
                             }
                             // Card 39R3: the wall as `check wall` measures it. Where open edges of faces turned different ways
                             // meet (Face Frames' Point joints, a frame standing on the ground), the wall along them meets the
                             // other layer in a sharp wedge: every point is a full distance from its faces, but the wedge is thin.
                             double least = ON_DBL_MAX;
                             for (double x : ds) least = std::min(least, std::abs(x));
                             if (!r.thinPlaces && pm.f.size() <= 20000) {
                                 const WallResult w = thinnestWall(std::make_shared<ON_Mesh>(meshFromPoly(pm)), least / 2);
                                 if (w.measured && w.thinnest < 0.25 * least)
                                     a.warnings.push_back(tr("The wall is %1 at the thinnest, at %2: where open edges of faces turned different ways "
                                                             "meet (Face Frames' Point joints on an open ring), the wall along them meets the other "
                                                             "layer in a sharp wedge. Subdividing keeps it thin (Loop most). Face Frames with Joints "
                                                             "Node gives a square wall there.",
                                                             shortNumber(w.thinnest),
                                                             shortNumber(w.at.x) + ", " + shortNumber(w.at.y) + ", " + shortNumber(w.at.z)));
                             }
                             return true;
                         }));
    ks.push_back(changer("mesh.stellate", "Stellate", {in("Height", Type::Number, num(1)), maybe(whole("Heights", Type::Number))}, true,
                         [](RunArgs& a, PolyMesh& pm, std::string& error) {
                             double h = 0;
                             if (!finiteIn(a.in[1], h, error)) return false;
                             std::vector<double> hs;
                             if (!perList(a, 2, pm.f.size(), true, hs, error)) return false;
                             if (hs.empty()) hs = {h};
                             pm = stellate(pm, hs);
                             return true;
                         }));
    ks.push_back(changer("mesh.offset", "Offset Mesh", {in("Distance", Type::Number, num(1)), maybe(whole("Distances", Type::Number))}, false,
                         [](RunArgs& a, PolyMesh& pm, std::string& error) {
                             double d = 0;
                             if (!finiteIn(a.in[1], d, error)) return false;
                             std::vector<double> ds;
                             if (!perList(a, 2, pm.v.size(), false, ds, error)) return false;
                             if (ds.empty()) ds = {d};
                             pm = offsetPoly(pm, ds);
                             return true;
                         }));
    {
        NodeKind k = meshKind("mesh.join", "Join Meshes");
        k.inputs = {whole("Meshes", Type::Geometry)};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<PolyMesh> all;
            for (const Value& v : a.in[0]) {
                if (v.empty()) continue;
                PolyMesh pm;
                if (!meshOf(Data{v}, pm, error)) return false;
                all.push_back(std::move(pm));
            }
            if (all.empty()) {
                error = tr("Needs a mesh.");
                return false;
            }
            a.out[0].push_back(meshValue(joinPoly(all)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(changer("mesh.weld", "Weld Mesh", {in("Tolerance", Type::Number, num(0.001))}, false, [](RunArgs& a, PolyMesh& pm, std::string& error) {
        double t = 0;
        if (!finiteIn(a.in[1], t, error)) return false;
        if (t < 0) {
            error = tr("The tolerance must not be negative.");
            return false;
        }
        const size_t before = pm.v.size();
        pm = weldPoints(pm, t);
        if (pm.v.size() < before) a.warnings.push_back(tr("%1 points welded.", (long long)(before - pm.v.size())));
        return true;
    }));
    {
        NodeKind k = meshKind("mesh.unweld", "Unweld Mesh");
        k.inputs = {meshIn(), in("Angle", Type::Number, num(30))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshOf(a.in[0], pm, error)) return false;
            double ang = 0;
            if (!finiteIn(a.in[1], ang, error)) return false;
            if (ang < 0 || ang > 180) {
                error = tr("The angle must be 0 to 180 degrees.");
                return false;
            }
            auto m = std::make_unique<ON_Mesh>(meshFromPoly(pm));
            unweldMesh(*m, ang, true);  // the Unweld command's own
            a.out[0].push_back(geometry(std::move(m)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(changer("mesh.flip", "Flip Mesh", {}, false, [](RunArgs&, PolyMesh& pm, std::string&) {
        pm = flipFaces(pm);
        return true;
    }));
    ks.push_back(changer("mesh.triangulate", "Triangulate Mesh", {}, true, [](RunArgs&, PolyMesh& pm, std::string&) {
        pm = triangulatePoly(pm);
        return true;
    }));
    ks.push_back(changer("mesh.quadrangulate", "Quadrangulate Mesh", {in("Angle", Type::Number, num(10))}, true,
                         [](RunArgs& a, PolyMesh& pm, std::string& error) {
                             double ang = 0;
                             if (!finiteIn(a.in[1], ang, error)) return false;
                             if (ang < 0 || ang > 180) {
                                 error = tr("The angle must be 0 to 180 degrees.");
                                 return false;
                             }
                             pm = quadrangulatePoly(pm, ang);
                             return true;
                         }));
    ks.push_back(changer("mesh.smooth", "Smooth Mesh",
                         {in("Strength", Type::Number, num(0.5)), in("Iterations", Type::Integer, integer(1)),
                          in("Keep Borders", Type::Boolean, boolean(true))},
                         false, [](RunArgs& a, PolyMesh& pm, std::string& error) {
                             double s = 0;
                             if (!finiteIn(a.in[1], s, error)) return false;
                             const long long it = integerOf(a.in[2]);
                             if (s < 0 || s > 1) {
                                 error = tr("The strength must be 0 to 1.");
                                 return false;
                             }
                             if (it < 0 || it > 1000) {
                                 error = tr("Iterations must be 0 to 1000.");
                                 return false;
                             }
                             pm = smoothPoly(pm, s, int(it), yes(a.in[3]));
                             return true;
                         }));

    // ---- taking apart
    {
        NodeKind k = meshKind("mesh.deconstruct", "Deconstruct Mesh");
        k.inputs = {meshIn()};
        k.outputs = {out("Vertices", Type::Point), out("Faces", Type::Text), out("Vertex Normals", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshOf(a.in[0], pm, error)) return false;
            // Card N-G1: a 526,112-face mesh made a million values in one run (DNURBS past 1.6 GB): refused before.
            if (!fitsOneRun((long long)(2 * pm.v.size() + pm.f.size()), 0,
                            tr("Taking apart this mesh (%1 points, %2 faces)", std::to_string(pm.v.size()), std::to_string(pm.f.size())), error))
                return false;
            for (const ON_3dPoint& p : pm.v) a.out[0].push_back(Value::point(p));
            for (const std::vector<int>& f : pm.f) a.out[1].push_back(Value::text(faceText(f)));
            for (const ON_3dVector& n : pointNormals(pm)) a.out[2].push_back(Value::vector(n));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.edges", "Mesh Edges");
        k.inputs = {meshIn()};
        k.outputs = {out("Edges", Type::Geometry), out("Naked Edges", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshOf(a.in[0], pm, error)) return false;
            const PolyEdges e = polyEdges(pm);
            long long naked = 0;
            for (size_t i = 0; i < e.ends.size(); ++i) naked += e.naked(int(i)) ? 1 : 0;
            if (!fitsOneRun((long long)e.ends.size() + naked, (long long)e.ends.size() + naked,
                            tr("Mesh Edges on this mesh (%1 edges)", std::to_string(e.ends.size())), error))  // card N-G1
                return false;
            for (size_t i = 0; i < e.ends.size(); ++i) {
                const ON_Line l(pm.v[size_t(e.ends[i].first)], pm.v[size_t(e.ends[i].second)]);
                a.out[0].push_back(geometry(new ON_LineCurve(l)));
                if (e.naked(int(i))) a.out[1].push_back(geometry(new ON_LineCurve(l)));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.face_props", "Face Properties");
        k.inputs = {meshIn()};
        k.outputs = {out("Centres", Type::Point), out("Normals", Type::Vector), out("Areas", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            if (!meshOf(a.in[0], pm, error)) return false;
            if (!fitsOneRun(3 * (long long)pm.f.size(), 0, tr("Face Properties of this mesh (%1 faces)", std::to_string(pm.f.size())), error))
                return false;  // card N-G1
            for (size_t f = 0; f < pm.f.size(); ++f) {
                a.out[0].push_back(Value::point(faceCentre(pm, int(f))));
                a.out[1].push_back(Value::vector(faceNormalOf(pm, int(f))));
                a.out[2].push_back(Value::number(faceAreaOf(pm, int(f))));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }

    // ---- building
    {
        NodeKind k = meshKind("mesh.construct", "Construct Mesh");
        k.inputs = {whole("Points", Type::Point), whole("Faces", Type::Text)};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            PolyMesh pm;
            for (const Value& v : a.in[0])
                if (const ON_3dPoint* p = v.asPoint()) pm.v.push_back(*p);
            int skipped = 0;
            for (const Value& v : a.in[1]) {
                const std::string* t = v.asText();
                std::vector<int> f;
                if (!t || !readFace(*t, f)) {
                    ++skipped;
                    continue;
                }
                bool ok = true;
                for (int c : f) ok = ok && c < int(pm.v.size());
                if (!ok) {
                    error = tr("Face %1 uses a point that is not there (there are %2 points).", t ? *t : std::string(), (long long)pm.v.size());
                    return false;
                }
                pm.f.push_back(f);
            }
            if (skipped) a.warnings.push_back(tr("%1 faces could not be read: write each as point indices, such as 0,1,2,3.", skipped));
            if (pm.f.empty()) {
                error = tr("There are no faces to make a mesh of.");
                return false;
            }
            pm.resetParents();
            a.out[0].push_back(meshValue(pm));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = meshKind("mesh.from_polylines", "Mesh from Polylines");
        k.inputs = {whole("Polylines", Type::Geometry), in("Tolerance", Type::Number, num(0.001))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            double tol = 0;
            if (!finiteIn(a.in[1], tol, error)) return false;
            std::vector<ON_Polyline> pls;
            int notPolyline = 0, open = 0;
            for (const Value& v : a.in[0]) {
                const ON_Curve* c = ON_Curve::Cast(geometryOf(v));
                ON_SimpleArray<ON_3dPoint> pts;
                if (!c || !c->IsPolyline(&pts) || pts.Count() < 3) {
                    ++notPolyline;
                    continue;
                }
                if (!c->IsClosed()) ++open;
                pls.emplace_back(pts);
            }
            if (notPolyline) a.warnings.push_back(tr("%1 inputs are not polylines of three corners or more: left out.", notPolyline));
            if (open) a.warnings.push_back(tr("%1 polylines are open: closed with a straight edge.", open));
            PolyMesh pm = polyFromPolylines(pls, std::max(tol, 0.0));
            if (pm.f.empty()) {
                error = tr("There are no faces to make a mesh of.");
                return false;
            }
            a.out[0].push_back(meshValue(pm));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool kMeshKindsAdded = addKindSource(makeMeshKinds);

}  // namespace

std::string meshKindDescription(const std::string& key)
{
    static const std::map<std::string, const char*> d = {
        {"mesh.box", QT_TRANSLATE_NOOP("DNURBS", "A box mesh on a plane, from its sizes and how many faces along each side")},
        {"mesh.pyramid", QT_TRANSLATE_NOOP("DNURBS", "A pyramid mesh: a regular polygon of Sides corners, Radius from the plane's origin, drawn to a point Height up its normal; Base closes the bottom")},
        {"mesh.catmull_clark", QT_TRANSLATE_NOOP("DNURBS", "Smooths a mesh into quads, each level four times the faces (Catmull-Clark); edges sharper than Crease Angle stay sharp")},
        {"mesh.loop", QT_TRANSLATE_NOOP("DNURBS", "Smooths a mesh into triangles, each level four times the faces (Loop); on a mesh with other faces the first level is a Catmull-Clark step, its quads then cut along the shorter diagonal; for quads Catmull-Clark is the better choice; edges sharper than Crease Angle stay sharp")},
        {"mesh.doo_sabin", QT_TRANSLATE_NOOP("DNURBS", "Smooths a mesh by cutting its corners: a face for each face, edge and point (Doo-Sabin); edges sharper than Crease Angle stay where they are, as a kept border does")},
        {"mesh.quad_split", QT_TRANSLATE_NOOP("DNURBS", "Splits each face into quads round its centre; no point moves")},
        {"mesh.triangle_split", QT_TRANSLATE_NOOP("DNURBS", "Splits each face into triangles at its edges' midpoints; no point moves, except that a flat mesh's long thin triangles are evened in their plane first (the outline stays)")},
        {"mesh.sierpinski", QT_TRANSLATE_NOOP("DNURBS", "Keeps each face's corner triangles and leaves the middle open")},
        {"mesh.dual", QT_TRANSLATE_NOOP("DNURBS", "Points at the faces' centres, a face round each inner point")},
        {"mesh.frame", QT_TRANSLATE_NOOP("DNURBS", "Opens each face, leaving a frame of the width (or ratio) given; Widths gives one per face (a window in each face); Joints Node makes the frames meet a small face round each point instead of in the point")},
        {"mesh.thicken", QT_TRANSLATE_NOOP("DNURBS", "Gives the mesh a thickness: an offset copy joined to it along the open edges; Distances gives one per point")},
        {"mesh.stellate", QT_TRANSLATE_NOOP("DNURBS", "Raises a pyramid on each face; Heights gives one per face (from an attractor, say), all in one mesh")},
        {"mesh.offset", QT_TRANSLATE_NOOP("DNURBS", "Moves every point along its normal by the distance; Distances gives one per point")},
        {"mesh.join", QT_TRANSLATE_NOOP("DNURBS", "All the meshes as one mesh")},
        {"mesh.weld", QT_TRANSLATE_NOOP("DNURBS", "Points within the tolerance made one, so the faces share them")},
        {"mesh.unweld", QT_TRANSLATE_NOOP("DNURBS", "Edges sharper than the angle shown sharp")},
        {"mesh.flip", QT_TRANSLATE_NOOP("DNURBS", "Turns every face to face the other way")},
        {"mesh.triangulate", QT_TRANSLATE_NOOP("DNURBS", "Cuts every face into triangles")},
        {"mesh.quadrangulate", QT_TRANSLATE_NOOP("DNURBS", "Joins pairs of nearly flat triangles into quads")},
        {"mesh.smooth", QT_TRANSLATE_NOOP("DNURBS", "Moves each point towards the average of its neighbours")},
        {"mesh.deconstruct", QT_TRANSLATE_NOOP("DNURBS", "A mesh's points, its faces as point indices, and the normals at its points")},
        {"mesh.edges", QT_TRANSLATE_NOOP("DNURBS", "A mesh's edges as lines, and the open ones on their own")},
        {"mesh.face_props", QT_TRANSLATE_NOOP("DNURBS", "Each face's centre, normal and area")},
        {"mesh.construct", QT_TRANSLATE_NOOP("DNURBS", "A mesh from points and faces written as point indices (0,1,2,3)")},
        {"mesh.from_polylines", QT_TRANSLATE_NOOP("DNURBS", "A face for each closed polyline, corners at one place shared")},
    };
    const auto it = d.find(key);
    return it != d.end() ? it->second : std::string();
}

const std::vector<std::string>& meshKindWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh Box"),
        QT_TRANSLATE_NOOP("DNURBS", "Catmull-Clark Subdivision"),
        QT_TRANSLATE_NOOP("DNURBS", "Loop Subdivision"),
        QT_TRANSLATE_NOOP("DNURBS", "Doo-Sabin Subdivision"),
        QT_TRANSLATE_NOOP("DNURBS", "Quad Split"),
        QT_TRANSLATE_NOOP("DNURBS", "Triangle Split"),
        QT_TRANSLATE_NOOP("DNURBS", "Sierpinski Triangles"),
        QT_TRANSLATE_NOOP("DNURBS", "Dual Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Face Frames"),
        QT_TRANSLATE_NOOP("DNURBS", "Thicken Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Stellate"),
        QT_TRANSLATE_NOOP("DNURBS", "Offset Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Join Meshes"),
        QT_TRANSLATE_NOOP("DNURBS", "Weld Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Unweld Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Flip Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Triangulate Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Quadrangulate Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Smooth Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Deconstruct Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh Edges"),
        QT_TRANSLATE_NOOP("DNURBS", "Face Properties"),
        QT_TRANSLATE_NOOP("DNURBS", "Construct Mesh"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh from Polylines"),
        QT_TRANSLATE_NOOP("DNURBS", "Mesh Pyramid"),
        QT_TRANSLATE_NOOP("DNURBS", "Radius"),
        QT_TRANSLATE_NOOP("DNURBS", "Sides"),
        QT_TRANSLATE_NOOP("DNURBS", "Base"),
        QT_TRANSLATE_NOOP("DNURBS", "Plane"),
        QT_TRANSLATE_NOOP("DNURBS", "X"),
        QT_TRANSLATE_NOOP("DNURBS", "Y"),
        QT_TRANSLATE_NOOP("DNURBS", "Z"),
        QT_TRANSLATE_NOOP("DNURBS", "X Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Y Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Z Count"),
        QT_TRANSLATE_NOOP("DNURBS", "Level"),
        QT_TRANSLATE_NOOP("DNURBS", "Keep Borders"),
        QT_TRANSLATE_NOOP("DNURBS", "Crease Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Joints"),
        QT_TRANSLATE_NOOP("DNURBS", "Parents"),
        QT_TRANSLATE_NOOP("DNURBS", "Width"),
        QT_TRANSLATE_NOOP("DNURBS", "By Ratio"),
        QT_TRANSLATE_NOOP("DNURBS", "Openings"),
        QT_TRANSLATE_NOOP("DNURBS", "Distance"),
        QT_TRANSLATE_NOOP("DNURBS", "Both Sides"),
        QT_TRANSLATE_NOOP("DNURBS", "Height"),
        QT_TRANSLATE_NOOP("DNURBS", "Heights"),
        QT_TRANSLATE_NOOP("DNURBS", "Widths"),
        QT_TRANSLATE_NOOP("DNURBS", "Distances"),
        QT_TRANSLATE_NOOP("DNURBS", "Meshes"),
        QT_TRANSLATE_NOOP("DNURBS", "Tolerance"),
        QT_TRANSLATE_NOOP("DNURBS", "Angle"),
        QT_TRANSLATE_NOOP("DNURBS", "Strength"),
        QT_TRANSLATE_NOOP("DNURBS", "Iterations"),
        QT_TRANSLATE_NOOP("DNURBS", "Vertices"),
        QT_TRANSLATE_NOOP("DNURBS", "Faces"),
        QT_TRANSLATE_NOOP("DNURBS", "Vertex Normals"),
        QT_TRANSLATE_NOOP("DNURBS", "Edges"),
        QT_TRANSLATE_NOOP("DNURBS", "Naked Edges"),
        QT_TRANSLATE_NOOP("DNURBS", "Centres"),
        QT_TRANSLATE_NOOP("DNURBS", "Normals"),
        QT_TRANSLATE_NOOP("DNURBS", "Areas"),
        QT_TRANSLATE_NOOP("DNURBS", "Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Polylines"),
    };
    return w;
}

}  // namespace dn::nodes
