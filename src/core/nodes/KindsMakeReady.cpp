// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E (docs/commands/batch66_jewelry_language.md, 66S's MakeReady): MakeReady as a node, category "Placing" with
// the other scale-free tools. The same code as the command (core/MakeReady.h makeReady): Scale is an input (Auto: from
// the input's size and the model's units) and gives only the defaults; Process Auto does the scale's own steps.
//
//   make.ready   Geometry, Scale, Process, Copies, ModelScale -> Made, Marks, Report
#include <algorithm>

#include "core/Document.h"
#include "core/MakeReady.h"
#include "core/Scales.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace pr = dn::production;

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Make Ready"), QT_TRANSLATE_NOOP("DNURBS", "Process"), QT_TRANSLATE_NOOP("DNURBS", "Copies"),
    QT_TRANSLATE_NOOP("DNURBS", "Model Scale"), QT_TRANSLATE_NOOP("DNURBS", "Made"),   QT_TRANSLATE_NOOP("DNURBS", "Marks"),
    QT_TRANSLATE_NOOP("DNURBS", "Report"),
};

NodeKind makeReadyKind()
{
    NodeKind k = kind("make.ready", "Make Ready", "Placing");
    k.group = "Making";
    Port scale = in("Scale", Type::Text, text("Auto"));
    scale.choices = [] {
        std::vector<std::pair<std::string, std::string>> out{{"Auto", "Auto"}};
        for (const auto& s : scales::all()) out.push_back({s.id, s.nameZh + "  " + s.id});
        return out;
    };
    Port process = in("Process", Type::Text, text("Auto"));
    process.choices = [] {
        return std::vector<std::pair<std::string, std::string>>{{"Auto", "Auto"}, {"Cast", "Cast"}, {"Print", "Print"}, {"MetalPrint", "MetalPrint"}, {"Cut", "Cut"}};
    };
    k.inputs = {whole("Geometry", Type::Geometry), scale, process, in("Copies", Type::Number, num(1)), in("Model Scale", Type::Number, num(0))};
    k.outputs = {out("Made", Type::Geometry), out("Marks", Type::Geometry), out("Report", Type::Text)};
    k.outputs[0].list = true;
    k.outputs[1].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<pr::ReadyInput> in;
        for (const Value& v : a.in[0])
            if (const ON_Geometry* g = geometryOf(v)) in.push_back({std::shared_ptr<const ON_Geometry>(g->Duplicate()), {}, {}, 0});
        if (in.empty()) return error = tr("Geometry: nothing to make ready."), false;
        pr::ReadyRequest rq;
        rq.scale = words(a.in[1]).empty() ? "Auto" : words(a.in[1]);
        rq.process = words(a.in[2]).empty() ? "Auto" : words(a.in[2]);
        rq.copies = std::max(1, int(number(a.in[3])));
        rq.modelScale = std::max(0.0, number(a.in[4]));
        rq.units = a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters;
        rq.tol = tolerance(a.ctx);
        const pr::ReadyResult r = pr::makeReady(in, rq);
        if (r.made.empty() && !r.why.empty()) return error = r.why, false;
        for (const auto& m : r.made) {
            if (!m.geometry) continue;
            // Marks: the points where a check found something; the rest is what was made.
            const bool mark = ON_Point::Cast(m.geometry.get()) != nullptr;
            a.out[mark ? 1 : 0].push_back(geometry(std::unique_ptr<ON_Geometry>(m.geometry->Duplicate())));
        }
        a.out[2].push_back(Value::text(r.text()));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Gets objects ready to be made (MakeReady), at any Scale: Jewelry puts the patterns on a resin print bed with supports and on a wax casting tree (after the jewelry check); Product on a print bed with supports; Sculpture cuts a casting into parts that fit the foundry, hollows them and adds pour cup, runner, gates and vents; Architecture prints a 1:200 model with supports and nests its flat faces on boards for laser cutting. Process Cast, Print, MetalPrint or Cut does one way at any scale; Copies of each; Model Scale 0 takes the scale's. Made is the beds, tree, parts, supports and sheets; Marks the points a check found; Report what was done and found"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] { return std::vector<NodeKind>{makeReadyKind()}; });

}  // namespace
}  // namespace dn::nodes::kindlib
