// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67C (docs/commands/batch67_vehicles.md "67C"): a vehicle's parametric parts. Every kind builds within its bounds
// and counts; its values change it; it is placed on a body's face by the face's name (a box, a curved body, the 67A
// package's own body); every category's package with its parts still passes its criteria and check vehicle_package and
// measures as before; the Vehicle command (Parts=, Wheel.Spokes=, Part= on a selected body with history) and the part
// nodes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Vehicle.h"
#include "core/VehicleParts.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace vh = dn::vehicle;

namespace {

ON_BoundingBox boxOf(const ON_Geometry& g)
{
    ON_BoundingBox b;
    if (const ON_Brep* br = ON_Brep::Cast(&g)) {
        for (int i = 0; i < br->m_E.Count(); ++i)
            if (const ON_Curve* c = br->m_E[i].EdgeCurveOf()) c->GetTightBoundingBox(b, true);
        for (int i = 0; i < br->m_F.Count(); ++i) {
            const ON_Surface* s = br->m_F[i].SurfaceOf();
            if (s && !s->IsPlanar()) s->GetTightBoundingBox(b, true);
        }
        if (b.IsValid()) return b;
    }
    g.GetTightBoundingBox(b, false);
    return b;
}

std::unique_ptr<ON_Brep> make(const std::string& kind, std::map<std::string, double> v = {}, const std::string& shape = {}, ON_Plane at = ON_Plane::World_xy)
{
    vh::PartSpec s;
    s.kind = kind;
    s.v = std::move(v);
    s.shape = shape;
    std::string why;
    auto b = vh::makePart(s, at, why);
    if (!b) std::printf("  %s not made: %s\n", kind.c_str(), why.c_str());
    return b;
}

bool good(const ON_Brep* b)
{
    if (!b) return false;
    ON_wString log;
    ON_TextLog tl(log);
    const bool ok = b->IsValid(&tl) && b->IsSolid();
    if (!ok) std::printf("  invalid part (%d faces): solid %d\n", b->m_F.Count(), b->IsSolid() ? 1 : 0);
    return ok;
}

std::unique_ptr<ON_Brep> boxBody(double x0, double y0, double z0, double x1, double y1, double z1)
{
    using P = ON_3dPoint;
    const ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    if (b && b->SolidOrientation() < 0) b->Flip();
    return b;
}

vh::Package package(const std::string& id, const std::string& detail = "full", std::map<std::string, double> partValues = {})
{
    vh::Params p;
    p.category = id;
    p.detail = detail;
    p.partValues = std::move(partValues);
    vh::Package pk;
    std::string why;
    const bool ok = vh::build(p, pk, why);
    if (!ok) std::printf("  %s not made: %s\n", id.c_str(), why.c_str());
    CHECK(ok);
    return pk;
}

const vh::Part* partOf(const vh::Package& pk, const std::string& name)
{
    for (const vh::Part& p : pk.parts)
        if (p.name == name) return &p;
    return nullptr;
}

int faces(const vh::Part* p)
{
    const ON_Brep* b = p && p->geometry ? ON_Brep::Cast(p->geometry.get()) : nullptr;
    return b ? b->m_F.Count() : 0;
}

}  // namespace

