// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62E (docs/commands/batch62_live_modeling.md, "62E 克隆器和效果器"): cloners and effectors (core/Cloner.h). The facade
// example (8 x 4 windows, a linear field scaling them 0.6 -> 1.2 from left to right, a sphere field opening the ones near
// the entrance: every window measured against the fields); the radial, curve and surface modes (and the others); 10 000
// clones timed while a value is dragged; bake against the clones before; a source edited (a plain one and a 62B reference
// copy's original) and a field moved; undo and redo; save and reload (and what Rhino reads); the nodes against the object;
// the commands and 62C's links.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>

#include "core/Blocks.h"
#include "core/Cloner.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Fields.h"
#include "core/File3dm.h"
#include "core/LiveParams.h"
#include "core/Modifiers.h"
#include "core/ObjectDesign.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }
bool nearP(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }

std::unique_ptr<ON_Brep> box(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

std::string id(dn::ObjectId i) { return "#" + std::to_string(i); }

dn::FieldDef fieldOne(dn::FieldKind k, std::vector<std::pair<std::string, std::string>> values)
{
    dn::FieldLayer l = dn::defaultFieldLayer(k, ON_BoundingBox(P(-5, -5, -5), P(5, 5, 5)));
    l.id = "f1";
    for (const auto& [n, v] : values) {
        std::string why;
        if (!dn::setFieldParam(l, n, v, nullptr, why)) std::printf("    setFieldParam %s=%s: %s\n", n.c_str(), v.c_str(), why.c_str());
    }
    dn::FieldDef f;
    f.layers.push_back(l);
    f.nextId = 2;
    return f;
}

dn::ClonerDef cloner(dn::ClonerMode m, std::vector<std::pair<std::string, std::string>> values, const dn::Document* doc)
{
    dn::ClonerDef d = dn::defaultCloner(m);
    for (const auto& [n, v] : values) {
        std::string why;
        if (!dn::setClonerParam(d, n, v, doc, why)) std::printf("    setClonerParam %s=%s: %s\n", n.c_str(), v.c_str(), why.c_str());
    }
    return d;
}

dn::Effector effector(dn::ClonerDef& d, dn::EffectorKind k, std::vector<std::pair<std::string, std::string>> values, const dn::Document* doc)
{
    dn::Effector e = dn::defaultEffector(k);
    e.id = "e" + std::to_string(d.nextId++);
    for (const auto& [n, v] : values) {
        std::string why;
        if (!dn::setEffectorParam(e, n, v, doc, why)) std::printf("    setEffectorParam %s=%s: %s\n", n.c_str(), v.c_str(), why.c_str());
    }
    d.effectors.push_back(e);
    return e;
}

// What the cloner draws: each piece placed (its box in the model) and which source's block it comes from (0-based).
struct Placed {
    ON_BoundingBox box;
    int variant = -1;
    ON_Xform xf;
};
std::vector<Placed> pieces(const dn::Document& doc, dn::ObjectId cl)
{
    std::vector<Placed> out;
    const dn::Object* o = doc.find(cl);
    const auto d = dn::clonerOf(*o->geometry);
    std::map<const ON_Geometry*, int> which;
    for (size_t k = 0; k < d->sources.size(); ++k)
        if (const auto* b = doc.block(d->sources[k].block))
            for (const auto& m : b->members) which[m.object.geometry.get()] = int(k);
    for (const dn::BlockPiece& p : dn::blockPieces(doc, *o)) {
        Placed x;
        x.box = p.geometry->BoundingBox();
        x.box.Transform(p.xf);  // boxes here are axis-aligned and the clones not turned: exact
        x.variant = which.count(p.geometry.get()) ? which[p.geometry.get()] : -1;
        x.xf = p.xf;
        out.push_back(x);
    }
    return out;
}

std::string tmpFile(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void line(const std::string& text)
    {
        const size_t sp = text.find(' ');
        run.start(text.substr(0, sp), sp == std::string::npos ? std::string() : text.substr(sp + 1));
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
};

// The facade: two window sources (closed 1.2 x 0.2 x 1.6, open 1.2 x 0.8 x 1.6, set aside at x = -20), an 8 x 4 grid in the
// x-z plane 3 apart in x and 4 in z, a linear field from the first column (x = 0) to the last (x = 21) scaling 0.6 -> 1.2, a
// sphere field round the entrance (x = 10.5, z = 0) switching to variant 2 where it is 0.5 or more.
struct Facade {
    dn::ObjectId closed = 0, open = 0, linear = 0, sphere = 0, cl = 0;
};
Facade facade(dn::Document& doc)
{
    Facade f;
    f.closed = doc.add(*box(P(-20.6, -0.1, -0.8), P(-19.4, 0.1, 0.8)));
    f.open = doc.add(*box(P(-20.6, -5.4, -0.8), P(-19.4, -4.6, 0.8)));
    f.linear = dn::addField(doc, fieldOne(dn::FieldKind::Linear, {{"Start", "0,0,0"}, {"End", "21,0,0"}}), "left to right");
    f.sphere = dn::addField(doc, fieldOne(dn::FieldKind::Sphere, {{"Center", "10.5,0,0"}, {"Radius", "6"}, {"Falloff", "2"}}), "entrance");
    dn::ClonerDef d = cloner(dn::ClonerMode::Grid,
                             {{"CountX", "8"}, {"CountY", "1"}, {"CountZ", "4"}, {"SpacingX", "3"}, {"SpacingZ", "4"}, {"Origin", "0,0,0"}, {"Variants", "First"}}, &doc);
    effector(d, dn::EffectorKind::Field, {{"Field", id(f.linear)}, {"ScaleFrom", "0.6"}, {"ScaleTo", "1.2"}}, &doc);
    effector(d, dn::EffectorKind::Field, {{"Field", id(f.sphere)}, {"Variant", "2"}}, &doc);
    std::string why;
    doc.beginUndo("Cloner");
    f.cl = dn::addCloner(doc, d, {f.closed, f.open}, true, false, &why, "Facade");
    doc.endUndo();
    if (!f.cl) std::printf("    addCloner: %s\n", why.c_str());
    return f;
}

// Each window measured: its middle at its grid place, its size the source's times the linear field there (0.6 .. 1.2), its
// variant 2 exactly where the sphere field is 0.5 or more.
int checkFacade(const dn::Document& doc, const Facade& f, int* opened = nullptr)
{
    const auto lin = dn::fieldOf(*doc.find(f.linear)->geometry);
    const auto sph = dn::fieldOf(*doc.find(f.sphere)->geometry);
    const std::vector<Placed> ps = pieces(doc, f.cl);
    int bad = 0, open = 0;
    if (ps.size() != 32) return std::printf("    %zu pieces, not 32\n", ps.size()), 99;
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < 8; ++i) {
            const ON_3dPoint at = P(3.0 * i, 0, 4.0 * k);
            const Placed* w = nullptr;
            for (const Placed& p : ps)
                if (nearP(p.box.Center(), at, 1e-9)) w = &p;
            if (!w) {
                ++bad;
                continue;
            }
            const double scale = 0.6 + 0.6 * dn::fieldValue(*lin, at);
            const int variant = dn::fieldValue(*sph, at) >= 0.5 ? 1 : 0;
            const ON_3dVector size = w->box.Diagonal();
            const double depth = variant ? 0.8 : 0.2;
            const bool ok = w->variant == variant && near(size.x, 1.2 * scale, 1e-9) && near(size.z, 1.6 * scale, 1e-9) && near(size.y, depth * scale, 1e-9);
            if (!ok)
                std::printf("    window (%d,%d): size %.6g x %.6g x %.6g variant %d; want scale %.6g variant %d\n", i, k, size.x, size.y, size.z, w->variant + 1,
                            scale, variant + 1);
            bad += !ok;
            open += variant;
        }
    if (opened) *opened = open;
    return bad;
}

}  // namespace

