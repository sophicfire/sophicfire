// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52C (docs/commands/batch52_structure.md, "52C"): candidate structures drawn on a form. Principal curvature lines
// (a barrel vault's run round the arch and along it; a sphere has none and gets isoparametric lines; a triaxial
// ellipsoid's umbilics are found and the lines stop round them); StructureLayout for each kind of grid (triangles on a
// dome, curvature lines against isoparametric quads on a hyperbolic paraboloid, arches and waffles on a vault, a shell,
// a regular frame with brackets in a box, a diagrid on a tower, a core with cantilever trusses, trusses and a space
// frame on a flat roof); millimetre and metre models alike; the command's layers, user text and the summary 51B's
// schedule reads; candidates side by side with the comparison; the structure following its form (stale, redrawn,
// joined to the form's undo step); the node; the time.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "core/Command.h"
#include "core/CommandRunner.h"
#include "core/CurvatureLines.h"
#include "core/Document.h"
#include "core/StructureLayout.h"
#include "core/StructureLayoutDoc.h"
#include "core/arch/Schedule.h"
#include "core/nodes/NodeKinds.h"
#include "core/DesignOptions.h"  // card 51C
#include "testing.h"
#include "timing.h"

namespace dn::nodes::kindlib {
const std::vector<std::string>& structureWords();
}

using namespace dn;
namespace st = dn::structure;

namespace {

std::shared_ptr<const ON_Geometry> brepOf(ON_Surface* s)
{
    ON_Brep* b = ON_Brep::New();
    b->Create(s);
    return std::shared_ptr<const ON_Geometry>(b);
}

// A spherical cap of radius R from the top down `downDeg`, its rim on z = 0.
std::shared_ptr<const ON_Geometry> cap(double R, double downDeg, double scale = 1)
{
    R *= scale;
    const double a = downDeg * ON_PI / 180;
    const double zRim = R * std::cos(a);
    ON_Arc arc;
    arc.Create(ON_Circle(ON_Plane(ON_3dPoint(0, 0, -zRim), ON_3dVector::XAxis, ON_3dVector::ZAxis), R), ON_Interval(ON_PI / 2 - a, ON_PI / 2));
    auto* rev = new ON_RevSurface();
    rev->m_curve = new ON_ArcCurve(arc);
    rev->m_axis = ON_Line(ON_3dPoint(0, 0, -zRim), ON_3dPoint(0, 0, 1 - zRim));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    return brepOf(rev);
}

// The upper half of a triaxial ellipsoid (semi-axes a, b, c along x, y, z), as NURBS.
std::shared_ptr<const ON_Geometry> ellipsoidCap(double a, double b, double c)
{
    ON_Arc arc;
    arc.Create(ON_Circle(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis), 1), ON_Interval(0, ON_PI / 2));
    ON_RevSurface rev;
    rev.m_curve = new ON_ArcCurve(arc);
    rev.m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    rev.m_angle = ON_Interval(0, 2 * ON_PI);
    rev.m_t = rev.m_angle;
    auto* ns = new ON_NurbsSurface();
    rev.GetNurbForm(*ns);
    ON_Xform xf = ON_Xform::DiagonalTransformation(a, b, c);
    ns->Transform(xf);
    return brepOf(ns);
}

// A barrel vault: a half cylinder of radius r along x, `len` long, its long edges on z = 0.
std::shared_ptr<const ON_Geometry> vault(double r, double len, double scale = 1)
{
    ON_Arc arc;
    arc.Create(ON_Circle(ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis), r * scale), ON_Interval(0, ON_PI));
    ON_ArcCurve ac(arc);
    auto* ns = new ON_NurbsSurface();
    ON_SumSurface sum;
    sum.Create(ac, ON_3dVector(len * scale, 0, 0));
    sum.GetNurbForm(*ns);
    return brepOf(ns);
}

std::shared_ptr<const ON_Geometry> box(double x, double y, double z, double x0 = 0)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, 0, 0), ON_3dPoint(x0 + x, 0, 0), ON_3dPoint(x0 + x, y, 0), ON_3dPoint(x0, y, 0),
                       ON_3dPoint(x0, 0, z), ON_3dPoint(x0 + x, 0, z), ON_3dPoint(x0 + x, y, z), ON_3dPoint(x0, y, z)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