TEST(vehicle67c_kinds)
{
    const auto& kinds = vh::partKinds();
    CHECK(kinds.size() == 16);
    std::set<std::string> ids;
    for (const vh::PartKind& k : kinds) {
        ids.insert(k.id);
        CHECK(!k.name.empty() && !k.nameZh.empty() && !k.what.empty() && !k.role.empty() && !k.face.empty() && !k.values.empty());
        for (const vh::PartValue& v : k.values) CHECK(v.def >= v.lo && v.def <= v.hi && !v.what.empty());
        CHECK(vh::partKind(k.id) == &k && vh::partKind(k.name) == &k);
    }
    for (const char* id : {"wheel", "lamp", "grille", "mirror", "handle", "wiper", "glass", "rotor", "propeller", "nacelle", "gear", "windows", "portholes", "mast", "sail", "rail"})
        CHECK(ids.count(id));
    CHECK(vh::partKind("tyre") && vh::partKind("tyre")->id == "wheel");
    CHECK(vh::partKind("Intake") && vh::partKind("Intake")->id == "grille");
    CHECK(vh::partKind("porthole") && vh::partKind("porthole")->id == "portholes");
    CHECK(vh::partValueOf(*vh::partKind("wheel"), "Spoke") == "spokes");
    CHECK(vh::partValueOf(*vh::partKind("gear"), "WheelWidth") == "wheel_width");
    std::string k, v;
    CHECK(vh::parsePartKey("Wheel.Spokes", k, v) && k == "wheel" && v == "spokes");
    CHECK(vh::parsePartKey("lamp.shape", k, v) && k == "lamp" && v == "shape");
    CHECK(!vh::parsePartKey("wheel.colour", k, v));
    CHECK(!vh::parsePartKey("mirror.shape", k, v));  // a mirror has no shapes
    CHECK(vh::isFittingRole("fitting") && vh::isFittingRole("pane") && !vh::isFittingRole("wheel"));
}

TEST(vehicle67c_each_part_builds_within_bounds)
{
    // Every kind made in its own frame: a valid closed solid (its pieces each closed), inside its size.
    for (const vh::PartKind& k : vh::partKinds()) {
        if (k.fromFace) continue;
        auto b = make(k.id);
        CHECK(good(b.get()));
    }
    // A wheel: exactly its diameter and width, centred on its axle; a tyre, a barrel, a hub, the spokes, a brake.
    {
        auto w = make("wheel", {{"diameter", 0.68}, {"width", 0.24}, {"spokes", 5}});
        const ON_BoundingBox b = boxOf(*w);
        CHECK(std::fabs(b.m_max.x - b.m_min.x - 0.68) < 1e-6 && std::fabs(b.m_max.y - b.m_min.y - 0.68) < 1e-6 && std::fabs(b.m_max.z - b.m_min.z - 0.24) < 1e-6);
        CHECK(b.Center().DistanceTo(ON_3dPoint::Origin) < 1e-6);
        // tyre 1 face, barrel 4, hub 3, 5 spokes of 6, brake disc 3 and caliper 6
        CHECK(w->m_F.Count() == 1 + 4 + 3 + 5 * 6 + 3 + 6);
    }
    // A rotor: its blades reach its diameter; the hub and n blades.
    {
        auto r = make("rotor", {{"diameter", 10}, {"blades", 4}});
        const ON_BoundingBox b = boxOf(*r);
        CHECK(std::fabs(b.m_max.x - b.m_min.x - 10) < 1e-6 && std::fabs(b.m_max.y - b.m_min.y - 10) < 1e-6);
        CHECK(b.m_max.z - b.m_min.z < 0.5);  // blades, not a disc's slab
        CHECK(r->m_F.Count() == 3 + 4 * 6);
        auto p = make("propeller", {{"diameter", 1.9}, {"blades", 3}});
        CHECK(p->m_F.Count() == 3 + 3 * 6 + 2);  // and the spinner's cone
        CHECK(boxOf(*p).m_max.z > 0.1);           // the spinner forward along the axis
    }
    // A nacelle: its diameter and length, its pylon from the face to the pod.
    {
        auto n = make("nacelle", {{"diameter", 2}, {"length", 3.6}, {"pylon", 0.5}});
        const ON_BoundingBox b = boxOf(*n);
        CHECK(std::fabs(b.m_max.x - b.m_min.x - 2) < 1e-3 && b.m_max.y - b.m_min.y >= 3.6 - 1e-3 && b.m_max.y - b.m_min.y < 3.6 + 0.6);
        CHECK(b.m_min.z < 0.0 + 1e-6 && std::fabs(b.m_max.z - 2.5) < 1e-3);
    }
    // Landing gear: down to the wheel's foot (leg + half the wheel), two wheels side by side.
    {
        auto g = make("gear", {{"leg", 1.0}, {"wheel", 0.8}, {"wheels", 2}});
        const ON_BoundingBox b = boxOf(*g);
        CHECK(std::fabs(b.m_max.z - 1.4) < 1e-6);
        CHECK(b.m_max.x - b.m_min.x > 0.5);
    }
    // A lamp, a grille, a handle, a mirror: inside their width and height on the face; a mirror reaches stalk + width.
    {
        auto l = make("lamp", {{"width", 0.4}, {"height", 0.1}});
        const ON_BoundingBox b = boxOf(*l);
        CHECK(b.m_max.x - b.m_min.x <= 0.4 + 1e-6 && b.m_max.y - b.m_min.y <= 0.1 + 1e-6);
        auto gr = make("grille", {{"width", 0.8}, {"height", 0.22}, {"frame", 0.02}});
        const ON_BoundingBox gb = boxOf(*gr);
        CHECK(gb.m_max.x - gb.m_min.x <= 0.8 + 0.02 + 1e-6 && gb.m_max.y - gb.m_min.y <= 0.22 + 0.02 + 1e-6);
        auto m = make("mirror", {{"width", 0.2}, {"stalk", 0.07}});
        CHECK(std::fabs(boxOf(*m).m_max.z - 0.27) < 0.01);
        auto mast = make("mast", {{"height", 12}});
        CHECK(std::fabs(boxOf(*mast).m_max.z - 12) < 1e-6);
    }
}

