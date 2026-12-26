// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// QuadRemesh on an input folded over itself (docs/commands/quadremesh_speed.md, sections 8 and 9). A voxel copy of such
// an input is made beside its layouts, and the point-by-point layouts are no longer made on the input when both
// whole-surface layouts came out unsound. The rule that goes with it: the input's own layout made that way is handed
// back only when it is a poor result; otherwise the input is laid out again with the point-by-point layouts and the
// choice is made as it always was, so what comes back is what the way before gave.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/MeshPrimitives.h"
#include "core/QuadRemesh.h"
#include "testing.h"

namespace {

// An ellipsoid whose faces lie back on their neighbours in a band: every vertex stays on the ellipsoid, but its height
// is moved by a wave steep enough to go backwards (three layers over one another where it does), as a mesh pulled onto
// another from far away is left. `amount` 0: the ellipsoid as it is.
ON_Mesh foldedEllipsoid(double amount, double from = 0.15, double width = 0.35)
{
    const double a = 10, b = 8, c = 6;
    ON_Plane pl = ON_xy_plane;
    ON_Mesh m = *dn::meshEllipsoid(pl, a, b, c, 60, 90);
    for (int v = 0; v < m.VertexCount(); ++v) {
        const ON_3dPoint p = m.Vertex(v);
        const double s = std::clamp(p.z / c, -1.0, 1.0);
        if (s <= from || s >= from + width) continue;
        const double s2 = std::clamp(s + amount * std::sin(2 * ON_PI * (s - from) / width), -0.999, 0.999);
        const double grow = std::sqrt(std::max(0.0, 1 - s2 * s2)) / std::sqrt(std::max(1e-12, 1 - s * s));
        m.SetVertex(v, ON_3dPoint(p.x * grow, p.y * grow, c * s2));
    }
    m.ComputeVertexNormals();
    return m;
}

struct Run {
    dn::QuadRemeshResult r;
    std::vector<std::string> said;
    bool beside() const { return !said.empty() && said[0].find("a voxel copy of it beside them") != std::string::npos; }
    bool again() const
    {
        return std::any_of(said.begin(), said.end(), [](const std::string& s) { return s.find("layouts on the input again") != std::string::npos; });
    }
};

Run run(const ON_Mesh& m, int target, const char* name = nullptr, const char* value = nullptr)
{
    dn::QuadRemeshSettings s;
    s.targetQuads = target;
    s.detectHardEdges = false;
    s.symmetry = 0;
    Run out;
    s.phase = [&](const std::string& what) { out.said.push_back(what); };
    if (name) setenv(name, value, 1);
    out.r = dn::quadRemesh(m, s);
    if (name) unsetenv(name);
    return out;
}

bool same(const dn::QuadRemeshResult& a, const dn::QuadRemeshResult& b)
{
    if (a.ok != b.ok || a.faces != b.faces || a.pts.size() != b.pts.size()) return false;
    for (size_t k = 0; k < a.pts.size(); ++k)
        if (a.pts[k].DistanceTo(b.pts[k]) > 1e-9) return false;
    return true;
}

}  // namespace

// An input with no folds: nothing of this applies, and the result is the one it was.
TEST(quadremesh_whole_first_not_for_a_clean_input)
{
    const ON_Mesh ball = foldedEllipsoid(0);
    const Run before = run(ball, 600, "DNURBS_QUADREMESH_INPUTWHOLEFIRST", "0"), now = run(ball, 600);
    CHECK(now.r.ok && before.r.ok);
    CHECK(!now.beside() && !now.again() && !now.r.pointByPointLeftOut);
    CHECK(same(now.r, before.r));
}

// Folded inputs, each the way before and as it is done now. Whatever path an input takes: (1) a layout of the input made
// without the point-by-point ones is handed back only as a poor result; (2) where the input was laid out again, the
// result is the one the way before gave; (3) a poor result of that kind, made to go on (the switch for this check),
// ends as the way before did too; (4) the way before never leaves the point-by-point layouts out.
TEST(quadremesh_whole_first_folded_inputs)
{
    struct Case {
        double amount;
        int target;
    };
    int beside = 0, leftOut = 0, again = 0, equal = 0, cases = 0;
    for (const Case c : {Case{0.09, 600}, Case{0.14, 600}, Case{0.2, 1500}, Case{0.3, 600}}) {
        const ON_Mesh m = foldedEllipsoid(c.amount);
        const Run before = run(m, c.target, "DNURBS_QUADREMESH_INPUTWHOLEFIRST", "0"), now = run(m, c.target);
        ++cases;
        CHECK(before.r.ok == now.r.ok);
        CHECK(!before.r.pointByPointLeftOut && !before.again());  // (4)
        if (now.beside()) ++beside;
        const bool eq = same(now.r, before.r);
        if (eq) ++equal;
        const char* path = "as before (nothing left out, or the copy's layout kept)";
        if (now.r.pointByPointLeftOut) {
            ++leftOut;
            path = "the input's whole-surface layout handed back, poor";
            CHECK(!now.r.poor.empty());  // (1)
            CHECK(!now.again());
            const Run on = run(m, c.target, "DNURBS_QUADREMESH_AGAINALWAYS", "1");  // (3)
            CHECK(on.again());
            CHECK(same(on.r, before.r));
        }
        if (now.again()) {
            ++again;
            path = "the input laid out again with the point-by-point layouts";
            CHECK(eq);  // (2)
            CHECK(!now.r.pointByPointLeftOut);
        }
        std::printf("    wave %.2f, %d quads asked: copy beside %s; %s; %zu faces (before %zu), %s%s\n", c.amount, c.target, now.beside() ? "yes" : "no", path,
                    now.r.faces.size(), before.r.faces.size(), eq ? "the same result" : "a different result", now.r.poor.empty() ? "" : ", poor");
    }
    std::printf("    %d inputs: copy beside in %d, the same result in %d, whole-surface layout handed back in %d, laid out again in %d\n", cases, beside, equal,
                leftOut, again);
    // Beside only where there are four cores and the memory for four layouts at once.
    CHECK(beside == cases || beside == 0);
}