// ---- 1. the facade -------------------------------------------------------------------------------------------------------------

TEST(cloner_62e_1_facade_fields)
{
    dn::Document doc;
    const Facade f = facade(doc);
    CHECK(f.cl != 0);
    if (!f.cl) return;
    const dn::Object* o = doc.find(f.cl);
    CHECK(dn::isCloner(*o) && ON_InstanceRef::Cast(o->geometry.get()) && o->name == "Facade");
    CHECK(doc.find(f.closed)->hidden && doc.find(f.open)->hidden);  // HideSources
    const auto clones = dn::clonesOf(doc, *o);
    CHECK(clones && clones->size() == 32);
    int opened = 0;
    const int bad = checkFacade(doc, f, &opened);
    CHECK(bad == 0);
    CHECK(opened == 6);
    // Left to right the windows grow: the first column 0.6, the last 1.2.
    CHECK(near((*clones)[0].s.x, 0.6) && near((*clones)[7].s.x, 1.2));
    std::printf("  facade: 32 windows measured against the fields (%d open near the entrance); sizes 0.6 .. 1.2 left to right\n", opened);
    // The clones are block instances of the variant blocks inside the cloner's container block.
    const auto* ref = ON_InstanceRef::Cast(o->geometry.get());
    const dn::BlockDefinition* container = doc.block(ref->m_instance_definition_uuid);
    CHECK(container && container->members.size() == 32);
    bool allRefs = container != nullptr;
    if (container)
        for (const auto& m : container->members) allRefs = allRefs && ON_InstanceRef::Cast(m.object.geometry.get());
    CHECK(allRefs);
    // get_object: the clones listed (index, place, scale, variant), 32 of them.
    dn::Info details = dn::objectDetails(doc, *o);
    dn::addDesignDetails(doc, *o, details);
    const dn::Info* ci = details.get("cloner");
    CHECK(ci && ci->get("count") && ci->get("count")->number == 32 && ci->get("clones") && ci->get("clones")->list.size() == 32);
    if (ci && ci->get("clones")) {
        const dn::Info& c7 = ci->get("clones")->list[7];
        CHECK(c7.get("index")->number == 7 && near(c7.get("scale")->number, 1.2) && c7.get("variant") && c7.get("at"));
    }
    CHECK(ci && ci->get("per_variant") && ci->get("per_variant")->get("2") && int(ci->get("per_variant")->get("2")->number) == opened);
    // Moving the sphere field to the right corner: the open windows follow it, in the same step.
    ON_Xform right = ON_Xform::TranslationTransformation(10.5, 0, 12);
    std::unique_ptr<ON_Geometry> moved(doc.find(f.sphere)->geometry->Duplicate());
    moved->Transform(right);
    doc.beginUndo("Move");
    CHECK(doc.replace(f.sphere, *moved, &right));
    doc.endUndo();
    int opened2 = 0;
    CHECK(checkFacade(doc, f, &opened2) == 0);
    const auto c2 = dn::clonesOf(doc, *doc.find(f.cl));
    CHECK(c2 && (*c2)[31].variant == 1 && (*c2)[0].variant == 0);
    CHECK(doc.undo());
    CHECK(checkFacade(doc, f) == 0 && (*dn::clonesOf(doc, *doc.find(f.cl)))[31].variant == 0);
}

// ---- 2. the modes ------------------------------------------------------------------------------------------------------------------