// A hyperbolic paraboloid over a square of side 2a: two opposite corners on the ground, the other two `h` up.
std::shared_ptr<const ON_Geometry> saddle(double a, double h, double scale = 1)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->MakeClampedUniformKnotVector(0, 1);
    s->MakeClampedUniformKnotVector(1, 1);
    s->SetCV(0, 0, ON_3dPoint(-a, -a, h) * scale);
    s->SetCV(1, 0, ON_3dPoint(a, -a, 0) * scale);
    s->SetCV(0, 1, ON_3dPoint(-a, a, 0) * scale);
    s->SetCV(1, 1, ON_3dPoint(a, a, h) * scale);
    return brepOf(s);
}

// An open cylinder (a tower's wall), radius r, height h.
std::shared_ptr<const ON_Geometry> tower(double r, double h)
{
    auto* rev = new ON_RevSurface();
    rev->m_curve = new ON_LineCurve(ON_3dPoint(r, 0, 0), ON_3dPoint(r, 0, h));
    rev->m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    rev->m_angle = ON_Interval(0, 2 * ON_PI);
    rev->m_t = rev->m_angle;
    return brepOf(rev);
}

st::LayoutResult lay(std::shared_ptr<const ON_Geometry> form, const std::string& system, st::Grid grid = st::Grid::Auto, double mpu = 1,
                     std::vector<double> floors = {})
{
    st::LayoutRequest rq;
    rq.forms = {std::move(form)};
    rq.system = system;
    rq.grid = grid;
    rq.metersPerUnit = mpu;
    rq.floors = std::move(floors);
    return st::layout(rq);
}

void show(const char* what, const st::LayoutResult& r)
{
    std::printf("  %s: %s %s, %zu members %.0f m, %zu nodes, %d panels %d not flat (warp %.3f), %zu shells, %zu umbilics, %.0f ms%s%s\n", what,
                r.system ? r.system->id.c_str() : "-", st::gridKey(r.grid), r.members.size(), r.totalLength * r.metersPerUnit, r.nodes.size(), r.panels,
                r.nonPlanar, r.maxWarp, r.shells.size(), r.umbilics.size(), r.ms, r.ok ? "" : " ERROR ", r.error.c_str());
}

int countWhat(const st::LayoutResult& r, const std::string& what)
{
    int n = 0;
    for (const auto& m : r.members)
        if (m.what.find(what) != std::string::npos) ++n;
    return n;
}

}  // namespace

// ---------------------------------------------------------------- curvature lines

TEST(curvature_lines_vault_runs_round_and_along)
{
    const auto v = vault(10, 30);
    const ON_Brep* b = ON_Brep::Cast(v.get());
    CurvatureLineOptions o;
    o.spacing = 3;
    const auto r = curvatureLines(*b, o);
    int fam[2] = {0, 0};
    double straightness = 0;  // family 1 (the smaller curvature: zero) runs along x, straight
    for (const auto& l : r.lines) {
        ++fam[l.family];
        if (l.family == 1) {
            ON_3dVector d = l.points[l.points.Count() - 1] - l.points[0];
            d.Unitize();
            straightness = std::max(straightness, 1 - std::fabs(d.x));
        }
    }
    std::printf("  vault: %d round, %d along, %zu umbilics, along lines off x by %.4f\n", fam[0], fam[1], r.umbilics.size(), straightness);
    CHECK(!r.umbilicSurface);
    CHECK(fam[0] >= 8 && fam[0] <= 13);  // 30 m long at 3 m
    CHECK(fam[1] >= 8 && fam[1] <= 13);  // half circumference 31.4 m at 3 m
    CHECK(straightness < 1e-3);
    CHECK(r.umbilics.empty());
}

TEST(curvature_lines_sphere_has_none)
{
    const auto c = cap(15, 70);
    const auto r = curvatureLines(*ON_Brep::Cast(c.get()), {});
    std::printf("  sphere: umbilic surface %d, %zu lines, note: %s\n", r.umbilicSurface, r.lines.size(), r.notes.empty() ? "-" : r.notes[0].c_str());
    CHECK(r.umbilicSurface && !r.flatSurface);
    CHECK(!r.lines.empty());
    CHECK(!r.notes.empty() && r.notes[0].find("umbilic") != std::string::npos);
    for (const auto& l : r.lines) CHECK(l.iso);
}

