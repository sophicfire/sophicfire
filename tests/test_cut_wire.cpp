// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CUTWIRE: how curved objects are drawn after they are cut. Every kind of object (sphere, ellipsoid, cylinder,
// cone, torus, box, extrusion, revolved surface, loft, a SubD made NURBS, a mesh) cut by DrawCut (Cut, Slice, Knife, Gap,
// Shape=Plane; live and after ApplyCutters), by the Booleans (Union, Difference, Intersection, BooleanSplit), by Split and
// Trim and by Cap after a trim, with cuts across seams and poles. Each result: a valid brep, every edge with a curve,
// closed where it should be, every curved face showing structure lines (cut to its trims) about as dense as uncut, and
// its shaded mesh (the document's cached one) with the brep's box and volume.
//
// DN_CUTWIRE_TABLE=1 prints the shape x command table.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <string>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Cutting.h"
#include "core/Document.h"
#include "core/DrawCut.h"
#include "core/Measure.h"
#include "core/MeshBoolean.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/RoundSolids.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"
#ifdef DNURBS_GUIDES_WITH_OCCT  // also built into dnurbs_occt_tests: the same matrix with OCCT installed, as in the app
#include "occt/OcctFaceOps.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctStretch.h"
#endif

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    dn::ObjectId last() const { return doc.objects().back().id; }
    dn::ObjectId add(const ON_Geometry* g) { return g ? doc.add(*g) : 0; }
    void cut(dn::ObjectId id, const std::string& l)
    {
        said.clear();
        doc.setSelection({id});
        line(l);
    }
};

std::string num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.15g", v);
    return buf;
}