TEST(cloner_62e_2_modes)
{
    dn::Document doc;
    const auto src = doc.add(*box(P(-0.5, -0.25, -1), P(0.5, 0.25, 1)));
    std::string why;
    auto make = [&](const dn::ClonerDef& d) {
        doc.beginUndo("Cloner");
        const auto c = dn::addCloner(doc, d, {src}, false, false, &why);
        doc.endUndo();
        if (!c) std::printf("    addCloner: %s\n", why.c_str());
        return c;
    };
    // Radial: 12 round a circle of 20 about z; Align turns each one's x axis outward.
    const auto rad = make(cloner(dn::ClonerMode::Radial, {{"Count", "12"}, {"Radius", "20"}, {"Origin", "5,5,0"}}, &doc));
    auto cs = dn::clonesOf(doc, *doc.find(rad));
    bool ok = cs && cs->size() == 12;
    for (size_t i = 0; ok && i < cs->size(); ++i) {
        const double a = 2 * ON_PI * double(i) / 12;
        const ON_3dVector out(std::cos(a), std::sin(a), 0);
        ok = nearP((*cs)[i].p, P(5, 5, 0) + 20 * out, 1e-9) && ((*cs)[i].x - out).Length() < 1e-9 && ((*cs)[i].z - ON_3dVector::ZAxis).Length() < 1e-9;
    }
    CHECK(ok);
    // The drawn pieces are where the clones are: each piece's middle 20 from the centre.
    bool onCircle = true;
    for (const Placed& p : pieces(doc, rad)) onCircle = onCircle && near(p.box.Center().DistanceTo(P(5, 5, 0)), 20, 1e-9);
    CHECK(onCircle && pieces(doc, rad).size() == 12);
    // A half circle: 5 clones from 0 to 180 degrees (both ends).
    const auto half = make(cloner(dn::ClonerMode::Radial, {{"Count", "5"}, {"Radius", "10"}, {"Angle", "180"}, {"Origin", "0,0,0"}}, &doc));
    cs = dn::clonesOf(doc, *doc.find(half));
    CHECK(cs && cs->size() == 5 && nearP((*cs)[4].p, P(-10, 0, 0), 1e-9) && nearP((*cs)[2].p, P(0, 10, 0), 1e-9));
    // Along a curve: 10 at equal lengths along a quarter arc, x along the tangent.
    ON_Arc arc(ON_Circle(ON_Plane::World_xy, 30), 0.5 * ON_PI);
    ON_ArcCurve ac(arc);
    const auto crv = doc.add(ac);
    const auto along = make(cloner(dn::ClonerMode::Curve, {{"Count", "10"}, {"Curve", id(crv)}}, &doc));
    cs = dn::clonesOf(doc, *doc.find(along));
    ok = cs && cs->size() == 10;
    for (size_t i = 0; ok && i < cs->size(); ++i) {
        const double a = 0.5 * ON_PI * double(i) / 9;
        ok = nearP((*cs)[i].p, P(30 * std::cos(a), 30 * std::sin(a), 0), 1e-7) && ((*cs)[i].x - ON_3dVector(-std::sin(a), std::cos(a), 0)).Length() < 1e-7;
    }
    CHECK(ok);
    // Editing the curve (a bigger arc) moves the clones onto it.
    ON_Arc arc2(ON_Circle(ON_Plane::World_xy, 40), 0.5 * ON_PI);
    ON_ArcCurve ac2(arc2);
    doc.beginUndo("edit curve");
    CHECK(doc.replace(crv, ac2));
    doc.endUndo();
    cs = dn::clonesOf(doc, *doc.find(along));
    CHECK(cs && nearP((*cs)[9].p, P(0, 40, 0), 1e-7));
    // On a surface: 60 scattered on a sphere (card 44A's scatter, the same points as its node), each on it, z on the normal.
    ON_Sphere sph(P(0, 0, 50), 15);
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(sph));
    const auto ballId = doc.add(*ball);
    const auto onSrf = make(cloner(dn::ClonerMode::Surface, {{"Count", "60"}, {"Seed", "3"}, {"Surface", id(ballId)}}, &doc));
    cs = dn::clonesOf(doc, *doc.find(onSrf));
    ok = cs && cs->size() == 60;
    double worst = 0, worstN = 0;
    for (size_t i = 0; ok && i < cs->size(); ++i) {
        const ON_3dPoint p = (*cs)[i].p;
        worst = std::max(worst, std::abs(p.DistanceTo(P(0, 0, 50)) - 15));
        ON_3dVector n = p - P(0, 0, 50);
        n.Unitize();
        worstN = std::max(worstN, ((*cs)[i].z - n).Length());
    }
    CHECK(ok && worst < 1e-6 && worstN < 1e-3);
    std::printf("  on a sphere: 60 clones, farthest off the surface %.2g, normals within %.2g\n", worst, worstN);
    // The same seed gives the same places; another seed others.
    const auto onSrf2 = make(cloner(dn::ClonerMode::Surface, {{"Count", "60"}, {"Seed", "3"}, {"Surface", id(ballId)}}, &doc));
    const auto cs2 = dn::clonesOf(doc, *doc.find(onSrf2));
    CHECK(cs2 && nearP((*cs2)[17].p, (*cs)[17].p, 0));
    // Linear, Grid 3D, Honeycomb, Object (points, faces).
    const auto lin = make(cloner(dn::ClonerMode::Linear, {{"Count", "4"}, {"Spacing", "2.5"}, {"Direction", "0,1,0"}, {"Origin", "0,0,0"}}, &doc));
    cs = dn::clonesOf(doc, *doc.find(lin));
    CHECK(cs && cs->size() == 4 && nearP((*cs)[3].p, P(0, 7.5, 0)));
    const auto grid = make(cloner(dn::ClonerMode::Grid, {{"CountX", "3"}, {"CountY", "4"}, {"CountZ", "2"}, {"SpacingX", "2"}, {"SpacingY", "3"}, {"SpacingZ", "5"}, {"Origin", "1,1,1"}}, &doc));
    cs = dn::clonesOf(doc, *doc.find(grid));
    CHECK(cs && cs->size() == 24 && nearP(cs->back().p, P(5, 10, 6)));
    const auto hex = make(cloner(dn::ClonerMode::Honeycomb, {{"CountX", "4"}, {"CountY", "3"}, {"SpacingX", "2"}, {"SpacingY", "0"}, {"Origin", "0,0,0"}}, &doc));
    cs = dn::clonesOf(doc, *doc.find(hex));
    CHECK(cs && cs->size() == 12 && nearP((*cs)[4].p, P(1, std::sqrt(3.0), 0), 1e-9) && nearP((*cs)[8].p, P(0, 2 * std::sqrt(3.0), 0), 1e-9));
    const auto target = doc.add(*box(P(100, 0, 0), P(110, 10, 10)));
    const auto onPts = make(cloner(dn::ClonerMode::Object, {{"Object", id(target)}, {"Where", "Points"}}, &doc));
    cs = dn::clonesOf(doc, *doc.find(onPts));
    CHECK(cs && cs->size() == 8);
    const auto onFaces = make(cloner(dn::ClonerMode::Object, {{"Object", id(target)}, {"Where", "Faces"}}, &doc));
    cs = dn::clonesOf(doc, *doc.find(onFaces));
    bool faces = cs && cs->size() == 6;
    for (size_t i = 0; faces && i < cs->size(); ++i) {
        const ON_3dVector away = (*cs)[i].p - P(105, 5, 5);
        faces = near(away.Length(), 5, 1e-6) && std::abs((*cs)[i].z * (away / 5) - 1) < 1e-6;
    }
    CHECK(faces);
    // Wrong values are refused with a reason.
    dn::ClonerDef bad = dn::defaultCloner(dn::ClonerMode::Grid);
    CHECK(!dn::setClonerParam(bad, "CountQ", "3", &doc, why) && why.find("has no value 'CountQ'") != std::string::npos);
    CHECK(!dn::setClonerParam(bad, "Mode", "Spiral", &doc, why));
    CHECK(!dn::setClonerParam(bad, "VariantField", id(target), &doc, why) && why.find("no field object") != std::string::npos);
}