TEST(curvature_lines_ellipsoid_umbilics)
{
    // A triaxial ellipsoid has four umbilics in the plane of its longest and shortest axes: two on the upper half.
    const auto e = ellipsoidCap(20, 14, 9);
    CurvatureLineOptions o;
    o.spacing = 2.5;
    const auto r = curvatureLines(*ON_Brep::Cast(e.get()), o);
    int nearXZ = 0;
    for (const auto& u : r.umbilics) {
        std::printf("  umbilic at %.2f,%.2f,%.2f r %.2f%s\n", u.at.x, u.at.y, u.at.z, u.radius, u.flat ? " flat" : "");
        if (std::fabs(u.at.y) < 2.5 && std::fabs(u.at.x) > 3) ++nearXZ;
    }
    std::printf("  ellipsoid: %zu lines, %zu umbilics\n", r.lines.size(), r.umbilics.size());
    CHECK(!r.umbilicSurface);
    CHECK(r.umbilics.size() >= 2 && nearXZ >= 2);
    CHECK(r.lines.size() > 20);
    // The lines follow their principal direction: each step along its family's direction.
    double worst = 0;
    const ON_Surface* s = ON_Brep::Cast(e.get())->m_F[0].SurfaceOf();
    for (const auto& l : r.lines)
        for (size_t i = 1; i + 2 < l.uv.size(); i += 5) {  // not the end steps (clipped to the edge)
            double k1, k2;
            ON_3dVector d1, d2;
            if (!principalAt(*s, l.uv[i].x, l.uv[i].y, k1, k2, d1, d2)) continue;
            ON_3dVector t = l.points[int(i) + 1] - l.points[int(i)];
            if (!t.Unitize()) continue;
            const bool swap = k1 + k2 < 0;  // family 0 bends most by size: the smaller algebraic curvature when the normal faces out
            const double w = 1 - std::fabs(t * ((l.family == 0) != swap ? d1 : d2));
            worst = std::max(worst, w);
        }
    std::printf("  worst step off its direction: %.4f\n", worst);
    CHECK(worst < 0.02);
}

// ---------------------------------------------------------------- layouts

TEST(layout_gridshell_triangles_on_a_dome)
{
    const auto r = lay(cap(15, 90), "steel_gridshell");
    show("dome steel grid shell", r);
    CHECK(r.ok && r.grid == st::Grid::Triangles);
    CHECK(r.panels > 200 && r.nonPlanar == 0);
    CHECK(r.nodes.size() > 100);
    // Area 2 pi R^2 = 1414 m2; even triangles of side L have about 3.46 / L m of members a m2.
    const double expect = 1414 * 3.46 / r.spacing;
    CHECK(r.totalLength > 0.6 * expect && r.totalLength < 1.6 * expect);
    CHECK(r.roleCount[int(st::Role::Support)] >= 1);  // the ring beam on the ground
    CHECK(!r.sizes.empty());
}

TEST(layout_curvature_lines_flatter_than_isoparms_on_a_hypar)
{
    const auto f = saddle(12, 8);
    const auto pc = lay(f, "timber_gridshell_rigid");
    const auto iq = lay(f, "timber_gridshell_rigid", st::Grid::Quads);
    show("hypar principal", pc);
    show("hypar isoparms", iq);
    CHECK(pc.ok && iq.ok && pc.grid == st::Grid::Curvature && iq.grid == st::Grid::Quads);
    CHECK(pc.panels > 20 && iq.panels > 20);
    const double sharePc = double(pc.nonPlanar) / pc.panels, shareIq = double(iq.nonPlanar) / iq.panels;
    std::printf("  not flat: principal %.2f, isoparms %.2f\n", sharePc, shareIq);
    CHECK(sharePc < shareIq);
    CHECK(shareIq > 0.5);  // a hyperbolic paraboloid's isoparametric quads are twisted
}

