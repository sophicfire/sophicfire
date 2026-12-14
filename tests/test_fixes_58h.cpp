// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 58H (docs/commands/batch58_scores.md and batch58_plan.md): what batch 58 left open — OffsetSrf on polysurfaces,
// mesh quality after booleans, face names, the AI-facing answers and the drawings.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/JewelryCraft.h"
#include "core/MeshPrimitives.h"
#include "core/Meshing.h"
#include "core/MeshBoolean.h"
#include "core/FlatMeshRefine.h"
#include "core/Modifiers.h"
#include "core/NodeGuides.h"
#include "core/OffsetSrf.h"
#include "core/nodes/NodeKinds.h"
#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/commands/MeshHoleCommands.h"
#include "core/SurfaceTools.h"
#include "core/arch/MassPhrase.h"
#include "testing.h"

namespace {
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onCancelled([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
    const ON_Brep* result() const
    {
        const auto sel = doc.selected();
        return sel.size() == 1 ? brep(sel[0]) : nullptr;
    }
};

ON_BoundingBox meshBox(const ON_Brep& b)
{
    ON_BoundingBox bb;
    for (const auto& v : dn::meshBrep(b).vertices) bb.Set(v, bb.IsValid());
    return bb;
}
}  // namespace

// Item 12 / A1: OffsetSrf takes a polysurface. A box offset out: the faces moved, the creases filled, the corners capped:
// one closed solid, 1 bigger all round (the corners chamfered). In: the faces cut back to meet (a smaller box).
TEST(fixes_58h_offsetsrf_polysurface_box)
{
    auto box = dn::jewelry::craft::boxBrep(0, 0, 0, 10, 10, 10);
    CHECK(box && box->IsSolid());
    std::string why;
    auto out = dn::offsetFace(*box, 1, 1e-3, why);
    CHECK(out && out->IsValid());
    if (out) {
        CHECK(out->IsSolid());
        const ON_BoundingBox bb = meshBox(*out);
        CHECK(std::abs(bb.m_min.x + 1) < 1e-3 && std::abs(bb.m_max.z - 11) < 1e-3);
        CHECK(dn::meshVolume(*out) > 1000);  // normals out, bigger than the box
    }
    CHECK(why.empty());
    std::string why2;
    auto in = dn::offsetFace(*box, -1, 1e-3, why2);
    CHECK(in && in->IsValid() && in->IsSolid());
    if (!in || !in->IsValid() || !in->IsSolid())
        std::printf("    inward: %s, valid %d, solid %d, faces %d: %s\n", in ? "made" : "none", in ? int(in->IsValid()) : 0,
                    in ? int(in->IsSolid()) : 0, in ? in->m_F.Count() : 0, why2.c_str());
    if (in) {
        const ON_BoundingBox bb = meshBox(*in);
        CHECK(std::abs(bb.m_min.x - 1) < 1e-3 && std::abs(bb.m_max.z - 9) < 1e-3);
        CHECK(std::abs(dn::meshVolume(*in) - 512) < 1);
    }
}

// The command: a polysurface is no longer left out; an open one (a box without its top) offset keeps its opening.
TEST(fixes_58h_offsetsrf_command_polysurface)
{
    Session s;
    auto box = dn::jewelry::craft::boxBrep(0, 0, 0, 10, 10, 10);
    const dn::ObjectId id = s.doc.add(*box);
    s.doc.setSelection({id});
    s.type({"OffsetSrf", "2"});
    const ON_Brep* r = s.result();
    CHECK(r && r != s.brep(id) && r->IsSolid());
    CHECK(!has(s.said, "not done yet"));
    // Open: the top face taken off.
    std::unique_ptr<ON_Brep> open(box->Duplicate());
    int top = -1;
    for (int fi = 0; fi < open->m_F.Count(); ++fi)
        if (open->m_F[fi].BoundingBox().m_min.z > 9.99) top = fi;
    CHECK(top >= 0);
    open->DeleteFace(open->m_F[top], true);
    open->Compact();
    CHECK(open->m_F.Count() == 5 && !open->IsSolid());
    std::string why;
    auto o = dn::offsetFace(*open, 1, 1e-3, why);
    CHECK(o && o->IsValid());
    if (o) {
        int naked = 0;
        for (int ei = 0; ei < o->m_E.Count(); ++ei) naked += o->m_E[ei].m_ti.Count() == 1;
        CHECK(naked > 0);                                    // the top stays open
        CHECK(meshBox(*o).m_max.z < 10 + 1e-3);              // not capped above the rim
        CHECK(std::abs(meshBox(*o).m_min.z + 1) < 1e-3);     // the bottom moved down
    }
}

// Item 26 / A3: FillMeshHoles closing a mesh whose faces faced in turns it out (check valid passes).
TEST(fixes_58h_fill_mesh_holes_turns_out)
{
    Session s;
    std::array<ON_3dPoint, 8> c{ON_3dPoint(0, 0, 0),   ON_3dPoint(10, 0, 0),  ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0),
                                ON_3dPoint(0, 0, 10),  ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    auto m = dn::meshBox(c, 4, 4, 4);
    CHECK(m && m->IsClosed());
    m->Flip();
    CHECK(dn::meshSignedVolume(*m) < 0);
    // The top's faces taken off: an open box, inside out.
    for (int fi = m->m_F.Count() - 1; fi >= 0; --fi) {
        const ON_MeshFace& f = m->m_F[fi];
        bool top = true;
        for (int k = 0; k < 4; ++k) top = top && m->m_V[f.vi[k]].z > 9.99;
        if (top) m->DeleteComponent(ON_COMPONENT_INDEX(ON_COMPONENT_INDEX::mesh_face, fi));
    }
    m->Compact();
    CHECK(!m->IsClosed());
    const dn::ObjectId id = s.doc.add(*m);
    s.doc.setSelection({id});
    dn::MeshHoleCommand::rememberedFillOuter() = true;
    s.type({"FillMeshHoles"});
    if (s.run.active()) s.run.input(dn::Input::enter());
    dn::MeshHoleCommand::rememberedFillOuter() = false;
    const auto* r = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    CHECK(r && r->IsClosed());
    CHECK(r && dn::meshSignedVolume(*r) > 0);
    CHECK(has(s.said, "turned to face out"));
}

// Item 26 / A3: SDFToMesh Keep=Exact (a box with a ball blended on it) has no faces of no area, and stays closed.
TEST(fixes_58h_sdf_exact_no_zero_area)
{
    dn::SdfTree t;
    dn::SdfNode box;
    box.shape = dn::SdfShape::Box;
    box.size = ON_3dVector(20, 20, 20);
    t.root.children.push_back(box);
    dn::SdfNode ball;
    ball.shape = dn::SdfShape::Sphere;
    ball.size = ON_3dVector(8, 8, 8);
    ball.xform = ON_Xform::TranslationTransformation(ON_3dVector(0, 0, 12));
    ball.blend = 2;
    t.root.children.push_back(ball);
    const auto r = dn::sdfExactMesh(t);
    CHECK(r.ok());
    int zero = 0;
    const double tol = 0.001;
    for (int fi = 0; fi < r.mesh.FaceCount(); ++fi) {
        const ON_MeshFace& f = r.mesh.m_F[fi];
        const ON_3dPoint a(r.mesh.m_V[f.vi[0]]), b(r.mesh.m_V[f.vi[1]]), c(r.mesh.m_V[f.vi[2]]);
        zero += ON_CrossProduct(b - a, c - a).Length() <= tol * tol;
    }
    std::printf("  sdf exact: %d faces, %d of no area, %d taken out\n", r.mesh.FaceCount(), zero, r.zeroAreaDropped);
    CHECK(zero == 0);
    ON_Mesh c(r.mesh);
    c.CombineIdenticalVertices(true, true);
    CHECK(c.IsClosed());
}

// Item 26 / A3: a mesh box minus a mesh cylinder: the box's faces round the hole meshed again, no spiky triangles, still
// closed and valid.
TEST(fixes_58h_mesh_boolean_even_rim)
{
    std::array<ON_3dPoint, 8> c{ON_3dPoint(0, 0, 0),   ON_3dPoint(20, 0, 0),  ON_3dPoint(20, 20, 0), ON_3dPoint(0, 20, 0),
                                ON_3dPoint(0, 0, 10),  ON_3dPoint(20, 0, 10), ON_3dPoint(20, 20, 10), ON_3dPoint(0, 20, 10)};
    auto box = dn::meshBox(c, 10, 10, 5);
    auto cyl = dn::meshRound(ON_Circle(ON_Plane(ON_3dPoint(10.3, 9.7, -5), ON_3dVector::ZAxis), 4.1), 20, 4.1, 1, 32, dn::MeshCapStyle::Triangles);
    CHECK(box && cyl);
    const dn::MeshBooleanResult r = dn::meshBoolean(*box, *cyl, dn::MeshBoolOp::Difference);
    CHECK(r.meshes.size() == 1);
    if (r.meshes.empty()) return;
    const ON_Mesh& m = r.meshes[0];
    const dn::TriangleQuality q = dn::triangleQuality(m);
    std::printf("  mesh boolean: %d triangles, min angle %.2f, mean min angle %.1f, %d regions even\n", q.triangles, q.minAngle,
                q.meanMinAngle, r.evenRegions);
    CHECK(r.evenRegions >= 2);  // top and bottom round the hole
    CHECK(m.IsClosed());
    CHECK(dn::meshSignedVolume(m) > 0);
    CHECK(std::abs(dn::meshSignedVolume(m) - (4000 - 10 * 32 * 0.5 * 4.1 * 4.1 * std::sin(2 * ON_PI / 32))) < 1);
    // The flat faces' triangles (normals straight up or down) are no longer spiky.
    double worstFlat = 180;
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        const ON_3dPoint a(m.m_V[f.vi[0]]), b(m.m_V[f.vi[1]]), d(m.m_V[f.vi[2]]);
        ON_3dVector n = ON_CrossProduct(b - a, d - a);
        if (!n.Unitize() || std::abs(n.z) < 0.999) continue;
        auto ang = [](const ON_3dPoint& p, const ON_3dPoint& q2, const ON_3dPoint& r2) {
            ON_3dVector u = q2 - p, v = r2 - p;
            u.Unitize(), v.Unitize();
            return std::acos(std::clamp(u * v, -1.0, 1.0)) * 180 / ON_PI;
        };
        worstFlat = std::min({worstFlat, ang(a, b, d), ang(b, d, a), ang(d, a, b)});
    }
    std::printf("  worst angle on the flat faces %.2f\n", worstFlat);
    CHECK(worstFlat > 5);  // 0.11 degrees before (DN_MESHBOOL_NO_EVEN=1), 7.4 now
}

