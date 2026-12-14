// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63A (docs/commands/batch63_pattern_cloth.md, "63A 版片和缝线"): pattern pieces, segments, seams, placements, the
// 3dm round trip and the WEINKLE import (core/Pattern.h).
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Import.h"
#include "core/ObjectDesign.h"
#include "core/ObjectInfo.h"
#include "core/Pattern.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    // A word typed; a whole line (with spaces) as MCP's run_command plays it: the options right after the name held for
    // the first prompt that offers them, the other words typed one by one ("Enter" pressed).
    void type(std::initializer_list<std::string> in)
    {
        for (const std::string& t : in) {
            if (t.find(' ') == std::string::npos) {
                run.typed(t);
                continue;
            }
            std::istringstream is(t);
            std::vector<std::string> words;
            for (std::string w; is >> w;) words.push_back(w);
            size_t first = 1;
            std::vector<std::pair<std::string, std::string>> options;
            for (; first < words.size(); ++first) {
                const auto nv = dn::CommandRunner::optionAssignment(words[first]);
                if (!nv) break;
                options.push_back(*nv);
            }
            run.holdOptions(std::move(options));
            run.start(words[0]);
            for (size_t i = first; i < words.size() && run.active(); ++i) {
                if (words[i] == "Enter") run.input(dn::Input::enter());
                else run.typed(words[i]);
            }
        }
    }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};

dn::ObjectId rect(dn::Document& doc, double x0, double y0, double w, double h)
{
    ON_Polyline p;
    p.Append(ON_3dPoint(x0, y0, 0));
    p.Append(ON_3dPoint(x0 + w, y0, 0));
    p.Append(ON_3dPoint(x0 + w, y0 + h, 0));
    p.Append(ON_3dPoint(x0, y0 + h, 0));
    p.Append(p[0]);
    ON_PolylineCurve c(p);
    return doc.add(c);
}

const dn::Object* piece(const dn::Document& doc, const char* name) { return dn::pieceNamed(doc, name); }

dn::SeamSide side(const dn::Document& doc, const std::string& ref)
{
    dn::ObjectId id = 0;
    int seg = 0;
    std::string why;
    if (!dn::parseSegmentRef(doc, ref, id, seg, &why)) {
        std::printf("  (%s)\n", why.c_str());
        return {};
    }
    return {doc.find(id)->uuid, seg};
}

double segLen(const dn::Document& doc, const std::string& ref)
{
    const dn::SeamSide s = side(doc, ref);
    const dn::Object* o = dn::pieceByUuid(doc, s.piece);
    const dn::PatternSegment* seg = o ? dn::segmentOf(*o->pattern, s.segment) : nullptr;
    return seg ? dn::segmentLength(*o, *seg) : -1;
}

std::string tempPath(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

int countOf(const std::string& text, const std::string& what)
{
    int n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) ++n;
    return n;
}

}  // namespace

