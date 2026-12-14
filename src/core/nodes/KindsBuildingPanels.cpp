// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The Building Panels node (batch 34B, docs/commands/ai_freeform.md): a surface divided into facade panels as the
// Panelize command does (core/SurfacePanels.h): curved quads, flat quads that still share corners, or flat triangles,
// with a joint between them; each panel's warp and type beside it, and the totals (count, the most warp, how many
// types) for a parametric facade to read and compare when a slider changes. Added with addKindSource.
#include <algorithm>
#include <cmath>

#include "core/SurfacePanels.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

// The node's words, for tools/i18n (the editor translates names and ports when it shows them).
[[maybe_unused]] const char* const kBuildingPanelWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Building Panels"), QT_TRANSLATE_NOOP("DNURBS", "Min Size"),   QT_TRANSLATE_NOOP("DNURBS", "Max Size"),
    QT_TRANSLATE_NOOP("DNURBS", "Gap"),             QT_TRANSLATE_NOOP("DNURBS", "Warp"),       QT_TRANSLATE_NOOP("DNURBS", "Type"),
    QT_TRANSLATE_NOOP("DNURBS", "Max Warp"),        QT_TRANSLATE_NOOP("DNURBS", "Types"),      QT_TRANSLATE_NOOP("DNURBS", "Cut Size"),
};

NodeKind buildingPanelsKind()
{
    NodeKind k = kind("facade.panels", "Building Panels", "Panels");
    k.inputs = {in("Surface", Type::Geometry),         in("Mode", Type::Integer, integer(1)),     in("U Count", Type::Integer, integer(0)),
                in("V Count", Type::Integer, integer(0)), in("Size", Type::Number, num(0)),       in("Min Size", Type::Number, num(0)),
                in("Max Size", Type::Number, num(0)),     in("Gap", Type::Number, num(0))};
    k.outputs = {out("Panels", Type::Geometry), out("Warp", Type::Number),  out("Type", Type::Integer), out("Cut Size", Type::Vector),
                 out("Count", Type::Integer),   out("Max Warp", Type::Number), out("Types", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        std::shared_ptr<const ON_Brep> keep;
        const ON_Brep* b = brepOf(a.in[0], keep);
        if (!b || b->m_F.Count() == 0) return error = tr("Surface takes a surface."), false;
        const long long mode = integerOf(a.in[1]);
        if (mode < 0 || mode > 2) return error = tr("Mode is 0 (curved quads), 1 (flat quads) or 2 (flat triangles)."), false;
        PanelizeOptions o;
        o.mode = mode == 0 ? PanelMode::Quad : mode == 1 ? PanelMode::PlanarQuad : PanelMode::Triangle;
        const long long u = integerOf(a.in[2]), v = integerOf(a.in[3]);
        if (u < 0 || v < 0 || u > 2000 || v > 2000) return error = tr("U Count and V Count: 0 (from the sizes) to 2000."), false;
        o.uCount = int(u), o.vCount = int(v);
        o.size = number(a.in[4]), o.minSize = number(a.in[5]), o.maxSize = number(a.in[6]), o.gap = number(a.in[7]);
        if (!o.uCount && !o.vCount && o.size <= 0 && o.minSize <= 0 && o.maxSize <= 0)
            return error = tr("Give Size, Min Size / Max Size, or the counts."), false;
        if (b->m_F.Count() > 1 && a.item == 0) a.warnings.push_back(tr("A polysurface: its first face is used."));
        const PanelizeResult r = panelize(b->m_F[0], o, tolerance(a.ctx));
        if (!r.error.empty()) return error = r.error, false;
        for (size_t i = 0; i < r.breps.size(); ++i) {
            a.out[0].push_back(geometry(std::make_unique<ON_Brep>(*r.breps[i])));
            a.out[1].push_back(Value::number(r.panels[i].warp));
            a.out[2].push_back(Value::integer(r.panels[i].type));
            a.out[3].push_back(Value::vector(ON_3dVector(r.panels[i].cutWidth, r.panels[i].cutHeight, 0)));
        }
        a.out[4].push_back(Value::integer((long long)r.panels.size()));
        a.out[5].push_back(Value::number(r.maxWarp));
        a.out[6].push_back(Value::integer(r.types));
        for (const std::string& n : r.notes)
            if (a.item == 0) a.warnings.push_back(n);
        return true;
    };
    return k;
}

[[maybe_unused]] const bool kBuildingPanelsAdded = addKindSource([] {
    addKindDescription("facade.panels", QT_TRANSLATE_NOOP("DNURBS", "Facade panels on a surface with a joint: curved or flat quads or flat triangles; each panel's warp, type and cut size, and the count, the most warp and how many types"));
    return std::vector<NodeKind>{buildingPanelsKind()};
});

}  // namespace

}  // namespace dn::nodes::kindlib
