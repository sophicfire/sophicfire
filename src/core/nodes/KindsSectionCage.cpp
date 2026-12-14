// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE (docs/commands/section_cage.md): the SectionCage command as a node. A table of sections (the command's
// Table= words, or its JSON) made a quad SubD cage, with the command's options as inputs. Own file (the hard-surface
// nodes are being added to the other Kinds files at the same time).
#include "core/SectionCage.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

std::vector<NodeKind> sectionCageKinds()
{
    std::vector<NodeKind> ks;
    NodeKind k = kind("subd.section_cage", QT_TRANSLATE_NOOP("DNURBS", "Section Cage"), "SubD");
    // Card 77H: Table is one text even though ';' is in it (nodes set, the guides and typed values split at ';' only for
    // inputs that are not whole multi-line texts); rows linked in as several items are joined with ';'.
    Port table = whole(QT_TRANSLATE_NOOP("DNURBS", "Table"), Type::Text, text("0:0,10;10,10;10,0;0,0/20:0,10;10,10;10,0;0,0"));
    table.multiline = true;
    k.inputs = {table,
                in("Axis", Type::Text, text("X")),
                in(QT_TRANSLATE_NOOP("DNURBS", "Mirror"), Type::Boolean, boolean(true)),
                in(QT_TRANSLATE_NOOP("DNURBS", "Cap"), Type::Boolean, boolean(true)),
                in(QT_TRANSLATE_NOOP("DNURBS", "Close Bottom"), Type::Boolean, boolean(false)),
                in(QT_TRANSLATE_NOOP("DNURBS", "Creases"), Type::Text, text("")),
                in(QT_TRANSLATE_NOOP("DNURBS", "Recesses"), Type::Text, text(""))};
    k.outputs = {out("SubD", Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Faces"), Type::Integer),
                 out(QT_TRANSLATE_NOOP("DNURBS", "Poles"), Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        CageSpec spec;
        std::string why;
        if (!cageOption(spec, "Axis", words(a.in[1]), why)) return error = why, false;
        std::string table;
        for (const Value& v : a.in[0]) {
            const std::string t = toText(v);
            if (t.empty()) continue;
            table += (table.empty() || table.back() == ';' || table.back() == '/' || t.front() == '/' ? "" : ";") + t;
        }
        const bool json = !table.empty() && table.find('{') != std::string::npos;
        if (json ? !parseCageJson(table, spec, why) : !cageOption(spec, "Table", table, why)) return error = why, false;
        spec.mirror = yes(a.in[2]);
        spec.cap = yes(a.in[3]) ? 3 : 0;
        spec.closeBottom = yes(a.in[4]);
        if (!words(a.in[5]).empty() && !cageOption(spec, "Crease", words(a.in[5]), why)) return error = why, false;
        if (!words(a.in[6]).empty() && !cageOption(spec, "Recess", words(a.in[6]), why)) return error = why, false;
        CageResult r = sectionCage(spec);
        if (!r.subd) return error = r.why, false;
        a.out[1].push_back(Value::integer(r.faces));
        a.out[2].push_back(Value::integer(r.poles));
        a.out[0].push_back(geometry(std::move(r.subd)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS",
                                                "A quad SubD cage from a table of sections (stations along an axis, the same number of points each; a half "
                                                "body mirrored): caps as quad patches, creases and recesses named by row and column"));
    ks.push_back(std::move(k));
    return ks;
}

[[maybe_unused]] const bool sectionCageKindsAdded = addKindSource([] { return sectionCageKinds(); });

}  // namespace

}  // namespace dn::nodes::kindlib
