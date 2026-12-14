// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59B (docs/commands/batch59_curved_architecture.md "59B"): the flowing form and sheet commands as nodes (category
// Flow): flow.loft, flow.blob, flow.ribbon, flow.shell_roof, flow.ruled, flow.crumple, flow.planarize, flow.check. Each
// generator also gives its check (the quality guard's report) and whether it passed (Ok); a result that crosses itself
// or has a kink is an error, not an output. Lengths in model units.
#include <algorithm>
#include <cmath>

#include "core/Document.h"
#include "core/FlowForms.h"
#include "core/SubD.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace fl = dn::flow;

std::unique_ptr<ON_Brep> brepFrom(const ON_Geometry* g, double tol)
{
    if (!g) return nullptr;
    if (const auto* b = ON_Brep::Cast(g)) return std::unique_ptr<ON_Brep>(b->Duplicate());
    if (const auto* x = ON_Extrusion::Cast(g)) return std::unique_ptr<ON_Brep>(x->BrepForm());
    if (const auto* s = ON_Surface::Cast(g)) {
        auto b = std::make_unique<ON_Brep>();
        ON_Surface* copy = static_cast<ON_Surface*>(s->Duplicate());
        b->Create(copy);
        return b;
    }
    if (const auto* sd = ON_SubD::Cast(g)) return subdToBrep(*sd, tol);
    return nullptr;
}

// The check's report and Ok; a failed check is the node's error (nothing handed on).
bool checked(RunArgs& a, const fl::Quality& q, size_t reportPort, std::string& error)
{
    a.out[reportPort].push_back(Value::text(q.text()));
    a.out[reportPort + 1].push_back(Value::boolean(q.ok()));
    if (!q.ok()) {
        std::string why;
        for (const std::string& p : q.problems) why += (why.empty() ? "" : "; ") + p;
        error = tr("Not handed over: %1", why);
        return false;
    }
    if (!q.sharp.empty()) a.warnings.push_back(tr("%1 place(s) tighter than the smallest radius allowed (see Check).", std::to_string(q.sharp.size())));
    return true;
}

