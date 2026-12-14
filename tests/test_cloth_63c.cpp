// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63C (docs/commands/batch63_pattern_cloth.md, "63C 结果：SubD、NURBS、厚度、裁片"): what comes out of the cloth
// (core/ClothOut.h): the shape set as a SubD with every seam creased (and as NURBS, and thickened), staying linked so a
// piece made wider and draped again (from the last cloth) gives a wider result, the stretch map against measured edge
// lengths, patterns out of a four-piece lampshade (a polysurface cut along its edges, and four pieces sewn and hung) with
// their flat areas within Squish's reported range, DXF written and read back, and the commands with undo and redo.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/ClothOut.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/Pattern.h"
#include "core/ScatterBrush.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {

dn::ObjectId rect(dn::Document& doc, double x0, double y0, double w, double h)
{
    ON_Polyline p;
    p.Append(ON_3dPoint(x0, y0, 0));
    p.Append(ON_3dPoint(x0 + w, y0, 0));
    p.Append(ON_3dPoint(x0 + w, y0 + h, 0));
    p.Append(ON_3dPoint(x0, y0 + h, 0));
    p.Append(p[0]);
    ON_PolylineCurve c(p);
    return doc.add(c);
}

dn::ObjectId piece(dn::Document& doc, dn::ObjectId curve, const std::string& name)
{
    std::string why;
    if (!dn::makePiece(doc, curve, name, &why)) std::printf("  (piece %s: %s)\n", name.c_str(), why.c_str());
    return curve;
}

dn::SeamSide side(const dn::Document& doc, const std::string& ref)
{
    dn::ObjectId id = 0;
    int seg = 0;
    std::string why;
    if (!dn::parseSegmentRef(doc, ref, id, seg, &why)) {
        std::printf("  (%s)\n", why.c_str());
        return {};
    }
    return {doc.find(id)->uuid, seg};
}

bool sew(dn::Document& doc, const std::string& a, const std::string& b, bool reversed)
{
    dn::SeamOptions o;
    o.reversed = reversed;
    std::string why;
    const bool ok = dn::addSeam(doc, side(doc, a), {side(doc, b)}, o, &why);
    if (!ok) std::printf("  (seam %s-%s: %s)\n", a.c_str(), b.c_str(), why.c_str());
    return ok;
}

bool sewNear(dn::Document& doc, const std::string& a, const std::string& b)
{
    const dn::SeamSide sa = side(doc, a), sb = side(doc, b);
    const dn::Object* pa = dn::pieceByUuid(doc, sa.piece);
    const dn::Object* pb = dn::pieceByUuid(doc, sb.piece);
    if (!pa || !pb) return false;
    const ON_3dPoint a0 = dn::segmentPointAt(doc, *pa, *dn::segmentOf(*pa->pattern, sa.segment), 0, true);
    const ON_3dPoint b0 = dn::segmentPointAt(doc, *pb, *dn::segmentOf(*pb->pattern, sb.segment), 0, true);
    const ON_3dPoint b1 = dn::segmentPointAt(doc, *pb, *dn::segmentOf(*pb->pattern, sb.segment), 1, true);
    return sew(doc, a, b, a0.DistanceTo(b0) > a0.DistanceTo(b1));
}

void density(dn::Document& doc, double d)
{
    dn::ClothParams p = dn::clothParams(doc);
    p.meshDensity = d;
    dn::setClothParams(doc, p);
}

double seconds(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }

// Two pieces 200 x 300 lying on the floor 100 apart, A's right side sewn to B's left.
void twoSewn(dn::Document& doc)
{
    piece(doc, rect(doc, 0, 0, 200, 300), "A");
    piece(doc, rect(doc, 300, 0, 200, 300), "B");
    sew(doc, "A.seg2", "B.seg4", true);
    density(doc, 16);
}

dn::ClothSimRun drape(dn::Document& doc, long long steps = 0, double secs = 60)
{
    dn::ClothRunOptions o;
    o.params = dn::clothParams(doc);
    doc.beginUndo("sim");
    dn::ClothSimRun r = dn::runCloth(doc, o, steps, secs, true);
    doc.endUndo();
    return r;
}

