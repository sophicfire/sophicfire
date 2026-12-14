// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 59A (docs/commands/batch59_curved_architecture.md, "59A 体块形操作"): the Mass Form node (arch.mass) in the
// Architecture category: footprints (closed curves, or closed solids whose foot is used) made into masses that are not
// upright boxes by operations written in order (twist 90; lean 8 toward=N from=10; taper 0.6; pixel 7.5 rule=random
// ...), as true geometry: sloped walls are sloped, a twist is a twisted ruled surface. The geometry is
// core/arch/MassForm.h; the MassForm command makes the same.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/Tr.h"
#include "core/arch/MassFlow.h"
#include "core/arch/MassForm.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/ModelContent.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace ms = dn::arch::mass;

constexpr const char* kCat = "Architecture";

[[maybe_unused]] const char* const kMassWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Mass Form"), QT_TRANSLATE_NOOP("DNURBS", "Footprint"), QT_TRANSLATE_NOOP("DNURBS", "Ops"),
    QT_TRANSLATE_NOOP("DNURBS", "Height"),    QT_TRANSLATE_NOOP("DNURBS", "Storeys"),   QT_TRANSLATE_NOOP("DNURBS", "Storey Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Path"),      QT_TRANSLATE_NOOP("DNURBS", "Mass"),      QT_TRANSLATE_NOOP("DNURBS", "Kind"),
    QT_TRANSLATE_NOOP("DNURBS", "Colour"),    QT_TRANSLATE_NOOP("DNURBS", "Faces"),     QT_TRANSLATE_NOOP("DNURBS", "Slope"),
    QT_TRANSLATE_NOOP("DNURBS", "Walkable"),  QT_TRANSLATE_NOOP("DNURBS", "Notes"),
};

std::string hexOf(const ON_Color& c)
{
    if (c == ON_Color::UnsetColor) return {};
    char b[16];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return b;
}