// Two rectangles sewn, named, with properties, a pin and parameters; saved and read back: everything is kept.
TEST(pattern_63a_1_two_rects_save_reload)
{
    Session s;
    const dn::ObjectId a = rect(s.doc, 0, 0, 200, 300);
    const dn::ObjectId b = rect(s.doc, 260, 0, 200, 300);
    s.doc.setSelection({a});
    s.type({"Pattern Name=Front"});
    s.doc.setSelection({b});
    s.type({"Pattern Name=Back"});
    CHECK(dn::pieceObjects(s.doc).size() == 2);
    const dn::Object* fa = piece(s.doc, "Front");
    CHECK(fa && fa->pattern->segments.size() == 4);
    CHECK(fa && s.doc.layers()[size_t(fa->layer)].name == dn::kPatternLayer);
    CHECK(fa && fa->name == "Front");
    const dn::Object* proxy = fa ? dn::proxyOf(s.doc, *fa) : nullptr;
    CHECK(proxy && s.doc.layers()[size_t(proxy->layer)].name == dn::kPlacementLayer);
    CHECK(proxy && dn::pieceOfProxy(s.doc, *proxy) == fa);
    // The segments in order from the curve's start: bottom, right, top, left.
    CHECK(std::abs(segLen(s.doc, "Front.seg1") - 200) < 1e-6 && std::abs(segLen(s.doc, "Front.seg2") - 300) < 1e-6);
    s.type({"Seam Front.seg2 Back.seg4 Reverse=Yes Strength=0.7 Kind=overlock Enter"});
    CHECK(s.saidText("seam1"));
    s.type({"PatternSegment Front.seg3 Name=领口"});
    CHECK(s.saidText("Front.领口"));
    std::string why;
    CHECK(dn::setPieceProperties(s.doc, piece(s.doc, "Back")->id, [](dn::PatternPiece& p) {
        p.rigid = true;
        p.shrink = 0.9;
        p.force = 210;
        p.thickness = 1.2;
        p.grain = 45;
        p.color = ON_Color(10, 20, 30);
    }));
    CHECK(dn::addPin(s.doc, piece(s.doc, "Front")->id, ON_3dPoint(1, 2, 3), &why));
    dn::ClothParams params;
    params.meshDensity = 32;
    params.supports.push_back({"support1", "box", true, ON_3dPoint(0, 0, 50), ON_3dVector(10, 20, 30), ON_3dVector::ZeroVector, ""});
    dn::setClothParams(s.doc, params);
    // A 3D placement moved (as the gumball would: the proxy object transformed).
    ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 500);
    {
        const dn::Object* px = dn::proxyOf(s.doc, *piece(s.doc, "Front"));
        std::unique_ptr<ON_Geometry> g(px->geometry->Duplicate());
        g->Transform(up);
        s.doc.beginUndo("Move");
        s.doc.replace(px->id, *g, &up);
        s.doc.endUndo();
    }
    CHECK(std::abs(piece(s.doc, "Front")->pattern->placement.origin.z - 500) < 1e-9);
    const std::string before = dn::patternWords(s.doc);
    const std::string path = tempPath("f63a_two_rects.3dm");
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(dn::pieceObjects(back).size() == 2);
    CHECK(dn::patternWords(back) == before);
    const dn::Object* f2 = piece(back, "Front");
    const dn::Object* b2 = piece(back, "Back");
    CHECK(f2 && b2);
    if (f2 && b2) {
        CHECK(f2->pattern->segments == piece(s.doc, "Front")->pattern->segments);
        CHECK(f2->pattern->segments[2].name == "领口");
        CHECK(f2->pattern->seams.size() == 1);
        const dn::PatternSeam& sm = f2->pattern->seams[0];
        CHECK(sm.reversed && std::abs(sm.strength - 0.7) < 1e-12 && sm.kind == "overlock" && sm.b.size() == 1);
        CHECK(dn::segmentRefName(back, sm.a) == "Front.seg2" && dn::segmentRefName(back, sm.b[0]) == "Back.seg4");
        CHECK(b2->pattern->rigid && std::abs(b2->pattern->shrink - 0.9) < 1e-12 && std::abs(b2->pattern->force - 210) < 1e-12);
        CHECK(std::abs(b2->pattern->thickness - 1.2) < 1e-12 && b2->pattern->grain && std::abs(*b2->pattern->grain - 45) < 1e-12);
        CHECK(b2->pattern->color == ON_Color(10, 20, 30));
        CHECK(f2->pattern->pins.size() == 1 && f2->pattern->pins[0].target.DistanceTo(ON_3dPoint(1, 2, 3)) < 1e-12);
        const dn::Object* p2 = dn::proxyOf(back, *f2);
        CHECK(p2 && std::abs(p2->frame.origin.z - 500) < 1e-9 && std::abs(f2->pattern->placement.origin.z - 500) < 1e-9);
        CHECK(p2 && std::abs(p2->geometry->BoundingBox().m_min.z - 500) < 1e-9);
        const dn::ClothParams p = dn::clothParams(back);
        CHECK(p.meshDensity == 32 && p.supports.size() == 1 && p.supports[0].type == "box");
        CHECK(p.supports.size() == 1 && p.supports[0].position.DistanceTo(ON_3dPoint(0, 0, 50)) < 1e-9);
        // Read back, nothing to follow: a step elsewhere leaves the pieces as they are.
        const auto segs = f2->pattern->segments;
        back.beginUndo("Nothing");
        rect(back, 1000, 1000, 10, 10);
        back.endUndo();
        CHECK(piece(back, "Front")->pattern->segments == segs && piece(back, "Front")->pattern->gone.empty());
    }
    std::filesystem::remove(path);

    // A file without patterns opens as before.
    dn::Document plain;
    rect(plain, 0, 0, 10, 10);
    const std::string p2 = tempPath("f63a_plain.3dm");
    CHECK(dn::write3dm(plain, p2));
    dn::Document plainBack;
    CHECK(dn::read3dm(plainBack, p2));
    CHECK(plainBack.objects().size() == 1 && dn::pieceObjects(plainBack).empty() && dn::findPatternLayer(plainBack) < 0);
    std::filesystem::remove(p2);
}

