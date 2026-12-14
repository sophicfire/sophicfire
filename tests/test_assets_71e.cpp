// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71E (docs/commands/batch71_blender_unreal.md, "71E 资产库"): the asset library. The built-in, the user's and the
// document's assets listed and found by Chinese and English words and tags; placing puts an asset at a point seated on
// the face below (objects, blocks, components, materials, styles); saving then loading again finds it (the user's folder
// and the document, through a .3dm too); a node group asset becomes a subnet node that computes; thumbnails are drawn and
// cached. The user's folder is a scratch folder under TMPDIR (never the real settings folder).
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <unistd.h>  // getpid

#include "core/Assets.h"
#include "core/Blocks.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/NamedItems.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/Subnet.h"
#include "testing.h"

namespace fs = std::filesystem;
namespace as = dn::assets;

namespace {

bool near(double a, double b, double tol) { return std::abs(a - b) <= tol; }

std::string scratch(const std::string& name)
{
    // Card 75D: one folder per process (two test runs at once, as when several cards test side by side, emptied each
    // other's thumbnail cache and assets_71e_6 found nothing made).
    const fs::path dir = fs::temp_directory_path() / ("sf71e-" + std::to_string(::getpid())) / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir.string();
}

dn::ObjectId addBox(dn::Document& doc, double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                       ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return doc.add(*b);
}

ON_BoundingBox boxOf(const dn::Document& doc, const std::vector<dn::ObjectId>& ids)
{
    ON_BoundingBox b;
    for (dn::ObjectId id : ids)
        if (const dn::Object* o = doc.find(id)) {
            if (dn::instanceRef(*o)) {
                const ON_InstanceRef* r = dn::instanceRef(*o);
                b.Union(dn::blockBox(doc, r->m_instance_definition_uuid, r->m_xform));
            } else b.Union(o->geometry->BoundingBox());
        }
    return b;
}

bool has(const std::vector<as::Hit>& hits, const std::string& key)
{
    for (const auto& h : hits)
        if (h.asset->key() == key) return true;
    return false;
}

std::string slurp(const std::string& p)
{
    std::ifstream in(fs::u8path(p), std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

}  // namespace

TEST(assets_71e_1_list_and_search_three_sources)
{
    const as::Library builtin = as::load({}, nullptr);
    CHECK(builtin.problems.empty());
    CHECK(builtin.assets.size() >= 25);
    std::set<std::string> kinds;
    for (const auto& a : builtin.assets) {
        kinds.insert(a.kind);
        CHECK(a.origin == as::Source::Builtin);
        CHECK(!a.name.empty() && !a.nameZh.empty() && !a.category.empty() && !a.tags.empty() && !a.author.empty() && !a.source.empty());
    }
    for (const char* k : {"object", "block", "node_group", "style", "component", "material"}) CHECK(kinds.count(k) == 1);
    // Declared kinds that wait for their batches.
    CHECK(as::kind("pose") && !as::kind("pose")->waitsFor.empty());
    CHECK(as::kind("pattern") && !as::kind("pattern")->waitsFor.empty());

    // The user's own and the document's.
    const std::string user = scratch("list");
    dn::Document doc;
    const dn::ObjectId chair = addBox(doc, 0, 0, 0, 500, 500, 800);
    as::SaveRequest q;
    q.name = "Garden chair";
    q.nameZh = "花园椅";
    q.category = "Garden";
    q.categoryZh = "花园";
    q.tags = {"garden", "花园", "chair"};
    q.ids = {chair};
    std::string why;
    CHECK(as::save(doc, q, user, &why).has_value());
    q.name = "Garden lamp";
    q.nameZh = "花园灯";
    q.tags = {"garden", "花园", "lamp", "灯"};
    q.toDocument = true;
    CHECK(as::save(doc, q, user, &why).has_value());
    // A block definition of the document is listed too.
    const dn::ObjectId part = addBox(doc, 2000, 0, 0, 2100, 100, 100);
    CHECK(dn::makeBlock(doc, {part}, ON_3dPoint(2000, 0, 0), "Planter A", &why) != 0);

    const as::Library lib = as::load(user, &doc);
    int perSource[3] = {0, 0, 0};
    for (const auto& a : lib.assets) ++perSource[int(a.origin)];
    CHECK(perSource[0] == int(builtin.assets.size()));
    CHECK(perSource[1] == 1);
    CHECK(perSource[2] == 2);  // the lamp and the block

    // Chinese, English, tags; every word must match.
    CHECK(has(as::search(lib, "窗"), "builtin:punched-window"));
    CHECK(has(as::search(lib, "窗"), "builtin:pointed-window"));
    CHECK(!has(as::search(lib, "窗"), "builtin:bench"));
    CHECK(has(as::search(lib, "window"), "builtin:french-window"));
    CHECK(as::search(lib, "尖拱 窗").size() >= 1 && as::search(lib, "尖拱 窗").front().asset->id == "pointed-window");
    CHECK(as::search(lib, "长凳").size() >= 1 && as::search(lib, "长凳").front().asset->id == "bench");
    CHECK(has(as::search(lib, "tree"), "builtin:tree-round") && has(as::search(lib, "树"), "builtin:tree-conifer"));
    CHECK(has(as::search(lib, "松树"), "builtin:tree-conifer") && !has(as::search(lib, "松树"), "builtin:tree-round"));
    CHECK(has(as::search(lib, "六边形"), "builtin:hex-cells"));
    CHECK(has(as::search(lib, "混凝土"), "builtin:concrete"));
    CHECK(has(as::search(lib, "Modernist"), "builtin:arch-modernist"));
    // Across the three sources.
    const auto garden = as::search(lib, "花园");
    CHECK(has(garden, "user:garden-chair") && has(garden, "document:garden-lamp"));
    CHECK(has(as::search(lib, "Planter A"), "document:block-planter-a"));
    CHECK(has(as::search(lib, "planter"), "builtin:planter"));
    // Filters.
    for (const auto& h : as::search(lib, "", "material")) CHECK(h.asset->kind == "material");
    CHECK(as::search(lib, "", "material").size() == 6);
    CHECK(as::search(lib, "", {}, "user").size() == 1);
    CHECK(as::search(lib, "花园", {}, "document").size() == 1);
    CHECK(as::search(lib, "nothing-like-this").empty());
    // The record as written reads back the same.
    const as::Asset* bench = lib.find("builtin:bench");
    CHECK(bench && lib.find("bench") == bench && lib.find("长凳") == bench);
    as::Asset again;
    CHECK(bench && as::readAsset(as::writeAsset(*bench), again) && again.nameZh == "长凳" && again.tags == bench->tags);
    CHECK(as::describe(*bench).find("Placing:") != std::string::npos);
    CHECK(!as::readAsset("{\"format\": \"other\"}", again, &why) && !why.empty());
}

TEST(assets_71e_2_place_seated_on_a_face)
{
    const as::Library lib = as::load({}, nullptr);
    dn::Document doc;
    const dn::ObjectId slab = addBox(doc, 0, 0, 0, 4000, 4000, 500);
    // The face below a point: the slab's top.
    const as::Spot top = as::spotBelow(doc, ON_3dPoint(1000, 1500, 3000));
    CHECK(top.host == slab && near(top.point.z, 500, 1e-6) && near(top.normal.z, 1, 1e-9));
    // A view ray is a short line from the eye: it still reaches the slab far away.
    const auto fromEye = as::rayHit(doc, ON_Line(ON_3dPoint(-20000, -20000, 20000), ON_3dPoint(-19997.8, -19997.8, 19998.05)));
    CHECK(fromEye && fromEye->host == slab && near(fromEye->point.z, 500, 1e-6));
    // A point inside the slab (z 0, as an AI often gives it): onto the slab's top.
    const as::Spot inSlab = as::spotBelow(doc, ON_3dPoint(1000, 1500, 0));
    CHECK(inSlab.host == slab && near(inSlab.point.z, 500, 1e-6) && near(inSlab.normal.z, 1, 1e-9) && !inSlab.inside);
    // Nothing below: the point itself, on no host.
    const as::Spot air = as::spotBelow(doc, ON_3dPoint(9000, 9000, 100));
    CHECK(air.host == 0 && near(air.point.z, 100, 1e-9));

    doc.beginUndo("place");
    const as::Placed bench = as::place(doc, *lib.find("bench"), top);
    doc.endUndo();
    CHECK(bench.ok && bench.ids.size() == 3 && bench.host == slab);
    const ON_BoundingBox bb = boxOf(doc, bench.ids);
    CHECK(near(bb.m_min.z, 500, 1e-6) && near(bb.m_max.z, 950, 1e-6));  // seated on the slab, 450 high
    CHECK(near(0.5 * (bb.m_min.x + bb.m_max.x), 1000, 1e-6) && near(0.5 * (bb.m_min.y + bb.m_max.y), 1500, 1e-6));
    CHECK(doc.find(bench.ids.front())->name == "seat");

    // On the slab's south side: standing out of the wall, along its normal.
    const auto side = as::rayHit(doc, ON_Line(ON_3dPoint(2000, -5000, 250), ON_3dPoint(2000, 5000, 250)));
    CHECK(side && side->host == slab && near(side->point.y, 0, 1e-6) && near(side->normal.y, -1, 1e-9));
    doc.beginUndo("place");
    const as::Placed post = as::place(doc, *lib.find("bollard"), *side);
    doc.endUndo();
    const ON_BoundingBox pb = boxOf(doc, post.ids);
    CHECK(post.ok && near(pb.m_max.y, 0, 1e-6) && near(pb.m_min.y, -900, 1e-6));  // 900 long, out of the face

    // Blocks: two trees share one definition; metres convert.
    dn::Document m;
    m.setUnits(ON::LengthUnitSystem::Meters);
    const dn::ObjectId ground = addBox(m, -50, -50, -1, 50, 50, 0);
    m.beginUndo("trees");
    const as::Placed t1 = as::place(m, *lib.find("tree-round"), as::spotBelow(m, ON_3dPoint(3, 4, 10)));
    const as::Placed t2 = as::place(m, *lib.find("tree-round"), as::spotBelow(m, ON_3dPoint(-6, 2, 10)));
    m.endUndo();
    CHECK(t1.ok && t2.ok && t1.ids.size() == 1 && t2.ids.size() == 1 && t1.host == ground);
    CHECK(m.blocks().size() == 1);
    const ON_BoundingBox tb = boxOf(m, t1.ids);
    CHECK(near(tb.m_min.z, 0, 1e-6) && tb.m_max.z > 4.5 && tb.m_max.z < 5.5);  // 5 m high, in metres
    CHECK(near(0.5 * (tb.m_min.x + tb.m_max.x), 3, 0.3));
    // A document's block placed back as an instance of it.
    const as::Library mlib = as::load({}, &m);
    const as::Asset* docTree = nullptr;
    for (const auto& a : mlib.assets)
        if (a.origin == as::Source::Document && a.kind == "block") docTree = &a;
    CHECK(docTree != nullptr);
    if (docTree) {
        m.beginUndo("tree 3");
        const as::Placed t3 = as::place(m, *docTree, as::spotBelow(m, ON_3dPoint(10, 10, 10)));
        m.endUndo();
        CHECK(t3.ok && m.blocks().size() == 1);
    }

    // A material onto the object below: its colour and the values 71A turns into PBR.
    doc.beginUndo("material");
    const as::Placed steel = as::place(doc, *lib.find("brushed-steel"), top);
    doc.endUndo();
    CHECK(steel.ok && doc.find(slab)->color == ON_Color(0x9a, 0xa0, 0xa6));
    bool metallic = false;
    for (const auto& [k, v] : doc.find(slab)->userStrings) metallic = metallic || (k == "material.Metallic" && v == "1");
    CHECK(metallic);
    // A style: the command to run on the host.
    const as::Placed st = as::place(doc, *lib.find("form-restrained-industrial"), top);
    CHECK(st.ok && st.command == "FormStyle Style=restrained-industrial" && st.host == slab);
    CHECK(as::place(doc, *lib.find("arch-modernist"), top).command == "ArchStyle Style=modernist");
    // A style or a component needs a face; a node group goes to the node editor.
    CHECK(!as::place(doc, *lib.find("arch-modernist"), air).ok);
    CHECK(!as::place(doc, *lib.find("punched-window"), air).ok);
    const as::Placed ng = as::place(doc, *lib.find("hex-cells"), air);
    CHECK(ng.ok && ng.nodeAsset.find("Hex Cells") != std::string::npos && ng.ids.empty());
    // A declared kind not made yet says so.
    as::Asset pose;
    pose.kind = "pose";
    pose.id = "sitting";
    pose.name = "Sitting";
    const as::Placed pp = as::place(doc, pose, top);
    CHECK(!pp.ok && pp.why.find("70B") != std::string::npos);
    as::Asset unknown = pose;
    unknown.kind = "spaceship";
    CHECK(!as::place(doc, unknown, top).ok);
    // A later batch adds its kind.
    as::registerKind({"jewel_setting", "Jewel setting", "镶口", "test", "", true});
    CHECK(as::kind("jewel_setting") != nullptr);
}

TEST(assets_71e_3_component_on_a_wall)
{
    const as::Library lib = as::load({}, nullptr);
    dn::Document doc;
    const dn::ObjectId wall = addBox(doc, 0, 0, 0, 6000, 300, 3000);
    const auto face = as::rayHit(doc, ON_Line(ON_3dPoint(3000, -4000, 1200), ON_3dPoint(3000, 4000, 1200)));
    CHECK(face && face->host == wall);
    if (!face) return;
    doc.beginUndo("window");
    const as::Placed w = as::place(doc, *lib.find("punched-window"), *face);
    doc.endUndo();
    CHECK(w.ok && w.ids.size() == 1 && w.host == wall);
    if (!w.ok) std::printf("  why: %s\n", w.why.c_str());
    const ON_BoundingBox wb = boxOf(doc, w.ids);
    CHECK(wb.IsValid() && wb.m_min.x > 1000 && wb.m_max.x < 5000 && wb.m_max.y <= 300 + 1e-6);
    // The wall was cut: more faces than a box.
    const auto* cut = ON_Brep::Cast(doc.find(wall)->geometry.get());
    CHECK(cut && cut->m_F.Count() > 6);
    // Every built-in component goes into a wall (the roof opening into a roof, in plan).
    for (const as::Asset& a : lib.assets) {
        if (a.kind != "component") continue;
        const bool roof = a.id == "roof-opening";
        dn::Document d;
        const dn::ObjectId h = roof ? addBox(d, 0, 0, 0, 6000, 6000, 300) : addBox(d, 0, 0, 0, 6000, 300, 6000);
        const as::Spot at = roof ? as::spotBelow(d, ON_3dPoint(3000, 3000, 5000))
                                 : *as::rayHit(d, ON_Line(ON_3dPoint(3000, -4000, 300), ON_3dPoint(3000, 4000, 300)));
        d.beginUndo("c");
        const as::Placed p = as::place(d, a, at);
        d.endUndo();
        CHECK(p.ok && p.host == h);
        if (!p.ok) std::printf("  %s: %s\n", a.id.c_str(), p.why.c_str());
    }
    // In the air: refused, with the reason.
    const as::Placed air = as::place(doc, *lib.find("door"), as::spotBelow(doc, ON_3dPoint(-9000, -9000, 0)));
    CHECK(!air.ok && air.why.find("onto an object") != std::string::npos);
}

TEST(assets_71e_4_save_reload_and_place)
{
    const std::string user = scratch("save");
    dn::Document doc;
    const dn::ObjectId a = addBox(doc, 1000, 1000, 200, 1400, 1600, 700);
    const dn::ObjectId b = addBox(doc, 1100, 1100, 700, 1300, 1500, 1100);
    doc.setObjectColor(a, ON_Color(200, 30, 30));
    doc.setObjectName(b, "lid");
    as::SaveRequest q;
    q.name = "Red box with a lid";
    q.nameZh = "带盖的红盒子";
    q.category = "Props";
    q.categoryZh = "道具";
    q.tags = {"box", "盒子", "red"};
    q.description = "Test asset.";
    q.ids = {a, b};
    std::string why;
    const auto saved = as::save(doc, q, user, &why);
    CHECK(saved.has_value());
    if (!saved) return;
    CHECK(fs::exists(fs::u8path(user) / (saved->id + ".json")) && fs::exists(fs::u8path(user) / (saved->id + ".3dm")));
    // Saved again under the same name: another id.
    const auto twice = as::save(doc, q, user, &why);
    CHECK(twice && twice->id != saved->id);
    // Reloaded: found by Chinese and English.
    const as::Library lib = as::load(user, nullptr);
    CHECK(has(as::search(lib, "红盒子"), "user:" + saved->id));
    CHECK(has(as::search(lib, "lid box"), "user:" + saved->id));
    const as::Asset* found = lib.find("user:" + saved->id);
    CHECK(found && found->category == "Props" && found->author == "me");
    // Placed into another document in metres: bottom middle at the point, sizes converted.
    dn::Document other;
    other.setUnits(ON::LengthUnitSystem::Meters);
    other.beginUndo("place");
    const as::Placed p = as::place(other, *found, as::spotBelow(other, ON_3dPoint(5, 5, 0)));
    other.endUndo();
    CHECK(p.ok && p.ids.size() == 2);
    const ON_BoundingBox bb = boxOf(other, p.ids);
    CHECK(near(bb.m_min.z, 0, 1e-9) && near(bb.m_max.z, 0.9, 1e-9) && near(bb.m_max.x - bb.m_min.x, 0.4, 1e-9));
    CHECK(near(0.5 * (bb.m_min.x + bb.m_max.x), 5, 1e-9));
    bool red = false, lid = false;
    for (dn::ObjectId id : p.ids) {
        red = red || other.find(id)->color == ON_Color(200, 30, 30);
        lid = lid || other.find(id)->name == "lid";
    }
    CHECK(red && lid);

    // Into the document: kept in the file.
    q.toDocument = true;
    q.name = "Kept in the file";
    q.nameZh = "存在文件里";
    q.ids = {a};
    const auto inDoc = as::save(doc, q, user, &why);
    CHECK(inDoc && inDoc->origin == as::Source::Document);
    const std::string path = (fs::u8path(scratch("save3dm")) / "assets.3dm").string();
    CHECK(dn::write3dm(doc, path, &why));
    dn::Document reopened;
    CHECK(dn::read3dm(reopened, path, &why));
    const as::Library rl = as::load({}, &reopened);
    const as::Asset* kept = rl.find("document:" + (inDoc ? inDoc->id : std::string()));
    CHECK(kept && kept->nameZh == "存在文件里" && has(as::search(rl, "存在文件"), kept->key()));
    if (kept) {
        reopened.beginUndo("place");
        const as::Placed k = as::place(reopened, *kept, as::spotBelow(reopened, ON_3dPoint(0, 0, 0)));
        reopened.endUndo();
        CHECK(k.ok && k.ids.size() == 1);
    }
    // Undo takes a document asset away again.
    doc.undo();
    CHECK(as::load({}, &doc).find("document:" + (inDoc ? inDoc->id : std::string())) == nullptr);
    // Refusals.
    as::SaveRequest none;
    none.name = "Nothing";
    CHECK(!as::save(doc, none, user, &why) && !why.empty());
    none.kind = "pose";
    CHECK(!as::save(doc, none, user, &why));
    // A material from an object's colour.
    as::SaveRequest mat;
    mat.kind = "material";
    mat.name = "Signal red";
    mat.ids = {a};
    const auto m = as::save(doc, mat, user, &why);
    CHECK(m && m->payload.str("colour") == "#c81e1e");
}

TEST(assets_71e_5_node_group_becomes_a_node)
{
    namespace dnn = dn::nodes;
    const as::Library lib = as::load({}, nullptr);
    const as::Asset* hex = lib.find("hex-cells");
    const as::Asset* circle = lib.find("circle-points");
    CHECK(hex && circle);
    if (!hex || !circle) return;
    dn::Document model;
    dnn::Graph g;
    std::string why;
    const dnn::NodeId id = as::addNodeGroup(g, *hex, 100, 50, &why);
    CHECK(id != 0);
    if (!id) {
        std::printf("  why: %s\n", why.c_str());
        return;
    }
    const dnn::Node* n = g.node(id);
    CHECK(n && dnn::isSubnetNode(*n) && n->prop("name") == "Hex cells" && n->x == 100);
    const dnn::NodeKind* k = g.kindOf(id);
    CHECK(k && k->outputs.size() == 2 && k->outputs[0].name == "Cells" && k->outputs[1].name == "Count");
    const dnn::NodeId c = as::addNodeGroup(g, *circle, 100, 300, &why);
    CHECK(c != 0);
    dnn::EvalContext ctx;
    ctx.model = &model;
    dnn::Evaluator ev(g);
    ev.runAll(ctx);
    const dnn::NodeState* s = g.state(id);
    CHECK(s && s->outputs.size() == 2 && s->outputs[0].size() == 24 && s->outputs[1].size() == 1);
    if (s && s->outputs.size() == 2 && !s->outputs[1].empty()) {
        const auto count = dnn::convert(s->outputs[1][0], dnn::Type::Number);
        CHECK(count && count->asNumber() && *count->asNumber() == 24);
    }
    const dnn::NodeState* cs = g.state(c);
    CHECK(cs && cs->outputs.size() == 2 && cs->outputs[1].size() == 12);
    // An asset of another kind is no node group.
    CHECK(as::addNodeGroup(g, *lib.find("bench"), 0, 0, &why) == 0 && !why.empty());
    // A node group saved by the user (a subnet node's text) is found and becomes a node again.
    const std::string user = scratch("nodes");
    as::SaveRequest q;
    q.kind = "node_group";
    q.name = "My hex";
    q.nameZh = "我的六边形";
    q.nodeText = as::nodeGroupText(*hex);
    dn::Document doc;
    const auto saved = as::save(doc, q, user, &why);
    CHECK(saved.has_value());
    const as::Library ul = as::load(user, nullptr);
    const as::Asset* mine = ul.find("user:my-hex");
    CHECK(mine && as::addNodeGroup(g, *mine, 0, 600, &why) != 0);
}

TEST(assets_71e_6_thumbnails_drawn_and_cached)
{
    const as::Library lib = as::load({}, nullptr);
    const std::string cache = scratch("thumbs");
    int drawn = 0;
    for (const auto& a : lib.assets) {
        bool made = false;
        const std::string file = as::thumbnailFile(a, nullptr, cache, &made, &lib);
        CHECK(!file.empty());
        if (file.empty()) {
            std::printf("  no thumbnail: %s\n", a.key().c_str());
            continue;
        }
        CHECK(made);
        const std::string png = slurp(file);
        const auto size = as::decodePngSize(png);
        CHECK(size && size->width == 128 && size->height == 128);
        ++drawn;
    }
    CHECK(drawn == int(lib.assets.size()));
    // A second time: nothing drawn, the same files.
    const size_t before = as::thumbnailsDrawn();
    for (const auto& a : lib.assets) {
        bool made = true;
        CHECK(!as::thumbnailFile(a, nullptr, cache, &made, &lib).empty() && !made);
    }
    CHECK(as::thumbnailsDrawn() == before);
    // The pictures show something, transparent around it.
    const as::Image tree = as::drawThumbnail(*lib.find("tree-round"), nullptr, 128);
    CHECK(tree.width == 128 && tree.opaquePixels() > 2000 && tree.opaquePixels() < 128 * 128 - 1000);
    CHECK(tree.rgba[3] == 0);  // a corner is background
    const as::Image ball = as::drawThumbnail(*lib.find("brass"), nullptr, 64);
    CHECK(ball.width == 64 && ball.opaquePixels() > 500);
    const as::Image window = as::drawThumbnail(*lib.find("punched-window"), nullptr, 96);
    CHECK(window.width == 96 && window.opaquePixels() > 1000);
    // A changed asset gets a new picture; a document's asset follows its objects.
    as::Asset changed = *lib.find("bench");
    changed.payload.get("recipe");
    changed.name = "Bench 2";
    bool made = false;
    const std::string f2 = as::thumbnailFile(changed, nullptr, cache, &made);
    CHECK(made && f2 != as::thumbnailFile(*lib.find("bench"), nullptr, cache));
    dn::Document doc;
    const dn::ObjectId box = addBox(doc, 0, 0, 0, 100, 100, 100);
    as::SaveRequest q;
    q.name = "Doc box";
    q.ids = {box};
    q.toDocument = true;
    std::string why;
    const auto da = as::save(doc, q, {}, &why);
    CHECK(da.has_value());
    if (da) {
        const std::string first = as::thumbnailFile(*da, &doc, cache, &made);
        CHECK(made && !first.empty());
        CHECK(as::thumbnailFile(*da, &doc, cache, &made) == first && !made);
        std::unique_ptr<ON_Geometry> g(doc.find(box)->geometry->Duplicate());
        g->Transform(ON_Xform::DiagonalTransformation(1, 1, 3));
        doc.replace(box, *g);
        CHECK(as::thumbnailFile(*da, &doc, cache, &made) != first && made);
    }
    // PNG bytes: signature, IHDR, IDAT, IEND.
    const std::string png = as::encodePng(ball);
    CHECK(png.size() > 64 * 64 * 4 && png.compare(1, 3, "PNG") == 0 && png.find("IEND") != std::string::npos);
}
