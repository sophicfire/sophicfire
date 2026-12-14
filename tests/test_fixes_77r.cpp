// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 77R (docs/commands/direct_pick_drag.md, docs/commands/subd_keys_modes.md): one switch for what a click picks of
// SubDs and solids. The mode commands, the selection filter they set, the SubD letters, and what a click that takes
// nothing is answered.
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/PickMode.h"
#include "core/SelectionFilter.h"
#include "core/SubDModes.h"
#include "core/SubDPicking.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    unsigned filter = dn::kFilterAll;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setSelectionFilterHooks([this] { return filter; }, [this](unsigned f) { filter = f; }, [] {});
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    dn::ObjectId lastId() const { return doc.objects().empty() ? 0 : doc.objects().back().id; }
    const ON_Geometry& shape(dn::ObjectId id) const { return *doc.find(id)->geometry; }
};

bool has(const std::string& text, const char* word) { return text.find(word) != std::string::npos; }

}  // namespace

// The mode (the filter) says what a click takes of solids: edges in Edge, faces in Face, nothing on its own else.
TEST(fixes_77r_solid_kinds_follow_the_mode)
{
    Session s;
    CHECK(dn::solidPickKinds(dn::kFilterAll) == 0);
    s.type({"SubDModeEdge"});
    CHECK(dn::subdModeOf(s.filter) == dn::SubDMode::Edge && dn::solidPickKinds(s.filter) == dn::SubDPickEdges);
    s.type({"SubDModeFace"});
    CHECK(dn::subdModeOf(s.filter) == dn::SubDMode::Face && dn::solidPickKinds(s.filter) == dn::SubDPickFaces);
    CHECK(has(s.said, "faces of SubDs and solids"));
    s.type({"SubDModeVertex"});
    CHECK(dn::subdModeOf(s.filter) == dn::SubDMode::Vertex && dn::solidPickKinds(s.filter) == 0);
    s.type({"SubDModeObject"});
    CHECK(s.filter == dn::kFilterAll && dn::solidPickKinds(s.filter) == 0);
    // The Selection Filter panel can leave both on: a click takes either, as the old Face/Edge button did.
    CHECK(dn::solidPickKinds(dn::SelectSubDEdges | dn::SelectSubDFaces) == (dn::SubDPickEdges | dn::SubDPickFaces));
    // A filter that keeps some objects picks objects.
    CHECK(dn::solidPickKinds(dn::SelectPolysurfaces | dn::SelectSubDFaces) == 0);
    // SelectionFilterFaces is the same state.
    s.type({"SelectionFilterFaces"});
    CHECK(dn::subdModeOf(s.filter) == dn::SubDMode::Face);
}

// Leaving a mode (or entering another) lets go of a solid's picked faces and edges too, as of a SubD's parts.
TEST(fixes_77r_mode_clears_solid_parts)
{
    Session s;
    s.type({"Box", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId box = s.lastId();
    s.type({"SubDModeFace"});
    s.doc.setFaceParts({{box, 0}});
    CHECK(s.doc.faceParts().size() == 1);
    s.type({"SubDModeEdge"});
    CHECK(s.doc.faceParts().empty());
    s.doc.setEdgeParts({{box, 1}});
    s.type({"SubDModeObject"});
    CHECK(s.doc.edgeParts().empty() && s.doc.selected().empty());
}

// E, C, L, K ... are for a picked SubD: with nothing or only a solid picked they are typed.
TEST(fixes_77r_letters_need_a_subd)
{
    Session s;
    CHECK(!dn::subdLettersApply(s.doc));
    s.type({"Box", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId box = s.lastId();
    s.type({"SubDBox", "10,0,0", "14,4,0", "4"});
    const dn::ObjectId sub = s.lastId();
    CHECK(box != sub && ON_SubD::Cast(&s.shape(sub)));
    s.type({"SubDModeFace"});
    CHECK(!dn::subdLettersApply(s.doc));  // nothing picked, though a SubD is there
    s.doc.setFaceParts({{box, 0}});
    CHECK(!dn::subdLettersApply(s.doc));
    s.doc.setFaceParts({});
    s.doc.setSelection({box});
    CHECK(!dn::subdLettersApply(s.doc));
    s.doc.clearSelection();
    const ON_SubD* sd = ON_SubD::Cast(&s.shape(sub));
    s.doc.selectSubDPart({sub, dn::SubDPartFace, sd->FirstFace()->m_id});
    CHECK(dn::subdLettersApply(s.doc));
    s.doc.clearPointSelection();
    s.doc.setSelection({box, sub});
    CHECK(dn::subdLettersApply(s.doc));
    s.doc.clearSelection();
    CHECK(!dn::subdLettersApply(s.doc));
}

// A click a mode takes nothing from is never silent: what is wrong, and what to use instead.
TEST(fixes_77r_hints)
{
    Session s;
    s.type({"Box", "0,0,0", "4,4,0", "4"});
    const dn::ObjectId box = s.lastId();
    s.type({"SubDBox", "10,0,0", "14,4,0", "4"});
    const dn::ObjectId sub = s.lastId();
    s.type({"Line", "0,0,0", "1,1,0"});
    const dn::ObjectId line = s.lastId();
    using M = dn::SubDMode;
    for (dn::ObjectId id : {box, sub, line}) CHECK(dn::pickModeHint(M::Object, s.shape(id)).empty());
    const std::string point = dn::pickModeHint(M::Vertex, s.shape(box));
    CHECK(has(point, "SolidPtOn") && has(point, "2 / 3") && !has(point, "\n"));
    CHECK(dn::createCommand("SolidPtOn") != nullptr);  // what it names is there
    CHECK(has(dn::pickModeHint(M::Vertex, s.shape(line)), "PointsOn"));
    CHECK(has(dn::pickModeHint(M::Vertex, s.shape(sub)), "closer"));
    CHECK(has(dn::pickModeHint(M::Edge, s.shape(box)), "closer to an edge"));
    CHECK(has(dn::pickModeHint(M::Edge, s.shape(sub)), "closer to an edge"));
    CHECK(has(dn::pickModeHint(M::Face, s.shape(box)), "inside a face"));
    CHECK(has(dn::pickModeHint(M::Face, s.shape(line)), "press 0"));
}
