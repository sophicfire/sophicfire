// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card HSNODE (docs/commands/hard_surface_nodes.md): the hard-surface node kinds with OCCT installed, as the app runs
// them: a chamfer with two distances, a fillet whose radius changes along the edge, faces drafted by OCCT, and the
// part the live test builds (box, chamfer, shell, draft) as one graph.
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Document.h"
#include "core/Measure.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "occt/OcctFaceOps.h"
#include "occt/OcctFillet.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

void install()
{
    dn::occt::installEdgeRounding();
    dn::occt::installFaceOps();
}

Data G(ON_Geometry* g) { return {Value::geometry(Value::Geometry(g))}; }
Data N(double v) { return {Value::number(v)}; }
Data T(const char* s) { return {Value::text(s)}; }

Data boxData(double x, double y, double z)
{
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0), ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
    return G(ON_BrepBox(c));
}

double volumeOf(const ON_Geometry* g)
{
    const ON_Brep* b = ON_Brep::Cast(g);
    return b ? dn::brepVolume(*b).value : NAN;
}

struct One {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    NodeId id = 0;
    explicit One(const char* key)
    {
        ctx.model = &model;
        id = g.add(key);
        CHECK(id);
    }
    One& set(const char* in, Data d)
    {
        CHECK(g.setValue(id, in, std::move(d)));
        return *this;
    }
    const Data& out(const char* o)
    {
        static const Data none;
        ev.runAll(ctx);
        const NodeState* s = g.state(id);
        const int i = g.kindOf(id)->outputIndex(o);
        return s && i >= 0 && size_t(i) < s->outputs.size() ? s->outputs[size_t(i)] : none;
    }
    const ON_Geometry* geo(const char* o)
    {
        const Data& d = out(o);
        return d.empty() || !d[0].asGeometry() ? nullptr : d[0].asGeometry()->get();
    }
    std::string txt(const char* o)
    {
        const Data& d = out(o);
        return d.empty() ? std::string("<none>") : toText(d[0]);
    }
    std::string error()
    {
        ev.runAll(ctx);
        const NodeState* s = g.state(id);
        return s ? s->error : std::string();
    }
};

const char* const kUpright = "side.east|side.north, side.north|side.west, side.south|side.west, side.east|side.south";

}  // namespace

TEST(occt_hs_nodes_chamfer_two_distances)
{
    install();
    One r("hs.chamfer");
    r.set("Solid", boxData(10, 10, 10)).set("Edges", T(kUpright)).set("Distance", N(1)).set("Distance 2", N(2));
    const ON_Brep* b = ON_Brep::Cast(r.geo("Solid"));
    std::printf("    two distances: %s; volume %.6g, kernel %s\n", r.error().c_str(), volumeOf(b), r.txt("Kernel").c_str());
    CHECK(b && b->IsSolid() && b->m_F.Count() == 10);
    CHECK(std::abs(volumeOf(b) - (1000 - 4 * 0.5 * 1 * 2 * 10)) < 1e-3);
    CHECK(r.txt("Kernel") == "OCCT");
    // An even chamfer with OCCT too.
    One e("hs.chamfer");
    e.set("Solid", boxData(10, 10, 10)).set("Edges", T(kUpright)).set("Distance", N(1));
    CHECK(std::abs(volumeOf(e.geo("Solid")) - 980) < 1e-3);
}

TEST(occt_hs_nodes_variable_fillet)
{
    install();
    One r("hs.fillet.variable");
    r.set("Solid", boxData(10, 10, 10)).set("Edges", T("side.east|side.north")).set("Parameters", {Value::number(0), Value::number(1)})
        .set("Radii", {Value::number(1), Value::number(3)});
    const ON_Brep* b = ON_Brep::Cast(r.geo("Solid"));
    std::printf("    variable fillet 1 to 3: %s; volume %.6g, kernel %s\n", r.error().c_str(), volumeOf(b), r.txt("Kernel").c_str());
    CHECK(b && b->IsSolid() && b->m_F.Count() == 7);
    // Between the volumes rounded at 1 and at 3 all along.
    const double v = volumeOf(b), at1 = 1000 - (1 - ON_PI / 4) * 10, at3 = 1000 - 9 * (1 - ON_PI / 4) * 10;
    CHECK(v < at1 - 1e-3 && v > at3 + 1e-3);
    CHECK(r.txt("Kernel") == "OCCT");
}