TEST(layout_umbilic_patch_triangulated)
{
    const auto r = lay(ellipsoidCap(20, 14, 9), "timber_gridshell_rigid");
    show("ellipsoid principal", r);
    CHECK(r.ok && r.umbilics.size() >= 2);
    CHECK(countWhat(r, "umbilic") > 0);
    bool said = false;
    for (const auto& n : r.notes) said = said || n.find("umbilic") != std::string::npos;
    CHECK(said);
}

TEST(layout_arches_and_waffle_on_a_vault)
{
    const auto v = vault(8, 40);
    const auto a = lay(v, "arches_secondary");
    show("vault arches", a);
    CHECK(a.ok && a.grid == st::Grid::Arches);
    const int arches = countWhat(a, "arch");
    CHECK(arches >= 7 && arches <= 10);  // 40 m at 5 m
    CHECK(countWhat(a, "purlin") >= 6);
    CHECK(countWhat(a, "pier") >= 2 * arches - 2);  // a pier at each arch foot
    // Arches lie across the vault (planes x = c).
    for (const auto& m : a.members)
        if (m.what == "arch") CHECK(std::fabs(m.line[0].x - m.line[m.line.Count() - 1].x) < 1e-6);
    const auto w = lay(v, "waffle_ribs");
    show("vault waffle", w);
    CHECK(w.ok && w.grid == st::Grid::Slices && w.panels > 50);
    for (const auto& m : w.members)
        if (m.role == st::Role::Primary) CHECK(m.section == "plate");
}

TEST(layout_shell_thickened)
{
    const auto r = lay(cap(20, 50), "thin_concrete_shell");
    show("cap shell", r);
    CHECK(r.ok && r.grid == st::Grid::Shell);
    CHECK(r.shells.size() == 1);
    CHECK(r.shellThickness > 0.06 && r.shellThickness < 0.13);
    if (!r.shells.empty()) {
        const ON_Brep* b = ON_Brep::Cast(r.shells[0].get());
        CHECK(b && b->IsSolid());
    }
    const auto h = lay(saddle(12, 8), "hypar_shell");
    show("hypar shell", h);
    CHECK(h.ok && h.shells.size() == 1);
    CHECK(countWhat(h, "ruling") > 4);
    CHECK(h.roleCount[int(st::Role::Edge)] >= 1);  // edge beams along the free edges
}

TEST(layout_regular_frame_and_skin)
{
    const auto r = lay(box(40, 30, 14), "regular_skin", st::Grid::Auto, 1, {4.5, 8.5});
    show("box frame", r);
    CHECK(r.ok && r.grid == st::Grid::Frame);
    const int cols = countWhat(r, "column"), roof = countWhat(r, "roof beam"), floor = countWhat(r, "floor beam");
    std::printf("  %d columns, %d roof beams, %d floor beams, %d brackets, farthest %.2f m\n", cols, roof, floor, countWhat(r, "bracket"),
                r.farthest.empty() ? 0.0 : r.farthest[0].distance);
    CHECK(cols >= 9 && cols <= 25);
    CHECK(roof > cols && floor >= 2 * roof - 4);
    CHECK(countWhat(r, "bracket") > 50);
    CHECK(!r.farthest.empty() && r.farthest[0].distance > 1.0);
}

TEST(layout_diagrid_on_a_tower)
{
    const auto r = lay(tower(15, 72), "diagrid_exoskeleton");
    show("tower diagrid", r);
    CHECK(r.ok && r.grid == st::Grid::Diagrid);
    const int diag = countWhat(r, "diagonal"), rings = countWhat(r, "ring");
    std::printf("  %d diagonals, %d rings\n", diag, rings);
    CHECK(diag >= 8);
    CHECK(rings >= 15);  // every storey of 3.6 m up 72 m
    CHECK(r.nodes.size() > 50);
}

