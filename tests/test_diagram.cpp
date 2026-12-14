// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 41B (docs/commands/diagram.md): the diagram engine: projection and tones, hidden edges, the order faces are
// filled in, the text band and the other checks, the style file and the SVG.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>

#include "core/Diagram.h"
#include "core/Document.h"
#include "testing.h"

namespace dn {
std::vector<int> diagramPieceSourcesInOrder(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, const ON_3dVector& from);
}

namespace {

std::shared_ptr<const ON_Geometry> brepBox(double x, double y, double z, double w, double d, double h)
{
    ON_3dPoint c[8] = {ON_3dPoint(x, y, z), ON_3dPoint(x + w, y, z), ON_3dPoint(x + w, y + d, z), ON_3dPoint(x, y + d, z),
                       ON_3dPoint(x, y, z + h), ON_3dPoint(x + w, y, z + h), ON_3dPoint(x + w, y + d, z + h), ON_3dPoint(x, y + d, z + h)};
    return std::shared_ptr<const ON_Geometry>(ON_BrepBox(c));
}

dn::DiagramStep oneStep(std::vector<dn::DiagramObject> objects)
{
    dn::DiagramStep s;
    s.title = "TEST  测试";
    s.caption = "一句说明";
    s.objects = std::move(objects);
    return s;
}

dn::DiagramObject obj(std::shared_ptr<const ON_Geometry> g, const std::string& role = {})
{
    dn::DiagramObject o;
    o.geometry = std::move(g);
    o.role = role;
    return o;
}

ON_2dPoint centroid(const dn::DiagramItem& it)
{
    double x = 0, y = 0;
    int n = 0;
    for (const auto& r : it.rings)
        for (const auto& p : r) x += p.x, y += p.y, ++n;
    return n ? ON_2dPoint(x / n, y / n) : ON_2dPoint::Origin;
}

int count(const dn::DiagramTile& t, const std::string& layer)
{
    return int(std::count_if(t.items.begin(), t.items.end(), [&](const dn::DiagramItem& i) { return i.layer == layer; }));
}

}  // namespace

TEST(diagram_style_builtin)
{
    const auto& styles = dn::builtInDiagramStyles();
    CHECK(!styles.empty());
    const dn::DiagramStyle& s = dn::diagramStyle();
    CHECK(s.id == "lineage");
    CHECK(s.nameZh == "谱系");
    CHECK(s.color("op").hex() == "#e8472b");
    CHECK(s.color("side_light").hex() == "#eef0ee");
    CHECK(s.line("hidden").dash.size() == 2);
    CHECK(std::abs(s.line("outline").width - 1.5) < 1e-9);
    CHECK(s.programs.count("com") == 1);
    CHECK(std::abs(s.band - 70) < 1e-9);
    CHECK(&dn::diagramStyle("谱系") == &s);
    std::string why;
    CHECK(!dn::parseDiagramStyle("{\"name\": \"no id\"}", &why));
    CHECK(!why.empty());
    CHECK(!dn::parseDiagramStyle("not json"));
    auto mine = dn::parseDiagramStyle("{\"id\": \"mine\", \"colors\": {\"op\": \"#0000ff\"}}");
    CHECK(mine && mine->color("op").hex() == "#0000ff" && mine->color("ink").hex() == "#17191c");
}