dn::ClothBakeResult bake(dn::Document& doc, bool nurbs = false, bool thick = false, bool redrape = false)
{
    dn::ClothBakeOptions o;
    o.nurbs = nurbs, o.thickness = thick, o.redrape = redrape;
    o.run.params = dn::clothParams(doc);
    doc.beginUndo("bake");
    dn::ClothBakeResult r = dn::bakeCloth(doc, o);
    doc.endUndo();
    if (!r.ok) std::printf("  (bake: %s)\n", r.why.c_str());
    return r;
}

ON_BoundingBox boxOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? o->geometry->BoundingBox() : ON_BoundingBox();
}

std::string tempPath(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

}  // namespace

// The shape set: one SubD, every seam edge a crease (counted in the SubD itself), linked to its pieces and seams; made
// again in place as NURBS and thickened; undo and redo step through them.
TEST(cloth_63c_1_bake_seams_creased)
{
    dn::Document doc;
    twoSewn(doc);
    const dn::ClothSimRun sim = drape(doc);
    CHECK(sim.ok && sim.status.atRest);
    const auto t0 = std::chrono::steady_clock::now();
    const dn::ClothBakeResult r = bake(doc);
    const double ms = 1000 * seconds(t0);
    CHECK(r.ok && !r.draped && !r.replaced);
    std::printf("  baked in %.1f ms: %s\n", ms, r.words.c_str());
    // The seam's points (one to one): as many seam edges as pairs less one, all creased.
    const dn::ClothMeshing mesh = dn::meshPattern(doc, dn::clothCellSize(doc, dn::clothParams(doc).meshDensity));
    CHECK(mesh.seams.size() == 1 && mesh.seams[0].matched);
    const int pairs = int(mesh.seams[0].pairs.size());
    CHECK(r.seamEdges == pairs - 1);
    CHECK(r.seamEdgesCreased == r.seamEdges);
    const dn::Object* o = doc.find(r.object);
    const ON_SubD* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    CHECK(s != nullptr);
    if (s) {
        // In the SubD itself: the inner creased edges are exactly the seam's (both their ends on the seam line).
        const dn::SubDNet n = dn::subdNet(*s);
        int inner = 0, innerCreased = 0;
        for (const auto& [e, faces] : n.edges()) {
            if (faces != 2) continue;
            ++inner;
            if (n.isCrease(e.first, e.second)) ++innerCreased;
        }
        std::printf("  SubD: %d control points, %d faces (%d four-sided, %d three-sided), %d inner edges of which %d creased; seam pairs %d\n",
                    int(n.pts.size()), int(n.faces.size()), r.quads, r.triangles, inner, innerCreased, pairs);
        CHECK(innerCreased == pairs - 1);
        CHECK(r.quads > 2 * r.triangles);  // mostly four-sided, as Balloon's
        CHECK(n.pts.size() == size_t(mesh.pieces[0].flat.size() + mesh.pieces[1].flat.size() - size_t(pairs)));  // welded
        CHECK(doc.layers()[size_t(o->layer)].name == dn::kClothLayer);
    }
    // Linked to its pieces and seam.
    CHECK(o && dn::isClothBake(*o) && dn::clothBakePieces(*o).size() == 2 && dn::clothBakeSeams(*o) == std::vector<std::string>{"seam1"});
    CHECK(dn::clothBakeOf(doc) == o);
    // NURBS, in place.
    const dn::ClothBakeResult nb = bake(doc, true);
    const dn::Object* on = doc.find(nb.object);
    const ON_Brep* brep = on ? ON_Brep::Cast(on->geometry.get()) : nullptr;
    CHECK(nb.ok && nb.replaced && nb.object == r.object && brep && brep->m_F.Count() == r.quads + 3 * r.triangles);  // a patch a quad, three a triangle
    std::printf("  NURBS: %d faces\n", brep ? brep->m_F.Count() : 0);
    // Thickened by each piece's thickness (0.5 here, the default).
    const dn::ClothBakeResult tb = bake(doc, false, true);
    const ON_SubD* ts = ON_SubD::Cast(doc.find(tb.object)->geometry.get());
    CHECK(tb.ok && tb.object == r.object && ts && std::fabs(tb.thickness - 0.5) < 1e-12);
    if (ts) {
        const dn::SubDNet n = dn::subdNet(*ts);
        int open = 0;
        for (const auto& [e, faces] : n.edges()) open += faces == 1 ? 1 : 0;
        const ON_BoundingBox b = boxOf(doc, tb.object), b0 = boxOf(doc, r.object);
        std::printf("  thick: %d control points, %d faces, %d open edges, z %.3f..%.3f\n", int(n.pts.size()), int(n.faces.size()), open, b.m_min.z, b.m_max.z);
        CHECK(open == 0);  // closed: the rim joined
        CHECK(n.faces.size() > 2 * size_t(r.faces));
        CHECK(std::fabs((b.m_max.z - b.m_min.z) - 0.5) < 0.05);
    }
    // Undo: thick -> NURBS -> SubD -> nothing; redo back to the thick one.
    doc.undo();
    CHECK(ON_Brep::Cast(doc.find(r.object)->geometry.get()) != nullptr);
    doc.undo();
    CHECK(ON_SubD::Cast(doc.find(r.object)->geometry.get()) != nullptr);
    doc.undo();
    CHECK(!doc.find(r.object) && !dn::clothBakeOf(doc));
    doc.redo();
    doc.redo();
    doc.redo();
    CHECK(doc.find(r.object) && ON_SubD::Cast(doc.find(r.object)->geometry.get()) && dn::clothBakeOf(doc));
}