TEST(layout_core_and_cantilever_trusses)
{
    // A block on the ground with an arm cantilevering 18 m out at the top.
    ON_Brep* b = ON_Brep::New();
    ON_Brep* lower = ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(20, 20, 0), ON_3dPoint(0, 20, 0),
                                                         ON_3dPoint(0, 0, 24), ON_3dPoint(20, 0, 24), ON_3dPoint(20, 20, 24), ON_3dPoint(0, 20, 24)}
                                    .data());
    ON_Brep* arm = ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(20, 0, 14), ON_3dPoint(38, 0, 14), ON_3dPoint(38, 20, 14), ON_3dPoint(20, 20, 14),
                                                       ON_3dPoint(20, 0, 24), ON_3dPoint(38, 0, 24), ON_3dPoint(38, 20, 24), ON_3dPoint(20, 20, 24)}
                                  .data());
    b->Append(*lower);
    b->Append(*arm);
    delete lower;
    delete arm;
    const auto r = lay(std::shared_ptr<const ON_Geometry>(b), "core_megatruss");
    show("cantilever core", r);
    CHECK(r.ok && r.grid == st::Grid::CoreTruss);
    CHECK(r.roleCount[int(st::Role::Cantilever)] > 6);
    CHECK(!r.shells.empty());  // the core
    double far = 0;
    for (const auto& m : r.members)
        if (m.role == st::Role::Cantilever)
            for (int i = 0; i < m.line.Count(); ++i) far = std::max(far, m.line[i].x);
    CHECK(far > 30);
}

TEST(layout_trusses_and_space_frame_on_a_flat_roof)
{
    const auto t = lay(box(36, 24, 8), "planar_trusses");
    show("flat trusses", t);
    CHECK(t.ok && t.grid == st::Grid::Trusses);
    CHECK(countWhat(t, "truss top chord") >= 6 && countWhat(t, "diagonal") > 40);
    const auto s = lay(box(36, 24, 8), "space_frame");
    show("flat space frame", s);
    CHECK(s.ok && s.grid == st::Grid::SpaceFrame);
    CHECK(countWhat(s, "bottom chord") > 20 && countWhat(s, "diagonal") > 100);
    CHECK(s.nonPlanar == 0);
}

TEST(layout_mm_and_m_alike)
{
    const auto m = lay(cap(15, 60), "steel_gridshell", st::Grid::Auto, 1);
    const auto mm = lay(cap(15, 60, 1000), "steel_gridshell", st::Grid::Auto, 0.001);
    show("m", m);
    show("mm", mm);
    CHECK(m.ok && mm.ok);
    CHECK(std::fabs(m.totalLength - mm.totalLength * 0.001) < 0.05 * m.totalLength);
    CHECK(std::abs(int(m.nodes.size()) - int(mm.nodes.size())) < int(m.nodes.size()) / 10 + 2);
    CHECK(std::fabs(m.members.front().depth - mm.members.front().depth * 0.001) < 1e-6);
}

TEST(layout_every_system_and_time)
{
    // Every system lays something out on a free roof, in a few seconds at most.
    auto* s = new ON_NurbsSurface(3, false, 4, 4, 5, 5);
    s->MakeClampedUniformKnotVector(0, 1);
    s->MakeClampedUniformKnotVector(1, 1);
    const double h[5][5] = {{0, 2, 3, 2, 0}, {2, 8, 6, 9, 2}, {3, 7, 4, 8, 3}, {2, 9, 6, 8, 2}, {0, 2, 3, 2, 0}};
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) s->SetCV(i, j, ON_3dPoint(i * 10.0, j * 8.0, h[i][j]));
    const auto form = brepOf(s);
    for (const st::System& sys : st::builtInLibrary().systems) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto r = lay(form, sys.id);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        show(sys.id.c_str(), r);
        CHECK(r.ok);
        CHECK(ms < testing::loadScaled(8000));
        CHECK(r.members.size() < 20000);
    }
}

// ---------------------------------------------------------------- the command and the document

namespace {
int onLayer(const Document& doc, const std::string& part)
{
    int n = 0;
    for (const Object& o : doc.objects())
        if (o.layer >= 0 && doc.layers()[size_t(o.layer)].name.find(part) != std::string::npos) ++n;
    return n;
}
std::string us(const Object& o, const std::string& k)
{
    for (const auto& [a, b] : o.userStrings)
        if (a == k) return b;
    return {};
}
const Object* summary(const Document& doc, const std::string& system = {})
{
    for (const Object& o : doc.objects())
        if (us(o, "struct.layout.role") == "summary" && (system.empty() || us(o, "struct.layout.system") == system)) return &o;
    return nullptr;
}
}  // namespace

