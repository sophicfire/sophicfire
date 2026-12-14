// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// AddMissingBlockAttributeKeys, ConvertTextToBlockAttribute, ExportLinkedBlocks, LayerBook, NestedClippingDrawing,
// SetPerFaceColorByFacePack (docs/commands/blocks_layers_more.md, section 5).
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/Annotation.h"
#include "core/AnnotationStyles.h"
#include "core/BlockAttributes.h"
#include "core/Blocks.h"
#include "core/ClippingDrawing.h"
#include "core/ClippingPlane.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FacePacks.h"
#include "core/File3dm.h"
#include "core/LayerBook.h"
#include "core/LayerNames.h"
#include "core/Layouts.h"
#include "testing.h"

namespace fs = std::filesystem;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::string tempFile(const char* name)
{
    // Card 56A: this test process's own temporary folder (the build folder was shared by runs at the same time).
    const fs::path dir = fs::temp_directory_path() / "test_files_blocks_layers_more";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / name).string();
}

const std::string* userValue(const dn::Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return &v;
    return nullptr;
}

// A door block: a rectangle and the text "D-01"; the instance's id.
struct Doors {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> said;
    dn::ObjectId first = 0, second = 0;
    ON_UUID block = ON_nil_uuid;
    Doors()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        ON_Polyline pl;
        for (const ON_3dPoint& p : {P(0, 0), P(900, 0), P(900, 2100), P(0, 2100), P(0, 0)}) pl.Append(p);
        const dn::ObjectId frame = doc.add(ON_PolylineCurve(pl));
        ON_Plane at = ON_Plane::World_xy;
        at.origin = P(100, 1000);
        at.UpdateEquation();
        const dn::ObjectId text = doc.add(*dn::makeText("D-01", at, 100));
        first = dn::makeBlock(doc, {frame, text}, P(0, 0), "Door");
        block = doc.blockNamed("Door")->id;
        second = dn::addInstance(doc, block, ON_Xform::TranslationTransformation(2000, 0, 0));
        doc.clearUndo();
    }
    bool saidAny(const std::string& part) const
    {
        for (const auto& s : said)
            if (s.find(part) != std::string::npos) return true;
        return false;
    }
    // The text an instance shows (its block's text, fields worked out with the instance's values).
    std::string shown(dn::ObjectId instance) const
    {
        for (const dn::BlockPiece& p : dn::blockPieces(doc, *doc.find(instance)))
            if (ON_Text::Cast(p.geometry.get()))
                return dn::expandTextFields(doc, dn::annotationText(*p.geometry), &doc.find(instance)->userStrings);
        return {};
    }
};

}  // namespace

// The field's text and its parts.
TEST(blocks_layers_more_fields)
{
    const dn::BlockAttributeField f{"DoorNo", "Door number", "D-01"};
    const std::string t = dn::blockAttributeFieldText(f);
    CHECK(t == "%<BlockAttributeText(\"DoorNo\",\"Door number\",\"D-01\")>%");
    CHECK(dn::blockAttributeFields("Door " + t + " / " + t) == std::vector<dn::BlockAttributeField>{f});
    CHECK(dn::expandBlockAttributeFields("Door " + t) == "Door D-01");
    const std::vector<std::pair<std::string, std::string>> mine{{"DoorNo", "D-07"}};
    CHECK(dn::expandBlockAttributeFields("Door " + t, &mine) == "Door D-07");
    CHECK(dn::expandBlockAttributeFields("no fields") == "no fields");
    CHECK(dn::validAttributeKey("DoorNo") && !dn::validAttributeKey("") && !dn::validAttributeKey("a\"b") && !dn::validAttributeKey("<x>"));
    dn::Object o;
    o.geometry = std::shared_ptr<const ON_Geometry>(dn::makeText("Room 1.02 / east", ON_Plane::World_xy, 10).release());
    CHECK(dn::suggestedAttributeKey(o) == "Room102east");
    o.name = "Tag";
    CHECK(dn::suggestedAttributeKey(o) == "Tag");
}

