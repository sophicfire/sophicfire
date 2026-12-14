// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44E (docs/commands/nodes_wedge.md): the Wedge node. It holds a wedge's definition: the parameters linked into
// Parameters, the metrics linked into Metrics, what its thumbnails draw (Show, Context) and its props (values per
// parameter, summaries, goals, mode). The work is done by the Wedge window (Open Wedge... on the node) and by MCP
// `nodes op=wedge`; computing the node itself only says which variant was applied last.
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Wedge.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

[[maybe_unused]] const char* const kWedgeNames[] = {QT_TRANSLATE_NOOP("DNURBS", "Wedge"), QT_TRANSLATE_NOOP("DNURBS", "Parameters"),
                                                    QT_TRANSLATE_NOOP("DNURBS", "Metrics"), QT_TRANSLATE_NOOP("DNURBS", "Show"),
                                                    QT_TRANSLATE_NOOP("DNURBS", "Applied")};

NodeKind wedgeKind()
{
    NodeKind k = kind(wedge::kWedgeKind, "Wedge", "Input");
    k.inputs = {maybe(whole("Parameters", Type::Any)), maybe(whole("Metrics", Type::Any)), maybe(whole("Show", Type::Geometry)),
                maybe(whole("Context", Type::Geometry))};
    k.outputs = {out("Applied", Type::Integer)};
    k.run = [](RunArgs& a, std::string&) {
        if (const std::string ap = a.node.prop("wedge.applied"); !ap.empty()) a.out[0].push_back(Value::integer(std::atoll(ap.c_str()) + 1));
        if (a.in[0].empty() || a.in[1].empty())
            a.warnings.push_back(tr("Link sliders, numbers or toggles to Parameters and the numbers to compare to Metrics, then Open Wedge... on the node."));
        return true;
    };
    return k;
}

const bool kDescribed = [] {
    addKindDescription(wedge::kWedgeKind,
                       QT_TRANSLATE_NOOP("DNURBS", "Tries every combination (or a random sample) of the linked parameters' values and compares the linked metrics in a table with thumbnails: Open Wedge... on the node"));
    return true;
}();

[[maybe_unused]] const bool kWedgeAdded = addKindSource([] { return std::vector<NodeKind>{wedgeKind()}; });

}  // namespace

}  // namespace dn::nodes::kindlib
