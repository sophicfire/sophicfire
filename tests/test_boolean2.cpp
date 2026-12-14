// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Boolean2Objects (docs/commands/boolean2_objects.md, section 5).
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
std::unique_ptr<ON_Brep> box(double x0, double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(x0, 0, 0), P(x0 + sx, 0, 0), P(x0 + sx, sy, 0), P(x0, sy, 0),
                       P(x0, 0, sz), P(x0 + sx, 0, sz), P(x0 + sx, sy, sz), P(x0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::vector<double> volumes(const dn::BooleanResult& r)
{
    std::vector<double> v;
    for (const auto& b : r.breps) v.push_back(b->IsSolid() ? dn::meshVolume(*b) : -1);
    std::sort(v.begin(), v.end());
    return v;
}
}  // namespace

TEST(boolean2_results)
{
    // 1: two 10-boxes, the second 5 along x.
    auto a = box(0, 10, 10, 10), b = box(5, 10, 10, 10);
    // 2: union 1500.
    auto u = volumes(dn::boolean2(*a, *b, dn::Boolean2Result::Union, tol));
    CHECK(u.size() == 1 && near(u[0], 1500));
    // 3: each difference 500.
    auto ab = volumes(dn::boolean2(*a, *b, dn::Boolean2Result::AMinusB, tol));
    auto ba = volumes(dn::boolean2(*a, *b, dn::Boolean2Result::BMinusA, tol));
    CHECK(ab.size() == 1 && near(ab[0], 500) && ba.size() == 1 && near(ba[0], 500));
    // 4: intersection 500.
    auto in = volumes(dn::boolean2(*a, *b, dn::Boolean2Result::Intersection, tol));
    CHECK(in.size() == 1 && near(in[0], 500));
    // 5: split: three of 500.
    auto sp = volumes(dn::boolean2(*a, *b, dn::Boolean2Result::Split, tol));
    CHECK(sp.size() == 3 && near(sp[0], 500) && near(sp[2], 500));
    // The difference a - b is the part with x < 5.
    auto abr = dn::boolean2(*a, *b, dn::Boolean2Result::AMinusB, tol);
    CHECK(abr.breps.size() == 1 && dn::insideSolid(*abr.breps[0], P(2, 5, 5)) && !dn::insideSolid(*abr.breps[0], P(8, 5, 5)));
}

TEST(boolean2_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto a = doc.add(*box(0, 10, 10, 10));
    const auto b = doc.add(*box(5, 10, 10, 10));
    // 7: union first; a click gives AMinusB; Enter takes it.
    run.typed("Boolean2Objects");
    CHECK(run.active() && run.prompt().selectObjects);
    doc.setSelection({a, b});
    run.input(dn::Input::enter());
    CHECK(run.active() && run.prompt().options[0].value == "Union");
    CHECK(!run.preview(P(0, 0)).shapes.empty());
    run.input(dn::Input::picked(P(0, 0)));
    CHECK(run.prompt().options[0].value == "AMinusB");
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 1);
    const ON_Brep* r = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(r && near(dn::meshVolume(*r), 500));
    // 8: one undo.
    run.typed("Undo");
    CHECK(doc.objects().size() == 2 && doc.find(a) && doc.find(b));
    // Remembered: AMinusB. Chosen by name: Split, DeleteInput=No keeps both.
    doc.setSelection({a, b});
    run.typed("Boolean2Objects");  // two solids selected first: straight to choosing
    CHECK(run.active() && run.prompt().options[0].value == "AMinusB");
    run.typed("Split");
    run.typed("DeleteInput");
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 5);
    run.typed("Undo");
    // 6: far apart: nothing.
    const auto far = doc.add(*box(50, 10, 10, 10));
    doc.setSelection({a, far});
    run.typed("Boolean2Objects");
    CHECK(!run.active() && doc.objects().size() == 3);
}