std::vector<NodeKind> flowKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("flow.loft", "Flow Loft", "Flow");
        k.inputs = {whole("Sections", Type::Geometry), in("Points", Type::Integer, integer(0)), in("Max Deviation", Type::Number, num(0)),
                    in("Cap", Type::Boolean, boolean(true)), in("Min Radius", Type::Number, num(0))};
        k.outputs = {out("Form", Type::Geometry), out("Points", Type::Integer), out("Deviation", Type::Number), out("Check", Type::Text), out("Ok", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<const ON_Curve*> cs;
            for (const Value& v : a.in[0])
                if (const auto* c = ON_Curve::Cast(geometryOf(v))) cs.push_back(c);
            if (cs.size() < 2) {
                error = tr("Sections takes two or more curves.");
                return false;
            }
            fl::FlowLoftOptions o;
            o.points = int(std::max<long long>(0, integerOf(a.in[1])));
            o.maxDeviation = std::max(0.0, number(a.in[2]));
            o.cap = yes(a.in[3]);
            o.quality.minRadius = std::max(0.0, number(a.in[4]));
            fl::FlowLoftResult r = fl::flowLoft(cs, o, tolerance(a.ctx));
            if (!r.brep) {
                error = r.error;
                return false;
            }
            if (!checked(a, r.quality, 3, error)) return false;
            a.out[0].push_back(geometry(std::move(r.brep)));
            a.out[1].push_back(Value::integer(r.points));
            a.out[2].push_back(Value::number(r.deviation));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A few sections (or plan curves at their heights) rebuilt to one structure and skinned into one smooth face (curvature-continuous across them), capped into a solid when they are closed and flat; checked before it is handed on"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("flow.blob", "Flow Blob", "Flow");
        k.inputs = {whole("Blocks", Type::Geometry), in("Segments", Type::Integer, integer(2)), in("Fit Size", Type::Boolean, boolean(true))};
        k.outputs = {out("SubD", Type::Geometry), out("Size Share", Type::Number), out("Bulge", Type::Number), out("Check", Type::Text), out("Ok", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<Block> blocks;
            for (const Value& v : a.in[0])
                if (const ON_Geometry* g = geometryOf(v); g && (ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Mesh::Cast(g))) {
                    Block b;
                    b.box = g->BoundingBox();
                    blocks.push_back(b);
                }
            if (blocks.empty()) {
                error = tr("Blocks takes boxes (polysurfaces, extrusions or meshes: their bounding boxes).");
                return false;
            }
            fl::BlobOptions o;
            o.segments = int(std::clamp<long long>(integerOf(a.in[1]), 1, 8));
            o.fitSize = yes(a.in[2]);
            fl::BlobResult r = fl::flowBlob(blocks, o, tolerance(a.ctx));
            if (!r.subd) {
                error = r.error;
                return false;
            }
            if (!checked(a, r.quality, 3, error)) return false;
            a.out[0].push_back(geometry(std::move(r.subd)));
            a.out[1].push_back(Value::number(std::min({r.sizeShare[0], r.sizeShare[1], r.sizeShare[2]})));
            a.out[2].push_back(Value::number(r.bulgeAfter));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A few overlapping blocks (their bounding boxes) to one SubD mass whose smooth surface keeps the blocks' size, rounds their convex edges and fills the concave corners without bulging past them"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("flow.ribbon", "Flow Ribbon", "Flow");
        k.inputs = {in("Curve", Type::Geometry), in("Width", Type::Number, num(10)), in("End Width", Type::Number, num(0)), in("Thickness", Type::Number, num(0)),
                    in("Twist", Type::Number, num(0))};
        k.outputs = {out("Ribbon", Type::Geometry), out("Surface", Type::Geometry), out("Check", Type::Text), out("Ok", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* c = ON_Curve::Cast(geometryOf(a.in[0]));
            if (!c) {
                error = tr("Curve takes the centre curve.");
                return false;
            }
            fl::RibbonOptions o;
            o.width = number(a.in[1]), o.endWidth = std::max(0.0, number(a.in[2])), o.thickness = std::max(0.0, number(a.in[3])), o.twist = number(a.in[4]);
            fl::RibbonResult r = fl::flowRibbon(*c, o, tolerance(a.ctx));
            if (!r.brep) {
                error = r.error;
                return false;
            }
            if (!checked(a, r.quality, 2, error)) return false;
            a.out[0].push_back(geometry(std::move(r.brep)));
            if (r.surface) a.out[1].push_back(geometry(std::move(r.surface)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "One continuous band along a centre curve (ground, wall, roof in one sweep): its width (to an end width), a thickness (0: a surface) and a twist in degrees; framed without turning, one face"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("flow.shell_roof", "Shell Roof", "Flow");
        k.inputs = {whole("Supports", Type::Point), maybe(in("Form", Type::Geometry)), in("Height", Type::Number, num(0)), in("Edge Rise", Type::Number, num(30)),
                    in("Nudge", Type::Number, num(50)), in("Thickness", Type::Number, num(0)), in("Density", Type::Integer, integer(700))};
        k.outputs = {out("Shell", Type::Geometry), out("Surface", Type::Geometry), out("Before", Type::Number), out("After", Type::Number), out("Check", Type::Text), out("Ok", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> sup;
            for (const Value& v : a.in[0])
                if (const ON_3dPoint* p = v.asPoint()) sup.push_back(*p);
            fl::ShellRoofOptions o;
            o.edgeRise = number(a.in[3]) / 100, o.nudge = std::clamp(number(a.in[4]), 0.0, 100.0) / 100, o.thickness = std::max(0.0, number(a.in[5]));
            o.density = int(std::clamp<long long>(integerOf(a.in[6]), 100, 4000));
            o.metersPerUnit = a.ctx.model ? ON::UnitScale(a.ctx.model->units(), ON::LengthUnitSystem::Meters) : 1.0;
            if (!(o.metersPerUnit > 0)) o.metersPerUnit = 1;
            fl::ShellRoofResult r;
            const double tol = tolerance(a.ctx);
            if (!a.in[1].empty() && geometryOf(a.in[1])) {
                const auto form = brepFrom(geometryOf(a.in[1]), tol);
                if (!form) {
                    error = tr("Form takes a surface.");
                    return false;
                }
                r = fl::shellRoofFrom(*form, sup, o, tol);
            } else {
                double span = 0;
                for (const auto& p : sup)
                    for (const auto& q : sup) span = std::max(span, ON_2dVector(p.x - q.x, p.y - q.y).Length());
                o.height = number(a.in[2]) > 0 ? number(a.in[2]) : 0.25 * span;
                r = fl::shellRoof(sup, o, tol);
            }
            if (!r.brep) {
                error = r.error;
                return false;
            }
            if (!checked(a, r.quality, 4, error)) return false;
            a.out[0].push_back(geometry(std::move(r.brep)));
            if (r.surface) a.out[1].push_back(geometry(std::move(r.surface)));
            a.out[2].push_back(Value::number(std::round(r.p90Before * 1000) / 10));
            a.out[3].push_back(Value::number(std::round(r.p90After * 1000) / 10));
            for (const std::string& n : r.notes) a.warnings.push_back(n);
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A thin shell roof on three or more support points and a height (edges arching up between the supports), or a given form, moved Nudge % toward the compression-only form on the same supports; Before and After are the deviation from it in % of the rise. Concept only"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("flow.ruled", "Ruled Sheet", "Flow");
        k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry)};
        k.outputs = {out("Surface", Type::Geometry), out("Developable", Type::Boolean), out("Twist", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* ca = ON_Curve::Cast(geometryOf(a.in[0]));
            const auto* cb = ON_Curve::Cast(geometryOf(a.in[1]));
            if (!ca || !cb) {
                error = tr("A and B take curves.");
                return false;
            }
            fl::RuledResult r = fl::ruledSurface(*ca, *cb, tolerance(a.ctx));
            if (!r.brep) {
                error = r.error;
                return false;
            }
            a.out[0].push_back(geometry(std::move(r.brep)));
            a.out[1].push_back(Value::boolean(r.developable));
            a.out[2].push_back(Value::number(r.twistDeg));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The ruled surface between two curves (RuledSrf: directions and seams lined up), whether it unrolls flat (Developable) and how far its normal turns along a ruling in degrees (Twist)"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("flow.crumple", "Crumple", "Flow");
        k.inputs = {in("Form", Type::Geometry), in("Amount", Type::Number, num(50)), in("Size", Type::Number, num(0)), in("Bend Limit", Type::Number, num(1.5)),
                    in("Seed", Type::Integer, integer(1))};
        Port panels = out("Panels", Type::Geometry), kinds = out("Kinds", Type::Text);
        panels.list = kinds.list = true;
        k.outputs = {panels, kinds, out("Bendable", Type::Integer), out("Folded", Type::Integer), out("Flat", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto form = brepFrom(geometryOf(a.in[0]), tolerance(a.ctx));
            if (!form) {
                error = tr("Form takes a surface, polysurface or SubD.");
                return false;
            }
            fl::CrumpleOptions o;
            o.amount = std::clamp(number(a.in[1]), 0.0, 100.0) / 100, o.size = std::max(0.0, number(a.in[2])), o.bendLimit = std::max(0.0, number(a.in[3])) / 100;
            o.seed = int(integerOf(a.in[4]));
            fl::CrumpleResult r = fl::crumple(*form, o, tolerance(a.ctx));
            if (!r.error.empty()) {
                error = r.error;
                return false;
            }
            for (fl::SkinPanel& p : r.panels) {
                a.out[1].push_back(Value::text(fl::panelKindKey(p.kind)));
                a.out[0].push_back(geometry(std::move(p.brep)));
            }
            a.out[2].push_back(Value::integer(r.bendable));
            a.out[3].push_back(Value::integer(r.fold));
            a.out[4].push_back(Value::integer(r.flat));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A rough form skinned with the panels of a crumpled sheet (Amount %): each panel a ruled quad when it can be cold bent (its corners within Bend Limit % of its diagonal off flat), else folded along a diagonal into two flat triangles; Kinds says bendable, fold or flat for each"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("flow.planarize", "Planarize", "Flow");
        k.inputs = {in("Surface", Type::Geometry), in("Mode", Type::Text, text("auto")), in("Size", Type::Number, num(0)), in("Tolerance", Type::Number, num(0))};
        Port panels = out("Panels", Type::Geometry), kinds = out("Kinds", Type::Text);
        panels.list = kinds.list = true;
        k.outputs = {panels, kinds, out("Deviation", Type::Number), out("Quads", Type::Integer), out("Folded", Type::Integer), out("Triangles", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto form = brepFrom(geometryOf(a.in[0]), tolerance(a.ctx));
            if (!form) {
                error = tr("Surface takes a surface, polysurface or SubD.");
                return false;
            }
            fl::PlanarizeOptions o;
            const std::string m = words(a.in[1]);
            o.mode = m == "quad" || m == "quads" ? fl::PlanarMode::Quad : m == "triangle" || m == "triangles" ? fl::PlanarMode::Triangle : fl::PlanarMode::Auto;
            o.size = std::max(0.0, number(a.in[2])), o.tolerance = std::max(0.0, number(a.in[3]));
            fl::PlanarizeResult r = fl::planarize(*form, o, tolerance(a.ctx));
            if (!r.error.empty()) {
                error = r.error;
                return false;
            }
            for (fl::SkinPanel& p : r.panels) {
                a.out[1].push_back(Value::text(p.kind == fl::PanelKind::Fold ? "folded" : p.corners == 3 ? "triangles" : "planar"));
                a.out[0].push_back(geometry(std::move(p.brep)));
            }
            a.out[2].push_back(Value::number(r.maxDeviation));
            a.out[3].push_back(Value::integer(r.quads));
            a.out[4].push_back(Value::integer(r.folded));
            a.out[5].push_back(Value::integer(r.triangles));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A curved surface as flat panels about Size: Mode auto (planar quads where the corners can come within Tolerance of one plane, the rest folded into two triangles), quad (every quad flattened) or triangle; Deviation is the largest distance of the panels from the surface"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("flow.check", "Flow Check", "Flow");
        k.inputs = {in("Geometry", Type::Geometry), in("Min Radius", Type::Number, num(0))};
        Port tight = out("Tight", Type::Point), cross = out("Crossings", Type::Point);
        tight.list = cross.list = true;
        k.outputs = {out("Ok", Type::Boolean), out("Report", Type::Text), out("Radius", Type::Number), tight, cross};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g) {
                error = tr("Geometry takes a surface, polysurface or SubD.");
                return false;
            }
            fl::QualityOptions o;
            o.minRadius = std::max(0.0, number(a.in[1]));
            const fl::Quality q = fl::checkQuality(*g, o, tolerance(a.ctx));
            a.out[0].push_back(Value::boolean(q.ok()));
            a.out[1].push_back(Value::text(q.text()));
            a.out[2].push_back(Value::number(q.flat ? 0 : q.minRadius));
            for (const ON_3dPoint& p : q.sharp) a.out[3].push_back(Value::point(p));
            for (const ON_3dPoint& p : q.crossings) a.out[4].push_back(Value::point(p));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The quality guard on any surface, polysurface or SubD: faces, continuity inside the faces, whether it crosses itself (Crossings), the smallest radius of curvature and the places tighter than Min Radius (0: 0.5 % of its size)"));
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool flowKindsAdded = addKindSource([] { return flowKinds(); });

}  // namespace

// The words the Flow nodes' names, ports and category use (for tools/i18n; the editor translates each).
const std::vector<std::string>& flowWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Flow"),         QT_TRANSLATE_NOOP("DNURBS", "Flow Loft"),     QT_TRANSLATE_NOOP("DNURBS", "Sections"),
        QT_TRANSLATE_NOOP("DNURBS", "Points"),       QT_TRANSLATE_NOOP("DNURBS", "Max Deviation"), QT_TRANSLATE_NOOP("DNURBS", "Cap"),
        QT_TRANSLATE_NOOP("DNURBS", "Min Radius"),   QT_TRANSLATE_NOOP("DNURBS", "Form"),          QT_TRANSLATE_NOOP("DNURBS", "Deviation"),
        QT_TRANSLATE_NOOP("DNURBS", "Check"),        QT_TRANSLATE_NOOP("DNURBS", "Ok"),            QT_TRANSLATE_NOOP("DNURBS", "Flow Blob"),
        QT_TRANSLATE_NOOP("DNURBS", "Blocks"),       QT_TRANSLATE_NOOP("DNURBS", "Segments"),      QT_TRANSLATE_NOOP("DNURBS", "Fit Size"),
        QT_TRANSLATE_NOOP("DNURBS", "SubD"),         QT_TRANSLATE_NOOP("DNURBS", "Size Share"),    QT_TRANSLATE_NOOP("DNURBS", "Bulge"),
        QT_TRANSLATE_NOOP("DNURBS", "Flow Ribbon"),  QT_TRANSLATE_NOOP("DNURBS", "Curve"),         QT_TRANSLATE_NOOP("DNURBS", "Width"),
        QT_TRANSLATE_NOOP("DNURBS", "End Width"),    QT_TRANSLATE_NOOP("DNURBS", "Thickness"),     QT_TRANSLATE_NOOP("DNURBS", "Twist"),
        QT_TRANSLATE_NOOP("DNURBS", "Ribbon"),       QT_TRANSLATE_NOOP("DNURBS", "Surface"),       QT_TRANSLATE_NOOP("DNURBS", "Shell Roof"),
        QT_TRANSLATE_NOOP("DNURBS", "Supports"),     QT_TRANSLATE_NOOP("DNURBS", "Height"),        QT_TRANSLATE_NOOP("DNURBS", "Edge Rise"),
        QT_TRANSLATE_NOOP("DNURBS", "Nudge"),        QT_TRANSLATE_NOOP("DNURBS", "Density"),       QT_TRANSLATE_NOOP("DNURBS", "Shell"),
        QT_TRANSLATE_NOOP("DNURBS", "Before"),       QT_TRANSLATE_NOOP("DNURBS", "After"),         QT_TRANSLATE_NOOP("DNURBS", "Ruled Sheet"),
        QT_TRANSLATE_NOOP("DNURBS", "A"),            QT_TRANSLATE_NOOP("DNURBS", "B"),             QT_TRANSLATE_NOOP("DNURBS", "Developable"),
        QT_TRANSLATE_NOOP("DNURBS", "Crumple"),      QT_TRANSLATE_NOOP("DNURBS", "Amount"),        QT_TRANSLATE_NOOP("DNURBS", "Size"),
        QT_TRANSLATE_NOOP("DNURBS", "Bend Limit"),   QT_TRANSLATE_NOOP("DNURBS", "Seed"),          QT_TRANSLATE_NOOP("DNURBS", "Panels"),
        QT_TRANSLATE_NOOP("DNURBS", "Kinds"),        QT_TRANSLATE_NOOP("DNURBS", "Bendable"),      QT_TRANSLATE_NOOP("DNURBS", "Folded"),
        QT_TRANSLATE_NOOP("DNURBS", "Flat"),         QT_TRANSLATE_NOOP("DNURBS", "Planarize"),     QT_TRANSLATE_NOOP("DNURBS", "Mode"),
        QT_TRANSLATE_NOOP("DNURBS", "Tolerance"),    QT_TRANSLATE_NOOP("DNURBS", "Quads"),         QT_TRANSLATE_NOOP("DNURBS", "Triangles"),
        QT_TRANSLATE_NOOP("DNURBS", "Flow Check"),   QT_TRANSLATE_NOOP("DNURBS", "Geometry"),      QT_TRANSLATE_NOOP("DNURBS", "Report"),
        QT_TRANSLATE_NOOP("DNURBS", "Radius"),       QT_TRANSLATE_NOOP("DNURBS", "Tight"),         QT_TRANSLATE_NOOP("DNURBS", "Crossings"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