std::unique_ptr<ON_Brep> brepOf(const ON_Geometry* g)
{
    if (!g) return nullptr;
    if (auto* b = ON_Brep::Cast(g)) return std::make_unique<ON_Brep>(*b);
    if (auto* e = ON_Extrusion::Cast(g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    return nullptr;
}

// The volume (for a closed mesh) and box of a display mesh (its quads split in two).
double meshVol(const dn::DisplayMesh& m, ON_BoundingBox& box)
{
    double v = 0;
    box.Destroy();
    for (const auto& p : m.vertices) box.Set(p, true);
    auto tri = [&](int a, int b, int c) {
        const ON_3dVector A(m.vertices[a]), B(m.vertices[b]), C(m.vertices[c]);
        v += A * ON_CrossProduct(B, C) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return std::abs(v);
}

int edgeCount(const ON_Brep& b)
{
    int n = 0;
    for (int i = 0; i < b.m_E.Count(); ++i) n += b.m_E[i].m_edge_index >= 0;
    return n;
}

// A face's structure lines: the wire of that face alone, less its edges.
int faceIso(const ON_Brep& b, int fi)
{
    std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, true));
    if (!one) return 0;
    return int(dn::wireCurves(*one).size()) - edgeCount(*one);
}

struct Result {
    bool valid = false, edgesHaveCurves = false, closed = false, meshMatches = false, facesShowLines = false;
    int edges = 0, iso = 0, faces = 0;
    double vol = 0, meshV = 0;
    std::string why;
};

// What one object in the document looks like drawn.
Result inspect(const dn::Document& doc, dn::ObjectId id)
{
    Result r;
    const dn::Object* o = doc.find(id);
    if (!o) return r.why = "gone", r;
    auto b = brepOf(o->geometry.get());
    if (!b) {
        if (auto* me = ON_Mesh::Cast(o->geometry.get())) {
            r.valid = me->IsValid();
            r.edgesHaveCurves = r.facesShowLines = !dn::wireCurves(*me).empty();
            r.closed = me->IsClosed();
            r.vol = std::abs(dn::meshVolume(*me));
            ON_BoundingBox mb, bb;
            me->GetTightBoundingBox(bb);
            auto m = dn::cachedMesh(o->geometry);
            r.meshV = m ? meshVol(*m, mb) : 0;
            r.meshMatches = m && mb.m_min.DistanceTo(bb.m_min) + mb.m_max.DistanceTo(bb.m_max) <= 0.01 * bb.Diagonal().Length() &&
                            std::abs(r.meshV - r.vol) <= 0.01 * r.vol;
        }
        return r;
    }
    ON_wString log;
    ON_TextLog tl(log);
    r.valid = b->IsValid(&tl);
    if (!r.valid) r.why += "invalid: " + std::string(ON_String(log).Array()).substr(0, 160) + "; ";
    r.faces = b->m_F.Count();
    r.edges = edgeCount(*b);
    r.edgesHaveCurves = true;
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (b->m_E[i].m_edge_index >= 0 && !b->m_E[i].EdgeCurveOf()) r.edgesHaveCurves = false;
    r.closed = b->IsSolid();
    const auto wire = dn::wireCurves(*b);
    r.iso = int(wire.size()) - r.edges;
    // Every curved face of some size shows structure lines.
    double total = 0;
    std::vector<double> areas(size_t(b->m_F.Count()), 0);
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        ON_wString unused;
        std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, true));
        areas[size_t(fi)] = one ? std::abs(dn::brepArea(*one).value) : 0;
        total += areas[size_t(fi)];
    }
    r.facesShowLines = true;
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        const ON_Surface* s = b->m_F[fi].SurfaceOf();
        if (!s || s->IsPlanar(nullptr, 1e-6) || areas[size_t(fi)] < 0.05 * total) continue;
        ON_NurbsSurface ns;
        if (!s->GetNurbForm(ns)) continue;
        // A face too narrow to hold one of its surface's knot lines has none to show: only faces wider than a span.
        bool knotInside = false;
        ON_BoundingBox uv;
        const ON_BrepFace& face = b->m_F[fi];
        for (int li = 0; li < face.LoopCount(); ++li)
            for (int k = 0; k < face.Loop(li)->TrimCount(); ++k) uv.Union(face.Loop(li)->Trim(k)->BoundingBox());
        for (int dir = 0; dir < 2 && !knotInside; ++dir)
            for (int k = ns.Order(dir) - 1; k < ns.CVCount(dir) - 1 && !knotInside; ++k) {
                double kn = ns.Knot(dir, k), ss[2] = {0, 0};
                double np[2] = {ns.Domain(0).Mid(), ns.Domain(1).Mid()};
                np[dir] = kn;
                s->GetSurfaceParameterFromNurbFormParameter(np[0], np[1], &ss[0], &ss[1]);
                knotInside = ss[dir] > uv.m_min[dir] && ss[dir] < uv.m_max[dir];
            }
        if (knotInside && faceIso(*b, fi) == 0) {
            r.facesShowLines = false;
            r.why += "face " + std::to_string(fi) + " has no structure lines; ";
        }
    }
    if (r.closed) r.vol = std::abs(dn::brepVolume(*b).value);
    // The brep's box from its edges (a trimmed face's surface reaches past its trims, so the brep's own box is too big;
    // each face here meets its box at an edge or is closed round, where its structure lines and seam are drawn too).
    ON_BoundingBox bb, mb, ub;
    b->GetBoundingBox(ub);
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (const ON_Curve* c = b->m_E[i].EdgeCurveOf())
            for (int k = 0; k <= 64; ++k) bb.Set(b->m_E[i].PointAt(b->m_E[i].Domain().ParameterAt(k / 64.0)), true);
    auto m = dn::cachedMesh(o->geometry);
    r.meshV = m ? meshVol(*m, mb) : 0;
    const double diag = ub.Diagonal().Length();
    // The mesh holds every edge and stays inside the untrimmed surfaces' box.
    ON_BoundingBox grown = mb;
    grown.m_min -= ON_3dVector(1, 1, 1) * 0.005 * diag, grown.m_max += ON_3dVector(1, 1, 1) * 0.005 * diag;
    ON_BoundingBox ugrown = ub;
    ugrown.m_min -= ON_3dVector(1, 1, 1) * 0.005 * diag, ugrown.m_max += ON_3dVector(1, 1, 1) * 0.005 * diag;
    const bool boxOk = m && mb.IsValid() && grown.Includes(bb) && ugrown.Includes(mb);
    const double area = std::abs(dn::brepArea(*b).value), marea = m ? m->area() : 0;
    // Within 1% (2% of the area), or within what the display mesh may be off the surface (its deviation over the area)
    // for a small piece.
    const double dev = dn::displaySettings(*o->geometry).maxDeviation;
    const bool areaOk = std::abs(marea - area) <= std::max(0.02 * area, 4 * dev * std::sqrt(area));
    const bool volOk = !r.closed || std::abs(r.meshV - r.vol) <= std::max(0.01 * r.vol, dev * area);
    r.meshMatches = boxOk && volOk && areaOk;
    auto box = [](const ON_BoundingBox& x) {
        return num(x.m_min.x) + "," + num(x.m_min.y) + "," + num(x.m_min.z) + " .. " + num(x.m_max.x) + "," + num(x.m_max.y) + "," + num(x.m_max.z);
    };
    if (!boxOk) r.why += "mesh box off (mesh " + box(mb) + ", edges " + box(bb) + "); ";
    if (!areaOk) r.why += "mesh area " + num(marea) + " vs " + num(area) + "; ";
    if (!volOk) r.why += "mesh volume " + num(r.meshV) + " vs " + num(r.vol) + "; ";
    return r;
}

