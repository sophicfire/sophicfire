// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-C of docs/commands/node_editor_gh.md (补节点; decision 5 of its §5): the nodes that take angles in degrees get a
// Radians switch, last among their inputs and off by default, so graphs that give angles as multiples of pi (as many
// written elsewhere do) need no conversion, and every graph saved before computes as it did. Added to the kinds once
// they are all made (NodeKinds.cpp), so the files that make them stay as they are.
#include <cmath>
#include <deque>
#include <map>

#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

// Each kind and its inputs given in degrees.
const std::map<std::string, std::vector<std::string>>& degreeInputs()
{
    static const std::map<std::string, std::vector<std::string>> m = {
        {"xf.rotate", {"Angle"}},
        {"xf.rotate.axis", {"Angle"}},
        {"xf.array.polar", {"Angle"}},
        {"xform.rotate.line", {"Angle"}},
        {"xform.shear.angle", {"Angle X", "Angle Y"}},
        {"pl.rotate", {"Angle"}},
        {"pt.polar", {"XY Angle", "Z Angle"}},
        {"pt.cylindrical", {"Angle"}},
        {"morph.twist", {"Angle"}},
        {"morph.maelstrom", {"Angle"}},
        {"morph.splop", {"Angle"}},
        {"sf.revolve", {"Start Angle", "End Angle"}},
        {"sf.extrude_angled", {"Angles"}},
        {"phys.angle", {"Angle"}},
        {"phys.hinge", {"Angle"}},
        {"draft.hatchline", {"Angle"}},
    };
    return m;
}

[[maybe_unused]] const char* kRadiansWord = QT_TRANSLATE_NOOP("DNURBS", "Radians");

}  // namespace

const std::vector<std::string>& radiansKinds()
{
    static const std::vector<std::string> keys = [] {
        std::vector<std::string> k;
        for (const auto& [key, ports] : degreeInputs()) k.push_back(key);
        return k;
    }();
    return keys;
}

void addAngleUnits(std::deque<NodeKind>& kinds)
{
    for (NodeKind& k : kinds) {
        const auto it = degreeInputs().find(k.key);
        if (it == degreeInputs().end() || k.input("Radians") || !k.run) continue;
        std::vector<size_t> which;
        for (const std::string& name : it->second) {
            const int i = k.inputIndex(name);
            if (i >= 0) which.push_back(size_t(i));
        }
        if (which.empty()) continue;
        const size_t flag = k.inputs.size();
        k.inputs.push_back(in("Radians", Type::Boolean, boolean(false)));
        auto run = k.run;
        k.run = [run, which, flag](RunArgs& a, std::string& error) {
            if (flag >= a.in.size() || !yes(a.in[flag])) return run(a, error);
            // The angles turned into degrees, then the kind runs as it always has.
            std::vector<Data> in = a.in;
            for (size_t i : which)
                for (Value& v : in[i])
                    if (!v.empty()) v = Value::number(number(Data{v}) * 180.0 / ON_PI);
            RunArgs b{a.node, in, a.out, a.warnings, a.ctx, a.item, a.items, a.inTrees, a.outTrees, a.inner, a.groups, a.joinRuns};
            return run(b, error);
        };
    }
}

}  // namespace dn::nodes::kindlib
