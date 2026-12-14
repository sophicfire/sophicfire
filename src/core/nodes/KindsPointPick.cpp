// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NPICK (docs/commands/node_point_pick.md): Pick Points (pt.pick), points picked in the viewports on its input's
// preview and kept in the node; Points by Region (pt.pick.region), points chosen by a rule. See PointPick.h.
#include <algorithm>
#include <cmath>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/PointPick.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace pk = dn::nodes::pick;

std::vector<NodeKind> pointPickKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind(pk::kPickKind, "Pick Points", "Point");
        k.wholeTree = true;
        // Of any type, so points stay points and geometry stays geometry (nothing converted on the way in).
        Port g = in(pk::kInput, Type::Any);
        g.optional = true;
        // Card NPICK-2: places offered once (lines meeting at a point give it once), on unless switched off.
        k.inputs = {g, in(pk::kMergeInput, Type::Boolean, boolean(true))};
        Port pts = out("Points", Type::Point), rest = out("Rest", Type::Point), idx = out("Indices", Type::Integer);
        pts.list = rest.list = idx.list = true;
        k.outputs = {pts, rest, idx};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<pk::Pick> picks = pk::readPicks(a.node.prop(pk::kPicksProp));
            const Tree& input = (*a.inTrees)[0];
            bool merge = true;
            if (!a.in[1].empty())
                if (const bool* b = a.in[1].front().asBoolean()) merge = *b;
            const double mergeBy = merge ? std::max(tolerance(a.ctx), 1e-9) : 0.0;
            const pk::Resolved r = pk::resolve(picks, input, mergeBy);
            for (const ON_3dPoint& p : r.points) a.out[0].push_back(Value::point(p));
            if (picks.empty()) {
                for (const pk::Candidate& c : pk::candidates(input, mergeBy))
                    if (c.index < 0) a.out[1].push_back(Value::point(c.point));
            } else {
                for (const ON_3dPoint& p : r.rest) a.out[1].push_back(Value::point(p));
            }
            for (int i : r.indices) a.out[2].push_back(Value::integer(i));
            if (r.replaced)
                a.warnings.push_back(tr("%1 picked points were no longer there (the input changed): the nearest point to where each was is taken. Pick again to fix them.",
                                        r.replaced));
            if (r.lost) a.warnings.push_back(tr("%1 picked points have nothing to be on: the input is empty.", r.lost));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind(pk::kRegionKind, "Points by Region", "Point");
        Port mode = in("Mode", Type::Text, text("BelowZ"));
        mode.choices = [] {
            std::vector<std::pair<std::string, std::string>> c;
            for (const std::string& m : pk::regionModes()) c.push_back({m, m});
            return c;
        };
        k.inputs = {whole("Points", Type::Any),
                    mode,
                    in("Z", Type::Number, num(0)),
                    in("Tolerance", Type::Number, num(0)),
                    maybe(in("Corner A", Type::Point)),
                    maybe(in("Corner B", Type::Point)),
                    maybe(whole("Box", Type::Geometry)),
                    maybe(whole("Near", Type::Geometry)),
                    maybe(in("Plane", Type::Plane)),
                    in("Distance", Type::Number, num(1)),
                    in("Count", Type::Integer, integer(1))};
        Port pts = out("Points", Type::Point), rest = out("Rest", Type::Point), idx = out("Indices", Type::Integer);
        pts.list = rest.list = idx.list = true;
        k.outputs = {pts, rest, idx};
        k.run = [](RunArgs& a, std::string& error) {
            const double tolIn = number(a.in[3]);
            if (!finite(tolIn, error)) return false;
            pk::Region r;
            r.mode = words(a.in[1]);
            r.z = number(a.in[2]);
            r.tolerance = tolIn > 0 ? tolIn : tolerance(a.ctx);
            r.distance = number(a.in[9]);
            r.count = integerOf(a.in[10]);
            if (!finite(r.z, error) || !finite(r.distance, error)) return false;
            if (!a.in[4].empty() && !a.in[5].empty()) {
                r.box = ON_BoundingBox(pointOf(a.in[4]), pointOf(a.in[4]));
                r.box.Set(pointOf(a.in[5]), true);
            }
            for (const Value& v : a.in[6])
                if (const ON_Geometry* g = geometryOf(v)) {
                    ON_BoundingBox b;
                    if (g->GetBoundingBox(b, false)) {
                        if (r.box.IsValid()) r.box.Union(b);
                        else r.box = b;
                    }
                }
            for (const Value& v : a.in[7])
                if (const ON_Geometry* g = geometryOf(v)) r.near.push_back(g);
            if (!a.in[8].empty()) r.plane = planeOf(a.in[8]);
            const std::vector<ON_3dPoint> pts = pk::regionPoints(a.in[0], tolerance(a.ctx));
            std::vector<int> chosen;
            std::string why;
            if (!pk::regionIndices(pts, r, chosen, why)) {
                error = tr(why.c_str());
                return false;
            }
            std::vector<char> taken(pts.size(), 0);
            for (int i : chosen) {
                taken[size_t(i)] = 1;
                a.out[0].push_back(Value::point(pts[size_t(i)]));
                a.out[2].push_back(Value::integer(i));
            }
            for (size_t i = 0; i < pts.size(); ++i)
                if (!taken[i]) a.out[1].push_back(Value::point(pts[i]));
            if (pts.empty()) a.warnings.push_back(tr("Points has no points (give points, curves, surfaces or meshes)."));
            else if (chosen.empty()) a.warnings.push_back(tr("No point is in the region."));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool kAdded = addKindSource([] {
    addKindDescription(pk::kPickKind,
                       QT_TRANSLATE_NOOP("DNURBS", "Points picked in the viewports on its input's preview, nothing baked: Pick in View (on the node or in its panel), then click points, curves, surfaces, meshes or SubDs; Shift adds, Ctrl (Cmd) takes off, drag a box, Enter ends, Esc cancels. The picks follow the input when it changes"));
    addKindDescription(pk::kRegionKind,
                       QT_TRANSLATE_NOOP("DNURBS", "Points chosen by a rule: BelowZ (at or below Z, within Tolerance), InBox (Box, or Corner A and Corner B), NearGeometry (within Distance of Near or Plane), LowestN or HighestN (Count of them). Points, or geometry's points (curve ends, vertices). Gives anchors without picking"));
    return pointPickKinds();
});

// The words the two nodes use (names, ports, errors) for the translation tools.
[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Pick Points"),  QT_TRANSLATE_NOOP("DNURBS", "Points by Region"), QT_TRANSLATE_NOOP("DNURBS", "Corner A"),
    QT_TRANSLATE_NOOP("DNURBS", "Corner B"),     QT_TRANSLATE_NOOP("DNURBS", "Near"), QT_TRANSLATE_NOOP("DNURBS", "Merge Coincident"),
    QT_TRANSLATE_NOOP("DNURBS", "InBox needs a box: Box, or Corner A and Corner B."),
    QT_TRANSLATE_NOOP("DNURBS", "NearGeometry needs Near (curves, surfaces, meshes) or a Plane."),
    QT_TRANSLATE_NOOP("DNURBS", "Count must be 0 or more."),
    QT_TRANSLATE_NOOP("DNURBS", "Mode is one of BelowZ, InBox, NearGeometry, LowestN, HighestN."),
};

}  // namespace

}  // namespace dn::nodes::kindlib
