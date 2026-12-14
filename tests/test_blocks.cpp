// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Blocks (docs/commands/blocks.md, section 5). Files go to build/test_files_blocks (nested_mirrored.3dm is also the file
// to open in the app by hand).
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>

#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "testing.h"
#include "timing.h"

namespace {
namespace fs = std::filesystem;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_Xform turn(double angle)
{
    ON_Xform r;
    r.Rotation(angle, ON_3dVector::ZAxis, ON_origin);
    return r;
}

std::string tempFile(const char* name)
{
    // Card 56A: this test process's own temporary folder (the build folder was shared by runs at the same time).
    const fs::path dir = fs::temp_directory_path() / "test_files_blocks";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / name).string();
}

bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) < tol; }

const ON_InstanceRef* refOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? dn::instanceRef(*o) : nullptr;
}

std::vector<dn::ObjectId> instancesOf(const dn::Document& doc, const std::string& name)
{
    const dn::BlockDefinition* b = doc.blockNamed(name);
    return b ? dn::blockInstances(doc, b->id) : std::vector<dn::ObjectId>{};
}

// Two lines (an L) made into block "A" with its base at (10, 0); the instance's id.
dn::ObjectId makeA(dn::Document& doc, dn::CommandRunner& run)
{
    const dn::ObjectId l1 = doc.add(ON_LineCurve(P(10, 0), P(12, 0)));
    const dn::ObjectId l2 = doc.add(ON_LineCurve(P(10, 0), P(10, 3)));
    doc.setSelection({l1, l2});
    run.start("Block");
    run.input(dn::Input::picked(P(10, 0)));
    run.typed("A");
    return doc.selected().empty() ? 0 : doc.selected()[0];
}

// The world points of what an instance draws (each piece's display points moved).
std::vector<ON_3dPoint> drawnPoints(const dn::Document& doc, dn::ObjectId id)
{
    std::vector<ON_3dPoint> out;
    for (const dn::BlockPiece& p : dn::blockPieces(doc, *doc.find(id)))
        for (ON_3dPoint q : dn::displayPoints(*p.geometry)) {
            q.Transform(p.xf);
            out.push_back(q);
        }
    return out;
}

}  // namespace

TEST(blocks_2_make_and_count)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const dn::ObjectId a = makeA(doc, run);
    CHECK(a != 0);
    CHECK(doc.objects().size() == 1);  // the two lines replaced by one instance
    CHECK(doc.blocks().size() == 1 && doc.blocks()[0].name == "A" && doc.blocks()[0].members.size() == 2);
    // The base point lands where it was: the instance draws the lines where they were.
    const auto pts = drawnPoints(doc, a);
    CHECK(pts.size() >= 4 && near(pts[0], P(10, 0)) && near(pts[1], P(12, 0)));
    // Three copies.
    for (int i = 1; i <= 3; ++i) {
        doc.setSelection({a});
        run.start("Copy");
        run.input(dn::Input::picked(P(0, 0)));
        run.input(dn::Input::picked(P(0, 10.0 * i)));
        run.input(dn::Input::enter());
    }
    CHECK(instancesOf(doc, "A").size() == 4);
    doc.setSelection({a});
    run.start("BlockInstances");
    CHECK(doc.selected().size() == 4);
    // The definition is untouched by moving an instance: Move changes the instance's transform only.
    doc.setSelection({a});
    run.start("Move");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(5, 0)));
    CHECK(near(drawnPoints(doc, a)[0], P(15, 0)));
    CHECK(near(doc.blocks()[0].members[0].object.geometry->BoundingBox().Min(), P(0, 0)));
    // Rotate and Mirror too.
    doc.setSelection({a});
    run.start("Mirror");
    run.input(dn::Input::picked(P(0, -100)));
    run.input(dn::Input::picked(P(0, 100)));
    // Mirror makes a mirrored copy; the original stays as it was.
    const dn::ObjectId m = doc.objects().back().id;
    CHECK(!dn::isMirrored(refOf(doc, a)->m_xform) && dn::isMirrored(refOf(doc, m)->m_xform));
    doc.clearSelection();
    run.start("SelMirroredBlocks");
    CHECK(doc.selected().size() == 1 && doc.selected()[0] == m);
    doc.clearSelection();
    run.start("MirroredBlockInstances");
    CHECK(doc.selected().size() == 1);
    doc.clearSelection();
    run.start("SelBlockInstance");
    CHECK(doc.selected().size() == 5);
    doc.clearSelection();
    run.start("SelBlockInstanceNamed");
    run.typed("a");  // any case
    CHECK(doc.selected().size() == 5);
}