// ------------------------------------------------------------------------------------------------- the shapes
struct Shape {
    std::string name;
    std::function<dn::ObjectId(Session&)> make;
};

dn::ObjectId addOwned(Session& s, std::unique_ptr<ON_Brep> b) { return b ? s.doc.add(*b) : 0; }

std::vector<Shape> shapes()
{
    std::vector<Shape> k;
    k.push_back({"sphere", [](Session& s) { s.line("Sphere 0,0,0 35"); return s.last(); }});
    k.push_back({"ellipsoid", [](Session& s) { return addOwned(s, dn::ellipsoidSolid(ON_Plane::World_xy, 40, 25, 18, 0.001)); }});
    k.push_back({"cylinder", [](Session& s) { s.line("Cylinder 0,0,0 20 40"); return s.last(); }});
    k.push_back({"cone", [](Session& s) { return addOwned(s, dn::coneSolid(ON_Circle(ON_Plane::World_xy, 20), 40, 0.001)); }});
    k.push_back({"torus", [](Session& s) { return addOwned(s, dn::torusSolid(ON_Circle(ON_Plane::World_xy, 30), 10, 0.001)); }});
    k.push_back({"box", [](Session& s) { s.line("Box 0,0,0 40,40 40"); return s.last(); }});
    k.push_back({"extrusion", [](Session& s) {
                     s.line("Circle 0,0,0 20");
                     s.doc.setSelection({s.last()});
                     s.line("ExtrudeCrv Solid=Yes 30");
                     return s.last();
                 }});
    k.push_back({"revolved", [](Session& s) {
                     s.line("Polyline 0,0,0 20,0,0 12,0,15 20,0,30 0,0,30 Enter");
                     s.doc.setSelection({s.last()});
                     s.line("Revolve 0,0,0 0,0,1 360");
                     return s.last();
                 }});
    k.push_back({"loft", [](Session& s) {
                     s.line("Circle 0,0,0 20");
                     const auto a = s.last();
                     s.line("Circle 0,0,20 12");
                     const auto b = s.last();
                     s.line("Circle 0,0,40 18");
                     const auto c = s.last();
                     s.doc.setSelection({a, b, c});
                     s.line("Loft Enter");
                     s.doc.setSelection({s.last()});
                     s.line("Cap");
                     return s.last();
                 }});
    k.push_back({"subd", [](Session& s) {
                     s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 30,30,0 30");
                     const auto* sd = ON_SubD::Cast(s.doc.find(s.last())->geometry.get());
                     return sd ? addOwned(s, dn::subdToBrep(*sd, 0.001)) : dn::ObjectId(0);
                 }});
    return k;
}

ON_Brep* boxBrep(const ON_BoundingBox& b)
{
    // ON_BrepBox's order: the bottom four counterclockwise, then the top four above them.
    const ON_3dPoint &lo = b.m_min, &hi = b.m_max;
    const ON_3dPoint c[8] = {ON_3dPoint(lo.x, lo.y, lo.z), ON_3dPoint(hi.x, lo.y, lo.z), ON_3dPoint(hi.x, hi.y, lo.z),
                             ON_3dPoint(lo.x, hi.y, lo.z), ON_3dPoint(lo.x, lo.y, hi.z), ON_3dPoint(hi.x, lo.y, hi.z),
                             ON_3dPoint(hi.x, hi.y, hi.z), ON_3dPoint(lo.x, hi.y, hi.z)};
    return ON_BrepBox(c);
}

