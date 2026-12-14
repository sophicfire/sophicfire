// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RemoveFeature without OCCT (batch 25 card C, docs/commands/remove_feature.md 第 6 节, row 10): the core tests do not
// install OCCT, so the command says it needs it and leaves the object alone. The OCCT cases are in
// tests/occt/test_occt_remove_feature.cpp.
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/OcctOnly.h"
#include "core/RemoveFeature.h"
#include "core/SolidKernel.h"
#include "testing.h"

TEST(remove_feature_without_occt)
{
    CHECK(dn::needsOcct("RemoveFeature") && dn::needsOcct("removefeature") && dn::needsOcct("OffsetFace"));
    CHECK(!dn::needsOcct("DeleteFaces"));
    CHECK(dn::occtMissing("DeleteFaces").empty());
    if (dn::occtAvailable()) return;  // a test binary with OCCT installed: nothing to check here
    CHECK(dn::occtMissing("RemoveFeature").find("needs OCCT") != std::string::npos);
    CHECK(!dn::featureRemovalAvailable());
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0),
                       ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    dn::RemoveFeatureResult r = dn::removeFeatures(*box, {0}, 0.001);
    CHECK(r.brep == nullptr && r.why.find("needs OCCT") != std::string::npos);
    CHECK(dn::filletChain(*box, 2, 0.001) == std::vector<int>{2});
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const dn::ObjectId id = doc.add(*box);
    run.typed("RemoveFeature");
    CHECK(!run.active());
    CHECK(said.find("needs OCCT") != std::string::npos);
    CHECK(ON_Brep::Cast(doc.find(id)->geometry.get())->m_F.Count() == 6);
}