TEST(blocks_3_block_edit_one_undo)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const dn::ObjectId a = makeA(doc, run);
    std::vector<dn::ObjectId> all = {a};
    for (int i = 1; i <= 3; ++i) all.push_back(dn::addInstance(doc, doc.blocks()[0].id, ON_Xform::TranslationTransformation(0, 10.0 * i, 0)));
    const size_t steps = doc.undoCount();
    doc.setSelection({a});
    run.start("BlockEdit");
    CHECK(doc.blockEdit().has_value());
    // Two working copies made where the instance is; the others fade and cannot be picked.
    std::vector<dn::ObjectId> work;
    for (const dn::Object& o : doc.objects())
        if (doc.inBlockEdit(o)) work.push_back(o.id);
    CHECK(work.size() == 2);
    CHECK(!doc.isSelectable(*doc.find(all[1])) && doc.fadedForBlockEdit(*doc.find(all[1])));
    CHECK(!doc.isVisible(*doc.find(a)));  // the instance itself is shown by its working copies
    // Change one line with a command (Move its second line up 1).
    doc.setSelection({work[1]});
    run.start("Move");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(0, 1)));
    // Undo goes back to the start of BlockEdit and redo forward again (still editing).
    CHECK(doc.undo());  // the move
    CHECK(doc.blockEdit().has_value());
    CHECK(doc.redo());
    run.start("BlockEditClose");
    CHECK(!doc.blockEdit().has_value());
    CHECK(doc.objects().size() == 4);
    // Every instance changed: its second line now starts at y = 1 in block coordinates.
    for (dn::ObjectId id : all) {
        const auto pts = drawnPoints(doc, id);
        const ON_3dPoint origin = refOf(doc, id)->m_xform * ON_origin;
        CHECK(pts.size() >= 4 && near(pts[2], origin + ON_3dVector(0, 1, 0)));
    }
    // One undo step for the whole edit, back to how it was.
    CHECK(doc.undoCount() == steps + 1);
    CHECK(doc.undoName() == "BlockEdit");
    CHECK(doc.undo());
    CHECK(doc.objects().size() == 4);
    CHECK(near(drawnPoints(doc, a)[2], P(10, 0)));
    // Discard: nothing changes, no step left.
    doc.setSelection({a});
    run.start("BlockEdit");
    run.start("BlockEditClose", "Discard");
    CHECK(!doc.blockEdit().has_value() && doc.objects().size() == 4 && doc.undoCount() == steps);
    // Card 39R2: undo back to the start of an edit, then once more: the edit ends as with Discard (the working copies
    // go, the block and its instances as they were, no step left, nothing to redo).
    doc.setSelection({a});
    run.start("BlockEdit");
    CHECK(doc.blockEdit().has_value() && doc.objects().size() == 6);
    std::vector<dn::ObjectId> work2;
    for (const dn::Object& o : doc.objects())
        if (doc.inBlockEdit(o)) work2.push_back(o.id);
    doc.setSelection({work2[0]});
    run.start("Move");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(0, 2)));
    CHECK(doc.undo());  // the move
    CHECK(doc.blockEdit().has_value());
    run.start("Undo");  // the start of the edit: leaves it
    CHECK(!doc.blockEdit().has_value());
    CHECK(doc.objects().size() == 4 && doc.undoCount() == steps && !doc.canRedo());
    CHECK(doc.isVisible(*doc.find(a)) && doc.isSelectable(*doc.find(all[1])));
    CHECK(near(drawnPoints(doc, a)[2], P(10, 0)));
    // Right after BlockEdit (nothing changed yet) one undo leaves it.
    doc.setSelection({a});
    run.start("BlockEdit");
    CHECK(doc.undo() && !doc.blockEdit().has_value() && doc.objects().size() == 4 && doc.undoCount() == steps);
}