TEST(layout_command_layers_strings_and_schedule)
{
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId id = doc.add(*cap(15, 80));
    doc.setSelection({id});
    CommandRunner runner(doc);
    std::string all;
    runner.onMessage([&](const std::string& m) { all += m + "\n"; });
    runner.typed("StructureLayout");
    runner.typed("System=steel_gridshell");
    runner.input(Input::enter());
    CHECK(!runner.active());
    CHECK(all.find("Total member length") != std::string::npos && all.find("Concept only") != std::string::npos);
    const int primary = onLayer(doc, "Primary"), supports = onLayer(doc, "Supports");
    std::printf("  objects: %zu, primary %d, supports %d, marks %d\n", doc.objects().size(), primary, supports, onLayer(doc, "Marks"));
    CHECK(primary > 10 && supports >= 1 && onLayer(doc, "Marks") == 1);
    const Object* s = summary(doc);
    CHECK(s != nullptr);
    if (s) {
        CHECK(std::atof(us(*s, "struct.layout.total_length_m").c_str()) > 500);
        CHECK(std::atoi(us(*s, "struct.layout.nodes").c_str()) > 50);
        CHECK(!us(*s, "struct.layout.args").empty() && !us(*s, "struct.layout.form_crc").empty());
    }
    bool memberText = false;
    for (const Object& o : doc.objects())
        if (us(o, "struct.layout.role") == "primary" && !us(o, "struct.layout.size_mm").empty() && !us(o, "struct.layout.length_m").empty()) memberText = true;
    CHECK(memberText);
    // 51B's schedule reads the totals.
    const auto table = arch::schedule::compute(doc);
    CHECK(table.structure.size() == 1 && table.structure[0].lengthM > 500 && table.structure[0].panels > 50);
    CHECK(json::write(arch::schedule::toJson(table)).find("\"structure\"") != std::string::npos);
    // Again: replaced, not added.
    const size_t before = doc.objects().size();
    doc.setSelection({id});
    runner.typed("StructureLayout");
    runner.typed("System=steel_gridshell");
    runner.input(Input::enter());
    CHECK(doc.objects().size() == before);
    // The form is untouched.
    CHECK(ON_Brep::Cast(doc.find(id)->geometry.get()) != nullptr);
}

TEST(layout_candidates_side_by_side)
{
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId id = doc.add(*cap(15, 70));
    doc.setSelection({id});
    CommandRunner runner(doc);
    std::string all;
    runner.onMessage([&](const std::string& m) { all += m + "\n"; });
    runner.typed("StructureLayout");
    runner.typed("Generate=Candidates");
    runner.input(Input::enter());
    CHECK(!runner.active());
    std::printf("%s\n", all.c_str());
    CHECK(all.find("Comparison") != std::string::npos);
    int summaries = 0, copies = 0;
    std::set<std::string> layers;
    double maxX = 0;
    for (const Object& o : doc.objects()) {
        if (us(o, "struct.layout.role") == "summary") {
            ++summaries;
            layers.insert(doc.layers()[size_t(o.layer)].name);
            CHECK(!us(o, "struct.layout.deviation_pct").empty());
        }
        if (us(o, "struct.layout.role") == "form") ++copies, maxX = std::max(maxX, o.geometry->BoundingBox().m_max.x);
    }
    std::printf("  %d systems, %d form copies, farthest copy x %.1f\n", summaries, copies, maxX);
    // Card 51C: the candidates are design options of the group "Structure", all drawn on the form (no copies beside
    // it), the first one primary and shown, the others hidden.
    const dn::options::Set opts = dn::options::read(doc);
    CHECK(summaries >= 3 && copies == 0 && maxX < 40);
    CHECK(opts.find("Structure") >= 0 && int(opts.groups[size_t(opts.find("Structure"))].options.size()) == summaries);
    int shown = 0;
    for (const Object& o : doc.objects())
        if (us(o, "struct.layout.role") == "summary") shown += doc.isVisible(o);
    CHECK(shown == 1);
    // The old way (each beside the form on its own layer, a light copy of the form there) is kept for asOptions=false.
    Document side;
    side.setUnits(ON::LengthUnitSystem::Meters);
    const ObjectId f2 = side.add(*cap(15, 70));
    side.beginUndo("candidates");
    const st::CandidatesRun r = st::layoutCandidates(side, {f2}, st::LayoutArgs{}, 3, false, false);
    side.endUndo();
    int sideCopies = 0;
    for (const Object& o : side.objects()) sideCopies += us(o, "struct.layout.role") == "form";
    CHECK(r.runs.size() >= 3 && sideCopies >= 2 && dn::options::read(side).groups.empty());
}