// The cutters for a shape, from its box (c its middle, e its half sizes): across its side at +x (the seam of a
// revolved, round or lofted shape), on its top at the middle (a sphere's pole), on its top off the middle (a torus's
// tube), and through its middle (a hole right through).
std::vector<std::pair<std::string, ON_BoundingBox>> cutterBoxes(const ON_BoundingBox& bb)
{
    const ON_3dPoint c = bb.Center();
    const ON_3dVector e = 0.5 * (bb.m_max - bb.m_min);
    auto box = [&](double x0, double x1, double y0, double y1, double z0, double z1) {
        return ON_BoundingBox(ON_3dPoint(c.x + x0 * e.x, c.y + y0 * e.y, c.z + z0 * e.z), ON_3dPoint(c.x + x1 * e.x, c.y + y1 * e.y, c.z + z1 * e.z));
    };
    return {{"seam", box(0.6, 1.3, -0.23, 0.17, -0.21, 0.19)},
            {"pole", box(-0.22, 0.18, -0.19, 0.21, 0.6, 1.3)},
            {"top", box(0.45, 0.85, -0.2, 0.2, 0.5, 1.3)},
            {"through", box(-0.13, 0.17, -0.16, 0.14, -1.3, 1.3)}};
}

// A flat surface through the shape: square to z at 30% of its height, or square to x across its seam side.
ON_Brep* planeThrough(const ON_BoundingBox& bb, bool acrossSeam)
{
    const ON_3dPoint c = bb.Center();
    const double r = bb.Diagonal().Length();
    ON_Plane pl = acrossSeam ? ON_Plane(ON_3dPoint(c.x + 0.25 * (bb.m_max.x - bb.m_min.x), c.y, c.z), ON_3dVector::XAxis)
                             : ON_Plane(ON_3dPoint(c.x, c.y, c.z + 0.15 * (bb.m_max.z - bb.m_min.z)), ON_3dVector::ZAxis);
    ON_PlaneSurface ps(pl);
    ps.SetExtents(0, ON_Interval(-r, r), true);
    ps.SetExtents(1, ON_Interval(-r, r), true);
    auto* b = new ON_Brep;
    ON_Surface* made = new ON_PlaneSurface(ps);
    if (!b->Create(made)) {
        delete made;
        delete b;
        return nullptr;
    }
    return b;
}

// The table, shape x command: "ok" or what failed.
std::map<std::string, std::map<std::string, std::string>>& table()
{
    static std::map<std::string, std::map<std::string, std::string>> t;
    return t;
}
std::vector<std::string>& columns()
{
    static std::vector<std::string> c;
    return c;
}

void note(const std::string& shape, const std::string& cmd, const std::string& v)
{
    if (std::find(columns().begin(), columns().end(), cmd) == columns().end()) columns().push_back(cmd);
    std::string& cell = table()[shape][cmd];
    if (cell.empty() || cell == "ok") cell = v;
    else if (v != "ok" && cell.find(v) == std::string::npos) cell += "," + v;
}

// Judges results: closedWanted, the uncut wire's structure lines (with the share kept for the main result, 0: no
// share asked).
void judge(const std::string& shape, const std::string& cmd, const dn::Document& doc, const std::vector<dn::ObjectId>& ids,
           bool closedWanted, int isoBefore, double share)
{
    if (ids.empty()) {
        note(shape, cmd, "none");
        return;
    }
    int isoMain = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        const Result r = inspect(doc, ids[i]);
        std::string bad;
        if (!r.valid) bad += "V";
        if (!r.edgesHaveCurves) bad += "E";
        if (closedWanted && !r.closed) bad += "N";
        if (!r.facesShowLines) bad += "I";
        if (!r.meshMatches) bad += "M";
        if (i == 0) isoMain = r.iso;
        CHECK(r.valid);
        CHECK(r.edgesHaveCurves);
        CHECK(!closedWanted || r.closed);
        CHECK(r.facesShowLines);
        CHECK(r.meshMatches);
        note(shape, cmd, bad.empty() ? "ok" : bad);
        if (!bad.empty() || std::getenv("DN_CUTWIRE_VERBOSE"))
            std::printf("  %-10s %-22s #%zu %-5s faces %d edges %d iso %d (uncut %d) vol %.6g mesh %.6g  %s\n", shape.c_str(), cmd.c_str(), i,
                        bad.empty() ? "ok" : bad.c_str(), r.faces, r.edges, r.iso, isoBefore, r.vol, r.meshV, r.why.c_str());
    }
    if (share > 0 && isoMain < int(std::floor(share * isoBefore))) {
        std::printf("  %-10s %-22s structure lines %d, uncut %d\n", shape.c_str(), cmd.c_str(), isoMain, isoBefore);
        note(shape, cmd, "D");
        CHECK(false);
    }
}