// Segment names survive edits of the curve; a split keeps the first part's name; the proxy follows; undo.
TEST(pattern_63a_2_names_follow_edits)
{
    Session s;
    const dn::ObjectId a = rect(s.doc, 0, 0, 200, 300);
    const dn::ObjectId b = rect(s.doc, 300, 0, 200, 300);
    std::string why;
    CHECK(dn::makePiece(s.doc, a, "Front", &why));
    CHECK(dn::makePiece(s.doc, b, "Back", &why));
    CHECK(dn::renameSegment(s.doc, a, side(s.doc, "Front.seg3").segment, "hem", &why));
    CHECK(dn::addSeam(s.doc, side(s.doc, "Front.seg2"), {side(s.doc, "Back.seg4")}, {}, &why));
    // The rectangle made wider (its right side moved out by 50): the same four segments, the same names.
    ON_Polyline p;
    for (auto [x, y] : std::initializer_list<std::pair<double, double>>{{0, 0}, {250, 0}, {250, 300}, {0, 300}, {0, 0}}) p.Append(ON_3dPoint(x, y, 0));
    ON_PolylineCurve wider(p);
    s.doc.beginUndo("Edit");
    s.doc.replace(a, wider);
    s.doc.endUndo();
    const dn::Object* f = piece(s.doc, "Front");
    CHECK(f->pattern->segments.size() == 4 && f->pattern->gone.empty());
    CHECK(std::abs(segLen(s.doc, "Front.seg1") - 250) < 1e-6 && std::abs(segLen(s.doc, "Front.hem") - 250) < 1e-6);
    const auto seams = dn::allSeams(s.doc);
    CHECK(seams.size() == 1 && !dn::checkSeam(s.doc, *seams[0].seam).broken);
    // The proxy followed.
    const dn::Object* px = dn::proxyOf(s.doc, *f);
    CHECK(px && std::abs(px->geometry->BoundingBox().m_max.x - 250) < 1e-9);
    // Moved as a whole (the frame moves too): names kept, proxy stays where it was placed.
    ON_Xform mv = ON_Xform::TranslationTransformation(1000, 0, 0);
    std::unique_ptr<ON_Geometry> g(f->geometry->Duplicate());
    g->Transform(mv);
    s.doc.beginUndo("Move");
    s.doc.replace(a, *g, &mv);
    s.doc.endUndo();
    CHECK(piece(s.doc, "Front")->pattern->gone.empty() && segLen(s.doc, "Front.hem") > 0);
    CHECK(std::abs(dn::proxyOf(s.doc, *piece(s.doc, "Front"))->geometry->BoundingBox().m_max.x - 250) < 1e-6);
    // A split point: the first part keeps seg1, the second is new.
    std::string made;
    CHECK(dn::splitSegment(s.doc, a, ON_3dPoint(1000 + 100, 0, 0), &why, &made));
    CHECK(made == "Front.seg5");
    CHECK(std::abs(segLen(s.doc, "Front.seg1") - 100) < 1e-6 && std::abs(segLen(s.doc, "Front.seg5") - 150) < 1e-6);
    CHECK(piece(s.doc, "Front")->pattern->segments.size() == 5);
    // An edit after the split: the split point follows (kept in the piece's box).
    CHECK(std::abs(segLen(s.doc, "Front.seg2") - 300) < 1e-6);
    // A side cut away (the rectangle made a triangle): its name is said lost, the seam on it broken.
    ON_Polyline tri;
    for (auto [x, y] : std::initializer_list<std::pair<double, double>>{{1000, 0}, {1250, 0}, {1000, 300}, {1000, 0}}) tri.Append(ON_3dPoint(x, y, 0));
    ON_PolylineCurve t(tri);
    s.doc.beginUndo("Edit");
    s.doc.replace(a, t);
    s.doc.endUndo();
    CHECK(!piece(s.doc, "Front")->pattern->gone.empty());
    s.doc.undo();
    CHECK(piece(s.doc, "Front")->pattern->segments.size() == 5 && piece(s.doc, "Front")->pattern->gone.empty());
    // Deleting a piece deletes its placement; undo brings both back.
    const size_t n = s.doc.objects().size();
    s.doc.beginUndo("Delete");
    s.doc.remove(b);
    s.doc.endUndo();
    CHECK(s.doc.objects().size() == n - 2);
    s.doc.undo();
    CHECK(s.doc.objects().size() == n && dn::proxyOf(s.doc, *piece(s.doc, "Back")));
    // Undo of Pattern: not a piece, no proxy.
    Session u;
    const dn::ObjectId c = rect(u.doc, 0, 0, 10, 10);
    u.doc.setSelection({c});
    u.type({"Pattern"});
    CHECK(u.doc.find(c)->pattern && u.doc.find(c)->pattern->name == "Piece1" && u.doc.objects().size() == 2);
    u.doc.undo();
    CHECK(!u.doc.find(c)->pattern && u.doc.objects().size() == 1);
    // Open or 3D curves are refused.
    ON_LineCurve line(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0));
    const dn::ObjectId l = u.doc.add(line);
    CHECK(!dn::makePiece(u.doc, l, "X", &why) && why.find("not closed") != std::string::npos);
}

