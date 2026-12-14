// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Broken objects read from files (docs/commands/open_broken_objects.md, section 5).
#include <cmath>
#include <filesystem>
#include <memory>

#include "core/Check.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box(double x0 = 0)
{
    ON_3dPoint c[8] = {P(x0, 0, 0), P(x0 + 10, 0, 0), P(x0 + 10, 10, 0), P(x0, 10, 0),
                       P(x0, 0, 10), P(x0 + 10, 0, 10), P(x0 + 10, 10, 10), P(x0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// A box with one edge's curve moved 1 off its faces (openNURBS finds it not valid).
ON_Brep broken(double x0 = 0)
{
    ON_Brep b(*box(x0));
    b.m_C3[b.m_E[0].m_c3i]->Translate(ON_3dVector(0, 0, 1));
    return b;
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// A file with two good boxes and a broken one (written by openNURBS itself), read into a document.
struct Opened {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    dn::ObjectId good1 = 0, good2 = 0, bad = 0;
    int invalid = -1;
    explicit Opened(const std::string& path)
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        {
            ONX_Model model;
            model.AddModelGeometryComponent(box(0).release(), nullptr, true);
            model.AddModelGeometryComponent(new ON_Brep(broken(20)), nullptr, true);
            model.AddModelGeometryComponent(box(40).release(), nullptr, true);
            model.Write(path.c_str(), 7);
        }
        int skipped = 0;
        dn::read3dm(doc, path, nullptr, &skipped, &invalid);
        for (const auto& o : doc.objects()) (o.broken ? bad : (good1 ? good2 : good1)) = o.id;
    }
};
}  // namespace

TEST(broken_1_to_4_open_save_find)
{
    const auto dir = std::filesystem::temp_directory_path();
    const std::string in = (dir / "dnurbs_broken_in.3dm").string(), out = (dir / "dnurbs_broken_out.3dm").string();
    Opened s(in);
    // 1: all three in, one counted broken.
    CHECK(s.doc.objects().size() == 3 && s.invalid == 1 && s.bad && s.good1 && s.good2);
    // 2: saved straight away and read again: still three, the broken one as it was (same faces and edges).
    CHECK(dn::write3dm(s.doc, out));
    dn::Document again;
    int skipped = 0, invalid = 0;
    CHECK(dn::read3dm(again, out, nullptr, &skipped, &invalid));
    CHECK(again.objects().size() == 3 && invalid == 1);
    for (const auto& o : again.objects())
        if (o.broken) {
            const auto* b = ON_Brep::Cast(o.geometry.get());
            CHECK(b && b->m_F.Count() == 6 && b->m_E.Count() == 12 && !b->IsValid());
        }
    // 3: SelBadObjects picks it.
    s.run.typed("SelBadObjects");
    CHECK(s.doc.selected().size() == 1 && s.doc.isSelected(s.bad));
    // 4: Check says why.
    s.run.typed("Check");
    CHECK(has(s.said, "NOT valid — an edge does not lie on its face (off by 1)"));
    std::filesystem::remove(in);
    std::filesystem::remove(out);
}

TEST(broken_5_to_10_commands)
{
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_broken_cmd.3dm").string();
    Opened s(path);
    // 5: Move takes it (still broken, moved), and one undo brings it back.
    s.doc.setSelection({s.bad});
    s.run.typed("Move");
    s.run.typed("0,0,0");
    s.run.typed("0,50,0");
    const dn::Object* o = s.doc.find(s.bad);
    CHECK(o && o->broken && std::abs(o->geometry->BoundingBox().m_min.y - 50) < 1e-9);
    s.run.typed("Undo");
    CHECK(std::abs(s.doc.find(s.bad)->geometry->BoundingBox().m_min.y) < 1e-9);
    // Copy keeps the copy (broken too).
    s.doc.setSelection({s.bad});
    s.run.typed("Copy");
    s.run.typed("0,0,0");
    s.run.typed("0,80,0");
    s.run.typed("");
    CHECK(s.doc.objects().size() == 4 && s.doc.objects().back().broken);
    s.run.typed("Undo");
    // 6: BooleanUnion with it among the objects: refused, and said why.
    s.said.clear();
    s.doc.setSelection({s.bad, s.good1});
    s.run.typed("BooleanUnion");
    CHECK(!s.run.active() && has(s.said, "1 selected object is not valid: Check tells why") && s.doc.objects().size() == 3);
    // Chosen after starting (Enter with it selected): refused too, the command keeps waiting.
    s.said.clear();
    s.doc.clearSelection();
    s.run.typed("BooleanUnion");
    s.doc.setSelection({s.bad, s.good1});
    s.run.typed("");
    CHECK(s.run.active() && has(s.said, "not valid"));
    s.run.input(dn::Input::escape());
    // 7: Shell, a face of it clicked: not taken.
    s.said.clear();
    s.doc.clearSelection();
    s.run.typed("Shell");
    s.run.input(dn::Input::pickedFace(s.bad, 0, P(25, 5, 0)));
    CHECK(s.run.active() && has(s.said, "not valid"));
    s.run.input(dn::Input::escape());
    // 8: Explode: six faces; the good ones good objects, the broken ones (those along the moved edge) kept, marked.
    s.doc.setSelection({s.bad});
    s.run.typed("Explode");
    size_t pieces = 0, stillBroken = 0;
    for (const auto& ob : s.doc.objects())
        if (ob.id != s.good1 && ob.id != s.good2) ++pieces, stillBroken += ob.broken;
    CHECK(pieces == 6 && stillBroken >= 1 && stillBroken < 6);
    s.run.typed("Undo");
    // 10: Delete it, undo: back, still marked broken.
    s.doc.setSelection({s.bad});
    s.run.typed("Delete");
    CHECK(!s.doc.find(s.bad));
    s.run.typed("Undo");
    CHECK(s.doc.find(s.bad) && s.doc.find(s.bad)->broken);
    std::filesystem::remove(path);
}

TEST(broken_9_shown_without_failing)
{
    // A face no mesh can be made of (a NaN in its surface): meshing gives nothing for it and does not hang or fail; the
    // document takes it only as broken.
    auto* srf = new ON_NurbsSurface(3, false, 4, 4, 4, 4);
    ON_MakeClampedUniformKnotVector(4, 4, srf->m_knot[0], 1);
    ON_MakeClampedUniformKnotVector(4, 4, srf->m_knot[1], 1);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) srf->SetCV(i, j, P(i, j, (i == 1 && j == 2) ? std::nan("") : 0));
    ON_Brep b;
    ON_Surface* raw = srf;
    b.Create(raw);
    CHECK(!b.IsValid());
    CHECK(dn::meshBrep(b, dn::displaySettings(b)).vertices.empty());
    dn::Document doc;
    CHECK(doc.add(b) == 0 && doc.add(b, -1, nullptr, true) != 0);
    // The broken box meshes as usual.
    const ON_Brep bb = broken();
    CHECK(!dn::meshBrep(bb, dn::displaySettings(bb)).vertices.empty());
}
