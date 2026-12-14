// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE3 (docs/commands/section_cage.md, "CAGE3"): the structure drawing as a check picture. A form is drawn the way
// a structure drawing builds it: the axis, a section at each station (cut through, the hidden side drawn too) with its
// centre cross, the outline tangent to the sections, and the lines along which the surface turns. Ours is drawn at its
// cage's stations, the reference at the places its outline turns; each axis carries the other's stations as ticks, so
// sections that miss the reference's turns show at a glance. The lines are made here; the window draws them (no Qt).
#include <algorithm>
#include <cmath>

#include "core/CageStations.h"
#include "core/Likeness.h"
#include "core/SectionCage.h"

namespace dn {

namespace {

LikenessResult::Section sectionAt(const TriSoup& s, int axis, double at, const std::string& why)
{
    LikenessResult::Section sec;
    sec.at = at, sec.why = why;
    sec.loops = sectionLoops(s, axis, at);
    ON_BoundingBox b;
    for (const auto& l : sec.loops)
        for (const auto& p : l) b.Set(p, b.IsValid());
    if (b.IsValid()) {
        const int U = axis == 2 ? 1 : 2, C = 3 - axis - U;
        sec.centre = b.Center();
        sec.across = 0.5 * (b.m_max[C] - b.m_min[C]), sec.up = 0.5 * (b.m_max[U] - b.m_min[U]);
    }
    return sec;
}

LikenessResult::Drawing drawingOf(const TriSoup& s, int L, const std::string& who)
{
    LikenessResult::Drawing d;
    d.who = who, d.lengthAxis = L;
    d.tris = s.tris;
    if (s.box.IsValid()) {
        ON_3dPoint c = s.box.Center();
        d.axis0 = c, d.axis1 = c;
        d.axis0[L] = s.box.m_min[L] - 0.04 * (s.box.m_max[L] - s.box.m_min[L]);
        d.axis1[L] = s.box.m_max[L] + 0.04 * (s.box.m_max[L] - s.box.m_min[L]);
    }
    return d;
}

}  // namespace

void likenessDrawings(const Document& doc, const LikenessRequest& req, const TriSoup& ours, const TriSoup& ref0, LikenessResult& R)
{
    const int L = R.lengthAxis;
    // ours whole (a half mirrored)
    TriSoup oursAll = ours;
    if (R.halfAxis >= 0) {
        for (const auto& tr : ours.tris) {
            std::array<ON_3dPoint, 3> m = tr;
            for (auto& p : m) p[R.halfAxis] = -p[R.halfAxis];
            oursAll.tris.push_back(m);
        }
        for (const auto& tr : oursAll.tris)
            for (const auto& p : tr) oursAll.box.Set(p, 1);
    }
    const TriSoup ref = withoutSmallParts(ref0, req.smallParts);
    // the turns, measured now when the check did not (a short time limit each)
    std::vector<TurnInfo> refTurns = R.refTurns, oursTurns = R.oursTurns;
    if (!req.turns) {
        refTurns = findTurns(ref, req.maxTurns, 4);
        oursTurns = findTurns(oursAll, 2 * req.maxTurns, 4);
    }
    // ours: its cage's stations (the SectionCage words kept on it), else where its outline turns
    LikenessResult::Drawing od = drawingOf(oursAll, L, "ours");
    for (ObjectId id : req.ours) {
        const Object* o = doc.find(id);
        if (!o) continue;
        std::string words;
        for (const auto& [k, v] : o->userStrings)
            if (k == "SectionCage") words = v;
        if (words.empty()) continue;
        CageSpec spec;
        std::string why;
        if (!parseCageWords(words, spec, why) || spec.axis != L) continue;
        for (size_t i = 0; i < spec.stations.size(); ++i)
            if (!spec.stations[i].empty()) od.sections.push_back(sectionAt(oursAll, L, spec.stations[i][0][L], "station s" + std::to_string(i)));
        break;
    }
    std::string notes;
    if (od.sections.empty())
        for (const auto& p : stationsFromOutline(oursAll, L, StationPickOptions(), notes)) od.sections.push_back(sectionAt(oursAll, L, p.at, p.why));
    for (const auto& t : oursTurns) od.turnLines.push_back(t.points);
    // the reference: at the stations given, else where its outline turns
    if (!ref.tris.empty()) {
        LikenessResult::Drawing rd = drawingOf(ref, L, "reference");
        if (!req.drawingStations.empty())
            for (double a : req.drawingStations) rd.sections.push_back(sectionAt(ref, L, a, "given"));
        else
            for (const auto& p : stationsFromOutline(ref, L, StationPickOptions(), notes)) rd.sections.push_back(sectionAt(ref, L, p.at, p.why));
        for (const auto& t : refTurns) rd.turnLines.push_back(t.points);
        for (const auto& s : rd.sections) od.otherStations.push_back(s.at);
        for (const auto& s : od.sections) rd.otherStations.push_back(s.at);
        R.drawings.push_back(std::move(od));
        R.drawings.push_back(std::move(rd));
    } else {
        R.drawings.push_back(std::move(od));
    }
}

}  // namespace dn