// B11 (batch46 line 253): intent with no op= reads the words as a mass only when they name architecture.
TEST(fixes_58h_intent_no_op_names_architecture)
{
    using dn::arch::mass::say::namesArchitecture;
    CHECK(namesArchitecture("a tower twisted 30 degrees"));
    CHECK(namesArchitecture("flowing office building like Hadid"));
    CHECK(namesArchitecture("扭转 30 度的塔"));
    CHECK(namesArchitecture("pixel-stacked housing"));
    CHECK(!namesArchitecture("a twisted vase"));
    CHECK(!namesArchitecture("a flowing bench, smooth and soft"));
    CHECK(!namesArchitecture("crumpled metal sculpture"));
}

// B12 (item 15): NamePendant, NameRing with Scale=Auto in a metre model (tolerance 1 mm): a pendant's letters are made at
// a pendant's size, to a tolerance of their own, not refused as smaller than the model's tolerance.
TEST(fixes_58h_lettering_auto_in_metres)
{
    for (const char* line : {"Text=\"Anna\"", "Text=I"}) {
        dn::Document doc;
        doc.setUnits(ON::LengthUnitSystem::Meters);
        doc.setAbsoluteTolerance(0.001);
        dn::CommandRunner run{doc};
        std::string said;
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        run.onCancelled([&](const std::string& m) { said += m + "\n"; });
        const bool ring = std::string(line) == "Text=I";
        run.start(ring ? "NameRing" : "NamePendant", line);
        run.input(dn::Input::enter());
        CHECK(!run.active());
        CHECK(!doc.objects().empty());
        if (doc.objects().empty()) std::printf("  %s said: %s\n", ring ? "NameRing" : "NamePendant", said.c_str());
        // A pendant's size in metres (a few centimetres), not a building's.
        ON_BoundingBox bb;
        for (const auto& o : doc.objects()) bb.Union(o.geometry->BoundingBox());
        CHECK(bb.IsValid() && bb.Diagonal().Length() < 0.2 && bb.Diagonal().Length() > 0.005);
    }
}