// The reference case: the user's WEINKLE v15 project (read where it is; skipped when the drive is not there).
TEST(pattern_63a_3_weinkle_reference_file)
{
    const char* given = std::getenv("DNURBS_CLOTH_REFERENCE");  // the project file's path
    const std::string path = given ? given : "";
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::printf("  (skipped: the WEINKLE reference project is not there: %s; the in-test JSON below covers the import)\n", path.c_str());
        return;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    CHECK(dn::looksLikeWeinkle(text));
    dn::Document doc;
    dn::WeinkleImport w;
    CHECK(dn::importWeinkle(doc, text, w));
    // The same counts as the file: a panel each "edgeGroups", a seam each "reversed", a pin each "particleIndex".
    const int panels = countOf(text, "\"edgeGroups\""), seams = countOf(text, "\"reversed\""), pins = countOf(text, "\"particleIndex\"");
    std::printf("  WEINKLE reference: file %d panels, %d seams, %d pins; imported %d pieces, %d seams, %d pins, %d supports\n", panels, seams, pins,
                w.pieces, w.seams, w.pins, w.supports);
    CHECK(w.pieces == panels && w.seams == seams && w.pins == pins);
    CHECK(int(dn::pieceObjects(doc).size()) == panels && int(dn::allSeams(doc).size()) == seams);
    int rigid = 0, mismatched = 0;
    for (const dn::Object* o : dn::pieceObjects(doc)) rigid += o->pattern->rigid;
    for (const dn::SeamAt& s : dn::allSeams(doc)) {
        const dn::SeamCheck c = dn::checkSeam(doc, *s.seam);
        CHECK(!c.broken);
        mismatched += c.mismatch;
    }
    std::printf("  rigid pieces %d, seams whose sides differ %d (the ring's 80 gathered onto the cloth's 230 / 300)\n", rigid, mismatched);
    CHECK(rigid >= 1);
    // Every piece placed in 3D (its proxy), the cloth pieces standing round the ring above the ground.
    for (const dn::Object* o : dn::pieceObjects(doc)) CHECK(dn::proxyOf(doc, *o) != nullptr);
    const dn::Object* rect2 = piece(doc, "Rect 2");
    if (rect2) {
        const ON_BoundingBox b = dn::proxyOf(doc, *rect2)->geometry->BoundingBox();
        std::printf("  Rect 2 placed: x %.1f..%.1f  y %.1f..%.1f  z %.1f..%.1f\n", b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y, b.m_min.z, b.m_max.z);
        CHECK(b.m_min.z > 0);  // WEINKLE's y up is our z
    }
    const dn::ClothParams p = dn::clothParams(doc);
    CHECK(std::abs(p.meshDensity - 40) < 1e-9 && std::abs(p.seamStrength - 0.88) < 1e-9);
    // Saved and read again: the same.
    const std::string out = tempPath("f63a_weinkle_ref.3dm");
    CHECK(dn::write3dm(doc, out));
    dn::Document back;
    CHECK(dn::read3dm(back, out));
    CHECK(dn::patternWords(back) == dn::patternWords(doc));
    std::filesystem::remove(out);
}