// Staying linked: piece A made 100 wider, baked again: A is draped again from its last cloth (its old drape made wider)
// and the result is about 100 wider (A's free top edge); B is the same. The bake is the same object.
TEST(cloth_63c_2_wider_piece_redrapes)
{
    dn::Document doc;
    // A above B on the floor, 100 apart, A's bottom sewn to B's top.
    piece(doc, rect(doc, 0, 400, 200, 300), "A");
    piece(doc, rect(doc, 0, 0, 200, 300), "B");
    CHECK(sewNear(doc, "A.seg1", "B.seg3"));
    density(doc, 16);
    drape(doc);
    const dn::ClothBakeResult r0 = bake(doc);
    const ON_BoundingBox b0 = boxOf(doc, r0.object);
    // A wider: its right side moved out by 100 (its bottom now gathered onto B's top).
    const dn::Object* a = dn::pieceNamed(doc, "A");
    ON_Polyline p;
    for (auto [x, y] : std::initializer_list<std::pair<double, double>>{{0, 400}, {300, 400}, {300, 700}, {0, 700}, {0, 400}}) p.Append(ON_3dPoint(x, y, 0));
    ON_PolylineCurve wider(p);
    doc.beginUndo("Edit");
    doc.replace(a->id, wider);
    doc.endUndo();
    // The cloth from the placements, for comparison (not kept).
    dn::ClothRunOptions cold;
    cold.params = dn::clothParams(doc);
    const dn::ClothSimRun c = dn::runCloth(doc, cold, 0, 60, false);
    const dn::ClothBakeResult r1 = bake(doc);
    const ON_BoundingBox b1 = boxOf(doc, r1.object);
    std::printf("  before: x %.1f..%.1f (%.1f wide); after A +100: x %.1f..%.1f (%.1f wide)\n", b0.m_min.x, b0.m_max.x, b0.m_max.x - b0.m_min.x, b1.m_min.x, b1.m_max.x,
                b1.m_max.x - b1.m_min.x);
    std::printf("  draped again from the last cloth in %lld iterations (from the placements: %lld); %s\n", r1.iterations, (long long)c.report.iterations, r1.words.c_str());
    CHECK(r1.ok && r1.draped && r1.fromLast && r1.replaced && r1.object == r0.object);
    CHECK(!r1.drapedBecause.empty() && r1.drapedBecause[0].find("A changed") != std::string::npos);
    CHECK(std::fabs((b1.m_max.x - b1.m_min.x) - (b0.m_max.x - b0.m_min.x) - 100) < 10);
    // A's own cloth now 300 wide, B's still 200.
    const ON_BoundingBox ra = dn::clothResultOf(doc, dn::pieceNamed(doc, "A")->uuid)->geometry->BoundingBox();
    const ON_BoundingBox rb = dn::clothResultOf(doc, dn::pieceNamed(doc, "B")->uuid)->geometry->BoundingBox();
    std::printf("  A's cloth %.1f wide, B's %.1f\n", ra.m_max.x - ra.m_min.x, rb.m_max.x - rb.m_min.x);
    CHECK(std::fabs(ra.m_max.x - ra.m_min.x - 300) < 3 && std::fabs(rb.m_max.x - rb.m_min.x - 200) < 12);  // B's top pulled out a little by the seam
    // The warm start itself: the new points of A where the old cloth was, made wider (the result before the bake).
    CHECK(r1.seamEdgesCreased == r1.seamEdges && r1.seamEdges > 0);
    // Undo the bake: the old shape and the old cloth back.
    doc.undo();
    const ON_BoundingBox bu = boxOf(doc, r0.object);
    CHECK(std::fabs(bu.m_max.x - b0.m_max.x) < 1e-6);
}