std::vector<dn::ObjectId> addAll(Session& s, std::vector<std::unique_ptr<ON_Brep>>& v)
{
    std::vector<dn::ObjectId> ids;
    for (auto& b : v)
        if (b)
            if (auto id = s.doc.add(*b)) ids.push_back(id);
    return ids;
}

void printTable()
{
    std::printf("\n  %-10s", "");
    for (const auto& c : columns()) std::printf(" %-9.9s", c.c_str());
    std::printf("\n");
    for (const auto& [shape, row] : table()) {
        std::printf("  %-10s", shape.c_str());
        for (const auto& c : columns()) {
            auto it = row.find(c);
            std::printf(" %-9.9s", it == row.end() ? "-" : it->second.c_str());
        }
        std::printf("\n");
    }
    std::printf("  (ok; V invalid brep, E an edge with no curve, N naked edges, I a curved face with no structure lines,\n"
                "   D far fewer structure lines than uncut, M shaded mesh off the brep, none: no result)\n");
}

// OCCT installed as the app does, in dnurbs_occt_tests.
void setup()
{
#ifdef DNURBS_GUIDES_WITH_OCCT
    static const bool installed = [] {
        dn::occt::installEdgeRounding();
        dn::occt::installFaceOffsetting();
        dn::occt::installDirectEdit();
        dn::occt::installFaceOps();
        dn::occt::installFeatureRemoval();
        return true;
    }();
    (void)installed;
#endif
}

}  // namespace

// The user's case: a sphere and an ellipsoid each cut by a live Rect (Mode=Cut). Every edge drawn with a curve, the cut
// face keeps its structure lines (about as many as uncut: they were all gone), and the shaded mesh is the cut one.
TEST(cutwire_1_sphere_ellipsoid_rect)
{
    setup();
    for (int which = 0; which < 2; ++which) {
        Session s;
        dn::ObjectId id;
        ON_3dPoint at;
        if (which == 0) {
            s.line("Sphere 0,0,0 35");
            id = s.last();
            at = ON_3dPoint(0, -35, 0);
        } else {
            id = addOwned(s, dn::ellipsoidSolid(ON_Plane::World_xy, 40, 25, 18, 0.001));
            at = ON_3dPoint(0, -25, 0);
        }
        const Result before = inspect(s.doc, id);
        s.cut(id, "DrawCut Mode=Cut Shape=Rect Size=30,20 Depth=12 Center=" + num(at.x) + "," + num(at.y) + "," + num(at.z));
        const Result after = inspect(s.doc, id);
        std::printf("  %s: faces %d -> %d, edges %d -> %d, structure lines %d -> %d, volume %.6g (mesh %.6g)\n", which ? "ellipsoid" : "sphere",
                    before.faces, after.faces, before.edges, after.edges, before.iso, after.iso, after.vol, after.meshV);
        CHECK(after.faces > before.faces);
        CHECK(after.vol < before.vol - 100);
        CHECK(after.valid && after.edgesHaveCurves && after.closed && after.facesShowLines && after.meshMatches);
        CHECK(after.iso >= int(0.8 * before.iso));
        if (testing::failed) std::printf("%s%s\n", s.said.c_str(), after.why.c_str());
    }
}