TEST(vehicle67c_values_change_the_part)
{
    // Spokes: 5 -> 9 adds four spokes' faces; split doubles them; a disc has none; wire has many thin rods.
    CHECK(make("wheel", {{"spokes", 9}})->m_F.Count() - make("wheel", {{"spokes", 5}})->m_F.Count() == 4 * 6);
    CHECK(make("wheel", {{"spokes", 5}}, "split")->m_F.Count() - make("wheel", {{"spokes", 5}})->m_F.Count() == 5 * 6);
    CHECK(make("wheel", {{"spokes", 28}}, "wire")->m_F.Count() > make("wheel", {}, "disc")->m_F.Count() + 28);
    // No brake: two pieces fewer.
    CHECK(make("wheel", {{"brake", 0}})->m_F.Count() == make("wheel", {})->m_F.Count() - 9);
    // Aspect: a lower profile tyre leaves a bigger rim (the barrel's outer radius).
    auto rimOf = [](double aspect) {
        auto w = make("wheel", {{"aspect", aspect}, {"spokes", 0}, {"brake", 0}}, "disc");
        // The disc's radius: the biggest planar circle face's bounding box.
        double r = 0;
        for (int i = 0; i < w->m_F.Count(); ++i) {
            ON_BoundingBox b;
            const ON_Surface* s = w->m_F[i].SurfaceOf();
            if (!s || !s->IsPlanar()) continue;
            std::unique_ptr<ON_Brep> one(w->DuplicateFace(i, false));
            b = boxOf(*one);
            if (b.m_max.z - b.m_min.z < 1e-6) r = std::max(r, (b.m_max.x - b.m_min.x) / 2);
        }
        return r;
    };
    CHECK(rimOf(0.3) > rimOf(0.7) + 0.05);
    // Lamps: slim, round and split differ; round cells add lenses.
    CHECK(make("lamp", {}, "round")->m_F.Count() != make("lamp", {}, "slim")->m_F.Count());
    CHECK(make("lamp", {{"cells", 3}}, "round")->m_F.Count() > make("lamp", {{"cells", 1}}, "round")->m_F.Count());
    CHECK(make("lamp", {}, "split")->m_F.Count() != make("lamp", {}, "slim")->m_F.Count());
    // Grille: more bars, more faces; mesh more than bars; closed fewest.
    CHECK(make("grille", {{"bars", 8}}, "bars")->m_F.Count() == make("grille", {{"bars", 4}}, "bars")->m_F.Count() + 4 * 6);
    CHECK(make("grille", {}, "mesh")->m_F.Count() > make("grille", {}, "bars")->m_F.Count());
    CHECK(make("grille", {}, "closed")->m_F.Count() < make("grille", {}, "bars")->m_F.Count());
    // Rotor blades, gear wheels, mast spreaders.
    CHECK(make("rotor", {{"blades", 5}})->m_F.Count() == 3 + 5 * 6);
    CHECK(boxOf(*make("gear", {{"wheels", 2}})).m_max.x > boxOf(*make("gear", {{"wheels", 1}})).m_max.x + 0.1);
    CHECK(make("mast", {{"spreaders", 3}})->m_F.Count() == make("mast", {{"spreaders", 1}})->m_F.Count() + 2 * 6);
    // A sail's camber bellies it out of its plane; the width sets the lamp.
    CHECK(boxOf(*make("sail", {{"camber", 0.12}})).m_max.z > boxOf(*make("sail", {{"camber", 0.02}})).m_max.z + 0.1);
    CHECK(std::fabs(boxOf(*make("lamp", {{"width", 0.6}})).m_max.x - 0.3) < 1e-6);
    // Values out of range, unknown values and shapes are refused.
    vh::PartSpec bad;
    bad.kind = "wheel";
    bad.v["spokes"] = 200;
    std::string why;
    CHECK(!vh::makePart(bad, ON_Plane::World_xy, why) && why.find("range") != std::string::npos);
    bad.v = {{"colour", 1}};
    CHECK(!vh::makePart(bad, ON_Plane::World_xy, why) && why.find("no value") != std::string::npos);
    bad.v.clear();
    bad.shape = "star";
    CHECK(!vh::makePart(bad, ON_Plane::World_xy, why) && why.find("no shape") != std::string::npos);
    // The kinds shaped by a face need a face.
    vh::PartSpec g;
    g.kind = "glass";
    CHECK(!vh::makePart(g, ON_Plane::World_xy, why) && why.find("face") != std::string::npos);
}