// Rows 1-3: ConvertTextToBlockAttribute inside BlockEdit, AddMissingBlockAttributeKeys, the values shown.
TEST(blocks_layers_more_1_2_3_attributes)
{
    Doors s;
    CHECK(s.shown(s.first) == "D-01" && s.shown(s.second) == "D-01");
    // Row 1: in BlockEdit, the text made an attribute (the key typed).
    s.doc.setSelection({s.first});
    s.run.start("BlockEdit");
    CHECK(s.doc.blockEdit().has_value());
    dn::ObjectId text = 0;
    for (const dn::Object& o : s.doc.objects())
        if (s.doc.inBlockEdit(o) && ON_Text::Cast(o.geometry.get())) text = o.id;
    CHECK(text != 0);
    s.doc.setSelection({text});
    s.run.typed("ConvertTextToBlockAttribute");
    CHECK(s.run.active() && s.run.prompt().text.find("<D-01>") != std::string::npos);  // the suggested key
    s.run.typed("DoorNo");
    CHECK(!s.run.active());
    CHECK(s.saidAny("1 text(s) made block attributes: DoorNo"));
    s.run.start("BlockEditClose");
    CHECK(!s.doc.blockEdit().has_value());
    const auto keys = dn::blockAttributeKeys(s.doc, s.block);
    CHECK(keys.size() == 1 && keys[0].key == "DoorNo" && keys[0].prompt == "DoorNo" && keys[0].value == "D-01");
    CHECK(s.shown(s.first) == "D-01" && s.shown(s.second) == "D-01");  // both still show D-01
    // Row 2: one instance has its own value; Enter with nothing selected gives every instance its missing keys.
    s.doc.setObjectUserStrings(s.second, {{"DoorNo", "D-02"}});
    s.doc.clearUndo();
    s.doc.clearSelection();
    s.run.typed("AddMissingBlockAttributeKeys");
    CHECK(s.run.active());
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.saidAny("1 attribute key(s) added to 1 instance(s)"));
    const std::string* v1 = userValue(*s.doc.find(s.first), "DoorNo");
    const std::string* v2 = userValue(*s.doc.find(s.second), "DoorNo");
    CHECK(v1 && *v1 == "D-01" && v2 && *v2 == "D-02");
    // Row 3: each instance shows its own value.
    CHECK(s.shown(s.first) == "D-01" && s.shown(s.second) == "D-02");
    // One undo step takes AddMissingBlockAttributeKeys back.
    CHECK(s.doc.undoName() == "AddMissingBlockAttributeKeys");
    s.doc.undo();
    CHECK(!userValue(*s.doc.find(s.first), "DoorNo") && userValue(*s.doc.find(s.second), "DoorNo"));
    // Nothing missing: said so.
    s.doc.setSelection({s.second});
    s.run.typed("AddMissingBlockAttributeKeys");
    CHECK(!s.run.active() && s.saidAny("No keys were missing"));
    // A model text: Enter takes the suggested key; a field is not converted twice; the field survives a save and open.
    ON_Plane at = ON_Plane::World_xy;
    at.origin = P(0, -500);
    at.UpdateEquation();
    const dn::ObjectId label = s.doc.add(*dn::makeText("Fire exit", at, 100));
    s.doc.setSelection({label});
    s.run.typed("ConvertTextToBlockAttribute");
    s.run.input(dn::Input::enter());
    CHECK(dn::blockAttributeFields(dn::annotationText(*s.doc.find(label)->geometry)).size() == 1 &&
          dn::blockAttributeFields(dn::annotationText(*s.doc.find(label)->geometry))[0].key == "Fireexit");
    CHECK(dn::expandTextFields(s.doc, dn::annotationText(*s.doc.find(label)->geometry)) == "Fire exit");
    s.doc.setSelection({label});
    s.run.typed("ConvertTextToBlockAttribute");
    CHECK(!s.run.active() && s.saidAny("block attributes already"));
    const std::string path = tempFile("attributes.3dm");
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const dn::BlockDefinition* b = back.blockNamed("Door");
    CHECK(b && dn::blockAttributeKeys(back, b->id).size() == 1);
    int withValue = 0;
    for (const dn::Object& o : back.objects())
        if (dn::instanceRef(o) && userValue(o, "DoorNo")) ++withValue;
    CHECK(withValue == 1);
}