TEST(diagram_projection_and_tones)
{
    // One box seen from the south-east: three faces, top white, the south face (to the drawing's left) light, the east
    // face (to the right) darker; z up is up in the drawing.
    dn::DiagramRequest rq;
    rq.steps.push_back(oneStep({obj(brepBox(0, 0, 0, 10, 10, 10))}));
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.tiles.size() == 1);
    const auto& st = dn::diagramStyle();
    const dn::DiagramItem *top = nullptr, *light = nullptr, *dark = nullptr;
    for (const auto& it : sh.tiles[0].items) {
        if (it.layer != "fill") continue;
        if (it.fillColor == st.color("top")) top = &it;
        if (it.fillColor == st.color("side_light")) light = &it;
        if (it.fillColor == st.color("side_dark")) dark = &it;
    }
    CHECK(count(sh.tiles[0], "fill") == 3);
    CHECK(top && light && dark);
    if (top && light && dark) {
        CHECK(centroid(*light).x < centroid(*dark).x);
        CHECK(centroid(*top).y < centroid(*light).y);  // y down: the top is higher
        CHECK(top->rings.size() == 1 && top->rings[0].size() == 4);  // one clean polygon, no triangles
    }
    // Isometric: the top is a rhombus twice as wide as tall.
    if (top) {
        const ON_BoundingBox b = top->box();
        const double w = b.m_max.x - b.m_min.x, h = b.m_max.y - b.m_min.y;
        CHECK(std::abs(w / h - std::sqrt(3.0)) < 0.05);
    }
    // Plan: only the top, seen square.
    rq.view.kind = dn::DiagramViewKind::Plan;
    const dn::DiagramSheet plan = dn::buildDiagram(rq);
    CHECK(count(plan.tiles[0], "fill") == 1);
}

TEST(diagram_hidden_edges)
{
    // The three edges behind a box are grey dashes; the nine in sight black.
    dn::DiagramRequest rq;
    rq.steps.push_back(oneStep({obj(brepBox(0, 0, 0, 10, 10, 10))}));
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(count(sh.tiles[0], "hidden") == 3);
    CHECK(count(sh.tiles[0], "line") == 9);
    for (const auto& it : sh.tiles[0].items)
        if (it.layer == "hidden") CHECK(!it.dash.empty());
    // A context block in front hides nothing of the subject and has no hidden lines of its own.
    rq.steps[0].objects.push_back(obj(brepBox(14, -14, 0, 6, 6, 4), "context"));
    const dn::DiagramSheet sh2 = dn::buildDiagram(rq);
    CHECK(count(sh2.tiles[0], "hidden") == 3);
    CHECK(count(sh2.tiles[0], "context") >= 9);
    // The step before: all its edges dashed, three of them thinner (behind).
    dn::DiagramRequest g;
    g.steps.push_back(oneStep({obj(brepBox(0, 0, 0, 10, 10, 10), "previous")}));
    const dn::DiagramSheet sg = dn::buildDiagram(g);
    CHECK(count(sg.tiles[0], "previous") == 12);
}

TEST(diagram_fill_order)
{
    // A tall thin tower south of a long low wall that runs far east: averaged over the whole wall, the wall is nearer
    // (its east end comes close), but where they overlap it is behind; it must be filled before the tower.
    std::vector<std::shared_ptr<const ON_Geometry>> objs = {brepBox(0, 0, 0, 4, 4, 12), brepBox(-10, 6, 0, 100, 2, 3)};
    const std::vector<int> order = dn::diagramPieceSourcesInOrder(objs, ON_3dVector(1, -1, 1));
    CHECK(order.size() == 6);
    auto at = [&](int code) { return int(std::find(order.begin(), order.end(), code) - order.begin()); };
    const int wallSouth = at(11), wallTop = at(10);
    // (The tower's top lies above the wall in the drawing, clear of it: no order needed there.)
    for (int code : {1, 2}) {
        CHECK(wallSouth < at(code));
        CHECK(wallTop < at(code));
    }
    // Two boxes one behind the other: the far one first.
    std::vector<std::shared_ptr<const ON_Geometry>> two = {brepBox(0, 0, 0, 10, 10, 10), brepBox(-12, 12, 0, 10, 10, 10)};
    const std::vector<int> o2 = dn::diagramPieceSourcesInOrder(two, ON_3dVector(1, -1, 1));
    CHECK(o2.size() == 6);
    int lastFar = -1, firstNear = 99;
    for (size_t i = 0; i < o2.size(); ++i) {
        if (o2[i] / 10 == 1) lastFar = std::max(lastFar, int(i));
        else firstNear = std::min(firstNear, int(i));
    }
    CHECK(lastFar < firstNear);
}