TEST(vehicle67c_placed_on_named_faces)
{
    // A box body 4 x 2 x 1.5: its faces by where they face.
    auto body = boxBody(0, -1, 0, 4, 1, 1.5);
    const auto names = vh::faceNamesOf(*body, nullptr);
    for (const char* n : {"top", "bottom", "side.east", "side.west", "side.north", "side.south"}) CHECK(std::find(names.begin(), names.end(), n) != names.end());
    // A lamp on the front (side.east), right of the middle as you face it (+y) and up.
    vh::PartSpec lamp;
    lamp.kind = "lamp";
    lamp.v = {{"width", 0.4}, {"height", 0.1}, {"depth", 0.04}};
    vh::Spot spot;
    spot.face = "side.east";
    spot.along = 0.5;
    spot.up = 0.2;
    std::string why;
    auto l = vh::makePartOn(lamp, *body, nullptr, spot, why);
    CHECK(good(l.get()));
    if (l) {
        const ON_BoundingBox b = boxOf(*l);
        CHECK(std::fabs(b.m_min.x - 3.98) < 1e-6 && std::fabs(b.m_max.x - 4.028) < 1e-6);  // half sunk, half proud, the light line on it
        CHECK(std::fabs(b.Center().y - 0.5) < 1e-6 && std::fabs(b.Center().z - 0.9) < 1e-6);
    }
    // The frame: z out of the face, y up it, x to the right as you face it.
    vh::FaceFrame ff;
    CHECK(vh::faceFrame(*body, nullptr, spot, ff, why) && ff.name == "side.east");
    CHECK(ff.plane.zaxis.x > 0.999 && ff.plane.yaxis.z > 0.999 && ff.plane.xaxis.y > 0.999);
    CHECK(std::fabs(ff.halfX - 1) < 1e-6 && std::fabs(ff.halfY - 0.75) < 1e-6);
    // A mirror on the left side reaches out of it; a handle on the right side.
    vh::PartSpec mirror;
    mirror.kind = "mirror";
    spot = vh::Spot();
    spot.face = "side.north";
    auto m = vh::makePartOn(mirror, *body, nullptr, spot, why);
    CHECK(good(m.get()) && boxOf(*m).m_max.y > 1 + 0.2);
    // Glass over the top, bowed up off it; windows along the left side; a rail round the top.
    vh::PartSpec glass;
    glass.kind = "glass";
    glass.v = {{"offset", 0.01}, {"bow", 0.05}};
    spot = vh::Spot();
    spot.face = "top";
    auto gl = vh::makePartOn(glass, *body, nullptr, spot, why);
    CHECK(good(gl.get()));
    if (gl) {
        const ON_BoundingBox b = boxOf(*gl);
        CHECK(b.m_min.z > 1.5 + 0.005 && b.m_max.z < 1.5 + 0.01 + 0.05 + 0.006 + 0.01);
        CHECK(b.m_min.x > 0 && b.m_max.x < 4 && b.m_max.x - b.m_min.x > 3.8);
    }
    vh::PartSpec win;
    win.kind = "windows";
    win.v = {{"count", 3}, {"pitch", 0.8}};
    spot.face = "side.north";
    auto w = vh::makePartOn(win, *body, nullptr, spot, why);
    CHECK(good(w.get()));
    if (w) CHECK(std::fabs(boxOf(*w).m_max.x - boxOf(*w).m_min.x - (1.6 + 0.25)) < 1e-6);
    vh::PartSpec rail;
    rail.kind = "rail";
    spot.face = "top";
    auto r = vh::makePartOn(rail, *body, nullptr, spot, why);
    CHECK(good(r.get()) && boxOf(*r).m_max.z > 1.5 + 0.6);
    // At: the face's point nearest a point.
    spot = vh::Spot();
    spot.face = "side.east";
    spot.hasAt = true;
    spot.at = ON_3dPoint(5, -0.6, 0.4);
    auto l2 = vh::makePartOn(lamp, *body, nullptr, spot, why);
    CHECK(l2 && std::fabs(boxOf(*l2).Center().y + 0.6) < 1e-6 && std::fabs(boxOf(*l2).Center().z - 0.4) < 1e-6);
    // A face that is not there: refused, the faces named.
    spot.face = "slope.north";
    CHECK(!vh::makePartOn(lamp, *body, nullptr, spot, why) && why.find("side.east") != std::string::npos);
    // A curved body: a lamp on a cylinder's wall stands out along the wall's normal.
    {
        ON_Cylinder cyl(ON_Circle(ON_Plane(ON_3dPoint(0, 0, 0), ON_3dVector::XAxis), 1.0), 4.0);
        std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
        const auto cn = vh::faceNamesOf(*c, nullptr);
        CHECK(std::find(cn.begin(), cn.end(), "wall") != cn.end());
        spot = vh::Spot();
        spot.face = "wall";
        spot.hasAt = true;
        spot.at = ON_3dPoint(2, 0, 3);
        auto lc = vh::makePartOn(lamp, *c, nullptr, spot, why);
        CHECK(lc && std::fabs(boxOf(*lc).Center().z - 1.0) < 0.01 && std::fabs(boxOf(*lc).Center().y) < 1e-3);
    }
    // On the 67A package's own body (by its names): the sedan's body has a front face named side.east.
    vh::Package plain = package("sedan", "none");
    const vh::Part* pb = partOf(plain, "body");
    CHECK(pb != nullptr);
    if (pb) {
        const ON_Brep& sb = *ON_Brep::Cast(pb->geometry.get());
        const std::string front = vh::faceNear(sb, nullptr, ON_3dPoint(5, 0, (plain.n("front_lip") + plain.n("nose")) / 2));
        CHECK(front == "side.east");
        spot = vh::Spot();
        spot.face = front;
        spot.along = -0.6;
        auto pl = vh::makePartOn(lamp, sb, nullptr, spot, why);
        CHECK(pl && boxOf(*pl).m_max.x > boxOf(sb).m_max.x - 0.06 && boxOf(*pl).Center().y < -0.3);
    }
}

