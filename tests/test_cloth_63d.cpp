// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63D (docs/commands/batch63_pattern_cloth.md, "63D 例子和 AI"): placePiece, the one call that puts a pattern piece
// in 3D by name (MCP cloth op=place): its middle at a point, its front facing a normal, its 2D +y along up; lying flat by
// default; one undo step; the segments' 3D directions follow, which is what the guide's rule for `reversed` reads.
#include <cmath>
#include <cstdio>
#include <string>

#include "core/Document.h"
#include "core/Pattern.h"
#include "testing.h"

namespace {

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

bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }

ON_3dPoint at(const dn::Document& doc, dn::ObjectId id, const char* seg, double f)
{
    const dn::Object* o = doc.find(id);
    for (const auto& s : o->pattern->segments)
        if (s.name == seg) return dn::segmentPointAt(doc, *o, s, f, true);
    return ON_3dPoint::UnsetPoint;
}

}  // namespace

TEST(cloth_63d_1_place_piece)
{
    dn::Document doc;
    const dn::ObjectId a = rect(doc, 500, 300, 200, 100);  // middle (600, 350)
    std::string why, said;
    CHECK(dn::makePiece(doc, a, "A", &why));
    // Standing, facing -y: the piece's x runs +X, its y runs up; the middle at (0, -100, 300).
    CHECK(dn::placePiece(doc, a, ON_3dPoint(0, -100, 300), ON_3dVector(0, -1, 0), ON_3dVector(0, 0, 1), &why, &said));
    CHECK(said.find("A placed at [0, -100, 300]") != std::string::npos);
    // seg1 (the bottom, running +x) runs +X at z 250; seg3 (the top) runs -X at z 350.
    CHECK(near(at(doc, a, "seg1", 0), ON_3dPoint(-100, -100, 250)));
    CHECK(near(at(doc, a, "seg1", 1), ON_3dPoint(100, -100, 250)));
    CHECK(near(at(doc, a, "seg3", 0), ON_3dPoint(100, -100, 350)));
    // The flat piece did not move.
    CHECK(near(doc.find(a)->geometry->BoundingBox().Center(), ON_3dPoint(600, 350, 0)));
    // Facing down (a cushion's bottom): x runs -X, y +Y; seg2 (x = +w/2) lies on the -X side.
    CHECK(dn::placePiece(doc, a, ON_3dPoint(0, 0, 10), ON_3dVector(0, 0, -1), ON_3dVector(0, 1, 0), &why));
    CHECK(near(at(doc, a, "seg2", 0.5), ON_3dPoint(-100, 0, 10)));
    CHECK(near(at(doc, a, "seg1", 0), ON_3dPoint(100, -50, 10)));
    // No up given, lying flat: the identity (x +X, y +Y); an up along the normal falls back to the world's Y.
    CHECK(dn::placePiece(doc, a, ON_3dPoint(0, 0, 800), ON_3dVector(0, 0, 1), ON_3dVector::UnsetVector, &why));
    CHECK(near(at(doc, a, "seg1", 0), ON_3dPoint(-100, -50, 800)));
    CHECK(dn::placePiece(doc, a, ON_3dPoint(0, 0, 800), ON_3dVector(0, 0, 2), ON_3dVector(0, 0, 5), &why));
    CHECK(near(at(doc, a, "seg1", 1), ON_3dPoint(100, -50, 800)));
    // One undo step each: two undos go back to facing down.
    CHECK(doc.undo());
    CHECK(doc.undo());
    CHECK(near(at(doc, a, "seg2", 0.5), ON_3dPoint(-100, 0, 10)));
    // Refused: a zero normal, not a piece.
    CHECK(!dn::placePiece(doc, a, ON_3dPoint(0, 0, 0), ON_3dVector(0, 0, 0), ON_3dVector(0, 1, 0), &why));
    CHECK(why.find("normal") != std::string::npos);
    const dn::ObjectId plain = rect(doc, 0, 0, 10, 10);
    CHECK(!dn::placePiece(doc, plain, ON_3dPoint(0, 0, 0), ON_3dVector(0, 0, 1), ON_3dVector(0, 1, 0), &why));
}

// The seam's ends as placed (op=list's [ENDS CROSS]): two standing neighbours, A's right side runs up, B's left side
// runs down: not reversed crosses, reversed meets.
TEST(cloth_63d_2_seam_ends_as_placed)
{
    dn::Document doc;
    const dn::ObjectId a = rect(doc, 0, 0, 300, 400), b = rect(doc, 400, 0, 300, 400);
    std::string why;
    CHECK(dn::makePiece(doc, a, "L", &why) && dn::makePiece(doc, b, "R", &why));
    CHECK(dn::placePiece(doc, a, ON_3dPoint(-155, 0, 600), ON_3dVector(0, -1, 0), ON_3dVector(0, 0, 1), &why));
    CHECK(dn::placePiece(doc, b, ON_3dPoint(155, 0, 600), ON_3dVector(0, -1, 0), ON_3dVector(0, 0, 1), &why));
    ON_UUID ua = doc.find(a)->uuid, ub = doc.find(b)->uuid;
    auto segId = [&](dn::ObjectId id, const char* n) {
        for (const auto& s : doc.find(id)->pattern->segments)
            if (s.name == n) return s.id;
        return 0;
    };
    dn::SeamOptions o;
    std::string name;
    CHECK(dn::addSeam(doc, {ua, segId(a, "seg2")}, {{ub, segId(b, "seg4")}}, o, &why, &name));
    auto ends = [&] {
        const std::string j = dn::seamInfo(doc, *dn::seamNamed(doc, name)).json();
        return j.find("\"placed_ends\":\"cross\"") != std::string::npos ? std::string("cross")
               : j.find("\"placed_ends\":\"meet\"") != std::string::npos ? std::string("meet") : j;
    };
    CHECK(ends() == "cross");
    dn::SeamEdit e;
    e.reversed = true;
    CHECK(dn::editSeam(doc, name, e, &why));
    CHECK(ends() == "meet");
}