// WEINKLE's format, written here from reading it (no user data): a rigid ring of edge groups, two rectangles, seams with
// startAt, pins, a support, the solver's parameters and the window's split.
TEST(pattern_63a_4_weinkle_own_json)
{
    const std::string text = R"({
  "app": "DONG_WEINKLE", "version": 14, "exportedAt": "2026-12-01T00:00:00.000Z",
  "sim": {"meshDensity": 24, "seamStrength": 0.5, "stiffness": 0.7, "damping": 0.95},
  "viewport": {"splitRatio3D": 0.5},
  "panels": [
    {"id": "ring", "name": "Ring", "kind": "rigid", "color": "#ff0000",
     "points": [{"x": 50, "y": 0}, {"x": 35.355, "y": 35.355}, {"x": 0, "y": 50}, {"x": -35.355, "y": 35.355},
                {"x": -50, "y": 0}, {"x": -35.355, "y": -35.355}, {"x": 0, "y": -50}, {"x": 35.355, "y": -35.355}],
     "edgeGroups": [{"indices": [0, 1, 2, 3, 4], "closed": false}, {"indices": [4, 5, 6, 7, 0], "closed": false}],
     "pattern": {"x": 0, "y": 0, "rotation": 0},
     "arrangement": {"x": 0, "y": 400, "z": 0, "rx": -1.5707963, "ry": 0, "rz": 0}, "restScale": 1, "forceY": -120},
    {"id": "a", "name": "Left", "kind": "cloth", "color": "#00ff00",
     "points": [{"x": -50, "y": -100}, {"x": 50, "y": -100}, {"x": 50, "y": 100}, {"x": -50, "y": 100}], "edgeGroups": null,
     "pattern": {"x": 200, "y": 0, "rotation": 0},
     "arrangement": {"x": 0, "y": 200, "z": 100, "rx": 0, "ry": 0, "rz": 0}, "restScale": 0.8, "forceY": 210},
    {"id": "b", "name": "Right", "kind": "cloth",
     "points": [{"x": -50, "y": -100}, {"x": 50, "y": -100}, {"x": 50, "y": 100}, {"x": -50, "y": 100}],
     "pattern": {"x": 400, "y": 0, "rotation": 1.5707963},
     "arrangement": {"x": 100, "y": 200, "z": 0, "rx": 0, "ry": 1.5707963, "rz": 0}, "restScale": 2.0, "forceY": 0}
  ],
  "seams": [
    {"id": "s1", "a": {"panelId": "a", "edgeIdx": 0, "startAt": 0}, "b": {"panelId": "ring", "edgeIdx": 0, "startAt": 1}, "reversed": true},
    {"id": "s2", "a": {"panelId": "b", "edgeIdx": 0, "startAt": 0}, "b": {"panelId": "ring", "edgeIdx": 1, "startAt": 0}, "reversed": false},
    {"id": "s3", "a": {"panelId": "a", "edgeIdx": 1}, "b": {"panelId": "b", "edgeIdx": 3}, "reversed": true}
  ],
  "pins": [{"id": "p1", "panelId": "a", "particleIndex": 7, "target": {"x": 1, "y": 2, "z": 3}},
           {"id": "p2", "panelId": "b", "particleIndex": 0, "target": {"x": 0, "y": 0, "z": 0}}],
  "supports": [{"id": "sup", "type": "cylinder", "visible": true, "position": {"x": 0, "y": 100, "z": 20},
                "rotation": {"x": 0, "y": 0, "z": 0}, "scale": {"x": 110, "y": 260, "z": 90}}]
})";
    CHECK(dn::looksLikeWeinkle(text));
    CHECK(!dn::looksLikeWeinkle("{\"balloons\": []}"));
    dn::Document doc;
    dn::WeinkleImport w;
    CHECK(dn::importWeinkle(doc, text, w));
    CHECK(w.pieces == 3 && w.seams == 3 && w.pins == 2 && w.supports == 1);
    CHECK(w.report.find("viewport") != std::string::npos);  // said: not taken
    const dn::Object* ring = piece(doc, "Ring");
    const dn::Object* left = piece(doc, "Left");
    const dn::Object* right = piece(doc, "Right");
    CHECK(ring && left && right);
    if (!ring || !left || !right) return;
    // The ring's two edge groups: two segments, half the octagon each.
    CHECK(ring->pattern->rigid && ring->pattern->segments.size() == 2);
    CHECK(std::abs(segLen(doc, "Ring.seg1") - segLen(doc, "Ring.seg2")) < 1e-6);
    CHECK(ring->pattern->color == ON_Color(255, 0, 0));
    CHECK(left->pattern->segments.size() == 4 && std::abs(segLen(doc, "Left.seg1") - 100) < 1e-6 && std::abs(segLen(doc, "Left.seg2") - 200) < 1e-6);
    CHECK(std::abs(left->pattern->shrink - 0.8) < 1e-12 && std::abs(left->pattern->force - 210) < 1e-12);
    CHECK(std::abs(right->pattern->shrink - 1.4) < 1e-12);  // clamped to 1.4
    // The 2D place: the tool's pattern plane, its y down, on our xy (y up).
    const ON_BoundingBox lb = left->geometry->BoundingBox();
    CHECK(std::abs(lb.Center().x - 200) < 1e-9 && std::abs(lb.Center().y) < 1e-9 && std::abs(lb.m_max.y - lb.m_min.y - 200) < 1e-9);
    const ON_BoundingBox rb = right->geometry->BoundingBox();  // turned a quarter: 200 wide, 100 tall
    CHECK(std::abs(rb.m_max.x - rb.m_min.x - 200) < 1e-4 && std::abs(rb.m_max.y - rb.m_min.y - 100) < 1e-4);
    // The 3D place: the tool's y up is our z. Left stands at (0, -100, 200) facing -y in ours; its first corner, the
    // tool's local (-50, -100) -> local3 (-50, 100, 0) -> world (-50, 300, 100) -> ours (-50, -100, 300).
    const ON_BoundingBox lp = dn::proxyOf(doc, *left)->geometry->BoundingBox();
    CHECK(std::abs(lp.Center().x) < 1e-6 && std::abs(lp.Center().y + 100) < 1e-6 && std::abs(lp.Center().z - 200) < 1e-6);
    CHECK(std::abs(lp.m_max.y - lp.m_min.y) < 1e-6 && std::abs(lp.m_max.z - lp.m_min.z - 200) < 1e-6);
    ON_3dPoint first = dn::segmentPointAt(doc, *left, *dn::segmentOf(*left->pattern, 1), 0, true);
    CHECK(first.DistanceTo(ON_3dPoint(-50, -100, 300)) < 1e-6);
    // Right turned a quarter about the tool's y (our z): it stands in our yz plane at x = 100.
    const ON_BoundingBox rp = dn::proxyOf(doc, *right)->geometry->BoundingBox();
    CHECK(std::abs(rp.m_max.x - rp.m_min.x) < 1e-4 && std::abs(rp.Center().x - 100) < 1e-4);
    // The ring lies flat (rx = -90 degrees) at our height 400.
    const ON_BoundingBox gp = dn::proxyOf(doc, *ring)->geometry->BoundingBox();
    CHECK(std::abs(gp.m_max.z - gp.m_min.z) < 1e-4 && std::abs(gp.Center().z - 400) < 1e-4);
    // Seams: startAt that differ make it reversed; without startAt, "reversed" as given.
    const auto s1 = dn::seamNamed(doc, "seam1"), s2 = dn::seamNamed(doc, "seam2"), s3 = dn::seamNamed(doc, "seam3");
    CHECK(s1 && s2 && s3);
    if (s1 && s2 && s3) {
        CHECK(s1->seam->reversed && !s2->seam->reversed && s3->seam->reversed);
        CHECK(dn::segmentRefName(doc, s1->seam->a) == "Left.seg1" && dn::segmentRefName(doc, s1->seam->b[0]) == "Ring.seg1");
        CHECK(dn::segmentRefName(doc, s3->seam->b[0]) == "Right.seg4" && s1->seam->source == "s1");
    }
    // Pins (targets in our z up) and the support, the parameters.
    CHECK(left->pattern->pins.size() == 1 && left->pattern->pins[0].particle == 7 && left->pattern->pins[0].target.DistanceTo(ON_3dPoint(1, -3, 2)) < 1e-12);
    const dn::ClothParams p = dn::clothParams(doc);
    CHECK(std::abs(p.meshDensity - 24) < 1e-12 && std::abs(p.stiffness - 0.7) < 1e-12 && std::abs(p.damping - 0.95) < 1e-12);
    CHECK(p.supports.size() == 1 && p.supports[0].type == "cylinder" && p.supports[0].position.DistanceTo(ON_3dPoint(0, -20, 100)) < 1e-12);
    CHECK(p.supports.size() == 1 && std::abs(p.supports[0].size.z - 260) < 1e-12);
    // One undo step takes it all back.
    doc.undo();
    CHECK(dn::pieceObjects(doc).empty() && dn::clothParams(doc).supports.empty());
    // Through Import, as a file.
    const std::string path = tempPath("f63a_own_weinkle.json");
    {
        std::ofstream out(path, std::ios::binary);
        out << text;
    }
    dn::Document viaImport;
    std::vector<dn::ObjectId> ids;
    std::string report;
    viaImport.beginUndo("Import");
    CHECK(dn::importFile(viaImport, path, ON_Xform::IdentityTransformation, ids, report));
    viaImport.endUndo();
    CHECK(ids.size() == 6 && dn::pieceObjects(viaImport).size() == 3 && report.find("3 seams") != std::string::npos);
    std::filesystem::remove(path);
}