// Row 4: ExportLinkedBlocks writes a linked block back to its file; Folder= writes elsewhere and leaves it alone.
TEST(blocks_layers_more_4_export_linked)
{
    Doors s;
    const std::string linked = tempFile("linked_door.3dm");
    std::error_code ec;
    fs::remove(linked, ec);
    // The block made a linked one (as reading a file with a linked block does).
    dn::BlockDefinition def = *s.doc.block(s.block);
    def.linkedFile = linked;
    s.doc.setBlock(def);
    // Edit it: a third member (a line).
    def.members.push_back(def.members.front());
    def.members.back().object.geometry = std::make_shared<ON_LineCurve>(P(0, 0), P(900, 2100));
    s.doc.setBlock(def);
    s.doc.clearUndo();
    s.doc.clearSelection();
    s.run.typed("ExportLinkedBlocks");
    CHECK(s.run.active() && s.run.prompt().options.size() == 1 && s.run.prompt().options[0].value == "Linked");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.saidAny("1 linked block(s) written"));
    dn::Document back;
    CHECK(dn::read3dm(back, linked));
    CHECK(back.objects().size() == 3);
    int lines = 0;
    for (const dn::Object& o : back.objects()) lines += ON_LineCurve::Cast(o.geometry.get()) ? 1 : 0;
    CHECK(lines == 1);
    CHECK(s.doc.undoCount() == 0);  // the model unchanged
    // Folder=: a copy named after the block; the linked file left as it was.
    const auto stamp = fs::last_write_time(linked, ec);
    const std::string folder = tempFile("exported");
    fs::remove_all(folder, ec);
    s.run.typed("ExportLinkedBlocks");
    s.run.typed("Folder=" + folder);
    CHECK(s.run.prompt().options[0].value == folder);
    s.run.input(dn::Input::enter());
    CHECK(fs::exists(fs::path(folder) / "Door.3dm"));
    CHECK(fs::last_write_time(linked, ec) == stamp);
    // No linked blocks: said so.
    dn::Document plain;
    dn::CommandRunner run{plain};
    std::string msg;
    run.onMessage([&](const std::string& m) { msg += m; });
    run.typed("ExportLinkedBlocks");
    CHECK(!run.active() && msg.find("no linked blocks") != std::string::npos);
}

// Row 5: LayerBook, a page a top-level layer, each detail showing that layer only; the same scale everywhere.
TEST(blocks_layers_more_5_layer_book)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto layer = [&](const char* name, int parent = -1) {
        dn::Layer l;
        l.name = name;
        l.parent = parent;
        return doc.addLayer(l);
    };
    const int a = layer("A"), b = layer("B"), sub = layer("Sub", b), c = layer("C"), empty = layer("Empty");
    (void)empty;
    const dn::ObjectId oa = doc.add(ON_LineCurve(P(0, 0), P(100, 0)), a);
    const dn::ObjectId ob = doc.add(ON_LineCurve(P(0, 50), P(100, 50)), b);
    const dn::ObjectId os = doc.add(ON_LineCurve(P(0, 60), P(100, 60)), sub);
    const dn::ObjectId oc = doc.add(ON_LineCurve(P(0, 100), P(100, 100)), c);
    doc.clearUndo();
    CHECK(dn::layerBookLayers(doc, true) == std::vector<int>({a, b, c}));
    CHECK(dn::layerBookLayers(doc, false) == std::vector<int>({a, b, sub, c}));
    run.typed("LayerBook");
    CHECK(run.active() && run.prompt().options.size() == 4 && run.prompt().options[0].value == "TopLevel" &&
          run.prompt().options[1].value == "Top" && run.prompt().options[2].value == "A4" && run.prompt().options[3].value == "Yes");
    run.input(dn::Input::enter());
    CHECK(!run.active());
    auto pages = dn::layerBookPages(doc);
    CHECK(pages.size() == 3);
    CHECK(doc.currentPage() == pages.front());
    const dn::ObjectId objs[4] = {oa, ob, os, oc};
    // Which of the four lines each page's detail shows.
    const bool expect[3][4] = {{true, false, false, false}, {false, true, true, false}, {false, false, false, true}};
    double scale = -1;
    for (size_t k = 0; k < pages.size(); ++k) {
        const dn::Page* p = doc.page(pages[k]);
        CHECK(p && p->width > p->height && std::abs(p->width - 297) < 1e-9);  // A4 landscape
        const auto details = dn::pageDetails(doc, pages[k]);
        CHECK(details.size() == 1);
        if (details.empty()) continue;
        const auto* d = dn::asDetail(doc.find(details[0])->geometry.get());
        if (scale < 0) scale = dn::detailScale(*d);
        CHECK(std::abs(dn::detailScale(*d) - scale) < 1e-9);  // one scale for the book
        for (int i = 0; i < 4; ++i) CHECK(!doc.hiddenInDetail(*doc.find(objs[i]), details[0]) == expect[k][i]);
        // The layer's name on the page.
        bool named = false;
        for (dn::ObjectId id : dn::pageObjects(doc, pages[k]))
            if (ON_Text::Cast(doc.find(id)->geometry.get()))
                named = dn::annotationText(*doc.find(id)->geometry) == (k == 0 ? "A" : k == 1 ? "B" : "C");
        CHECK(named);
    }
    CHECK(doc.page(pages[1])->name == "LayerBook 2 B");
    // Running again: still three pages (the old ones replaced). Layers=All: a page for Sub too, its parent's line hidden.
    run.typed("LayerBook");
    run.typed("Layers=All");
    CHECK(run.prompt().options[0].value == "All");
    run.input(dn::Input::enter());
    pages = dn::layerBookPages(doc);
    CHECK(pages.size() == 4 && doc.pages().size() == 4);
    const auto subDetail = dn::pageDetails(doc, pages[2]);
    CHECK(subDetail.size() == 1 && doc.page(pages[2])->name == "LayerBook 3 B::Sub");
    if (subDetail.size() == 1) {
        CHECK(!doc.hiddenInDetail(*doc.find(os), subDetail[0]));
        CHECK(doc.hiddenInDetail(*doc.find(ob), subDetail[0]) && doc.hiddenInDetail(*doc.find(oa), subDetail[0]));
    }
    // One undo step.
    CHECK(doc.undoName() == "LayerBook");
    doc.undo();
    CHECK(dn::layerBookPages(doc).size() == 3);
    // Saved and opened: the pages and what each detail hides are kept.
    const std::string path = tempFile("layer_book.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(dn::layerBookPages(back).size() == 3);
}

