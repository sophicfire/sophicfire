// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75F (F07, docs/commands/batch75_leftover_fixes.md): the Fillet modifier on a strongly twisted shape, with OCCT's
// rounding installed as the app has it (Kernel=Auto: OCCT first, then Sophicfire's own).
#include <cstdio>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Modifiers.h"
#include "core/SolidKernel.h"
#include "occt/OcctFillet.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    Session() { dn::occt::installEdgeRounding(); }
    dn::ObjectId box(double x, double y, double h)
    {
        for (const std::string& t : {std::string("Box"), std::string("0,0"), std::to_string(x) + "," + std::to_string(y), std::to_string(h)})
            run.typed(t);
        return doc.objects().back().id;
    }
};

bool addLayer(dn::Document& doc, dn::ObjectId id, dn::ModKind k, std::vector<std::pair<std::string, std::string>> values = {})
{
    const dn::Object* o = doc.find(id);
    auto s = dn::stackOf(doc, *o);
    const auto input = dn::evaluateStack(*s, doc.absoluteTolerance(), true).geometry;
    dn::Modifier m = dn::defaultModifier(k, *input, ON_Plane::World_xy);
    m.id = "m" + std::to_string(s->nextId++);
    std::string why;
    for (const auto& [n, v] : values)
        if (!dn::setParam(m, n, v, &doc, why)) return false;
    s->layers.push_back(m);
    doc.beginUndo("add modifier");
    const bool ok = dn::applyStack(doc, id, s);
    doc.endUndo();
    return ok;
}

}  // namespace

// A box twisted (and bent) with its top edges rounded by the Fillet modifier.
TEST(occt_leftovers_75f_07_fillet_on_twisted_box)
{
    for (double twist : {40.0, 90.0, 180.0, 360.0}) {
        Session s;
        const auto id = s.box(4, 4, 20);
        CHECK(addLayer(s.doc, id, dn::ModKind::Twist, {{"Degrees", std::to_string(twist)}}));
        CHECK(addLayer(s.doc, id, dn::ModKind::Bend, {{"Degrees", "25"}}));
        CHECK(addLayer(s.doc, id, dn::ModKind::Fillet, {{"Radius", "0.3"}}));
        const auto* in = ON_Brep::Cast(dn::layerInput(*s.doc.find(id)->modifiers, 2, s.doc.absoluteTolerance()).get());
        CHECK(in != nullptr);
        if (!in) continue;
        std::vector<int> top;
        for (int e = 0; e < in->m_E.Count(); ++e)
            if (in->m_E[e].PointAt(in->m_E[e].Domain().Mid()).z > 15 && in->m_E[e].PointAtStart().DistanceTo(in->m_E[e].PointAtEnd()) > 1e-6) {
                const ON_3dPoint a = in->m_E[e].PointAtStart(), b = in->m_E[e].PointAtEnd();
                if (std::abs(a.z - b.z) < 3) top.push_back(e);
            }
        std::printf("  twist %.0f: %zu top edges\n", twist, top.size());
        const auto names = dn::layerPartNames(*s.doc.find(id)->modifiers, 2, top, false, s.doc.absoluteTolerance());
        std::string list;
        for (const auto& n : names) list += (list.empty() ? "" : ",") + n;
        s.doc.beginUndo("edges");
        CHECK(dn::setLayerParts(s.doc, id, 2, "Edges", top));
        s.doc.endUndo();
        const auto& st = *s.doc.find(id)->modifiers;
        std::printf("  twist %.0f: modifier: %s\n", twist, st.cache[2].problem.empty() ? "done" : st.cache[2].problem.c_str());
        // As the app runs it (Auto: OCCT first) the four top edges round, a closed solid with four more faces.
        CHECK(top.size() == 4 && st.cache[2].problem.empty());
        const auto* out = ON_Brep::Cast(st.cache[2].geometry.get());
        CHECK(out && out->IsSolid() && out->m_F.Count() >= 10);
        // Each kernel on its own, for the record; where Sophicfire's own fails it names the corner, not the bare old message.
        for (auto k : {dn::SolidKernel::OCCT, dn::SolidKernel::DNURBS}) {
            const auto r = dn::roundEdges(*in, top, 0.3, false, s.doc.absoluteTolerance(), k);
            const bool done = r.brep && r.failed.empty();
            std::printf("    %s: %s%s\n", dn::kernelName(k), done ? "done" : "failed: ", done ? "" : (r.why.empty() ? r.fallback.c_str() : r.why.front().c_str()));
            if (k == dn::SolidKernel::OCCT) CHECK(done);
            else if (!done && !r.why.empty()) CHECK(r.why.front().find("could not be cut at the ends") == std::string::npos);
        }
    }
}