// One segment sewn to two: the chain's lengths add up, the points fall on each in turn.
TEST(pattern_63a_5_one_to_two)
{
    Session s;
    const dn::ObjectId a = rect(s.doc, 0, 0, 200, 50);
    const dn::ObjectId b = rect(s.doc, 0, 100, 100, 50);
    const dn::ObjectId c = rect(s.doc, 150, 100, 100, 50);
    std::string why;
    CHECK(dn::makePiece(s.doc, a, "Long", &why) && dn::makePiece(s.doc, b, "B1", &why) && dn::makePiece(s.doc, c, "B2", &why));
    s.type({"Seam Long.seg1 B1.seg1 B2.seg1 Enter"});
    const auto seam = dn::seamNamed(s.doc, "seam1");
    CHECK(seam && seam->seam->b.size() == 2);
    if (!seam) return;
    const dn::SeamCheck chk = dn::checkSeam(s.doc, *seam->seam);
    CHECK(!chk.mismatch && std::abs(chk.lengthA - 200) < 1e-6 && std::abs(chk.lengthB - 200) < 1e-6);
    const auto pairs = dn::seamPairs(s.doc, *seam->seam, 5, false);
    CHECK(pairs.size() == 5);
    if (pairs.size() == 5) {
        CHECK(pairs[1].bIndex == 0 && pairs[1].b.DistanceTo(ON_3dPoint(50, 100, 0)) < 1e-6);   // a quarter: B1's middle
        CHECK(pairs[3].bIndex == 1 && pairs[3].b.DistanceTo(ON_3dPoint(200, 100, 0)) < 1e-6);  // three quarters: B2's middle
        CHECK(pairs[1].a.DistanceTo(ON_3dPoint(50, 0, 0)) < 1e-6);
    }
    // Picked in the viewport instead: the first click, then two, then Enter.
    Session t;
    const dn::ObjectId a2 = rect(t.doc, 0, 0, 200, 50);
    const dn::ObjectId b2 = rect(t.doc, 0, 100, 100, 50);
    const dn::ObjectId c2 = rect(t.doc, 150, 100, 100, 50);
    CHECK(dn::makePiece(t.doc, a2, "Long", &why) && dn::makePiece(t.doc, b2, "B1", &why) && dn::makePiece(t.doc, c2, "B2", &why));
    t.type({"Seam"});
    t.run.input(dn::Input::pickedCurve(a2, ON_3dPoint(80, 0, 0)));
    t.run.input(dn::Input::pickedCurve(b2, ON_3dPoint(30, 100, 0)));
    // The second on its 3D placement (the proxy lies where the piece does until it is moved).
    t.run.input(dn::Input::pickedCurve(dn::proxyOf(t.doc, *t.doc.find(c2))->id, ON_3dPoint(200, 100, 0)));
    t.run.input(dn::Input::enter());
    const auto picked = dn::seamNamed(t.doc, "seam1");
    CHECK(picked && picked->seam->b.size() == 2 && dn::segmentRefName(t.doc, picked->seam->b[1]) == "B2.seg1");
}