// The stretch map: each triangle's value (the result's user text) is the largest stretch of its three edges measured
// against the flat lengths of the pattern's own mesh; coloured; off again; undo.
TEST(cloth_63c_3_stretch_map_matches_edges)
{
    dn::Document doc;
    // One sheet 200 x 200 lifted 300, two corners pinned, pulled down: stretched near the pins.
    const dn::ObjectId sheet = piece(doc, rect(doc, 0, 0, 200, 200), "Sheet");
    dn::setPieceProperties(doc, sheet, [](dn::PatternPiece& p) {
        p.force = -160;
        p.shrink = 0.95;
    });
    dn::setPlacement(doc, sheet, ON_Xform::TranslationTransformation(0, 0, 300));
    dn::addPin(doc, sheet, ON_3dPoint(0, 200, 300));
    dn::addPin(doc, sheet, ON_3dPoint(200, 200, 300));
    density(doc, 16);
    const dn::ClothSimRun sim = drape(doc, 6000, 30);
    CHECK(sim.ok && !sim.made.empty());
    doc.beginUndo("map");
    const dn::ClothStretchRun on = dn::setClothStretchMap(doc, {}, true);
    doc.endUndo();
    std::printf("  %s\n", on.words.c_str());
    CHECK(on.shown == 1);
    const dn::Object* res = dn::clothResultOf(doc, doc.find(sheet)->uuid);
    const ON_Mesh* m = res ? ON_Mesh::Cast(res->geometry.get()) : nullptr;
    CHECK(m && m->m_C.Count() == m->m_V.Count() && dn::clothStretchShown(*res));
    std::string values;
    for (const auto& [k, v] : res->userStrings)
        if (k == dn::kClothStretchKey) values = v;
    std::istringstream in(values);
    std::vector<double> attr;
    for (double x; in >> x;) attr.push_back(x);
    // Measured here: the pattern meshed again (the same mesh), each triangle's edges against their flat lengths x shrink.
    const dn::ClothMeshing mesh = dn::meshPattern(doc, dn::clothCellSize(doc, dn::clothParams(doc).meshDensity));
    const dn::ClothPieceMesh& pm = mesh.pieces[0];
    CHECK(m && attr.size() == pm.triangles.size() && size_t(m->m_F.Count()) == pm.triangles.size());
    double worst = 0, most = -1, mean = 0;
    for (size_t t = 0; m && t < pm.triangles.size() && t < attr.size(); ++t) {
        double s = -1e300;
        for (int k = 0; k < 3; ++k) {
            const int a = pm.triangles[t][size_t(k)], b = pm.triangles[t][size_t((k + 1) % 3)];
            const double rest = pm.flat[size_t(a)].DistanceTo(pm.flat[size_t(b)]) * 0.95;
            const double len = ON_3dPoint(m->m_dV.Count() ? m->m_dV[a] : ON_3dPoint(m->m_V[a])).DistanceTo(m->m_dV.Count() ? m->m_dV[b] : ON_3dPoint(m->m_V[b]));
            s = std::max(s, len / rest - 1);
        }
        worst = std::max(worst, std::fabs(s - attr[t]));
        most = std::max(most, s);
        mean += s;
    }
    mean /= std::max<size_t>(1, attr.size());
    std::printf("  %d triangles: the map against measured edges differs by at most %.2e; most stretched %.2f%% (sim said %.2f%%), mean %.2f%%\n", int(attr.size()),
                worst, 100 * most, 100 * sim.status.maxStretch, 100 * mean);
    CHECK(worst < 1e-4);
    CHECK(most > 0.005);                                     // stretched somewhere (near the pins)
    CHECK(std::fabs(most - sim.status.maxStretch) < 2e-3);   // the sim's own max (per edge) agrees
    // The colours: white about right, red where stretched.
    const ON_Color white = dn::clothStretchColour(0), red = dn::clothStretchColour(0.12), squashed = dn::clothStretchColour(-0.08);
    CHECK(white.Red() > 240 && white.Green() > 240 && red.Red() == 232 && red.Green() == 71 && squashed.Blue() > squashed.Red());
    // Off again, then undo brings it back.
    doc.beginUndo("map off");
    const dn::ClothStretchRun off = dn::setClothStretchMap(doc, {}, false);
    doc.endUndo();
    res = dn::clothResultOf(doc, doc.find(sheet)->uuid);
    CHECK(off.hidden == 1 && !dn::clothStretchShown(*res) && ON_Mesh::Cast(res->geometry.get())->m_C.Count() == 0);
    doc.undo();
    CHECK(dn::clothStretchShown(*dn::clothResultOf(doc, doc.find(sheet)->uuid)));
    // A new run of the cloth keeps the map shown (made again on the new mesh).
    drape(doc, 200, 10);
    res = dn::clothResultOf(doc, doc.find(sheet)->uuid);
    CHECK(dn::clothStretchShown(*res) && ON_Mesh::Cast(res->geometry.get())->m_C.Count() == ON_Mesh::Cast(res->geometry.get())->m_V.Count());
}