TEST(vehicle67c_packages_with_parts_pass_their_checks)
{
    int fittings = 0;
    for (const std::string& id : vh::ids()) {
        vh::Package full = package(id), plain = package(id, "none");
        // Every part a valid closed solid (the ground and the waterline planes).
        for (const vh::Part& p : full.parts) {
            // Card 67B's body: its glass patches are open surfaces, its panel lines curves, its cage a SubD.
            if (p.role == "window" || p.role == "seam" || p.role == "cage") {
                fittings += p.role == "window" ? 1 : 0;  // the body's own glass stands in for the panes
                continue;
            }
            const ON_Brep* b = p.geometry ? ON_Brep::Cast(p.geometry.get()) : nullptr;
            const bool ok = b && b->IsValid() && (p.role == "ground" || p.role == "waterline" || b->IsSolid());
            if (!ok) std::printf("  %s: %s (%s) not a valid solid\n", id.c_str(), p.name.c_str(), p.role.c_str());
            CHECK(ok);
            fittings += vh::isFittingRole(p.role) ? 1 : 0;
        }
        for (const std::string& n : full.notes)
            if (n.find("could not be fitted") != std::string::npos || n.find("kept its plain") != std::string::npos) {
                std::printf("  %s: %s\n", id.c_str(), n.c_str());
                CHECK(false);
            }
        // Its criteria and its check as before.
        const auto fit = vh::fitId(full, id);
        const bool fitOk = fit.total() > 0 && fit.passed == fit.total();
        if (!fitOk) std::printf("  %s with parts: %s\n", id.c_str(), fit.text().c_str());
        CHECK(fitOk);
        int fails = 0;
        for (const auto& c : vh::check(full)) {
            if (c.level == "fail") std::printf("  %s with parts: %s\n", id.c_str(), c.text.c_str());
            fails += c.level == "fail" ? 1 : 0;
        }
        CHECK(fails == 0);
        // Measured as before: the fittings are not the envelope, the wheels and rotors keep their size.
        const auto a = vh::measure(full), b = vh::measure(plain);
        for (const char* k : {"length", "wheelbase_ratio", "track_width", "wheel_share", "ground_clearance", "rotors", "rotor_length", "mast_length", "people", "axles",
                              "roof_share", "rear_glass_slope", "hood_share", "length_beam", "freeboard", "aspect_ratio"}) {
            if (!a.count(k) || !b.count(k)) continue;
            if (std::fabs(a.at(k) - b.at(k)) > 1e-6) std::printf("  %s: %s %g with parts, %g without\n", id.c_str(), k, a.at(k), b.at(k));
            CHECK(std::fabs(a.at(k) - b.at(k)) < 1e-6);
        }
        CHECK(full.parts.size() >= plain.parts.size());
    }
    CHECK(fittings > 100);
    // The parts are there: a sedan's wheels have rims and tyres, a helicopter's rotor is blades, a drone's props two blades.
    vh::Package sedan = package("sedan");
    const vh::Part* fl = partOf(sedan, "wheel front left");
    CHECK(fl && faces(fl) > 20);
    // Card 67F: the side glass is in panes between the pillars.
    for (const char* n : {"headlamps", "grille", "tail lamps", "mirrors", "door handles left", "door handles right", "windscreen", "front door glass left", "wipers"})
        CHECK(partOf(sedan, n) != nullptr);
    vh::Package heli = package("helicopter");
    const vh::Part* rotor = partOf(heli, "main rotor");
    CHECK(rotor && faces(rotor) == 3 + 4 * 6);
    if (rotor) CHECK(boxOf(*rotor->geometry).m_max.z - boxOf(*rotor->geometry).m_min.z < 0.6);
    CHECK(partOf(heli, "tail rotor") && faces(partOf(heli, "tail rotor")) == 3 + 2 * 6);
    vh::Package drone = package("drone");
    CHECK(partOf(drone, "rotor 1") && faces(partOf(drone, "rotor 1")) == 3 + 2 * 6);
    vh::Package light = package("light-aircraft");
    CHECK(partOf(light, "propeller") && faces(partOf(light, "propeller")) == 3 + 2 * 6 + 2);
    vh::Package air = package("airliner");
    CHECK(partOf(air, "pylon 1") && partOf(air, "nose gear") && partOf(air, "windows left") && partOf(air, "main gear left"));
    vh::Package sail = package("sailboat");
    CHECK(partOf(sail, "rail left") && partOf(sail, "portholes left") && faces(partOf(sail, "mast")) > 3);
    // Basic: the wheels and rotors but no fittings; the parts' values from the package's own (Wheel.Spokes, Lamp.Shape).
    vh::Package basic = package("sedan", "basic");
    CHECK(!partOf(basic, "headlamps") && faces(partOf(basic, "wheel front left")) == faces(fl));
    vh::Package seven = package("sedan", "full", {{"wheel.spokes", 7}, {"lamp.shape", 1}});
    CHECK(faces(partOf(seven, "wheel front left")) == faces(fl) + 2 * 6);
    CHECK(faces(partOf(seven, "headlamps")) != faces(partOf(sedan, "headlamps")));
    // The JSON keeps them.
    vh::Params p;
    p.category = "sedan";
    p.detail = "basic";
    p.partValues = {{"wheel.spokes", 7}};
    vh::Params back;
    CHECK(vh::paramsFromJson(vh::paramsJson(p), back) && back.detail == "basic" && back.partValues.at("wheel.spokes") == 7);
    CHECK(vh::paramsText(p).find("Parts=basic") != std::string::npos);
}