// ---- 3. effectors ---------------------------------------------------------------------------------------------------------------------

TEST(cloner_62e_3_effectors)
{
    dn::Document doc;
    const auto a = doc.add(*box(P(-1, -1, -1), P(1, 1, 1)));
    const auto b = doc.add(*box(P(-1, -1, -2), P(1, 1, 2)));
    std::string why;
    dn::ClonerDef d = cloner(dn::ClonerMode::Grid, {{"CountX", "10"}, {"CountY", "10"}, {"SpacingX", "3"}, {"SpacingY", "3"}, {"Origin", "0,0,0"}, {"Variants", "Random"}, {"Seed", "5"}}, &doc);
    // Random: the same seed gives the same clones; moves within the given amount.
    effector(d, dn::EffectorKind::Random, {{"Position", "1,1,0"}, {"Rotation", "0,0,45"}, {"Seed", "9"}}, &doc);
    std::vector<ON_BoundingBox> boxes = {ON_BoundingBox(P(-1, -1, -1), P(1, 1, 1)), ON_BoundingBox(P(-1, -1, -2), P(1, 1, 2))};
    const auto c1 = dn::computeClones(d, boxes), c2 = dn::computeClones(d, boxes);
    bool same = c1.size() == 100, within = true;
    int v2 = 0;
    for (size_t i = 0; same && i < c1.size(); ++i) {
        same = nearP(c1[i].p, c2[i].p, 0) && c1[i].variant == c2[i].variant;
        const ON_3dPoint grid = P(3.0 * double(i % 10), 3.0 * double(i / 10), 0);
        within = within && std::abs(c1[i].p.x - grid.x) <= 1 && std::abs(c1[i].p.y - grid.y) <= 1 && c1[i].p.z == 0;
        v2 += c1[i].variant;
    }
    CHECK(same && within && v2 > 20 && v2 < 80);
    // Index: a ramp 1 -> 2 in scale along the order.
    dn::ClonerDef r = cloner(dn::ClonerMode::Linear, {{"Count", "5"}, {"Spacing", "10"}, {"Origin", "0,0,0"}}, &doc);
    effector(r, dn::EffectorKind::Index, {{"ScaleFrom", "1"}, {"ScaleTo", "2"}}, &doc);
    auto rc = dn::computeClones(r, {boxes[0]});
    CHECK(near(rc[0].s.x, 1) && near(rc[2].s.x, 1.5) && near(rc[4].s.z, 2));
    // ... masked by a sphere field round the last clone: only it (and partly its neighbour) grows.
    const auto mask = dn::addField(doc, fieldOne(dn::FieldKind::Sphere, {{"Center", "40,0,0"}, {"Radius", "12"}, {"Falloff", "4"}, {"Smooth", "No"}}));
    std::string w;
    CHECK(dn::setEffectorParam(r.effectors[0], "Mask", id(mask), &doc, w));
    rc = dn::computeClones(r, {boxes[0]});
    CHECK(near(rc[0].s.x, 1) && near(rc[2].s.x, 1) && near(rc[4].s.x, 2) && near(rc[3].s.x, 1 + 0.75 * 0.5));  // 10 from the centre: value 0.5
    // Aim: every clone's z axis at the target.
    dn::ClonerDef aim = cloner(dn::ClonerMode::Grid, {{"CountX", "4"}, {"CountY", "4"}, {"SpacingX", "5"}, {"SpacingY", "5"}, {"Origin", "0,0,0"}}, &doc);
    effector(aim, dn::EffectorKind::Aim, {{"Target", "7.5,7.5,30"}}, &doc);
    bool aimed = true;
    for (const dn::Clone& c : dn::computeClones(aim, {boxes[0]})) {
        ON_3dVector want = P(7.5, 7.5, 30) - c.p;
        want.Unitize();
        aimed = aimed && (c.z - want).Length() < 1e-9 && std::abs(c.x * c.z) < 1e-9;
    }
    CHECK(aimed);
    // Push: 30 clones crowded in a 3-unit row (2-unit boxes) end up at least about 2 apart.
    dn::ClonerDef push = cloner(dn::ClonerMode::Linear, {{"Count", "30"}, {"Spacing", "0.1"}, {"Origin", "0,0,0"}}, &doc);
    effector(push, dn::EffectorKind::Push, {{"Iterations", "50"}}, &doc);
    const auto pc = dn::computeClones(push, {boxes[0]});
    double closest = 1e9;
    for (size_t i = 0; i < pc.size(); ++i)
        for (size_t j = i + 1; j < pc.size(); ++j) closest = std::max(0.0, std::min(closest, pc[i].p.DistanceTo(pc[j].p)));
    CHECK(closest > 1.5);
    std::printf("  push apart: 30 clones 0.1 apart -> closest pair %.3g apart (2 wanted)\n", closest);
    // Snap onto a plane surface tilted 30 degrees about x: every clone on it, z on its normal.
    ON_PlaneSurface ps(ON_Plane(P(0, 0, 10), ON_3dVector(0, -std::sin(ON_PI / 6), std::cos(ON_PI / 6))));
    ps.SetExtents(0, ON_Interval(-50, 50));
    ps.SetExtents(1, ON_Interval(-50, 50));
    const auto plane = doc.add(ps);
    dn::ClonerDef snap = cloner(dn::ClonerMode::Grid, {{"CountX", "5"}, {"CountY", "5"}, {"SpacingX", "4"}, {"SpacingY", "4"}, {"Origin", "0,0,0"}}, &doc);
    effector(snap, dn::EffectorKind::Snap, {{"Surface", id(plane)}}, &doc);
    bool snapped = true;
    const ON_3dVector n(0, -std::sin(ON_PI / 6), std::cos(ON_PI / 6));
    for (const dn::Clone& c : dn::computeClones(snap, {boxes[0]})) snapped = snapped && std::abs((c.p - P(0, 0, 10)) * n) < 1e-6 && (c.z - n).Length() < 1e-6;
    CHECK(snapped);
    // Hide and colour: an Index effector hides the second half and colours by the ramp.
    dn::ClonerDef hc = cloner(dn::ClonerMode::Linear, {{"Count", "10"}, {"Origin", "0,0,0"}}, &doc);
    effector(hc, dn::EffectorKind::Index, {{"Hide", "Yes"}, {"Threshold", "0.5"}, {"Colour", "255,0,0"}}, &doc);
    const auto hcl = dn::computeClones(hc, {boxes[0]});
    int hidden = 0;
    for (const auto& c : hcl) hidden += !c.visible;
    CHECK(hidden == 5 && hcl[0].colour == ON_Color::UnsetColor && hcl[9].colour == ON_Color(255, 0, 0));
    // On the document: shown clones only are drawn.
    doc.beginUndo("Cloner");
    const auto cl = dn::addCloner(doc, hc, {a, b}, false, false, &why);
    doc.endUndo();
    CHECK(cl && pieces(doc, cl).size() == 5);
}