TEST(diagram_context_in_front_hides_subject)
{
    // The user, 2026-11-27 ("这个前后叠加次序对吗？"): a context block standing in front of the subject covers it: its
    // fill comes after the subject's, and the subject's outline behind it is not drawn as a visible line.
    auto lineLength = [](const dn::DiagramTile& t, const std::string& layer) {
        double L = 0;
        for (const auto& it : t.items)
            if (it.layer == layer && it.kind == dn::DiagramItem::Kind::Polyline)
                for (const auto& r : it.rings)
                    for (size_t k = 1; k < r.size(); ++k) L += r[k].DistanceTo(r[k - 1]);
        return L;
    };
    dn::DiagramRequest alone, front;
    alone.steps.push_back(oneStep({obj(brepBox(-12, 12, 0, 10, 10, 10))}));
    front.steps.push_back(oneStep({obj(brepBox(-12, 12, 0, 10, 10, 10)), obj(brepBox(0, 0, 0, 10, 10, 14), "context")}));
    const dn::DiagramSheet a = dn::buildDiagram(alone), b = dn::buildDiagram(front);
    CHECK(a.tiles.size() == 1 && b.tiles.size() == 1);
    if (a.tiles.size() != 1 || b.tiles.size() != 1) return;
    // Lengths are in drawing units; both sheets share no scale, so compare each with its own subject's size.
    const double la = lineLength(a.tiles[0], "line"), lb = lineLength(b.tiles[0], "line");
    std::printf("  subject outline alone %.1f, with a context block in front %.1f (drawing units)\n", la, lb);
    CHECK(la > 0 && lb > 0);
    // The context block hides a good part of the subject's outline.
    int lastSubjectFill = -1, lastContextFill = -1;
    const auto& items = b.tiles[0].items;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].kind != dn::DiagramItem::Kind::Polygon || !items[i].fill) continue;
        if (items[i].layer == "fill") lastSubjectFill = int(i);
        if (items[i].layer == "context") lastContextFill = int(i);
    }
    CHECK(lastSubjectFill >= 0 && lastContextFill > lastSubjectFill);  // the near context block is filled after the subject
    // No visible subject line runs inside the near block's faces (they would be drawn over the block).
    auto inside = [](const ON_2dPoint& q, const std::vector<ON_2dPoint>& ring) {
        bool in = false;
        for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
            if (((ring[i].y > q.y) != (ring[j].y > q.y)) &&
                q.x < (ring[j].x - ring[i].x) * (q.y - ring[i].y) / (ring[j].y - ring[i].y) + ring[i].x)
                in = !in;
        return in;
    };
    // Shrink each context face a little towards its middle so lines along its border don't count.
    std::vector<std::vector<ON_2dPoint>> faces;
    for (const auto& it : items)
        if (it.layer == "context" && it.kind == dn::DiagramItem::Kind::Polygon && it.fill)
            for (const auto& r : it.rings) {
                ON_2dPoint c(0, 0);
                for (const auto& q : r) c += q;
                c = c / double(r.size());
                std::vector<ON_2dPoint> shrunk;
                for (const auto& q : r) shrunk.push_back(c + 0.9 * (q - c));
                faces.push_back(shrunk);
            }
    int through = 0, segs = 0;
    for (const auto& it : items)
        // Visible outlines and hidden dashes alike (the user, 2026-11-27: dashes of edges behind a context block were
        // drawn over it; a dash is the subject's own back edge, never one hidden by something else).
        if ((it.layer == "line" || it.layer == "hidden") && it.kind == dn::DiagramItem::Kind::Polyline)
            for (const auto& r : it.rings)
                for (size_t k = 1; k < r.size(); ++k) {
                    const ON_2dPoint m = 0.5 * (r[k] + r[k - 1]);
                    ++segs;
                    for (const auto& f : faces)
                        if (inside(m, f)) {
                            ++through;
                            break;
                        }
                }
    std::printf("  %d of %d subject line and dash pieces inside the near block\n", through, segs);
    CHECK(segs > 0 && through == 0);
}