// B16 (batch46 line 259): find_commands finds modifiers by plain words.
TEST(fixes_58h_modifiers_by_words)
{
    auto names = [](const std::string& q) {
        std::string out;
        for (const auto* k : dn::modifierKindsForQuery(q)) out += std::string(k->name) + " ";
        return out;
    };
    CHECK(has(names("twist modifier"), "Twist"));
    CHECK(names("twist modifier").rfind("Twist", 0) == 0);
    CHECK(has(names("a live bend I can change later, as a modifier"), "Bend"));
    CHECK(!names("modifier").empty());          // the word alone: every kind
    CHECK(has(names("taper"), "Taper"));       // a kind's own name
    CHECK(names("round the edges of a solid").empty());  // no modifier asked, no kind named
}

// B9 (item 14): describe_node gives an example's metre values in the model's units, so it runs as it is in a millimetre
// model (terrain.plane's 60 m wide ground: 60000).
TEST(fixes_58h_node_example_in_model_units)
{
    const dn::NodeGuide* g = dn::findNodeGuide("terrain.plane");
    const dn::nodes::NodeKind* k = dn::nodes::findKind("terrain.plane");
    CHECK(g && k);
    if (!g || !k) return;
    const std::string mm = dn::nodeGuideJson(*g, *k, 1000), m = dn::nodeGuideJson(*g, *k, 1), plain = dn::nodeGuideJson(*g, *k);
    CHECK(has(mm, "port=Width value=60000  (60 m, in the model's units)"));
    CHECK(has(mm, "port=Grade value=0.1\""));  // not a length: as it is
    CHECK(has(m, "port=Width value=60  (60 m"));
    CHECK(has(plain, "port=Width value=60  (metres"));
    const dn::NodeGuide* u = dn::findNodeGuide("urban.blocks");
    const dn::nodes::NodeKind* uk = dn::nodes::findKind("urban.blocks");
    if (u && uk) CHECK(has(dn::nodeGuideJson(*u, *uk, 1000), "value=200000,160000,0;100000,185000,0;0,160000,0"));
}