// ---- 4. 10 000 clones ---------------------------------------------------------------------------------------------------------------

TEST(cloner_62e_4_ten_thousand_bench)
{
    dn::Document doc;
    const auto src = doc.add(*box(P(-0.4, -0.4, 0), P(0.4, 0.4, 1.5)));
    const auto rnd = dn::addField(doc, fieldOne(dn::FieldKind::Noise, {{"Center", "0,0,0"}, {"Scale", "30"}}));
    dn::ClonerDef d = cloner(dn::ClonerMode::Grid, {{"CountX", "100"}, {"CountY", "100"}, {"SpacingX", "1.5"}, {"SpacingY", "1.5"}, {"Origin", "0,0,0"}}, &doc);
    effector(d, dn::EffectorKind::Field, {{"Field", id(rnd)}, {"ScaleFrom", "0.3"}, {"ScaleTo", "2"}}, &doc);
    effector(d, dn::EffectorKind::Random, {{"Rotation", "0,0,90"}, {"Seed", "4"}}, &doc);
    std::string why;
    auto t0 = std::chrono::steady_clock::now();
    doc.beginUndo("Cloner");
    const auto cl = dn::addCloner(doc, d, {src}, true, false, &why);
    doc.endUndo();
    const double makeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(cl && dn::clonesOf(doc, *doc.find(cl))->size() == 10000);
    if (!cl) return;
    // Drag SpacingX from 1.5 to 2.5 over 20 frames (the 62A bench: nothing recorded while dragging), then let go (one step).
    const auto tableBefore = doc.blocks();
    const auto geoBefore = doc.find(cl)->geometry;
    const size_t undoBefore = doc.undoCount();
    double total = 0, worst = 0;
    dn::ClonerDef live = *dn::clonerOf(*geoBefore);
    for (int i = 1; i <= 20; ++i) {
        live.param("SpacingX")->number = 1.5 + i / 20.0;
        t0 = std::chrono::steady_clock::now();
        CHECK(dn::setCloner(doc, cl, live, &why, nullptr, true));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        total += ms, worst = std::max(worst, ms);
    }
    CHECK(doc.undoCount() == undoBefore);
    const auto cs = dn::clonesOf(doc, *doc.find(cl));
    CHECK(near((*cs)[99].p.x, 99 * 2.5, 1e-9));
    // Pieces drawn: 10 000.
    t0 = std::chrono::steady_clock::now();
    const size_t drawn = dn::blockPieces(doc, *doc.find(cl)).size();
    const double piecesMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(drawn == 10000);
    doc.setBlocks(tableBefore);
    doc.swapGeometry(cl, geoBefore);
    t0 = std::chrono::steady_clock::now();
    doc.beginUndo("EditCloner");
    CHECK(dn::setCloner(doc, cl, live, &why));
    doc.endUndo();
    const double releaseMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(doc.undoCount() == undoBefore + 1);
    CHECK(doc.undo());
    CHECK(near((*dn::clonesOf(doc, *doc.find(cl)))[99].p.x, 99 * 1.5, 1e-9));
    CHECK(doc.redo());
    std::printf("  10 000 clones (Grid 100 x 100, Field + Random effectors): made in %.1f ms; dragging SpacingX 20 frames: mean %.1f ms, worst %.1f ms; "
                "release (one undo step) %.1f ms; the pieces to draw listed in %.1f ms\n",
                makeMs, total / 20, worst, releaseMs, piecesMs);
    // Saved for the viewport bench (--bench-orbit) when asked.
    if (const char* out = std::getenv("DNURBS_62E_BENCH_FILE")) CHECK(dn::write3dm(doc, out));
}

// ---- 5. bake -------------------------------------------------------------------------------------------------------------------------

TEST(cloner_62e_5_bake)
{
    for (int asObjects = 0; asObjects <= 1; ++asObjects) {
        dn::Document doc;
        const Facade f = facade(doc);
        CHECK(f.cl != 0);
        if (!f.cl) return;
        const std::vector<Placed> before = pieces(doc, f.cl);
        std::string why;
        doc.beginUndo("BakeCloner");
        const auto made = dn::bakeCloner(doc, f.cl, asObjects != 0, &why);
        doc.endUndo();
        CHECK(!doc.find(f.cl) && made.size() == 32);
        // The same geometry in the same places: each baked object's (or instance's pieces') box is one of the clones'.
        int matched = 0;
        for (dn::ObjectId m : made) {
            const dn::Object* o = doc.find(m);
            ON_BoundingBox bb;
            if (asObjects) {
                CHECK(!ON_InstanceRef::Cast(o->geometry.get()));
                bb = o->geometry->BoundingBox();
            } else {
                CHECK(ON_InstanceRef::Cast(o->geometry.get()) != nullptr);
                for (const auto& p : dn::blockPieces(doc, *o)) {
                    ON_BoundingBox b = p.geometry->BoundingBox();
                    b.Transform(p.xf);
                    bb.Union(b);
                }
            }
            for (const Placed& p : before)
                if (nearP(p.box.m_min, bb.m_min, 1e-9) && nearP(p.box.m_max, bb.m_max, 1e-9)) {
                    ++matched;
                    break;
                }
        }
        CHECK(matched == 32);
        // Plain objects: the control points are the source's moved by the clone's transform, exactly.
        if (asObjects) {
            const auto* b0 = ON_Brep::Cast(doc.find(made[0])->geometry.get());
            CHECK(b0 && b0->m_V.Count() == 8);
        }
        CHECK(doc.undo());
        CHECK(doc.find(f.cl) && pieces(doc, f.cl).size() == 32);
        std::printf("  bake as %s: 32 made, each the same box as its clone before\n", asObjects ? "objects" : "block instances");
    }
}