TEST(blocks_4_unique_block)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const dn::ObjectId a = makeA(doc, run);
    const dn::ObjectId b = dn::addInstance(doc, doc.blocks()[0].id, ON_Xform::TranslationTransformation(0, 10, 0));
    doc.setSelection({b});
    run.start("CreateUniqueBlock");
    CHECK(doc.blocks().size() == 2);
    CHECK(refOf(doc, a)->m_instance_definition_uuid != refOf(doc, b)->m_instance_definition_uuid);
    doc.setSelection({b});
    run.start("BlockEdit");
    for (const dn::Object& o : dn::Objects(doc.objects()))
        if (doc.inBlockEdit(o)) doc.remove(o.id), doc.add(ON_LineCurve(P(0, 0), P(0, 50)));  // changed beyond recognition
    run.start("BlockEditClose");
    CHECK(near(drawnPoints(doc, a)[1], P(12, 0)));  // the first one stays
    CHECK(drawnPoints(doc, b).size() == 2 * doc.blocks()[1].members.size());
    CHECK(near(drawnPoints(doc, b).back(), P(0, 50)));
}

TEST(blocks_1_5_file_nested_mirrored)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // Inner block "Bolt": a red circle (its own colour) and a line by parent; outer block "Plate": a rectangle and two
    // Bolts (nested). Instances of Plate: one plain, one mirrored, one turned and scaled.
    dn::BlockDefinition bolt;
    bolt.id = ON_CreateId();
    bolt.name = "Bolt";
    {
        dn::BlockMember c;
        c.object.geometry = std::make_shared<ON_ArcCurve>(ON_Circle(P(0, 0), 0.5));
        c.object.color = ON_Color(220, 30, 30);
        dn::BlockMember l;
        l.object.geometry = std::make_shared<ON_LineCurve>(P(-0.5, 0), P(0.5, 0));
        l.colorByParent = true;
        bolt.members = {c, l};
    }
    doc.setBlock(bolt);
    dn::BlockDefinition plate;
    plate.id = ON_CreateId();
    plate.name = "Plate";
    {
        ON_Polyline r;
        for (const ON_3dPoint& p : {P(0, 0), P(6, 0), P(6, 3), P(0, 3), P(0, 0)}) r.Append(p);
        dn::BlockMember m;
        m.object.geometry = std::make_shared<ON_PolylineCurve>(r);
        plate.members.push_back(m);
        for (double x : {1.5, 4.5}) {
            auto ref = std::make_shared<ON_InstanceRef>();
            ref->m_instance_definition_uuid = bolt.id;
            ref->m_xform = ON_Xform::TranslationTransformation(x, 1.5, 0);
            dn::BlockMember b;
            b.object.geometry = ref;
            b.colorByParent = true;
            plate.members.push_back(b);
        }
    }
    doc.setBlock(plate);
    const dn::ObjectId plain = dn::addInstance(doc, plate.id, ON_Xform::TranslationTransformation(0, 0, 0));
    const dn::ObjectId mirrored = dn::addInstance(doc, plate.id, ON_Xform::MirrorTransformation(ON_Plane(P(-2, 0), ON_3dVector::XAxis).plane_equation));
    const dn::ObjectId turned =
        dn::addInstance(doc, plate.id, ON_Xform::TranslationTransformation(0, 10, 0) * turn(ON_PI / 6) *
                                           ON_Xform::DiagonalTransformation(2));
    doc.setObjectColor(plain, ON_Color(0, 0, 255));
    CHECK(dn::isMirrored(refOf(doc, mirrored)->m_xform) && !dn::isMirrored(refOf(doc, turned)->m_xform));
    // Pieces: rectangle + 2 x (circle + line); the bolt's line takes the plain instance's blue (by parent, two levels).
    const auto pieces = dn::blockPieces(doc, *doc.find(plain));
    CHECK(pieces.size() == 5);
    CHECK(pieces[1].color == ON_Color(220, 30, 30) && pieces[2].color == ON_Color(0, 0, 255));
    const ON_BoundingBox mbox = doc.find(mirrored)->geometry->BoundingBox();
    CHECK(std::abs(mbox.m_min.x - -10) < 1e-6 && std::abs(mbox.m_max.x - -4) < 1e-6);

    const std::string path = tempFile("nested_mirrored.3dm");
    std::string err;
    CHECK(dn::write3dm(doc, path, &err));
    // What openNURBS itself reads (as Rhino would): two definitions, three instances, members hidden in definitions.
    {
        ONX_Model model;
        CHECK(model.Read(path.c_str()));
        int idefs = 0, refs = 0, members = 0;
        ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::InstanceDefinition);
        for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent()) ++idefs;
        ONX_ModelComponentIterator git(model, ON_ModelComponent::Type::ModelGeometry);
        for (const ON_ModelComponent* mc = git.FirstComponent(); mc; mc = git.NextComponent()) {
            const auto* mg = ON_ModelGeometryComponent::Cast(mc);
            if (mg->Attributes(nullptr)->IsInstanceDefinitionObject()) ++members;
            else if (ON_InstanceRef::Cast(mg->Geometry(nullptr))) ++refs;
        }
        CHECK(idefs == 2 && refs == 3 && members == 5);
    }
    dn::Document back;
    CHECK(dn::read3dm(back, path, &err));
    CHECK(back.blocks().size() == 2 && back.objects().size() == 3);
    CHECK(back.blockNamed("Plate") && back.blockNamed("Plate")->members.size() == 3);
    CHECK(back.blockNamed("Bolt")->members[1].colorByParent);
    CHECK(instancesOf(back, "Plate").size() == 3);
    CHECK(dn::notShownSummary(back).empty());  // all shown now
    for (size_t i = 0; i < 3; ++i) {
        const ON_BoundingBox b0 = doc.objects()[i].geometry->BoundingBox(), b1 = back.objects()[i].geometry->BoundingBox();
        CHECK(near(b0.m_min, b1.m_min) && near(b0.m_max, b1.m_max));
    }
    CHECK(back.find(back.objects()[0].id)->uuid == doc.objects()[0].uuid);  // IDs kept
    // 6: Explode the nested (plain) instance: one level: the rectangle and two Bolt instances, where they were.
    const dn::ObjectId p0 = back.objects()[0].id;
    const auto before = drawnPoints(back, p0);
    back.setSelection({p0});
    dn::CommandRunner run2{back};
    run2.start("Explode");
    CHECK(back.objects().size() == 5);
    int bolts = 0;
    std::vector<ON_3dPoint> after;
    for (const dn::Object& o : back.objects()) {
        if (const ON_InstanceRef* r = dn::instanceRef(o)) {
            bolts += r->m_instance_definition_uuid == back.blockNamed("Bolt")->id;
            if (r->m_instance_definition_uuid == back.blockNamed("Bolt")->id) {
                const auto pts = drawnPoints(back, o.id);
                after.insert(after.end(), pts.begin(), pts.end());
            }
        } else if (o.id > p0) {
            for (const ON_3dPoint& q : dn::displayPoints(*o.geometry)) after.push_back(q);
        }
    }
    CHECK(bolts == 2);
    ON_BoundingBox bb, ba;
    for (const auto& q : before) bb.Set(q, true);
    for (const auto& q : after) ba.Set(q, true);
    CHECK(near(bb.m_min, ba.m_min, 1e-4) && near(bb.m_max, ba.m_max, 1e-4));
    CHECK(back.undo());
    CHECK(back.objects().size() == 3);
}