TEST(vehicle67c_command_parts_and_history)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    // The package with its part values: seven split spokes.
    run.start("Vehicle", "Type=sedan Wheel.Spokes=7 Wheel.Shape=split");
    CHECK(said.find("Vehicle Sedan") != std::string::npos || said.find("Vehicle ") != std::string::npos);
    int wheelFaces = 0;
    dn::ObjectId body = 0;
    for (const dn::Object& o : doc.objects()) {
        std::string role, part;
        for (const auto& [k, v] : o.userStrings) {
            if (k == vh::kRoleKey) role = v;
            if (k == vh::kPartKey) part = v;
        }
        if (part == "wheel front left") wheelFaces = ON_Brep::Cast(o.geometry.get()) ? ON_Brep::Cast(o.geometry.get())->m_F.Count() : 0;
        if (role == "body") body = o.id;
    }
    CHECK(wheelFaces == 1 + 4 + 3 + 7 * 12 + 3 + 6);
    // History keeps them: the wheelbase dragged, the wheels still have seven split spokes.
    std::string why;
    doc.beginUndo("drag");
    const int remade = dn::setHistoryValue(doc, body, "wheelbase", 3000, &why);
    doc.endUndo();
    CHECK(remade > 20);
    for (const dn::Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == vh::kPartKey && v == "wheel front left") CHECK(ON_Brep::Cast(o.geometry.get()) && ON_Brep::Cast(o.geometry.get())->m_F.Count() == wheelFaces);
    // Parts=none: the plain package.
    said.clear();
    const size_t before = doc.objects().size();
    run.start("Vehicle", "Type=sedan Parts=none Body=0");  // card 67B: without the body surfaces too
    CHECK(doc.objects().size() - before < 20);
    // Parts=List names the kinds.
    said.clear();
    run.start("Vehicle", "Parts=List");
    CHECK(said.find("portholes") != std::string::npos && said.find("spokes=5") != std::string::npos);
    // Part=lamp on a selected box body's front face (millimetres), then the body grows: the lamp follows.
    dn::Document d2;
    d2.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::CommandRunner run2(d2);
    std::string s2;
    run2.onMessage([&](const std::string& s) { s2 += s + "\n"; });
    const dn::ObjectId box = d2.add(*boxBody(0, -1000, 0, 4000, 1000, 1500));
    d2.setSelection({box});
    run2.start("Vehicle", "Part=lamp Face=side.east Along=0.5 Up=0.2 Width=300 Shape=round");
    if (s2.find("with history") == std::string::npos) std::printf("  %s\n", s2.c_str());
    CHECK(s2.find("on face side.east") != std::string::npos && s2.find("with history") != std::string::npos);
    const dn::Object* lamp = nullptr;
    for (const dn::Object& o : d2.objects())
        if (o.id != box) lamp = &o;
    CHECK(lamp != nullptr);
    if (lamp) {
        const ON_BoundingBox b = boxOf(*lamp->geometry);
        CHECK(std::fabs(b.Center().y - 500) < 1 && b.m_max.x > 4000 && b.m_max.x - b.m_min.x < 100 && b.m_max.y - b.m_min.y <= 300 + 1e-6);
    }
    d2.beginUndo("longer");
    d2.replace(box, *boxBody(0, -1000, 0, 5000, 1000, 1500));
    d2.endUndo();
    lamp = nullptr;
    for (const dn::Object& o : d2.objects())
        if (o.id != box) lamp = &o;
    CHECK(lamp && boxOf(*lamp->geometry).m_max.x > 5000);
    // A face that is not on the body: refused with the names.
    s2.clear();
    d2.setSelection({box});
    run2.start("Vehicle", "Part=mirror Face=nowhere");
    CHECK(s2.find("no face \"nowhere\"") != std::string::npos);
    // Nothing selected: a wheel at the origin, 660 mm.
    s2.clear();
    d2.setSelection({});
    run2.start("Vehicle", "Part=wheel Diameter=660 Width=220 Spokes=6");
    CHECK(s2.find("at the origin") != std::string::npos);
    const dn::Object& last = d2.objects().back();
    CHECK(std::fabs(boxOf(*last.geometry).m_max.x - 330) < 1e-3);
}