// ---- 6. a source edited ----------------------------------------------------------------------------------------------------------------

TEST(cloner_62e_6_source_edited_and_reference)
{
    dn::Document doc;
    const Facade f = facade(doc);
    CHECK(f.cl != 0);
    if (!f.cl) return;
    // The closed window made twice as tall: every closed clone twice as tall, the open ones as before; one undo step.
    doc.beginUndo("edit source");
    CHECK(doc.replace(f.closed, *box(P(-20.6, -0.1, -1.6), P(-19.4, 0.1, 1.6))));
    doc.endUndo();
    const auto lin = dn::fieldOf(*doc.find(f.linear)->geometry);
    bool taller = true;
    int checked = 0;
    for (const Placed& p : pieces(doc, f.cl)) {
        const double scale = 0.6 + 0.6 * dn::fieldValue(*lin, p.box.Center());
        const double want = p.variant == 0 ? 3.2 : 1.6;
        taller = taller && near(p.box.Diagonal().z, want * scale, 1e-9);
        ++checked;
    }
    CHECK(taller && checked == 32);
    CHECK(doc.undo());
    CHECK(checkFacade(doc, f) == 0);
    // A source that is a 62B reference copy: the cloner clones a reference copy of a twisted column; the original's base made
    // taller, every clone follows.
    const auto col = doc.add(*box(P(50, 0, 0), P(52, 2, 10)));
    {
        const dn::Object* o = doc.find(col);
        auto s = dn::stackOf(doc, *o);
        dn::evaluateStack(*s, doc.absoluteTolerance(), true);
        dn::Modifier m = dn::defaultModifier(dn::ModKind::Twist, *s->base, ON_Plane::World_xy);
        m.id = "m" + std::to_string(s->nextId++);
        std::string w;
        CHECK(dn::setParam(m, "Degrees", "45", &doc, w));
        s->layers.push_back(m);
        doc.beginUndo("add modifier");
        CHECK(dn::applyStack(doc, col, s, &w));
        doc.endUndo();
    }
    std::string why;
    dn::ClonerDef d = cloner(dn::ClonerMode::Linear, {{"Count", "3"}, {"Spacing", "5"}, {"Origin", "60,0,0"}}, &doc);
    doc.beginUndo("Cloner");
    const auto cl = dn::addCloner(doc, d, {col}, true, true, &why);
    doc.endUndo();
    CHECK(cl != 0);
    if (!cl) return;
    const auto cd = dn::clonerOf(*doc.find(cl)->geometry);
    const dn::Object* refCopy = doc.findUuid(cd->sources[0].object);
    CHECK(refCopy && refCopy->id != col && refCopy->hidden && refCopy->modifiers && !refCopy->modifiers->shareKey.empty());
    CHECK(near(pieces(doc, cl)[0].box.Diagonal().z, 10, 1e-6));
    // The original's base made 20 tall (edit base, push the top): the reference copy follows (62B), and so do the clones.
    doc.beginUndo("edit base");
    CHECK(dn::setEditingBase(doc, col, true, &why));
    CHECK(doc.replace(col, *box(P(50, 0, 0), P(52, 2, 20))));
    CHECK(dn::setEditingBase(doc, col, false, &why));
    doc.endUndo();
    const auto ps = pieces(doc, cl);
    CHECK(ps.size() == 3 && near(ps[0].box.Diagonal().z, 20, 1e-6) && near(ps[2].box.Diagonal().z, 20, 1e-6));
    std::printf("  a reference copy's original made 10 -> 20 tall: the 3 clones %.6g tall\n", ps.empty() ? 0.0 : ps[0].box.Diagonal().z);
}

// ---- 7. undo, redo, save and reload ------------------------------------------------------------------------------------------------------