TEST(blocks_7_thousand_instances)
{
    dn::Document doc;
    dn::BlockDefinition b;
    b.id = ON_CreateId();
    b.name = "Peg";
    ON_3dPoint c[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 3), P(1, 0, 3), P(1, 1, 3), P(0, 1, 3)};
    dn::BlockMember m;
    m.object.geometry = std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
    b.members = {m};
    doc.setBlock(b);
    for (int i = 0; i < 1000; ++i) dn::addInstance(doc, b.id, ON_Xform::TranslationTransformation(2.0 * (i % 40), 2.0 * (i / 40), 0));
    const auto t0 = std::chrono::steady_clock::now();
    size_t n = 0;
    for (const dn::Object& o : doc.objects()) n += dn::blockPieces(doc, o).size();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(n == 1000);
    CHECK(ms < testing::loadScaled(50));  // what a frame walks through to draw them all: no geometry copied
    const std::string path = tempFile("thousand.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    const auto t1 = std::chrono::steady_clock::now();
    CHECK(dn::read3dm(back, path));
    const double readMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    CHECK(back.objects().size() == 1000 && back.blocks().size() == 1);
    CHECK(readMs < testing::loadScaled(3000));
    // A file can be 1000 instances of one definition: written once.
    std::printf("  thousand.3dm: %llu bytes, read in %.0f ms\n", (unsigned long long)fs::file_size(path), readMs);
    CHECK(fs::file_size(path) < 1500000);
}