namespace {

struct Room {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    explicit Room(bool walls = true)
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setActiveViewport([] { return 1; });
        if (!walls) return;
        // Walls 200 thick, 2700 high; a door 900 x 2100 in the front wall (y 0..200).
        box(P(0, 0, 0), P(1500, 200, 2700));
        box(P(2400, 0, 0), P(4000, 200, 2700));
        box(P(1500, 0, 2100), P(2400, 200, 2700));
        box(P(0, 2800, 0), P(4000, 3000, 2700));
        box(P(0, 200, 0), P(200, 2800, 2700));
        box(P(3800, 200, 0), P(4000, 2800, 2700));
    }
    dn::ObjectId box(const ON_3dPoint& lo, const ON_3dPoint& hi)
    {
        ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                           P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        return doc.add(*b);
    }
    dn::ObjectId plane(const ON_3dPoint& origin, const ON_3dVector& x, const ON_3dVector& y)
    {
        ON_Plane p(origin, x, y);
        p.UpdateEquation();
        return doc.add(dn::makeClippingPlane(p, -500, 4500, -500, 3200, doc.viewportIds()));
    }
    std::vector<const dn::Object*> role(const dn::ClippingDrawingInfo& d, const char* r) const
    {
        std::vector<const dn::Object*> out;
        for (dn::ObjectId id : d.members)
            if (const std::string* v = userValue(*doc.find(id), dn::kDrawingRoleKey); v && *v == r) out.push_back(doc.find(id));
        return out;
    }
};

ON_BoundingBox boxOf(const std::vector<const dn::Object*>& objs)
{
    ON_BoundingBox b;
    for (const auto* o : objs) o->geometry->GetBoundingBox(b, true);
    return b;
}

}  // namespace

