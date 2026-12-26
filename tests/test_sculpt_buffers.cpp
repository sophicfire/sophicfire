// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Roadmap 15, the buffers of a Sculpt stroke (docs/commands/sculpt_ai.md, 11.3): a mesh whose faces stay through the
// stroke keeps no mesh from the stroke's start and no master display mesh. What must still hold: each stroke's undo step
// is exact (places, normals, the mask), the display mesh shown at every move is the mesh, and nothing holds the mesh the
// stroke began with.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Meshing.h"
#include "core/Sculpt.h"
#include "testing.h"

namespace {

ON_3dPoint at(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::rememberedSculpt() = dn::SculptSettings{};
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    void drag(const ON_Line& ray, int part)
    {
        run.setCursorRay(ray, {});
        dn::Input in;
        in.kind = dn::Input::Kind::Drag;
        in.part = part;
        run.input(in);
    }
    void stroke(const std::vector<ON_Line>& rays)
    {
        for (size_t k = 0; k <= rays.size(); ++k) drag(rays[std::min(k, rays.size() - 1)], k == 0 ? 0 : k == rays.size() ? 2 : 1);
    }
    std::shared_ptr<const ON_Geometry> geometry(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry : nullptr;
    }
    const ON_Mesh* mesh(dn::ObjectId id) const { return ON_Mesh::Cast(geometry(id).get()); }
};

// A ray along -X onto (y, z) from the +X side.
ON_Line fromRight(double y, double z) { return ON_Line(at(50, y, z), at(-50, y, z)); }

// A ball of quads (triangles at the poles), its seam's vertices doubled; with double-precision vertices when asked.
ON_Mesh ball(double r, int around, int rings, bool dbl)
{
    ON_Mesh m;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i <= around; ++i) {
            const double v = ON_PI * j / rings - ON_PI / 2, u = 2 * ON_PI * (i % around) / around;
            ON_3dPoint p(r * std::cos(v) * std::cos(u), r * std::cos(v) * std::sin(u), r * std::sin(v));
            for (int a = 0; a < 3; ++a)
                if (std::abs(p[a]) < 1e-9) p[a] = 0;
            m.m_V.Append(ON_3fPoint(p));
            m.m_N.Append(ON_3fVector(ON_3dVector(p) / r));
        }
    auto corner = [&](int i, int j) { return i + j * (around + 1); };
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < around; ++i) {
            ON_MeshFace f;
            f.vi[0] = corner(i, j), f.vi[1] = corner(i + 1, j), f.vi[2] = corner(i + 1, j + 1), f.vi[3] = corner(i, j + 1);
            if (j == 0) f.vi[1] = f.vi[2], f.vi[2] = f.vi[3];
            else if (j == rings - 1) f.vi[3] = f.vi[2];
            m.m_F.Append(f);
        }
    if (dbl) m.UpdateDoublePrecisionVertices();
    return m;
}

// All of a mesh that a stroke may change.
struct Snap {
    std::vector<ON_3dPoint> places;
    std::vector<ON_3fPoint> singles;
    std::vector<ON_3fVector> normals;
    std::vector<float> mask;
    bool operator==(const Snap& o) const
    {
        if (places.size() != o.places.size() || mask != o.mask) return false;
        for (size_t k = 0; k < places.size(); ++k)
            if (!(places[k] == o.places[k]) || !(singles[k] == o.singles[k]) || !(normals[k] == o.normals[k])) return false;
        return true;
    }
    bool operator!=(const Snap& o) const { return !(*this == o); }
};
Snap snapOf(const ON_Mesh* m)
{
    Snap s;
    if (!m) return s;
    for (int v = 0; v < m->VertexCount(); ++v) {
        s.places.push_back(m->Vertex(v));
        s.singles.push_back(m->m_V[v]);
        s.normals.push_back(m->m_N[v]);
    }
    s.mask = dn::sculptMask(*m);
    s.mask.resize(size_t(m->VertexCount()), 0.f);
    return s;
}

}  // namespace