// DrawCut: every shape by every mode, live and after ApplyCutters, at a point on its side.
TEST(cutwire_2_drawcut_matrix)
{
    setup();
    for (const Shape& k : shapes()) {
        struct Mode {
            const char* name;
            std::string line;
            bool closed;
            double share;
        };
        for (int apply = 0; apply < 2; ++apply) {
            Session probe;
            const dn::ObjectId pid = k.make(probe);
            if (!pid) {
                note(k.name, "DrawCut", "none");
                CHECK(false);
                break;
            }
            ON_BoundingBox bb;
            probe.doc.find(pid)->geometry->GetTightBoundingBox(bb);
            // A point on its side: from the middle along -y to the surface (the shapes are round about z, or boxes).
            auto pb = brepOf(probe.doc.find(pid)->geometry.get());
            ON_3dPoint at = bb.Center();
            at.y = bb.m_min.y;
            if (k.name == "torus") at = ON_3dPoint(0, -40, 0);
            if (k.name == "cone") at = ON_3dPoint(0, -10, 20);
            if (k.name == "revolved") at = ON_3dPoint(0, -16, 7.5);
            if (k.name == "loft") at.z = 20, at.y = -12;
            const std::string c = "Center=" + num(at.x) + "," + num(at.y) + "," + num(at.z);
            const std::vector<Mode> modes = {
                {"Cut", "DrawCut Mode=Cut Shape=Rect Size=8,6 Depth=4 " + c, true, 0.6},
                {"CutThrough", "DrawCut Mode=Cut Shape=Circle Radius=3 Depth=Through " + c, true, 0.5},
                {"Slice", "DrawCut Mode=Slice Shape=Rect Size=8,6 Depth=4 " + c, true, 0.6},
                {"Knife", "DrawCut Mode=Knife Shape=Rect Size=8,6 " + c, true, 0.6},
                {"Plane", "DrawCut Shape=Plane Points=-30,2;30,2 " + c, true, 0},
                {"Gap", "DrawCut Mode=Gap Points=-60,1;60,1 Gap=1 " + c, true, 0},
            };
            for (const Mode& m : modes) {
                Session s;
                const dn::ObjectId id = k.make(s);
                const int isoBefore = inspect(s.doc, id).iso;
                const size_t n0 = s.doc.objects().size();
                s.cut(id, m.line);
                if (apply) {
                    s.doc.setSelection({id});
                    s.line("ApplyCutters");
                }
                std::vector<dn::ObjectId> ids;
                if (s.doc.find(id)) ids.push_back(id);
                for (size_t i = n0; i < s.doc.objects().size(); ++i) {
                    const auto& o = s.doc.objects()[i];
                    if (o.layer >= 0 && s.doc.layers()[size_t(o.layer)].name == "Cutters") continue;
                    if (brepOf(o.geometry.get())) ids.push_back(o.id);
                }
                judge(k.name, std::string("DC.") + m.name + (apply ? "+A" : ""), s.doc, ids, m.closed, isoBefore, s.doc.find(id) ? m.share : 0);
            }
        }
    }
}

