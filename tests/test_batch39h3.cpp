// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39H3 (docs/commands/batch39_plan.md, row 8): a polysurface's edges by a plane (where's plane, any direction, or
// x / y / z) and by a loop with an edge (a face's boundary loop through it, or its tangent chain), as list_edges and
// select_parts take them (plane= and loop= are made into these where keys).
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "core/BrepWhere.h"
#include "core/File3dm.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> box(double x, double y, double z)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(x, 0, 0), P(x, y, 0), P(0, y, 0), P(0, 0, z), P(x, 0, z), P(x, y, z), P(0, y, z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

dn::json::Value J(const std::string& text) { return *dn::json::parse(text); }

// The edge whose middle is `m`.
int edgeAt(const ON_Brep& b, const ON_3dPoint& m)
{
    for (int e = 0; e < b.m_E.Count(); ++e)
        if (b.m_E[e].PointAt(b.m_E[e].Domain().Mid()).DistanceTo(m) < 1e-9) return e;
    return -1;
}

// The face whose middle is `m`.
int faceAt(const ON_Brep& b, const ON_3dPoint& m)
{
    for (int f = 0; f < b.m_F.Count(); ++f)
        if (b.m_F[f].BoundingBox().Center().DistanceTo(m) < 1e-9) return f;
    return -1;
}

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST(batch39h3_edges_by_plane)
{
    dn::initOpenNurbs();
    const auto b = box(10, 20, 5);
    std::string why;
    // The four top edges, by an axis plane and by origin + normal; the top face too.
    const auto byZ = dn::brepPartsWhere(*b, false, J(R"({"plane": {"z": 5}})"), 0.001, &why);
    CHECK(byZ && byZ->size() == 4);
    const auto byNormal = dn::brepPartsWhere(*b, false, J(R"({"plane": {"origin": [3, 3, 5], "normal": [0, 0, 2]}})"), 0.001, &why);
    CHECK(byNormal && *byNormal == *byZ);
    const auto byPoint = dn::brepPartsWhere(*b, false, J(R"({"plane": {"point": [0, 0, 5], "normal": [0, 0, -1]}})"), 0.001, &why);
    CHECK(byPoint && *byPoint == *byZ);
    const auto topFace = dn::brepPartsWhere(*b, true, J(R"({"plane": {"z": 5}})"), 0.001, &why);
    CHECK(topFace && topFace->size() == 1 && (*topFace)[0] == faceAt(*b, P(5, 10, 5)));
    // A slanted plane through the front top edge and the back bottom edge holds just those two.
    const auto slant = dn::brepPartsWhere(*b, false, J(R"({"plane": {"origin": [0, 0, 5], "normal": [0, 5, 20]}})"), 0.001, &why);
    CHECK(slant && slant->size() == 2);
    // Near enough with tol: a plane 0.01 off finds nothing at the default reach, all four with tol 0.05.
    const auto off = dn::brepPartsWhere(*b, false, J(R"({"plane": {"z": 5.01}})"), 0.001, &why);
    CHECK(off && off->empty());
    const auto offTol = dn::brepPartsWhere(*b, false, J(R"({"plane": {"z": 5.01}, "tol": 0.05})"), 0.001, &why);
    CHECK(offTol && offTol->size() == 4);
    // A wrong plane is said.
    CHECK(!dn::brepPartsWhere(*b, false, J(R"({"plane": {"normal": [0, 0, 1]}})"), 0.001, &why) && has(why, "plane is"));
}

TEST(batch39h3_edges_by_loop)
{
    dn::initOpenNurbs();
    const auto b = box(10, 20, 5);
    const int front = edgeAt(*b, P(5, 0, 5));
    const int top = faceAt(*b, P(5, 10, 5)), frontFace = faceAt(*b, P(5, 0, 2.5));
    CHECK(front >= 0 && top >= 0 && frontFace >= 0);
    std::string why, says;
    // An edge alone: the loop of its more level face (the top): its four edges, and the answer says which.
    const auto loop = dn::brepLoopEdges(*b, J(std::to_string(front)), &why, &says);
    CHECK(loop && loop->size() == 4);
    CHECK(has(says, "face " + std::to_string(top)) && has(says, "other face is " + std::to_string(frontFace)));
    const auto top4 = dn::brepPartsWhere(*b, false, J(R"({"plane": {"z": 5}})"), 0.001, &why);
    CHECK(loop && top4 && *loop == *top4);
    // The other face's loop: the front face's four edges, one of them on the top.
    const auto other = dn::brepLoopEdges(*b, J(R"({"edge": )" + std::to_string(front) + R"(, "face": )" + std::to_string(frontFace) + "}"), &why);
    CHECK(other && other->size() == 4 && std::find(other->begin(), other->end(), front) != other->end());
    // As where keys, with a plane: the front loop's edges on the top are only that edge.
    const auto both = dn::brepPartsWhere(
        *b, false, J(R"({"loop": {"edge": )" + std::to_string(front) + R"(, "face": )" + std::to_string(frontFace) + R"(}, "z": 5})"), 0.001, &why);
    CHECK(both && both->size() == 1 && (*both)[0] == front);
    // A box's edges meet square: the tangent chain is the edge alone.
    const auto chain = dn::brepLoopEdges(*b, J(R"({"edge": )" + std::to_string(front) + R"(, "tangent": true})"), &why, &says);
    CHECK(chain && chain->size() == 1 && has(says, "tangent chain"));
    // Wrong ones are said.
    CHECK(!dn::brepLoopEdges(*b, J("99"), &why) && has(why, "not one of this polysurface's edges"));
    CHECK(!dn::brepLoopEdges(*b, J(R"({"edge": )" + std::to_string(front) + R"(, "face": 99})"), &why) && has(why, "is not on face 99"));
    CHECK(!dn::brepPartsWhere(*b, true, J(R"({"loop": 0})"), 0.001, &why) && has(why, "loop picks edges"));
    CHECK(!dn::brepLoopEdges(*b, J(R"({"edge": 0, "side": 1})"), &why) && has(why, "does not know 'side'"));
}