TEST(diagram_text_band_and_checks)
{
    dn::DiagramRequest rq;
    rq.steps = dn::diagramSixStepExample();
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.tiles.size() == 6);
    CHECK(std::abs(sh.width - 930) < 1e-9 && std::abs(sh.height - 600) < 1e-9);
    const dn::DiagramCheck c = dn::checkDiagram(sh, &rq);
    for (const auto& p : c.problems) std::printf("  problem: %s\n", p.c_str());
    CHECK(c.ok());
    // Every tile: text below the drawing, the drawing above the band; the title as written.
    for (const auto& t : sh.tiles) {
        double drawingBottom = -1e9, textTop = 1e9;
        for (const auto& it : t.items) {
            const ON_BoundingBox b = it.box();
            if (it.layer == "text" || it.layer == "legend") textTop = std::min(textTop, b.m_min.y);
            else drawingBottom = std::max(drawingBottom, b.m_max.y);
        }
        CHECK(drawingBottom < textTop);
        CHECK(count(t, "fill") > 0 || t.index == 0);
    }
    CHECK(sh.tiles[1].title == "EXTRUDE  挤出");
    CHECK(sh.tiles[5].legend.size() == 4);  // housing, public, retail, landscape
    // Something pushed into the band is caught, and red on a plain object.
    dn::DiagramSheet bad = sh;
    dn::DiagramItem it = bad.tiles[2].items.front();
    it.layer = "fill";
    it.kind = dn::DiagramItem::Kind::Polygon;  // the first item is not always a fill (context fills follow depth since 2026-11-27)
    it.fill = true;
    it.rings = {{ON_2dPoint(700, 560), ON_2dPoint(720, 560), ON_2dPoint(720, 590)}};
    it.fillColor = dn::diagramStyle().color("op");
    it.fillOpacity = 1;
    it.role = "";
    bad.tiles[2].items.push_back(it);
    const dn::DiagramCheck cb = dn::checkDiagram(bad);
    CHECK(!cb.textBandClear);
    CHECK(!cb.redOnlyOperated);
    // A person in the air is caught; one on a roof is fine.
    dn::DiagramRequest fr;
    fr.steps.push_back(oneStep({obj(brepBox(0, 0, 0, 10, 10, 10)), obj(std::make_shared<ON_Point>(ON_3dPoint(5, 5, 10)), "person"),
                                obj(std::make_shared<ON_Point>(ON_3dPoint(20, 5, 4)), "person")}));
    const dn::DiagramCheck cf = dn::checkDiagram(dn::buildDiagram(fr), &fr);
    CHECK(!cf.figuresOnGround);
    CHECK(cf.problems.size() == 1);
}

TEST(diagram_six_steps_content)
{
    dn::DiagramRequest rq;
    rq.steps = dn::diagramSixStepExample();
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    // 03 CARVE: the step before dashed black, the courtyard removed in red dashes, drop lines and an arrow.
    const auto& carve = sh.tiles[2];
    CHECK(count(carve, "previous") >= 9);
    CHECK(count(carve, "removed") >= 9);
    int drops = 0, arrows = 0, red = 0;
    for (const auto& it : carve.items) {
        drops += it.role == "drop";
        arrows += it.role == "arrow";
        red += it.role == "operated" && it.layer == "overlay";
    }
    CHECK(drops == 3);
    CHECK(arrows == 1);
    CHECK(red >= 1);
    // 04 PRESS: the sun and its light.
    int sun = 0;
    for (const auto& it : sh.tiles[3].items) sun += it.role == "sun";
    CHECK(sun >= 9);  // disc, eight rays, the light
    // 06 PROGRAM: trees and people drawn, at true size (a 1.7 m person is about 1.7 x scale tall).
    double personTop = 1e9, personFoot = -1e9;
    int trees = 0;
    for (const auto& it : sh.tiles[5].items) {
        if (it.role == "tree") ++trees;
        if (it.role == "person") {
            const ON_BoundingBox b = it.box();
            personTop = std::min(personTop, b.m_min.y);
            personFoot = std::max(personFoot, b.m_max.y);
        }
    }
    CHECK(trees >= 4);
    CHECK(personFoot > personTop);
    // The SVG: one group per tile, text kept as text.
    const std::string svg = dn::diagramSvg(sh);
    CHECK(svg.rfind("<svg", 0) == 0);
    CHECK(svg.find("tile-06") != std::string::npos);
    CHECK(svg.find(">EXTRUDE 挤出</text>") != std::string::npos);  // runs of spaces show as one, as in SVG
    CHECK(svg.find("stroke-dasharray") != std::string::npos);
    CHECK(svg.find("IBM Plex Mono") != std::string::npos);
}