// Rows 6 and 7: NestedClippingDrawing, the front wall's section limited to x <= 2000 by a second plane.
TEST(blocks_layers_more_6_7_nested_clipping_drawing)
{
    Room r;
    const double tol = r.doc.absoluteTolerance();
    const dn::ObjectId front = r.plane(P(0, 100, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis);  // cuts away y < 100
    const dn::ObjectId limit = r.plane(P(2000, 0, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis); // cuts away x > 2000
    r.doc.clearUndo();
    r.doc.clearSelection();
    r.run.typed("NestedClippingDrawing");
    CHECK(r.run.active() && r.run.prompt().text.find("clipping plane to draw") != std::string::npos);
    r.doc.setSelection({front});
    r.run.input(dn::Input::enter());
    CHECK(r.run.active() && r.run.prompt().text.find("limit") != std::string::npos);
    r.run.typed("Place=InPlace");
    r.doc.setSelection({limit});
    r.run.input(dn::Input::enter());
    CHECK(!r.run.active());
    const auto drawings = dn::clippingDrawings(r.doc);
    CHECK(drawings.size() == 1);
    if (drawings.size() != 1) return;
    const auto& d = drawings[0];
    CHECK(d.options.nested.size() == 1 && d.options.nested[0] == r.doc.find(limit)->uuid);
    const auto sections = r.role(d, "Section"), fills = r.role(d, "Fill"), behind = r.role(d, "Projected");
    // Two closed sections: the wall left of the door (0..1500) and the lintel cut back to 1500..2000; the wall right of
    // the door is gone.
    CHECK(sections.size() == 2 && fills.size() == 2);
    for (const auto* o : sections) CHECK(ON_Curve::Cast(o->geometry.get()) && ON_Curve::Cast(o->geometry.get())->IsClosed());
    const ON_BoundingBox sb = boxOf(sections);
    CHECK(sb.m_max.x <= 2000 + 10 * tol && sb.m_min.x >= -10 * tol && std::abs(sb.m_max.x - 2000) < 10 * tol);
    bool lintel = false;
    for (const auto* o : sections) {
        const ON_BoundingBox b = o->geometry->BoundingBox();
        lintel = lintel || (std::abs(b.m_min.x - 1500) < 10 * tol && std::abs(b.m_max.x - 2000) < 10 * tol &&
                            std::abs(b.m_min.z - 2100) < 10 * tol && std::abs(b.m_max.z - 2700) < 10 * tol);
    }
    CHECK(lintel);
    // The lines behind stay inside the limit too (the back wall seen through the door: x 1500..2000).
    CHECK(!behind.empty());
    if (!behind.empty()) CHECK(boxOf(behind).m_max.x <= 2000 + 10 * tol);
    // One undo step.
    CHECK(r.doc.undoName() == "NestedClippingDrawing");
    // Row 7: saved and opened, Update finds the limiting plane and makes the same.
    const std::string path = tempFile("nested_clipping.3dm");
    CHECK(dn::write3dm(r.doc, path));
    Room back(false);
    CHECK(dn::read3dm(back.doc, path));
    back.run.typed("UpdateClippingDrawings");
    back.run.typed("All");
    const auto again = dn::clippingDrawings(back.doc);
    CHECK(again.size() == 1);
    if (again.size() == 1) {
        CHECK(again[0].options.nested.size() == 1 && back.doc.findUuid(again[0].options.nested[0]));
        CHECK(back.role(again[0], "Section").size() == 2 && back.role(again[0], "Fill").size() == 2);
        CHECK(boxOf(back.role(again[0], "Section")).m_max.x <= 2000 + 10 * tol);
    }
    // The limiting plane deleted: Update draws the whole section again.
    back.doc.remove(back.doc.findUuid(again[0].options.nested[0])->id);
    back.run.typed("UpdateClippingDrawings");
    back.run.typed("All");
    const auto whole = dn::clippingDrawings(back.doc);
    CHECK(whole.size() == 1 && back.role(whole[0], "Section").size() == 3);
}

// The cut closed along the second plane (a plain square cut in two).
TEST(blocks_layers_more_clip_section_curves)
{
    ON_Polyline sq;
    for (const ON_3dPoint& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) sq.Append(p);
    std::vector<std::unique_ptr<ON_Curve>> in;
    in.push_back(std::make_unique<ON_PolylineCurve>(sq));
    ON_PlaneEquation keepLeft;
    keepLeft.Create(P(4, 0), ON_3dVector::XAxis);  // value x - 4: x <= 4 kept
    auto out = dn::clipSectionCurves(std::move(in), ON_Plane::World_xy, {keepLeft}, 1e-6);
    CHECK(out.size() == 1);
    if (out.size() == 1) {
        CHECK(out[0]->IsClosed());
        const ON_BoundingBox b = out[0]->BoundingBox();
        CHECK(std::abs(b.m_max.x - 4) < 1e-9 && std::abs(b.m_min.x) < 1e-9 && std::abs(b.m_max.y - 10) < 1e-9);
    }
    // A ring (square with a square hole) cut through the hole: one closed U-shape... two loops become one region.
    std::vector<std::unique_ptr<ON_Curve>> ring;
    ring.push_back(std::make_unique<ON_PolylineCurve>(sq));
    ON_Polyline hole;
    for (const ON_3dPoint& p : {P(3, 3), P(7, 3), P(7, 7), P(3, 7), P(3, 3)}) hole.Append(p);
    ring.push_back(std::make_unique<ON_PolylineCurve>(hole));
    keepLeft.Create(P(5, 0), ON_3dVector::XAxis);
    auto u = dn::clipSectionCurves(std::move(ring), ON_Plane::World_xy, {keepLeft}, 1e-6);
    CHECK(u.size() == 1 && u[0]->IsClosed());
}

// Rows 8 and 9: SetPerFaceColorByFacePack.
TEST(blocks_layers_more_8_9_face_packs)
{
    // A 4 x 4 grid of quads and a triangle apart from it (one touching the grid makes the corner it touches
    // extraordinary, and the grid's packs stop there).
    ON_Mesh m;
    for (int j = 0; j <= 4; ++j)
        for (int i = 0; i <= 4; ++i) m.SetVertex(m.VertexCount(), ON_3dPoint(i, j, 0));
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) m.SetQuad(m.FaceCount(), j * 5 + i, j * 5 + i + 1, (j + 1) * 5 + i + 1, (j + 1) * 5 + i);
    const int t0 = m.VertexCount();
    m.SetVertex(t0, ON_3dPoint(6, 0, 0));
    m.SetVertex(t0 + 1, ON_3dPoint(7, 0, 0));
    m.SetVertex(t0 + 2, ON_3dPoint(6, 1, 0));
    m.SetTriangle(m.FaceCount(), t0, t0 + 1, t0 + 2);
    std::unique_ptr<ON_SubD> grid(ON_SubD::CreateFromMesh(&m, nullptr, nullptr));
    CHECK(grid && grid->FaceCount() == 17);
    if (!grid) return;
    const auto packs = dn::subdFacePacks(*grid);
    CHECK(packs.size() == 17 && dn::facePackCount(packs) == 2);
    // A box of 1 x 1 x 1: six packs; 3 x 3 x 3: six packs of nine.
    const ON_3dPoint corners[8] = {P(0, 0), P(4, 0), P(4, 4), P(0, 4), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    std::unique_ptr<ON_SubD> cube(ON_SubD::CreateSubDBox(corners, ON_SubDEdgeTag::Smooth, 1, 1, 1, nullptr));
    std::unique_ptr<ON_SubD> box3(ON_SubD::CreateSubDBox(corners, ON_SubDEdgeTag::Smooth, 3, 3, 3, nullptr));
    CHECK(cube && dn::facePackCount(dn::subdFacePacks(*cube)) == 6);
    if (box3) {
        const auto p3 = dn::subdFacePacks(*box3);
        CHECK(dn::facePackCount(p3) == 6);
        std::map<unsigned, int> size;
        for (const auto& [f, p] : p3) ++size[p];
        for (const auto& [p, n] : size) CHECK(n == 9);
    }
    // The command: colours by pack, one undo step; Clear takes them off.
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& s) { said += s; });
    const dn::ObjectId id = doc.add(*grid);
    doc.clearUndo();
    doc.clearSelection();
    run.typed("SetPerFaceColorByFacePack");
    CHECK(run.active() && run.prompt().options.size() == 1 && run.prompt().options[0].name == "Clear");
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(!run.active() && said.find("2 pack(s)") != std::string::npos);
    const auto* s = ON_SubD::Cast(doc.find(id)->geometry.get());
    CHECK(s && s->HasPerFaceColors());
    std::set<unsigned> colours;
    ON_SubDFaceIterator it(*s);
    for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace()) {
        colours.insert(unsigned(f->PerFaceColor()));
        CHECK(f->PackId() != 0 && f->PerFaceColor() == ON_Color::RandomColor(f->PackId()));
    }
    CHECK(colours.size() == 2);
    CHECK(doc.undoName() == "SetPerFaceColorByFacePack");
    doc.setSelection({id});
    run.typed("SetPerFaceColorByFacePack");
    CHECK(!run.active());  // preselected: done at once
    doc.setSelection({id});
    run.start("SetPerFaceColorByFacePack", "Clear");
    CHECK(!ON_SubD::Cast(doc.find(id)->geometry.get())->HasPerFaceColors());
    doc.undo();
    CHECK(ON_SubD::Cast(doc.find(id)->geometry.get())->HasPerFaceColors());
}