// Five strokes one over the other (Clay, Mask, Clay across the mask, Move, Smooth there and back over one place), each
// taken back and made again inside Sculpt and after it: every state is the one it was, to the last bit of every place,
// normal and mask value. (The step's "before" used to be read from the whole mesh kept from the stroke's start; it is
// noted now the first time a move changes a vertex.)
TEST(sculpt_buffers_undo_from_notes_is_exact)
{
    for (const bool dbl : {false, true}) {
        Session s;
        const auto id = s.doc.add(ball(5, 96, 48, dbl));
        s.doc.setSelection({id});
        std::vector<Snap> states{snapOf(s.mesh(id))};
        s.type({"Sculpt", "Symmetry=Off", "DynamicTopology=Off", "Brush=Clay", "Radius=1.5", "Strength=60"});
        s.stroke({fromRight(0, 0), fromRight(0.4, 0), fromRight(0.8, 0.2), fromRight(1.2, 0.5), fromRight(1.6, 0.6)});
        states.push_back(snapOf(s.mesh(id)));
        s.type({"Brush=Mask", "Radius=1.2", "Strength=100"});
        s.stroke({fromRight(0.8, 0.2), fromRight(1.0, 0.4), fromRight(1.3, 0.5)});
        states.push_back(snapOf(s.mesh(id)));
        s.type({"Brush=Clay", "Radius=1.5", "Strength=80"});
        s.stroke({fromRight(-0.5, 0.2), fromRight(0.2, 0.3), fromRight(0.9, 0.3), fromRight(1.6, 0.4), fromRight(2.2, 0.4)});
        states.push_back(snapOf(s.mesh(id)));
        s.type({"Brush=Move", "Radius=2", "Strength=50"});
        s.stroke({fromRight(-1.5, -1), fromRight(-1.5, -0.6), fromRight(-1.4, -0.2), fromRight(-1.2, 0.2)});
        states.push_back(snapOf(s.mesh(id)));
        s.type({"Brush=Smooth", "Radius=1.5", "Strength=100"});
        s.stroke({fromRight(0, 0), fromRight(0.6, 0.1), fromRight(1.2, 0.3), fromRight(0.6, 0.1), fromRight(0, 0), fromRight(0.6, 0.1)});
        states.push_back(snapOf(s.mesh(id)));
        CHECK(s.run.active());
        for (size_t k = 1; k < states.size(); ++k) CHECK(states[k] != states[k - 1]);
        CHECK(states[2].places == states[1].places);  // the Mask stroke moved nothing
        CHECK(states[2].mask != states[1].mask);
        const size_t n = states.size() - 1;
        // Inside Sculpt: back to the start, forward to the end.
        bool back = true, forward = true;
        for (size_t k = n; k-- > 0;) {
            s.type({"Undo"});
            back = back && snapOf(s.mesh(id)) == states[k];
        }
        CHECK(back);
        for (size_t k = 1; k <= n; ++k) {
            s.type({"Redo"});
            forward = forward && snapOf(s.mesh(id)) == states[k];
        }
        CHECK(forward);
        CHECK(s.run.active());
        // A stroke after the Redo starts from the mesh as it is, and is taken back to it.
        s.type({"Brush=Clay", "Radius=1", "Strength=60"});
        s.stroke({fromRight(0.3, -1), fromRight(0.8, -1)});
        CHECK(snapOf(s.mesh(id)) != states[n]);
        s.type({"Undo"});
        CHECK(snapOf(s.mesh(id)) == states[n]);
        // After Sculpt: the document's own Undo and Redo.
        s.run.input({dn::Input::Kind::Enter});
        CHECK(!s.run.active());
        CHECK(snapOf(s.mesh(id)) == states[n]);
        back = forward = true;
        for (size_t k = n; k-- > 0;) back = back && s.doc.undo() && snapOf(s.mesh(id)) == states[k];
        CHECK(back);
        for (size_t k = 1; k <= n; ++k) forward = forward && s.doc.redo() && snapOf(s.mesh(id)) == states[k];
        CHECK(forward);
        std::printf("  %s vertices: %zu strokes back and forward inside Sculpt and after it, every state exact\n",
                    dbl ? "double-precision" : "single-precision", n);
    }
}

// While a stroke is under way nothing holds the mesh it began with (it used to be kept whole to the stroke's end: with
// its display mesh, 184 MB at two million faces), and the display mesh shown at each move is the mesh at that move.
TEST(sculpt_buffers_nothing_held_from_the_strokes_start)
{
    Session s;
    const auto id = s.doc.add(ball(5, 160, 80, true));
    s.doc.setSelection({id});
    s.type({"Sculpt", "Symmetry=Off", "DynamicTopology=Off", "Brush=Clay", "Radius=1.5", "Strength=60"});
    auto shownIsTheMesh = [&] {
        const auto g = s.geometry(id);
        const auto* m = ON_Mesh::Cast(g.get());
        const auto shown = dn::cachedMesh(g);
        if (!m || !shown || shown->vertices.size() != size_t(m->VertexCount())) return false;
        // Its places are the mesh's exactly; its normals the mesh's as unit vectors (the mesh's are single precision).
        double placeOff = 0, normalOff = 0;
        for (int v = 0; v < m->VertexCount(); ++v) {
            placeOff = std::max(placeOff, shown->vertices[size_t(v)].DistanceTo(m->Vertex(v)));
            ON_3dVector n(m->m_N[v]);
            n.Unitize();
            normalOff = std::max(normalOff, (shown->normals[size_t(v)] - n).Length());
        }
        if (placeOff > 0 || normalOff > 1e-6) std::printf("  display off: places %.3g, normals %.3g\n", placeOff, normalOff);
        return placeOff == 0 && normalOff <= 1e-6;
    };
    bool shown = true, let = true;
    int moves = 0;
    for (int strokeNo = 0; strokeNo < 3; ++strokeNo) {
        const std::weak_ptr<const ON_Geometry> began = s.geometry(id);
        const double z = -0.6 + 0.6 * strokeNo;
        s.drag(fromRight(0, z), 0);
        for (int k = 1; k <= 6; ++k) {
            s.drag(fromRight(0.3 * k, z + 0.05 * k), 1);
            shown = shown && shownIsTheMesh();
            ++moves;
        }
        // Six moves on: the mesh as the stroke began is gone (the first stroke began with the mesh as it was added,
        // which the document's own history keeps: that one is not Sculpt's to let go).
        if (strokeNo > 0) let = let && began.expired();
        s.drag(fromRight(1.8, z + 0.3), 2);
        shown = shown && shownIsTheMesh();
    }
    CHECK(shown);
    CHECK(let);
    std::printf("  %d moves in three strokes: the display mesh was the mesh at each; no stroke's starting mesh was held\n", moves);
    // A Move stroke reads where its points were when it began: still exact after the others.
    const Snap before = snapOf(s.mesh(id));
    s.type({"Brush=Move", "Radius=2", "Strength=50"});
    s.stroke({fromRight(-1.5, -1), fromRight(-1.5, -0.5), fromRight(-1.4, 0)});
    CHECK(snapOf(s.mesh(id)) != before);
    CHECK(shownIsTheMesh());
    s.type({"Undo"});
    CHECK(snapOf(s.mesh(id)) == before);
    s.run.input({dn::Input::Kind::Enter});
    CHECK(shownIsTheMesh());
}