TEST(blocks_misc_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const dn::ObjectId a = makeA(doc, run);
    // BlockResetScale: scaled 3x and turned: back to 1, turning and place kept.
    const ON_Xform turnScale = ON_Xform::TranslationTransformation(5, 5, 0) * turn(ON_PI / 2) *
                               ON_Xform::DiagonalTransformation(3);
    {
        ON_InstanceRef r(*refOf(doc, a));
        r.m_xform = turnScale;
        doc.replace(a, r);
    }
    doc.setSelection({a});
    run.start("BlockResetScale");
    const ON_Xform& x = refOf(doc, a)->m_xform;
    CHECK(near(x * ON_origin, P(5, 5)));
    CHECK(near(x * ON_3dPoint(1, 0, 0), P(5, 6)));
    // AddObjectsToBlock: a point at (5, 7) world goes into the block where it is.
    const dn::ObjectId pt = doc.add(ON_Point(P(5, 7)));
    run.start("AddObjectsToBlock");
    doc.select(a);
    run.input(dn::Input::enter());
    doc.select(pt);
    run.input(dn::Input::enter());
    CHECK(!doc.find(pt) && doc.blocks()[0].members.size() == 3);
    CHECK(near(ON_Point::Cast(doc.blocks()[0].members[2].object.geometry.get())->point, P(2, 0)));
    // Insert by block name (existing block), at a point.
    run.start("Insert", "A");
    run.input(dn::Input::picked(P(100, 0)));
    CHECK(instancesOf(doc, "A").size() == 2);
    // Insert a file As=Block: one instance of a new block named after the file.
    dn::Document other;
    other.add(ON_LineCurve(P(0, 0), P(1, 1)));
    other.add(ON_Point(P(2, 2)));
    const std::string path = tempFile("part.3dm");
    CHECK(dn::write3dm(other, path));
    const size_t before = doc.objects().size();
    run.start("Insert", "As=Block " + path);
    run.input(dn::Input::picked(P(0, 50)));
    CHECK(doc.objects().size() == before + 1);
    CHECK(doc.blockNamed("part") && doc.blockNamed("part")->members.size() == 2);
    // Without As=Block the objects come in as they are.
    run.start("Insert", path);
    run.input(dn::Input::picked(P(0, 60)));
    CHECK(doc.objects().size() == before + 3);
    // A layer holding block geometry cannot be deleted.
    const int l = doc.addLayer({"Parts", ON_Color::Black});
    dn::BlockDefinition d = *doc.blockNamed("part");
    d.members[0].object.layer = l;
    doc.setBlock(d);
    std::string why;
    CHECK(!doc.deleteLayer(l, &why) && why.find("part") != std::string::npos);
    // Picking: a click on any piece takes the instance.
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(p.x * 10, -p.y * 10); };
    const auto under = dn::pickAll(doc, top, ON_2dPoint(1000 + 5, 0), 3);  // on A's first line at (100.5, 0)
    CHECK(!under.empty() && dn::instanceRef(*doc.find(under[0])));
    // BlockManager on the command line lists them.
    std::string said;
    run.onMessage([&](const std::string& s) { said += s; });
    run.start("BlockManager");
    CHECK(said.find("\"A\" (2 instances)") != std::string::npos);
}