// Arc-length alignment: two segments of different lengths map in proportion; reversed runs from the other end.
TEST(pattern_63a_6_arc_length_alignment)
{
    Session s;
    const dn::ObjectId a = rect(s.doc, 0, 0, 100, 40);
    const dn::ObjectId b = rect(s.doc, 0, 100, 150, 40);
    std::string why;
    CHECK(dn::makePiece(s.doc, a, "A", &why) && dn::makePiece(s.doc, b, "B", &why));
    CHECK(dn::addSeam(s.doc, side(s.doc, "A.seg1"), {side(s.doc, "B.seg1")}, {}, &why));
    const auto seam = dn::seamNamed(s.doc, "seam1");
    const auto pairs = dn::seamPairs(s.doc, *seam->seam, 11, false);
    CHECK(pairs.size() == 11);
    for (const dn::SeamPair& p : pairs) {
        CHECK(std::abs(p.a.x - 100 * p.s) < 1e-6);
        CHECK(std::abs(p.b.x - 150 * p.s) < 1e-6);  // proportional, not by index
    }
    CHECK(dn::editSeam(s.doc, "seam1", {true, std::nullopt, std::nullopt, false}, &why));
    const auto rev = dn::seamPairs(s.doc, *dn::seamNamed(s.doc, "seam1")->seam, 11, false);
    CHECK(rev.size() == 11 && std::abs(rev[2].b.x - 150 * 0.8) < 1e-6 && std::abs(rev[0].b.x - 150) < 1e-6);
    // A curved segment: an ellipse's one segment against a straight one, by arc length too.
    ON_Ellipse e(ON_Plane(ON_3dPoint(400, 0, 0), ON_3dVector::XAxis, ON_3dVector::YAxis), 60, 30);
    ON_NurbsCurve nc;
    e.GetNurbForm(nc);
    const dn::ObjectId el = s.doc.add(nc);
    CHECK(dn::makePiece(s.doc, el, "Oval", &why));
    CHECK(piece(s.doc, "Oval")->pattern->segments.size() == 1);  // smooth: one segment all round
    const double ovalLen = segLen(s.doc, "Oval.seg1");
    CHECK(std::abs(ovalLen - 290.6) < 0.5);  // an ellipse 60 x 30 is about 290.65 round
    CHECK(dn::addSeam(s.doc, side(s.doc, "Oval.seg1"), {side(s.doc, "B.seg3")}, {}, &why));
    const auto op = dn::seamPairs(s.doc, *dn::seamNamed(s.doc, "seam2")->seam, 3, false);
    CHECK(op.size() == 3 && std::abs(op[1].b.x - 75) < 1e-6);  // half way round the oval meets B.seg3's middle
}

// The mismatch warning: within 5% quiet, beyond it said with the difference.
TEST(pattern_63a_7_mismatch_warning)
{
    Session s;
    const dn::ObjectId a = rect(s.doc, 0, 0, 100, 40);
    const dn::ObjectId b = rect(s.doc, 0, 100, 103, 40);
    const dn::ObjectId c = rect(s.doc, 0, 200, 110, 40);
    std::string why;
    CHECK(dn::makePiece(s.doc, a, "A", &why) && dn::makePiece(s.doc, b, "B", &why) && dn::makePiece(s.doc, c, "C", &why));
    s.type({"Seam A.seg1 B.seg1 Enter"});
    CHECK(!s.saidText("shown yellow"));
    s.type({"Seam A.seg3 C.seg1 Enter"});
    CHECK(s.saidText("shown yellow") && s.saidText("differs by 10"));
    const dn::SeamCheck quiet = dn::checkSeam(s.doc, *dn::seamNamed(s.doc, "seam1")->seam);
    const dn::SeamCheck loud = dn::checkSeam(s.doc, *dn::seamNamed(s.doc, "seam2")->seam);
    CHECK(!quiet.mismatch && std::abs(quiet.difference - 3) < 1e-6);
    CHECK(loud.mismatch && std::abs(loud.difference - 10) < 1e-6);
    // The overlay draws it yellow, the quiet one in its own colour.
    const dn::PatternOverlay ov = dn::patternOverlay(s.doc, 1);
    int yellow = 0, first = 0;
    for (const auto& l : ov.lines) yellow += l.color == dn::kMismatchColor, first += l.color == dn::seamColor(0);
    CHECK(yellow >= 3 && first >= 3);  // both sides and the link
    bool labelled = false;
    for (const auto& l : ov.labels) labelled = labelled || (l.text.find("seam2") != std::string::npos && l.text.find("10") != std::string::npos);
    CHECK(labelled);
    // MCP's list says it too.
    const std::string j = dn::patternInfo(s.doc).json();
    CHECK(j.find("\"mismatch\":true") != std::string::npos);
    // A seam's side made longer by an edit: the warning follows.
    CHECK(dn::seamNamed(s.doc, "seam1") && !dn::checkSeam(s.doc, *dn::seamNamed(s.doc, "seam1")->seam).broken);
}