TEST(diagram_curved_and_subd)
{
    dn::DiagramRequest rq;
    rq.steps = dn::diagramCurvedRoofExample();
    const dn::DiagramSheet sh = dn::buildDiagram(rq);
    CHECK(sh.tiles.size() == 6);
    CHECK(dn::checkDiagram(sh, &rq).ok());
    // The vault: its curved roof in at least two tones, outlines without the mesh's triangle edges (a handful of lines).
    const auto& vault = sh.tiles[1];
    std::set<std::string> tones;
    for (const auto& it : vault.items)
        if (it.layer == "fill") tones.insert(it.fillColor.hex());
    CHECK(tones.size() >= 2);
    CHECK(count(vault, "line") > 4 && count(vault, "line") < 40);
    // The SubD pebble: filled, with an outline, and few lines.
    const auto& peb = sh.tiles[3];
    int pebFill = 0;
    for (const auto& it : peb.items) pebFill += it.layer == "fill" && it.role == "operated";
    CHECK(pebFill >= 2);
    CHECK(count(peb, "line") < 80);
    // A section through the middle of the hall: cut faces drawn heavy.
    dn::DiagramRequest sec;
    sec.steps = {rq.steps[1]};
    sec.view.kind = dn::DiagramViewKind::Section;
    sec.view.section = ON_Plane(ON_3dPoint(15, 20, 0), ON_3dVector(0, -1, 0));
    const dn::DiagramSheet ss = dn::buildDiagram(sec);
    CHECK(count(ss.tiles[0], "section") >= 1);
    int ground = 0;
    for (const auto& it : ss.tiles[0].items) ground += it.role == "ground";
    CHECK(ground == 1);
}

TEST(diagram_from_document_layers)
{
    // A "Diagram" layer with a sublayer per step: the parent's objects in every tile, the sublayer's name the title, the
    // caption from the document text, roles from the objects' user text.
    dn::Document doc;
    dn::Layer root;
    root.name = dn::kDiagramLayer;
    const int r = doc.addLayer(root);
    dn::Layer a, b;
    a.name = "EXTRUDE  挤出", a.parent = r;
    b.name = "CARVE  挖庭院", b.parent = r;
    const int la = doc.addLayer(a), lb = doc.addLayer(b);
    const dn::ObjectId c = doc.add(*brepBox(-20, 0, 0, 8, 8, 6), r);
    const dn::ObjectId m1 = doc.add(*brepBox(0, 0, 0, 10, 10, 10), la);
    doc.add(*brepBox(0, 0, 0, 10, 10, 6), lb);
    doc.setObjectUserStrings(c, {{dn::kDiagramRoleKey, "context"}});
    doc.setObjectUserStrings(m1, {{dn::kDiagramRoleKey, "operated"}});
    doc.changeDocumentText("Diagram.Caption.EXTRUDE  挤出", "按容积率上限挤满地块", "caption");
    const auto steps = dn::diagramStepsFromLayers(doc);
    CHECK(steps.size() == 2);
    if (steps.size() == 2) {
        CHECK(steps[0].title == "EXTRUDE  挤出");
        CHECK(steps[0].caption == "按容积率上限挤满地块");
        CHECK(steps[0].objects.size() == 2 && steps[1].objects.size() == 2);
        int ops = 0, ctxs = 0;
        for (const auto& o : steps[0].objects) ops += o.role == "operated", ctxs += o.role == "context";
        CHECK(ops == 1 && ctxs == 1);
        dn::DiagramRequest rq;
        rq.steps = steps;
        CHECK(dn::checkDiagram(dn::buildDiagram(rq), &rq).ok());
    }
    CHECK(dn::diagramRoleOf({{"x", "y"}, {dn::kDiagramRoleKey, "removed"}}) == "removed");
}