TEST(vehicle67c_part_nodes)
{
    using dn::nodes::Value;
    // One node a kind, in the Vehicle category.
    for (const vh::PartKind& k : vh::partKinds()) {
        const dn::nodes::NodeKind* nk = dn::nodes::findKind("vehicle." + k.id);
        CHECK(nk && nk->category == "Vehicle");
    }
    // A wheel without a body, in a millimetre model: 700 mm across.
    dn::Document mm;
    mm.setUnits(ON::LengthUnitSystem::Millimeters);
    dn::nodes::Graph g;
    const auto w = g.add("vehicle.wheel");
    g.setValue(w, "Diameter", {Value::number(700)});
    g.setValue(w, "Width", {Value::number(240)});
    g.setValue(w, "Shape", {Value::text("split")});
    dn::nodes::EvalContext ec;
    ec.model = &mm;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    const auto* s = g.state(w);
    CHECK(s && s->error.empty());
    if (s && !s->error.empty()) std::printf("  node error: %s\n", s->error.c_str());
    if (s && !s->outputs.empty() && !s->outputs[0].empty()) {
        const ON_Geometry* geo = s->outputs[0].front().asGeometry()->get();
        CHECK(geo && std::fabs(boxOf(*geo).m_max.x - boxOf(*geo).m_min.x - 700) < 1e-3);
    }
    // A lamp on a body's face by name.
    dn::Document m;
    m.setUnits(ON::LengthUnitSystem::Meters);
    dn::nodes::Graph g2;
    const auto l = g2.add("vehicle.lamp");
    g2.setValue(l, "Body", {Value::geometry(Value::Geometry(boxBody(0, -1, 0, 4, 1, 1.5).release()))});
    g2.setValue(l, "Face", {Value::text("side.east")});
    g2.setValue(l, "Along", {Value::number(-0.5)});
    dn::nodes::EvalContext e2;
    e2.model = &m;
    dn::nodes::Evaluator ev2(g2);
    ev2.runAll(e2);
    const auto* s2 = g2.state(l);
    CHECK(s2 && s2->error.empty());
    if (s2 && !s2->error.empty()) std::printf("  node error: %s\n", s2->error.c_str());
    if (s2 && s2->outputs.size() == 3 && !s2->outputs[0].empty()) {
        const ON_Geometry* geo = s2->outputs[0].front().asGeometry()->get();
        CHECK(geo && boxOf(*geo).m_max.x > 4 && boxOf(*geo).Center().y < -0.4);
        CHECK(s2->outputs[1].front().asText() && *s2->outputs[1].front().asText() == "side.east");
    }
}