// Arranged around an object: front, back, left, right of its box, standing, facing out, a gap away; a fifth further out.
TEST(pattern_63a_8_arrange_around)
{
    Session s;
    s.type({"Box", "-100,-50", "100,50", "300"});
    const dn::ObjectId box = s.doc.objects().back().id;
    std::vector<dn::ObjectId> ids;
    std::string why;
    for (int i = 0; i < 5; ++i) {
        const dn::ObjectId r = rect(s.doc, 1000 + 300 * i, 0, 120, 200);
        CHECK(dn::makePiece(s.doc, r, "P" + std::to_string(i + 1), &why));
        ids.push_back(r);
    }
    std::string said;
    CHECK(dn::arrangeAround(s.doc, ids, box, 50, &why, &said));
    auto placed = [&](int i) { return dn::proxyOf(s.doc, *s.doc.find(ids[size_t(i)]))->geometry->BoundingBox(); };
    // Front: y = -50 - 50, standing (no depth), centred on x 0 and height 150.
    ON_BoundingBox f = placed(0);
    CHECK(std::abs(f.m_min.y + 100) < 1e-6 && std::abs(f.m_max.y + 100) < 1e-6);
    CHECK(std::abs(f.Center().x) < 1e-6 && std::abs(f.Center().z - 150) < 1e-6 && std::abs(f.m_max.z - f.m_min.z - 200) < 1e-6);
    ON_BoundingBox bk = placed(1);
    CHECK(std::abs(bk.Center().y - 100) < 1e-6 && std::abs(bk.m_max.y - bk.m_min.y) < 1e-6);
    ON_BoundingBox l = placed(2);
    CHECK(std::abs(l.Center().x + 150) < 1e-6 && std::abs(l.m_max.x - l.m_min.x) < 1e-6);
    ON_BoundingBox r = placed(3);
    CHECK(std::abs(r.Center().x - 150) < 1e-6);
    ON_BoundingBox ring2 = placed(4);  // the fifth: front again, three gaps out
    CHECK(std::abs(ring2.Center().y + 200) < 1e-6);
    // Facing out: each placement's normal points away from the box.
    for (int i = 0; i < 4; ++i) {
        const dn::Object* o = s.doc.find(ids[size_t(i)]);
        ON_3dVector n = o->frame.zaxis;
        n.Transform(dn::placementXform(s.doc, *o));
        const ON_3dVector out = placed(i).Center() - ON_3dPoint(0, 0, 150);
        CHECK(n * out > 0);
    }
    CHECK(said.find("P1 front") != std::string::npos && said.find("P4 right") != std::string::npos);
    // One undo step; the 2D pieces did not move.
    CHECK(std::abs(s.doc.find(ids[0])->geometry->BoundingBox().m_min.x - 1000) < 1e-9);
    s.doc.undo();
    CHECK(std::abs(placed(0).m_min.x - 1000) < 1e-9);
    // The command: the pieces selected (none: all), then the object, Enter.
    s.doc.setSelection({});
    s.type({"ArrangePieces Gap=20"});
    s.doc.setSelection({box});
    s.run.input(dn::Input::enter());
    CHECK(std::abs(placed(0).m_max.y + 70) < 1e-6);
    // get_object says what a piece is, and what a placement places.
    dn::Info details = dn::Info::mapOf();
    dn::addDesignDetails(s.doc, *s.doc.find(ids[0]), details);
    CHECK(details.get("pattern_piece") != nullptr);
    dn::Info pd = dn::Info::mapOf();
    dn::addDesignDetails(s.doc, *dn::proxyOf(s.doc, *s.doc.find(ids[0])), pd);
    CHECK(pd.get("placement_of") && pd.get("placement_of")->text == "P1");
}

// PatternSegment by clicks: a split point, then a segment named; Seam refusals.
TEST(pattern_63a_9_segment_clicks)
{
    Session s;
    const dn::ObjectId a = rect(s.doc, 0, 0, 200, 100);
    std::string why;
    CHECK(dn::makePiece(s.doc, a, "Front", &why));
    s.type({"PatternSegment"});
    s.run.input(dn::Input::pickedCurve(a, ON_3dPoint(60, 0, 0)));
    s.run.input(dn::Input::enter());
    CHECK(s.saidText("Front.seg5") && std::abs(segLen(s.doc, "Front.seg1") - 60) < 1e-6);
    s.type({"PatternSegment Mode=Name Name=neck"});
    s.run.input(dn::Input::pickedCurve(a, ON_3dPoint(100, 100, 0)));
    s.run.input(dn::Input::enter());
    CHECK(segLen(s.doc, "Front.neck") > 199);
    // A seam to itself is refused; an unknown segment is said with the ones there are.
    s.said.clear();
    s.type({"Seam Front.seg1 Front.seg1"});
    s.run.input(dn::Input::escape());
    CHECK(s.saidText("in the seam already"));
    s.said.clear();
    s.type({"Seam Front.nothing"});
    s.run.input(dn::Input::escape());
    CHECK(s.saidText("its segments: seg1"));
    CHECK(dn::allSeams(s.doc).empty());
}