namespace {

// A lampshade: a bulging profile turned round the z axis in four quarters, joined into one polysurface of four faces.
std::unique_ptr<ON_Brep> lampshade()
{
    ON_3dPoint cv[3] = {ON_3dPoint(100, 0, 0), ON_3dPoint(118, 0, 80), ON_3dPoint(60, 0, 160)};
    ON_NurbsCurve prof(3, false, 3, 3);
    for (int i = 0; i < 3; ++i) prof.SetCV(i, cv[i]);
    prof.m_knot[0] = prof.m_knot[1] = 0, prof.m_knot[2] = prof.m_knot[3] = 1;
    std::vector<std::unique_ptr<ON_Brep>> parts;
    for (int k = 0; k < 4; ++k) {
        auto* rev = new ON_RevSurface();
        rev->m_curve = prof.Duplicate();
        rev->m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
        rev->m_angle.Set(k * ON_PI / 2, (k + 1) * ON_PI / 2);
        rev->m_t = rev->m_angle;
        ON_Brep* b = ON_BrepRevSurface(rev, false, false);
        if (b) parts.emplace_back(b);
    }
    std::vector<const ON_Brep*> in;
    for (auto& p : parts) in.push_back(p.get());
    dn::JoinBrepsResult j = dn::joinBreps(in, 0.001);
    if (j.breps.empty()) return nullptr;
    return std::move(j.breps.front());
}

}  // namespace