TEST(layout_follows_the_form)
{
    Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    doc.beginUndo("form");
    const ObjectId id = doc.add(*vault(8, 30));
    doc.endUndo();
    st::LayoutArgs a;
    a.system = "arches_secondary";
    doc.beginUndo("layout");
    const auto run = st::layoutAndBake(doc, {id}, a);
    doc.endUndo();
    CHECK(run.result.ok);
    CHECK(st::staleLayouts(doc).empty());
    const double before = std::atof(us(*summary(doc), "struct.layout.total_length_m").c_str());
    const size_t objectsBefore = doc.objects().size();
    // The form made longer (a step of its own), then the structure redrawn and joined to that step.
    doc.beginUndo("stretch");
    ON_Xform xf = ON_Xform::DiagonalTransformation(1.5, 1, 1);
    std::unique_ptr<ON_Geometry> g(doc.find(id)->geometry->Duplicate());
    g->Transform(xf);
    doc.replace(id, *g);
    doc.endUndo();
    CHECK(st::staleLayouts(doc).size() == 1);
    std::string said;
    int n = 0;
    doc.joinLastUndo("follow", [&] { n = st::refreshLayouts(doc, &said); });
    std::printf("  %s", said.c_str());
    CHECK(n == 1);
    CHECK(st::staleLayouts(doc).empty());
    const double after = std::atof(us(*summary(doc), "struct.layout.total_length_m").c_str());
    std::printf("  total length %.1f -> %.1f m\n", before, after);
    CHECK(after > 1.25 * before);
    CHECK(doc.undoName() == "stretch");
    // One undo takes both back.
    CHECK(doc.undo());
    CHECK(st::staleLayouts(doc).empty());
    CHECK(std::fabs(std::atof(us(*summary(doc), "struct.layout.total_length_m").c_str()) - before) < 0.01);
    CHECK(doc.objects().size() == objectsBefore);
    // Live=No: left as it is.
    st::LayoutArgs b = a;
    b.live = false;
    doc.beginUndo("layout 2");
    st::layoutAndBake(doc, {id}, b);
    doc.endUndo();
    doc.beginUndo("stretch 2");
    doc.replace(id, *g);
    doc.endUndo();
    CHECK(st::staleLayouts(doc).empty());
}

TEST(layout_node)
{
    using namespace dn::nodes;
    const auto& w = kindlib::structureWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    const NodeKind* k = nullptr;
    for (const NodeKind& n : nodeKinds())
        if (n.key == "struct.layout") k = &n;
    CHECK(k != nullptr);
    if (!k) return;
    bool ok = has(k->name) && has(k->category) && !kindDescription(k->key).empty();
    for (const Port& p : k->inputs) ok = ok && has(p.name);
    for (const Port& p : k->outputs) ok = ok && has(p.name);
    CHECK(ok);
}

TEST(layout_solids_weight)
{
    // The solids stay light: a grid shell on a 30 m dome is a few tens of thousands of triangles.
    const auto r = lay(cap(15, 90), "steel_gridshell");
    const ON_Mesh m = st::memberMesh(r.members);
    std::printf("  dome grid shell: %zu members, %d solid triangles (faces)\n", r.members.size(), m.m_F.Count());
    CHECK(m.m_F.Count() > 1000 && m.m_F.Count() < 80000);
    CHECK(m.IsValid());
    double inside = 0;  // six times the volume: the solids' faces look outward
    auto tri = [&](int a, int b, int c) { inside += ON_TripleProduct(ON_3dVector(m.m_V[a]), ON_3dVector(m.m_V[b]), ON_3dVector(m.m_V[c])); };
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        tri(f.vi[0], f.vi[1], f.vi[2]);
        if (f.vi[3] != f.vi[2]) tri(f.vi[0], f.vi[2], f.vi[3]);
    }
    CHECK(inside > 0);
}