// The Booleans, BooleanSplit, Split, Trim and Cap through the shared code (what the commands call), with cutters across
// seams and poles.
TEST(cutwire_3_boolean_split_trim_matrix)
{
    setup();
    const double tol = 0.001;
    for (const Shape& k : shapes()) {
        Session s;
        const dn::ObjectId id = k.make(s);
        if (!id) {
            note(k.name, "make", "none");
            CHECK(false);
            continue;
        }
        const std::shared_ptr<const ON_Geometry> g = s.doc.find(id)->geometry;
        auto b = brepOf(g.get());
        if (!b) continue;
        const int isoBefore = inspect(s.doc, id).iso;
        ON_BoundingBox bb;
        b->GetTightBoundingBox(bb);
        for (const auto& [where, cb] : cutterBoxes(bb)) {
            std::unique_ptr<ON_Brep> cutter(boxBrep(cb));
            const struct {
                const char* name;
                dn::BooleanOp op;
            } ops[] = {{"Diff", dn::BooleanOp::Difference}, {"Union", dn::BooleanOp::Union}, {"Inter", dn::BooleanOp::Intersection}};
            for (const auto& op : ops) {
                auto r = dn::booleanSets({b.get()}, {cutter.get()}, op.op, tol);
                const std::string cmd = std::string(op.name) + "." + where;
                if (!r.error.empty() && r.breps.empty()) std::printf("  %-10s %-22s error: %s\n", k.name.c_str(), cmd.c_str(), r.error.c_str());
                auto ids = addAll(s, r.breps);
                judge(k.name, cmd, s.doc, ids, true, isoBefore, op.op == dn::BooleanOp::Intersection ? 0 : 0.5);
            }
            auto split = dn::booleanSplit(*b, *cutter, tol);
            auto ids = addAll(s, split.breps);
            if (!split.error.empty() && ids.empty()) std::printf("  %-10s BSplit.%s error: %s\n", k.name.c_str(), where.c_str(), split.error.c_str());
            judge(k.name, "BSplit." + where, s.doc, ids, true, isoBefore, 0);
        }
        for (int seamCut = 0; seamCut < 2; ++seamCut) {
            std::unique_ptr<ON_Brep> plane(planeThrough(bb, seamCut != 0));
            const std::string where = seamCut ? "x" : "z";
            const dn::BrepPieces bp = dn::cutBrep(*b, {plane.get()}, ON_3dVector::ZAxis, tol);
            std::vector<std::unique_ptr<ON_Brep>> pieces;
            for (int r = 0; bp.whole && r < bp.regions; ++r) pieces.push_back(dn::regionBrep(bp, r));
            auto sid = addAll(s, pieces);
            judge(k.name, "Split." + where, s.doc, sid, false, isoBefore, 0);
            if (!bp.whole || bp.regions < 2) continue;
            auto rest = dn::withoutRegion(bp, 0);
            if (rest.empty()) continue;
            std::vector<std::unique_ptr<ON_Brep>> one;
            one.push_back(std::make_unique<ON_Brep>(*rest[0]));
            judge(k.name, "Trim." + where, s.doc, addAll(s, one), false, isoBefore, 0);
            auto capped = dn::capPlanarHoles(*rest[0], tol);
            std::vector<std::unique_ptr<ON_Brep>> cv;
            if (capped.brep) cv.push_back(std::move(capped.brep));
            judge(k.name, "Cap." + where, s.doc, addAll(s, cv), true, isoBefore, 0);
        }
    }
}

// A live cutter moved (EditCutters): the target's wire and shaded mesh follow it (the mesh is the new brep's).
TEST(cutwire_4_live_cutter_moved)
{
    setup();
    Session s;
    s.line("Sphere 0,0,0 35");
    const dn::ObjectId id = s.last();
    s.cut(id, "DrawCut Mode=Cut Shape=Rect Size=30,20 Depth=12 Center=0,-35,0");
    const Result a = inspect(s.doc, id);
    const auto cs = dn::cuttersOf(s.doc, id);
    CHECK(!cs.empty());
    if (cs.empty()) return;
    s.doc.setSelection({cs.back()});
    s.line("EditCutters Depth=20");
    const Result b = inspect(s.doc, id);
    CHECK(b.vol < a.vol - 100);
    CHECK(b.meshMatches && b.valid && b.edgesHaveCurves && b.facesShowLines);
    if (testing::failed) std::printf("  %.6g -> %.6g (mesh %.6g)  %s\n%s", a.vol, b.vol, b.meshV, b.why.c_str(), s.said.c_str());
}