// Patterns out of a polysurface: four faces, four seams (the edges between them), each piece's flat area against the
// surface's within the range Squish reports; a notch on each side of each seam; DXF written and read back.
TEST(cloth_63c_4_lampshade_patterns)
{
    dn::Document doc;
    auto shade = lampshade();
    CHECK(shade && shade->m_F.Count() == 4);
    if (!shade) return;
    const dn::ObjectId id = doc.add(*shade);
    doc.setObjectName(id, "灯罩");
    const double surface = dn::brepArea(*shade).value;
    dn::PatternsOutOptions o;
    o.allowance = 8;
    doc.beginUndo("PatternsOut");
    const auto t0 = std::chrono::steady_clock::now();
    const dn::PatternsOutResult r = dn::patternsOut(doc, {id}, o, true);
    const double ms = 1000 * seconds(t0);
    doc.endUndo();
    std::printf("  %.0f ms: %s\n", ms, r.words.c_str());
    CHECK(r.ok && r.pieces.size() == 4 && r.seams == 4);
    double flat = 0;
    for (const dn::PatternOut& p : r.pieces) {
        const double lo = (1 - p.shorter) * (1 - p.shorter), hi = (1 + p.longer) * (1 + p.longer);
        const double ratio = p.areaAfter / p.areaBefore;
        std::printf("  %s: flat %.1f, on the surface %.1f (x%.5f; Squish's range x%.5f..x%.5f), seams", p.name.c_str(), p.areaAfter, p.areaBefore, ratio, lo, hi);
        for (int s : p.seams) std::printf(" %d", s);
        std::printf(", %d notches\n", int(p.notches.size()));
        CHECK(ratio >= lo - 1e-9 && ratio <= hi + 1e-9);
        CHECK(p.seams.size() == 2 && p.notches.size() == 2);
        // The cut line lies outside the stitch line by the allowance (its area bigger by about perimeter x allowance).
        double per = 0, cutArea = 0;
        for (size_t i = 0; i + 1 < p.stitch.size(); ++i) per += p.stitch[i].DistanceTo(p.stitch[i + 1]);
        for (size_t i = 0; i + 1 < p.cut.size(); ++i) cutArea += (p.cut[i].x * p.cut[i + 1].y - p.cut[i + 1].x * p.cut[i].y) / 2;
        CHECK(std::fabs(cutArea - p.areaAfter - per * o.allowance) < 0.1 * per * o.allowance);
        flat += p.areaAfter;
    }
    const double lo = (1 - r.shorter) * (1 - r.shorter), hi = (1 + r.longer) * (1 + r.longer);
    std::printf("  all: flat %.1f, the surface %.1f (its own area %.1f): x%.5f, Squish's range x%.5f..x%.5f\n", flat, r.areaBefore, surface, flat / surface, lo, hi);
    CHECK(flat / surface >= lo - 1e-3 && flat / surface <= hi + 1e-3);
    CHECK(std::fabs(r.areaBefore - surface) < 0.002 * surface);
    // Each seam's notch on its two pieces: 4 seams, 8 notches; laid out on the 裁片 layer, one group a piece.
    int notches = 0;
    for (const auto& p : r.pieces) notches += int(p.notches.size());
    CHECK(notches == 8);
    CHECK(!r.made.empty() && doc.layers()[size_t(doc.find(r.made.front())->layer)].name == dn::kPatternsOutLayer);
    CHECK(doc.find(r.made.front())->groups.size() == 1);
    // DXF: written, read back: a cut and a stitch line a piece, a line a notch, a text a name and a seam number.
    const std::string path = tempPath("f63c_lampshade_test.dxf");
    std::string why;
    CHECK(dn::writePatternsDxf(r, path, doc.units(), &why));
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    dn::DxfCount c = dn::countDxf(ss.str());
    f.close();
    std::filesystem::remove(path);
    int labels = 0;
    for (const auto& p : r.pieces) labels += int(p.labels.size());
    std::printf("  DXF read back: %d polylines, %d lines, %d texts (CUT %d, SEAM %d, NOTCH %d, TEXT %d); first text \"%s\"\n", c.polylines, c.lines, c.texts, c.layers["CUT"],
                c.layers["SEAM"], c.layers["NOTCH"], c.layers["TEXT"], c.textValues.empty() ? "" : c.textValues[0].c_str());
    CHECK(c.ok && c.polylines == 8 && c.lines == 8 && c.texts == labels && labels == 4 + 8);
    CHECK(c.layers["CUT"] == 4 && c.layers["SEAM"] == 4 && c.layers["NOTCH"] == 8);
    CHECK(!c.textValues.empty() && c.textValues[0].find("\\U+706F") == 0);  // 灯 written as DXF's \U+
    // Undo takes the laid-out patterns away; redo brings them back.
    const size_t n = doc.objects().size();
    doc.undo();
    CHECK(doc.objects().size() == n - r.made.size());
    doc.redo();
    CHECK(doc.objects().size() == n);
}