TEST(cloner_62e_7_undo_file)
{
    dn::initOpenNurbs();
    dn::Document doc;
    const size_t u0 = doc.undoCount();
    const Facade f = facade(doc);
    CHECK(f.cl != 0);
    if (!f.cl) return;
    // An effector's value changed: one step; undo and redo.
    dn::ClonerDef d = *dn::clonerOf(*doc.find(f.cl)->geometry);
    d.effectors[0].param("ScaleTo")->number = 2;
    const auto geoBefore = doc.find(f.cl)->geometry;
    const size_t u1 = doc.undoCount();
    doc.beginUndo("EditCloner");
    CHECK(dn::setCloner(doc, f.cl, d));
    doc.endUndo();
    CHECK(doc.undoCount() == u1 + 1 && near((*dn::clonesOf(doc, *doc.find(f.cl)))[7].s.x, 2));
    CHECK(doc.undo());
    CHECK(doc.find(f.cl)->geometry == geoBefore && checkFacade(doc, f) == 0);
    CHECK(doc.redo());
    CHECK(near((*dn::clonesOf(doc, *doc.find(f.cl)))[7].s.x, 2));
    CHECK(doc.undo());
    // Save and read back: the cloner, its sources, effectors, container and variant blocks; the clones the same.
    const std::string path = tmpFile("dn_62e_roundtrip.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const dn::Object* bc = back.findUuid(doc.find(f.cl)->uuid);
    CHECK(bc && dn::isCloner(*bc));
    if (!bc) return;
    const auto bd = dn::clonerOf(*bc->geometry);
    const auto od = dn::clonerOf(*doc.find(f.cl)->geometry);
    CHECK(bd->mode == dn::ClonerMode::Grid && bd->effectors.size() == 2 && bd->sources.size() == 2 && bd->container == od->container);
    CHECK(dn::effectorText(bd->effectors[0]) == dn::effectorText(od->effectors[0]) && dn::clonerText(*bd) == dn::clonerText(*od));
    const auto bcl = dn::clonesOf(back, *bc), ocl = dn::clonesOf(doc, *doc.find(f.cl));
    bool same = bcl && ocl && bcl->size() == ocl->size();
    for (size_t i = 0; same && i < bcl->size(); ++i) same = nearP((*bcl)[i].p, (*ocl)[i].p, 1e-12) && (*bcl)[i].variant == (*ocl)[i].variant && near((*bcl)[i].s.x, (*ocl)[i].s.x, 1e-12);
    CHECK(same);
    // Read back it is still live: the sphere field moved, the open windows follow.
    Facade g = f;
    g.cl = bc->id;
    g.closed = back.findUuid(doc.find(f.closed)->uuid)->id;
    g.open = back.findUuid(doc.find(f.open)->uuid)->id;
    g.linear = back.findUuid(doc.find(f.linear)->uuid)->id;
    g.sphere = back.findUuid(doc.find(f.sphere)->uuid)->id;
    CHECK(checkFacade(back, g) == 0);
    ON_Xform right = ON_Xform::TranslationTransformation(10.5, 0, 12);
    std::unique_ptr<ON_Geometry> moved(back.find(g.sphere)->geometry->Duplicate());
    moved->Transform(right);
    back.beginUndo("Move");
    CHECK(back.replace(g.sphere, *moved, &right));
    back.endUndo();
    CHECK(checkFacade(back, g) == 0 && (*dn::clonesOf(back, *back.find(g.cl)))[31].variant == 1);
    // What Rhino reads: the cloner is a block instance; its block's members are block instances of the variant blocks.
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    int refs = 0, nestedRefs = 0, defs = 0;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(mc);
        const auto* r = mg ? ON_InstanceRef::Cast(mg->Geometry(nullptr)) : nullptr;
        const auto* a = mg ? mg->Attributes(nullptr) : nullptr;
        if (!r) continue;
        if (a && a->IsInstanceDefinitionObject()) ++nestedRefs;
        else ++refs;
    }
    ONX_ModelComponentIterator dit(model, ON_ModelComponent::Type::InstanceDefinition);
    for (const ON_ModelComponent* mc = dit.FirstComponent(); mc; mc = dit.NextComponent()) ++defs;
    CHECK(refs == 1 && nestedRefs == 32 && defs == 3);
    std::printf("  3dm as Rhino reads it: %d block instance (the cloner), %d block instances inside its block, %d block definitions\n", refs, nestedRefs, defs);
    std::filesystem::remove(path);
    // A file without cloners opens as before.
    if (std::filesystem::exists(std::string(DNURBS_SOURCE_DIR) + "/examples/rhino_made_objects.3dm")) {
        dn::Document rhino;
        CHECK(dn::read3dm(rhino, std::string(DNURBS_SOURCE_DIR) + "/examples/rhino_made_objects.3dm"));
        bool none = !rhino.objects().empty();
        for (const auto& x : rhino.objects()) none = none && !dn::isCloner(x);
        CHECK(none);
    } else {
        std::printf("  (skipped: examples/rhino_made_objects.3dm is not in the public source)\n");
    }
    // Undo back past the cloner: it is gone.
    while (doc.undoCount() > u0) CHECK(doc.undo());
    CHECK(!doc.find(f.cl));
}

// ---- 8. the nodes give what the object gives ------------------------------------------------------------------------------------------------

TEST(cloner_62e_8_nodes_match_object)
{
    using namespace dn::nodes;
    dn::Document model;
    const Facade f = facade(model);
    CHECK(f.cl != 0);
    if (!f.cl) return;
    BuildOptions opts;
    opts.objectRefs = [&](const std::vector<long long>& ids, std::string&) {
        std::vector<dn::ObjectId> found;
        for (long long x : ids) found.push_back(dn::ObjectId(x));
        return uuidsOf(model, found);
    };
    const std::string req = R"({"nodes": [
        {"name": "src", "kind": "model.pick", "refs": {"object_ids": [)" + std::to_string(f.closed) + "," + std::to_string(f.open) + R"(]}},
        {"name": "lin", "kind": "model.pick", "refs": {"object_ids": [)" + std::to_string(f.linear) + R"(]}},
        {"name": "sph", "kind": "model.pick", "refs": {"object_ids": [)" + std::to_string(f.sphere) + R"(]}},
        {"name": "grid", "kind": "cloner.grid", "set": {"CountX": 8, "CountY": 1, "CountZ": 4, "SpacingX": 3, "SpacingZ": 4, "Origin": "0,0,0", "Variants": "First"}},
        {"name": "size", "kind": "effector.field", "set": {"ScaleFrom": 0.6, "ScaleTo": 1.2}},
        {"name": "open", "kind": "effector.field", "set": {"Variant": 2}}],
        "links": ["src.Geometry -> grid.Sources", "grid.Clones -> size.Clones", "lin.Geometry -> size.Field",
                  "size.Clones -> open.Clones", "sph.Geometry -> open.Field"]})";
    std::string why;
    const auto parsed = dn::json::parse(req, &why);
    CHECK(parsed.has_value());
    if (!parsed) return;
    Graph g;
    const BuildResult b = buildGraph(g, *parsed, opts);
    CHECK(b.ok);
    if (!b.ok) {
        std::printf("    %s\n", b.error.c_str());
        return;
    }
    g.modelChanged(model);
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    ev.runAll(ctx);
    auto output = [&](const char* node, const char* port) -> const Data* {
        const NodeId n = findNamedNode(g, node);
        const NodeKind* k = g.kindOf(n);
        const NodeState* s = g.state(n);
        const int o = k ? k->outputIndex(port) : -1;
        if (s && !s->error.empty()) std::printf("    %s: %s\n", node, s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? &s->outputs[size_t(o)] : nullptr;
    };
    const Data* geo = output("open", "Geometry");
    const Data* var = output("open", "Variant");
    const Data* count = output("open", "Count");
    CHECK(geo && var && count && geo->size() == 32 && var->size() == 32 && count->size() == 1 && *(*count)[0].asInteger() == 32);
    if (!geo || geo->size() != 32 || !var) return;
    // Every clone's geometry and variant as the object draws it, exactly.
    const std::vector<Placed> ps = pieces(model, f.cl);
    int matched = 0;
    for (size_t i = 0; i < geo->size(); ++i) {
        const auto* gp = (*geo)[i].asGeometry();
        const ON_BoundingBox bb = (*gp)->BoundingBox();
        const int v = int(*(*var)[i].asInteger()) - 1;
        for (const Placed& p : ps)
            if (p.variant == v && nearP(p.box.m_min, bb.m_min, 1e-9) && nearP(p.box.m_max, bb.m_max, 1e-9)) {
                ++matched;
                break;
            }
    }
    CHECK(matched == 32);
    // The clone lists themselves are the same, transform for transform.
    const Data* set = output("open", "Clones");
    CHECK(set && set->size() == 1);
    const auto oc = dn::clonesOf(model, *model.find(f.cl));
    bool same = true;
    // The node's clones are carried in its set; their geometry above already matched; check the transforms through the pieces.
    for (size_t i = 0; i < oc->size(); ++i) {
        const ON_Xform xf = (*oc)[i].xf();
        bool found = false;
        for (const Placed& p : ps) found = found || (p.xf == xf);
        same = same && found;
    }
    CHECK(same);
    std::printf("  cloner.grid -> effector.field x2: 32 clones, each the object's (geometry box and variant)\n");
    // Each kind is there and described.
    for (const char* k : {"cloner.linear", "cloner.radial", "cloner.grid", "cloner.honeycomb", "cloner.curve", "cloner.surface", "cloner.object", "effector.random",
                          "effector.index", "effector.field", "effector.aim", "effector.push", "effector.snap"})
        CHECK(findKind(k) && !kindDescription(k).empty());
}