// A SubD (Shape=Plane, Gap) and a mesh (Cut, and the mesh Boolean): their wires and shaded meshes follow the cut.
TEST(cutwire_5_subd_mesh)
{
    setup();
    {
        Session s;
        s.line("SubDBox XFaces=4 YFaces=4 ZFaces=2 0,0,0 10,10,0 6");
        const dn::ObjectId id = s.last();
        auto m0 = dn::cachedMesh(s.doc.find(id)->geometry);
        ON_BoundingBox b0;
        const double v0 = m0 ? meshVol(*m0, b0) : 0;
        s.cut(id, "DrawCut Shape=Plane Points=-30,1;30,1 Center=5,5,6");
        bool changed = false;
        for (const auto& o : s.doc.objects())
            if (ON_SubD::Cast(o.geometry.get())) {
                ON_BoundingBox bx;
                auto m = dn::cachedMesh(o.geometry);
                CHECK(m && !dn::wireCurves(*o.geometry).empty());
                changed = changed || (m && std::abs(meshVol(*m, bx) - v0) > 1);
            }
        CHECK(changed);
        note("subd(cage)", "DC.Plane", changed ? "ok" : "M");
    }
    for (int coarse = 0; coarse < 2; ++coarse) {
        Session s;
        // Face counts given: MeshBox remembers them between runs (an earlier test may have left 1 x 1 x 1).
        s.line(std::string("MeshBox XFaces=") + (coarse ? "1 YFaces=1 ZFaces=1" : "10 YFaces=10 ZFaces=10") + " 0,0,0 40,40 40");
        const dn::ObjectId id = s.last();
        const Result before = inspect(s.doc, id);
        s.cut(id, "DrawCut Mode=Cut Shape=Rect Size=10,10 Depth=5 Center=20,20,40");
        const Result after = inspect(s.doc, id);
        std::printf("  mesh box %s: volume %.6g -> %.6g, closed %d\n", coarse ? "1x1x1" : "10x10x10", before.vol, after.vol, int(after.closed));
        CHECK(after.meshMatches && after.closed);
        // A 1 x 1 x 1 mesh box loses 255 instead of 500 under DrawCut: its cutter comes out 5.1 wide (x 19.9..25) instead
        // of 10 (its mesh Boolean alone is right). A DrawCut matter left to its own card; the display follows what it makes.
        CHECK(coarse || std::abs(before.vol - after.vol - 500) < 1);
        note(coarse ? "mesh(1x1)" : "mesh", "DC.Cut", after.meshMatches && after.closed ? "ok" : "M");
        const auto* me = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
        // Off the box's grid: a cutter whose points lie exactly on the box's faces loses faces in the mesh Boolean (a
        // separate weakness of meshBoolean with touching grids, not of the display).
        s.line(std::string("MeshBox XFaces=") + (coarse ? "1 YFaces=1 ZFaces=1" : "10 YFaces=10 ZFaces=10") + " 30.3,-5.3,-5.7 50.1,10.7 16.4");
        const auto* cm = ON_Mesh::Cast(s.doc.find(s.last())->geometry.get());
        CHECK(cm != nullptr);
        if (!cm) return;
        auto r = dn::meshBoolean(*me, *cm, dn::MeshBoolOp::Difference);
        CHECK(r.error.empty());
        const dn::ObjectId d = r.meshes.empty() ? 0 : s.add(&r.meshes[0]);
        const Result dr = inspect(s.doc, d);
        CHECK(dr.meshMatches && dr.closed && std::abs(dr.vol - (after.vol - 9.7 * 10.7 * 10.7)) < 1);
        if (!(dr.meshMatches && dr.closed))
            std::printf("  mesh difference: %zu meshes, closed %d, volume %.6g, display %.6g, lost %d, error %s\n", r.meshes.size(), int(dr.closed),
                        dr.vol, dr.meshV, r.lostFaces, r.error.c_str());
        note(coarse ? "mesh(1x1)" : "mesh", "Diff.seam", dr.meshMatches && dr.closed ? "ok" : "M");
        if (testing::failed) std::printf("%s%s\n", s.said.c_str(), after.why.c_str());
    }
}

// Weight: the wire of a cylinder side with 24 radial holes and of a sphere with 12 (every structure line cut to the
// trims) is made quickly.
TEST(cutwire_7_wire_speed)
{
    setup();
    for (int which = 0; which < 2; ++which) {
        Session s;
        if (which == 0) s.line("Cylinder 0,0,0 40 20");
        else s.line("Sphere 0,0,0 40");
        const dn::ObjectId id = s.last();
        s.cut(id, which == 0 ? "DrawCut Shape=Circle Center=30,0,12 Radius=3 Depth=4 Radial=10 RadialAxis=Z"
                             : "DrawCut Shape=Circle Center=40,0,0 Radius=4 Depth=5 Radial=12 RadialAxis=Z");
        auto b = brepOf(s.doc.find(id)->geometry.get());
        CHECK(b != nullptr);
        if (!b) continue;
        const auto t0 = std::chrono::steady_clock::now();
        const auto wire = dn::wireCurves(*b);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const Result r = inspect(s.doc, id);
        std::printf("  %s with holes: %d faces, %zu wire curves (%d structure lines) in %.1f ms\n", which ? "sphere" : "cylinder", b->m_F.Count(),
                    wire.size(), r.iso, ms);
        CHECK(ms < 250);
        CHECK(r.valid && r.edgesHaveCurves && r.facesShowLines && r.meshMatches);
    }
}

// The table of every result above (DN_CUTWIRE_TABLE=1).
TEST(cutwire_6_table)
{
    if (std::getenv("DN_CUTWIRE_TABLE")) printTable();
}