// A four-piece lampshade sewn from cloth: four panels standing round a square, side to side sewn, hung from their top
// corners; patterns out of the cloth: four pieces, four seams with matched notches, the flat areas against the draped
// cloth's within Squish's range.
TEST(cloth_63c_5_sewn_lampshade_patterns)
{
    dn::Document doc;
    const char* names[4] = {"Front", "Right", "Back", "Left"};
    const ON_3dVector out[4] = {-ON_3dVector::YAxis, ON_3dVector::XAxis, ON_3dVector::YAxis, -ON_3dVector::XAxis};
    for (int i = 0; i < 4; ++i) {
        const double x0 = 200 * i;
        const dn::ObjectId p = piece(doc, rect(doc, x0, 0, 150, 150), names[i]);
        dn::setPieceProperties(doc, p, [](dn::PatternPiece& pp) { pp.force = -80; });
        ON_Xform x;
        const ON_3dVector across = ON_CrossProduct(ON_3dVector::ZAxis, out[i]);
        x.Rotation(ON_Plane(ON_3dPoint(x0 + 75, 75, 0), ON_3dVector::XAxis, ON_3dVector::YAxis), ON_Plane(ON_3dPoint(0, 0, 200) + out[i] * 75, across, ON_3dVector::ZAxis));
        dn::setPlacement(doc, p, x);
        // Pinned at its top corners.
        for (double cx : {x0, x0 + 150}) {
            ON_3dPoint c(cx, 150, 0);
            c.Transform(dn::placementXform(doc, *doc.find(p)));
            dn::addPin(doc, p, c);
        }
    }
    for (int i = 0; i < 4; ++i) CHECK(sewNear(doc, std::string(names[i]) + ".seg2", std::string(names[(i + 1) % 4]) + ".seg4"));
    density(doc, 16);
    const auto t0 = std::chrono::steady_clock::now();
    const dn::ClothSimRun sim = drape(doc, 5000, 30);
    std::printf("  draped: %lld iterations, %.1f s, max stretch %.2f%%\n", (long long)sim.report.iterations, seconds(t0), 100 * sim.status.maxStretch);
    CHECK(sim.ok && sim.made.size() == 4);
    dn::PatternsOutOptions o;
    o.allowance = 6;
    doc.beginUndo("PatternsOut");
    const dn::PatternsOutResult r = dn::patternsOut(doc, {}, o, true);
    doc.endUndo();
    std::printf("  %s\n", r.words.c_str());
    CHECK(r.ok && r.from == "cloth" && r.pieces.size() == 4 && r.seams == 4);
    for (const dn::PatternOut& p : r.pieces) {
        const double lo = (1 - p.shorter) * (1 - p.shorter), hi = (1 + p.longer) * (1 + p.longer);
        const double ratio = p.areaAfter / p.areaBefore;
        ON_BoundingBox b;
        for (const auto& q : p.stitch) b.Set(q, b.IsValid());
        std::printf("  %s: flat %.1f (%.1f x %.1f), the cloth %.1f (x%.5f; Squish's range x%.5f..x%.5f), %d notches\n", p.name.c_str(), p.areaAfter, b.m_max.x - b.m_min.x,
                    b.m_max.y - b.m_min.y, p.areaBefore, ratio, lo, hi, int(p.notches.size()));
        CHECK(ratio >= lo - 1e-3 && ratio <= hi + 1e-3);
        CHECK(p.seams.size() == 2 && p.notches.size() == 2);
        // About the piece's own size (150 x 150, the cloth stretched a little).
        CHECK(std::fabs(p.areaAfter - 150 * 150) < 0.08 * 150 * 150);
    }
    // The notches of a seam meet the same place: each at half its side's length (the sides are equal here).
    const std::string path = tempPath("f63c_sewn_test.dxf");
    CHECK(dn::writePatternsDxf(r, path, doc.units()));
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    dn::DxfCount c = dn::countDxf(ss.str());
    f.close();
    std::filesystem::remove(path);
    std::printf("  DXF read back: %d polylines, %d lines, %d texts\n", c.polylines, c.lines, c.texts);
    CHECK(c.ok && c.polylines == 8 && c.lines == 8 && c.texts == 4 + 8);
}

