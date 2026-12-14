// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65B (docs/commands/batch65_arch_style_quality.md, "65B"): the Architectural Move node (arch.move, Architecture
// category). It adds one signature move (core/arch/StyleMoves.h) to a style: a style's name or JSON in (empty: neutral),
// the move picked from the library with where it acts (On, Levels) and its parameters, the style with the move added out.
// Chained, several moves build up; wired into Building Rules' Style input, the building is made with them (each move's
// outcome, and what could not be made, in Building Rules' warnings).
#include "core/Tr.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {
namespace kindlib {
namespace {

namespace st = dn::arch::style;
namespace mv = dn::arch::moves;

[[maybe_unused]] const char* const kMoveWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Architectural Move"), QT_TRANSLATE_NOOP("DNURBS", "Move"), QT_TRANSLATE_NOOP("DNURBS", "On"),
    QT_TRANSLATE_NOOP("DNURBS", "Levels"),             QT_TRANSLATE_NOOP("DNURBS", "Params"), QT_TRANSLATE_NOOP("DNURBS", "Moves"),
};

std::vector<std::pair<std::string, std::string>> moveChoices()
{
    std::vector<std::pair<std::string, std::string>> out;
    std::string group;
    for (const mv::Info& i : mv::library()) {
        if (i.group != group) {
            group = i.group;
            out.push_back({"", "## " + group});
        }
        out.push_back({i.op, i.whatZh + "  " + i.op});
    }
    return out;
}

NodeKind moveKind()
{
    NodeKind k = kind("arch.move", "Architectural Move", "Architecture");
    k.inputs = {in("Style", Type::Text, text("")), in("Move", Type::Text, text("light_slits")), in("On", Type::Text, text("")),
                in("Levels", Type::Text, text("")), in("Params", Type::Text, text(""))};
    k.inputs[1].choices = [] { return moveChoices(); };
    k.outputs = {out("Style", Type::Text), out("Moves", Type::Text)};
    k.outputs[1].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const std::string name = words(a.in[0]), op = words(a.in[1]), on = words(a.in[2]), levels = words(a.in[3]), params = words(a.in[4]);
        dn::json::Value style;
        std::string why;
        if (!st::resolve(name.empty() ? std::string("neutral") : name, style, why)) return error = tr("Style: %1.", why), false;
        if (!mv::info(op)) return error = tr("Move: \"%1\" is no move (describe_style name=moves lists them).", op), false;
        dn::json::Value move = dn::json::Value::object();
        if (!params.empty()) {
            std::string jwhy;
            const auto p = dn::json::parse(params, &jwhy);
            if (!p || !p->isObject()) return error = tr("Params: a group of fields {\"width\": 0.3, ...} (%1).", jwhy.empty() ? std::string("not a group") : jwhy), false;
            move = *p;
        }
        move.set("op", dn::json::Value::string(op));
        if (!on.empty()) move.set("on", dn::json::Value::string(on));
        if (!levels.empty()) move.set("levels", dn::json::Value::string(levels));
        dn::json::Value withIt;
        if (!mv::withMove(style, move, withIt, why)) return error = why + ".", false;
        // the style as written must still be a style (the move's fields checked against the format)
        for (const std::string& w : st::validate(withIt))
            if (w.rfind("moves", 0) == 0) return error = w + ".", false;
        a.out[0].push_back(Value::text(dn::json::write(withIt)));
        dn::json::Value ops;
        if (mv::movesOf(withIt, ops, why))
            for (const auto& o : ops.items) a.out[1].push_back(Value::text(o.str("op") + (o.str("name").empty() ? "" : " (" + o.str("name") + ")")));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Adds a signature move to an architectural style: Style is a style's name or JSON (empty: neutral); Move is one of the library's moves (wall plates, light slits, a fine-stick lattice, deep eaves, a folded roof, a courtyard ...; describe_style name=moves lists them with their parameters); On names the facades (all, N S E W, long, short, front, ends, court), Levels the storeys (all, ground, top, upper, 2-4); Params the move's own numbers as JSON ({\"width\": 0.25, \"count\": 3}), lengths in metres. Style out is the style with the move added: chain several, then wire it into Building Rules' Style input. Moves lists the style's moves in the order they run (mass and plan moves first)"));
    return k;
}

[[maybe_unused]] const bool kMoveAdded = addKindSource([] { return std::vector<NodeKind>{moveKind()}; });

}  // namespace
}  // namespace kindlib
}  // namespace dn::nodes