TEST(occt_hs_nodes_draft_and_part)
{
    install();
    {
        One r("hs.draft");
        r.set("Solid", boxData(10, 10, 10)).set("Angle", N(5));
        const double top = 10 - 2 * 10 * std::tan(5 * ON_PI / 180);
        const double want = 10.0 / 3 * (100 + top * top + 10 * top);
        std::printf("    draft 5: %s; volume %.6g (frustum %.6g), kernel %s\n", r.error().c_str(), volumeOf(r.geo("Solid")), want, r.txt("Kernel").c_str());
        CHECK(std::abs(volumeOf(r.geo("Solid")) - want) < 1e-2);
    }
    {
        // A curved wall: OCCT drafts it (a cylinder 5 round, 10 high, into a cone frustum).
        One r("hs.draft");
        r.set("Solid", G(occt_shapes::cylinder(ON_Plane::World_xy, 5, 10).release())).set("Angle", N(5));
        const double top = 5 - 10 * std::tan(5 * ON_PI / 180);
        const double want = ON_PI * 10 / 3 * (25 + top * top + 5 * top);
        std::printf("    cylinder drafted 5: %s; volume %.6g (cone frustum %.6g), kernel %s\n", r.error().c_str(), volumeOf(r.geo("Solid")), want,
                    r.txt("Kernel").c_str());
        CHECK(r.txt("Kernel") == "OCCT");
        CHECK(std::abs(volumeOf(r.geo("Solid")) - want) < 1e-2 * want);
    }
    // The live test's part as one graph: a box, its upright edges chamfered, shelled open at the top, its walls drafted.
    dn::Document model;
    Graph g;
    const NodeId box = g.add("sf.domain_box"), ch = g.add("hs.chamfer"), sh = g.add("hs.shell"), dr = g.add("hs.draft");
    CHECK(box && ch && sh && dr);
    CHECK(g.setValue(box, "X End", N(40)) && g.setValue(box, "Y End", N(30)) && g.setValue(box, "Z End", N(20)));
    CHECK(g.connect(box, "Box", ch, "Solid") && g.setValue(ch, "Edges", T(kUpright)) && g.setValue(ch, "Distance", N(4)));
    CHECK(g.connect(ch, "Solid", sh, "Solid") && g.setValue(sh, "Thickness", N(2)) && g.setValue(sh, "Open Faces", T("top")));
    CHECK(g.connect(sh, "Solid", dr, "Solid") && g.setValue(dr, "Angle", N(3)));
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    ev.runAll(ctx);
    for (NodeId id : {box, ch, sh, dr})
        if (const NodeState* s = g.state(id); s && !s->error.empty()) std::printf("    node %s: %s\n", g.node(id)->kind.c_str(), s->error.c_str());
    const NodeState* s = g.state(dr);
    CHECK(s && s->error.empty());
    const ON_Geometry* part = s && !s->outputs.empty() && !s->outputs[0].empty() && s->outputs[0][0].asGeometry() ? s->outputs[0][0].asGeometry()->get() : nullptr;
    const ON_Brep* b = ON_Brep::Cast(part);
    CHECK(b && b->IsSolid() && b->IsValid());
    std::printf("    box, chamfer, shell, draft: %d faces, volume %.6g, kernel %s\n", b ? b->m_F.Count() : 0, volumeOf(b),
                s && s->outputs.size() > 3 && !s->outputs[3].empty() ? toText(s->outputs[3][0]).c_str() : "?");
    CHECK(b && b->m_F.Count() == 19);  // 8 walls and the rim outside, 8 inside, the bottom inside and out
}