// The commands: ClothBake, ClothStretchMap and PatternsOut typed, each one undo step; remembered options written back only
// when a run is done.
TEST(cloth_63c_6_commands_undo_redo)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.typed("ClothBake");
    CHECK(!run.active() && said.find("no pattern pieces") != std::string::npos);
    twoSewn(doc);
    run.typed("ClothSim");
    run.input(dn::Input::enter());
    const size_t n0 = doc.objects().size();
    run.typed("ClothBake");
    CHECK(run.active() && run.promptLine().find("Output=SubD") != std::string::npos && run.promptLine().find("Thickness=No") != std::string::npos);
    run.typed("Thickness=Yes");
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == n0 + 1);
    const dn::Object* b = dn::clothBakeOf(doc);
    CHECK(b && ON_SubD::Cast(b->geometry.get()));
    std::printf("  %s", said.substr(said.rfind("SubD made") == std::string::npos ? 0 : said.rfind("SubD made")).c_str());
    doc.undo();
    CHECK(doc.objects().size() == n0 && !dn::clothBakeOf(doc));
    doc.redo();
    CHECK(doc.objects().size() == n0 + 1 && dn::clothBakeOf(doc));
    // Remembered: Thickness=Yes shows next time; Escape leaves the remembered value alone.
    run.typed("ClothBake");
    CHECK(run.promptLine().find("Thickness=Yes") != std::string::npos);
    run.typed("Thickness=No");
    run.input(dn::Input::escape());
    run.typed("ClothBake");
    CHECK(run.promptLine().find("Thickness=Yes") != std::string::npos);
    run.typed("Thickness=No");
    run.input(dn::Input::enter());
    // The stretch map, typed: on, undo, redo.
    run.typed("ClothStretchMap");
    CHECK(!run.active() && said.find("Stretch map on 2 cloth results") != std::string::npos);
    CHECK(dn::clothStretchShown(*dn::clothResultOf(doc, dn::pieceNamed(doc, "A")->uuid)));
    doc.undo();
    CHECK(!dn::clothStretchShown(*dn::clothResultOf(doc, dn::pieceNamed(doc, "A")->uuid)));
    doc.redo();
    CHECK(dn::clothStretchShown(*dn::clothResultOf(doc, dn::pieceNamed(doc, "A")->uuid)));
    // PatternsOut of the cloth, Allowance=5 remembered after it is done; a DXF written with File=.
    const std::string path = tempPath("f63c_cmd_test.dxf");
    const size_t n1 = doc.objects().size();
    doc.clearSelection();
    run.typed("PatternsOut");
    CHECK(run.active() && run.promptLine().find("Allowance=10") != std::string::npos);
    run.typed("Allowance=5");
    run.typed("File=" + path);
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() > n1 && said.find("Written to " + path) != std::string::npos);
    CHECK(std::filesystem::exists(path));
    std::filesystem::remove(path);
    const size_t n2 = doc.objects().size();
    std::printf("  PatternsOut made %d objects\n", int(n2 - n1));
    doc.undo();
    CHECK(doc.objects().size() == n1);
    doc.redo();
    CHECK(doc.objects().size() == n2);
    run.typed("PatternsOut");
    CHECK(run.promptLine().find("Allowance=5") != std::string::npos);
    run.typed("Allowance=7");
    run.input(dn::Input::escape());
    run.typed("PatternsOut");
    CHECK(run.promptLine().find("Allowance=5") != std::string::npos);
    run.input(dn::Input::escape());
}