std::vector<NodeKind> massKinds()
{
    NodeKind k = kind("arch.mass", "Mass Form", kCat);
    Port path = maybe(in("Path", Type::Geometry));
    k.inputs = {whole("Footprint", Type::Geometry), whole("Ops", Type::Text, text("twist 60")), in("Height", Type::Number, num(-1)),
                in("Storeys", Type::Integer, integer(0)), in("Storey Height", Type::Number, num(-1)), path,
                in("Form", Type::Text, text(""))};  // card 59E-2: last, so older graphs keep their wires
    Port mass = out("Mass", Type::Geometry), kindP = out("Kind", Type::Text), colour = out("Colour", Type::Text), notes = out("Notes", Type::Text);
    for (Port* p : {&mass, &kindP, &colour, &notes}) p->list = true;
    k.outputs = {mass, kindP, colour, out("Faces", Type::Integer), out("Slope", Type::Number), out("Walkable", Type::Boolean), notes};
    k.run = [](RunArgs& a, std::string& error) {
        const Lengths& L = lengths();
        const double m = L.model > 0 ? L.model : 1;
        std::vector<ms::Op> ops;
        std::string why;
        // Ops is taken whole: a list of texts is the ops in its order (a text with ';' split into a list joins again).
        std::string opsText;
        for (const Value& v : a.in[1])
            if (const std::string* t = v.asText()) opsText += (opsText.empty() ? "" : "\n") + *t;
        if (!ms::parseOps(opsText, m, ops, why)) return error = why + ".", false;
        // Card 59E-2: a form over the ops (flowFormText's one line, lengths in model units).
        ms::FormSpec form;
        if (a.in.size() > 6 && !a.in[6].empty())
            if (const std::string* t = a.in[6][0].asText(); t && !ms::parseFlowForm(*t, m, form, why)) return error = tr("Form: %1.", why), false;
        const double H = number(a.in[2]), sh = number(a.in[4]);
        const long long n = integerOf(a.in[3]);
        if (!(H > 0) || !std::isfinite(H)) return error = tr("Height is the mass's height (more than 0)."), false;
        if (!(sh > 0) || !std::isfinite(sh)) return error = tr("Storey Height is more than 0."), false;
        if (n < 0 || n > 300) return error = tr("Storeys is 0 (from the height) to 300."), false;
        std::shared_ptr<const ON_Curve> pathCurve;
        if (a.in.size() > 5 && !a.in[5].empty())
            if (const ON_Curve* c = curveOf(a.in[5])) pathCurve.reset(c->DuplicateCurve());
        const double tol = tolerance(a.ctx);
        const Data items = withoutEmpty(a, 0, "Footprint");
        if (items.empty()) return error = tr("Give a Footprint: a closed curve or a closed solid."), false;
        long long faces = 0, made = 0;
        double slope = -1;
        bool walkable = false;
        for (size_t i = 0; i < items.size(); ++i) {
            const ON_Geometry* g = geometryOf(items[i]);
            ms::Request rq;
            rq.m = m, rq.tol = tol, rq.height = H, rq.storeys = int(n), rq.storeyHeight = sh, rq.ops = ops, rq.path = pathCurve;
            rq.form = form;
            if (!g || !ms::planFromGeometry(*g, tol, rq, why)) {
                a.warnings.push_back(tr("Footprint item %1: %2; it is left out.", (long long)i, why));
                continue;
            }
            if (ON_Brep::Cast(g) || ON_Extrusion::Cast(g)) rq.height = H;  // the Height input, not the solid's own
            const ms::Form F = ms::makeForm(rq);
            if (!F.ok) {
                if (items.size() == 1) return error = F.why + ".", false;
                a.warnings.push_back(tr("Footprint item %1: %2.", (long long)i, F.why));
                continue;
            }
            for (const auto& p : F.pieces) {
                auto b = std::make_unique<ON_Brep>(*p.brep);
                dn::nodes::model::Attrs at;
                at.name = "Mass " + std::to_string(made + 1) + " / " + p.kind + (p.label.empty() ? std::string() : " " + p.label);
                dn::nodes::model::putAttrs(*b, at);
                if (p.colour != ON_Color::UnsetColor) dn::nodes::display::setColour(*b, p.colour);
                a.out[0].push_back(geometry(std::move(b)));
                a.out[1].push_back(Value::text(p.kind));
                a.out[2].push_back(Value::text(hexOf(p.colour)));
            }
            for (const std::string& t : F.notes) a.out[6].push_back(Value::text(t));
            faces += F.faces;
            if (F.slope >= 0) slope = F.slope, walkable = F.walkable;
            ++made;
        }
        if (!made) return error = tr("No footprint could be made into a mass."), false;
        a.out[3].push_back(Value::integer(faces));
        a.out[4].push_back(Value::number(slope));
        a.out[5].push_back(Value::boolean(walkable));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Footprints (closed curves, or closed solids: their foot) made into masses that are not upright boxes, by operations written in order, one a line or ';': twist (angle, per storey or total, about the centre or a corner), lean (angle toward a side, from a storey), taper / pyramid / inverted (the top's scale), bend (angle or radius toward a side, or along the Path curve), round (corner radius, or shape capsule, ellipse, curve), ramp (a roof plane at a slope toward a side, walkable up to 1:12) and pull (a corner or side pulled up from a low end), pixel (cells removed by rules random, sun, view, cells; pushed; coloured), stack (boxes turned and shifted, each resting on the one below), path (a band along a ring, a snake or the Path curve). Form makes the result a curved or broken form after the ops (flow, ruled, blob, ribbon, shell, plate, crumple, shards, capsules), one line as 'flow swell=0.15 top=0.6 toward=E' (lengths in model units). True geometry: sloped walls are sloped, a twist is a twisted ruled surface; stepped storeys with mode=stepped. Impossible combinations are refused with the reason. Lengths in the model's units"));
    withLengths(k, {LengthMode::Model, {{"Height", 30, 1, 2, 2000, "a mass"}, {"Storey Height", 3.5, 1, 2.2, 30, "a storey"}}});
    return {std::move(k)};
}

[[maybe_unused]] const bool massKindsAdded = addKindSource([] { return massKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