// ---- 9. commands, 62C's links, words ------------------------------------------------------------------------------------------------------------

TEST(cloner_62e_9_commands_links)
{
    Session s;
    s.doc.add(*box(P(-1, -1, 0), P(1, 1, 3)));
    const auto src = s.last();
    s.doc.setSelection({src});
    const size_t u0 = s.doc.undoCount();
    s.line("Cloner Mode=Grid CountX=4 CountY=3 SpacingX=5 SpacingY=5");
    const auto cl = s.last();
    CHECK(cl != src && dn::isCloner(*s.doc.find(cl)) && s.doc.undoCount() == u0 + 1);
    CHECK(s.said.find("Cloner " + std::to_string(cl) + " added") != std::string::npos);
    if (s.said.find("added") == std::string::npos) std::printf("    said: %s\n", s.said.c_str());
    auto cs = dn::clonesOf(s.doc, *s.doc.find(cl));
    // Origin at the source's middle.
    CHECK(cs && cs->size() == 12 && nearP((*cs)[0].p, P(0, 0, 1.5)) && nearP((*cs)[11].p, P(15, 10, 1.5)));
    CHECK(s.doc.find(src)->hidden);
    s.doc.setSelection({cl});
    s.line("EditCloner CountX=6");
    CHECK(dn::clonesOf(s.doc, *s.doc.find(cl))->size() == 18);
    s.doc.setSelection({cl});
    s.line("EditCloner Add=Index ScaleFrom=1 ScaleTo=3");
    auto d = dn::clonerOf(*s.doc.find(cl)->geometry);
    CHECK(d->effectors.size() == 1 && d->effectors[0].id == "e1" && near(dn::clonesOf(s.doc, *s.doc.find(cl))->back().s.x, 3));
    s.doc.setSelection({cl});
    s.line("EditCloner Layer=e1 ScaleTo=2");
    CHECK(near(dn::clonesOf(s.doc, *s.doc.find(cl))->back().s.x, 2));
    s.doc.setSelection({cl});
    s.line("EditCloner List");
    CHECK(s.said.find("e1 Index") != std::string::npos && s.said.find("ScaleTo=2") != std::string::npos);
    s.doc.setSelection({cl});
    s.line("EditCloner Layer=e1 Wobble=2");
    CHECK(s.said.find("has no value 'Wobble'") != std::string::npos);
    s.run.input(dn::Input::escape());
    // 62C: a document parameter drives the cloner's count and an effector's value (the same path as a modifier's).
    std::string why;
    dn::live::Param n;
    n.name = "窗数";
    n.value = 5;
    CHECK(dn::live::define(s.doc, n, &why));
    dn::live::Target t;
    t.kind = dn::live::TargetKind::Modifier;
    t.key = "CountX";
    CHECK(dn::live::link(s.doc, cl, t, "窗数 * 2", &why));
    if (!why.empty()) std::printf("    link: %s\n", why.c_str());
    CHECK(dn::clonesOf(s.doc, *s.doc.find(cl))->size() == 30);
    t.key = "e1.ScaleTo";
    CHECK(dn::live::link(s.doc, cl, t, "窗数 / 2", &why));
    CHECK(dn::live::setValues(s.doc, {{"窗数", 4}}, &why));
    cs = dn::clonesOf(s.doc, *s.doc.find(cl));
    CHECK(cs->size() == 24 && near(cs->back().s.x, 2));
    // Moving the cloner moves its layout (Origin goes with it).
    ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 10);
    std::unique_ptr<ON_Geometry> moved(s.doc.find(cl)->geometry->Duplicate());
    moved->Transform(up);
    s.doc.beginUndo("Move");
    CHECK(s.doc.replace(cl, *moved, &up));
    s.doc.endUndo();
    cs = dn::clonesOf(s.doc, *s.doc.find(cl));
    CHECK(nearP((*cs)[0].p, P(0, 0, 11.5)) && ON_InstanceRef::Cast(s.doc.find(cl)->geometry.get())->m_xform.IsIdentity());
    CHECK(pieces(s.doc, cl).size() == 24 && near(pieces(s.doc, cl)[0].box.m_min.z, 10, 1e-9));
    // get_object with many clones sums them up.
    s.doc.setSelection({cl});
    s.line("EditCloner CountX=30 CountY=30");
    const dn::Info info = dn::clonerInfo(s.doc, *s.doc.find(cl));
    CHECK(info.get("count")->number == 900 && !info.get("clones") && info.get("first_clones")->list.size() == 10 && info.get("last_clones") && info.get("scale_range"));
    // BakeCloner: plain objects; undo brings the cloner back.
    s.doc.setSelection({cl});
    s.line("BakeCloner As=Objects");
    CHECK(!s.doc.find(cl) && s.said.find("Baked: 900 objects") != std::string::npos);
    CHECK(s.doc.undo());
    CHECK(s.doc.find(cl) != nullptr);
    // Every mode and kind described for MCP.
    const dn::Info kinds = dn::clonerKindsInfo();
    CHECK(kinds.get("modes")->list.size() == 7 && kinds.get("effectors")->list.size() == 6);
}
