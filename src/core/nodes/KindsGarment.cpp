// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 68A (docs/commands/batch68_garments.md, "68A"): the garment.body node, the Mannequin command's body (core/Mannequin.h):
// Body, System and Size from the size tables (data/garment/sizes.json; Size empty: the body's test size), any measure in cm
// over it (0: the size's), a Pose; out come the smooth body (SubD), its measuring lines and their ids, and the measures
// read back off it. Added with addKindSource (a new category, Garment).
#include <string>

#include "core/Mannequin.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/Lengths.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Garment"),  QT_TRANSLATE_NOOP("DNURBS", "Mannequin Body"), QT_TRANSLATE_NOOP("DNURBS", "System"),
    QT_TRANSLATE_NOOP("DNURBS", "Size"),     QT_TRANSLATE_NOOP("DNURBS", "Pose"),           QT_TRANSLATE_NOOP("DNURBS", "Height"),
    QT_TRANSLATE_NOOP("DNURBS", "Bust"),     QT_TRANSLATE_NOOP("DNURBS", "Waist"),          QT_TRANSLATE_NOOP("DNURBS", "Hip"),
    QT_TRANSLATE_NOOP("DNURBS", "Shoulder"), QT_TRANSLATE_NOOP("DNURBS", "Arm"),            QT_TRANSLATE_NOOP("DNURBS", "Leg"),
    QT_TRANSLATE_NOOP("DNURBS", "Lines"),    QT_TRANSLATE_NOOP("DNURBS", "Line Ids"),       QT_TRANSLATE_NOOP("DNURBS", "Measures"),
};

std::vector<NodeKind> garmentKinds()
{
    std::vector<NodeKind> ks;
    NodeKind k = kind("garment.body", "Mannequin Body", "Garment");
    k.inputs = {in("Body", Type::Text, text("woman")), in("System", Type::Text, text("GB")), in("Size", Type::Text, text("")),
                in("Pose", Type::Text, text("Stand")), in("Height", Type::Number, num(0)),    in("Bust", Type::Number, num(0)),
                in("Waist", Type::Number, num(0)),     in("Hip", Type::Number, num(0)),       in("Shoulder", Type::Number, num(0)),
                in("Arm", Type::Number, num(0)),       in("Leg", Type::Number, num(0)),       in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    k.inputs[0].choices = [] { return std::vector<std::pair<std::string, std::string>>{{"woman", "woman"}, {"man", "man"}, {"child", "child"}}; };
    k.inputs[1].choices = [] { return std::vector<std::pair<std::string, std::string>>{{"GB", "GB"}, {"EU", "EU"}, {"US", "US"}}; };
    k.inputs[3].choices = [] {
        return std::vector<std::pair<std::string, std::string>>{{"Stand", "Stand"}, {"Walk", "Walk"}, {"Sit", "Sit"}, {"ArmsUp", "ArmsUp"}};
    };
    k.outputs = {out("Body", Type::Geometry), out("Lines", Type::Geometry), out("Line Ids", Type::Text), out("Measures", Type::Text)};
    k.outputs[1].list = true;
    k.outputs[2].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const std::string body = garment::parseBody(words(a.in[0]));
        if (body.empty()) return error = tr("Body is woman, man or child."), false;
        const garment::SizeRow* r = garment::findSize(words(a.in[1]), body, words(a.in[2]));
        if (!r) return error = tr("Size: no such size for this body and system (the Mannequin command lists them)."), false;
        garment::MannequinSpec s = garment::specOf(*r);
        if (auto p = garment::parsePose(words(a.in[3]))) s.pose = *p;
        else return error = tr("Pose is Stand, Walk, Sit or ArmsUp."), false;
        double* f[] = {&s.m.height, &s.m.bust, &s.m.waist, &s.m.hip, &s.m.shoulder, &s.m.arm, &s.m.leg};
        for (int i = 0; i < 7; ++i)
            if (const double v = number(a.in[size_t(4 + i)]); v > 0) *f[i] = v, s.size.clear();
        const Lengths& L = lengths();
        s.unitsPerCm = (L.model > 0 ? L.model : 1000) / 100;
        garment::Mannequin m = garment::buildMannequin(s);
        if (!m.ok) return error = m.why, false;
        // Placed on the plane (the floor between its feet at the plane's origin, facing the plane's -y).
        const ON_Plane pl = a.in[11].empty() ? ON_Plane::World_xy : planeOf(a.in[11]);
        ON_Xform x;
        x.Rotation(ON_Plane::World_xy, pl);
        auto sd = std::make_unique<ON_SubD>(*m.body);
        sd->Transform(x);
        a.out[0].push_back(geometry(std::move(sd)));
        for (const garment::MannequinLine& l : m.lines) {
            ON_Polyline pts;
            for (const ON_3dPoint& p : l.points) pts.Append(x * p);
            if (l.closed && !l.points.empty()) pts.Append(x * l.points.front());
            a.out[1].push_back(geometry(new ON_PolylineCurve(pts)));
            a.out[2].push_back(Value::text(l.id));
        }
        a.out[3].push_back(Value::text(garment::measuresLine(s, m)));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A mannequin to drape garments on (Mannequin): Body woman, man or child; System GB, EU or US and Size from the size tables (empty: the body's test size); any measure in cm over the size's (0: the size's); Pose Stand, Walk, Sit or ArmsUp. Body is one smooth SubD; Lines the bust, waist and hip lines, shoulder lines, side seams and centre front and back, named in Line Ids; Measures the girths read back off the surface"));
    ks.push_back(std::move(k));
    return ks;
}

[[maybe_unused]] const bool kAdded = addKindSource([] { return garmentKinds(); });

}  // namespace
}  // namespace dn::nodes::kindlib
