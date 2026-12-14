// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48B (docs/commands/proportions.md): the Proportions command as nodes. Proportion Analysis reads parts given as
// geometry (an outline, bays, storeys, openings, other parts: their boxes seen in a plane) and gives the relations with
// their errors, the baseline (what random layouts of the same parts find), the relation lines and the JSON. Control
// Lines draws a proportion system on a frame (a construction step graph worked out; its products as curves). Card 48D:
// System dynamic draws a root rectangle's armature, Root / Armature / Pick / Options choosing it; the picked lines and
// points come out on their own (Picked, Points, Names).
#include <algorithm>
#include <cmath>

#include <sstream>

#include "core/Document.h"
#include "core/DynamicSymmetry.h"
#include "core/Proportion.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

namespace pr = dn::proportion;

std::vector<NodeKind> proportionKinds()
{
    std::vector<NodeKind> ks;
    const ON_Plane front(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
    {
        NodeKind k = kind("proportion.analyze", "Proportion Analysis", "Architecture");
        k.inputs = {maybe(in("Outline", Type::Geometry)), maybe(whole("Bays", Type::Geometry)),  maybe(whole("Storeys", Type::Geometry)),
                    maybe(whole("Openings", Type::Geometry)), maybe(whole("Parts", Type::Geometry)), in("Plane", Type::Plane, plane(front)),
                    in("Systems", Type::Text, text("all")),   maybe(in("Style", Type::Text)),       in("Tolerance", Type::Number, num(1)),
                    in("Trials", Type::Integer, integer(200))};
        Port relations = out("Relations", Type::Text), errors = out("Errors", Type::Number), lines = out("Lines", Type::Geometry);
        relations.list = errors.list = lines.list = true;
        k.outputs = {out("Report", Type::Text), relations, errors, lines, out("Found", Type::Integer), out("Random", Type::Number), out("Data", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            pr::Layout l;
            l.plane = planeOf(a.in[5]);
            if (!l.plane.IsValid()) l.plane = ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
            ON_Xform toPlane;
            toPlane.ChangeBasis(ON_Plane::World_xy, l.plane);
            const char* kinds[5] = {"outline", "bay", "storey", "opening", "part"};
            for (int i = 0; i < 5; ++i)
                for (const Value& v : a.in[size_t(i)]) {
                    const ON_Geometry* g = geometryOf(v);
                    if (!g) continue;
                    ON_BoundingBox b;
                    if (!g->GetTightBoundingBox(b, false, &toPlane) || !(b.m_max.x > b.m_min.x) || !(b.m_max.y > b.m_min.y)) continue;
                    l.rects.push_back({std::string(kinds[i]) + " " + std::to_string(l.rects.size() + 1), kinds[i], b.m_min.x, b.m_min.y, b.m_max.x, b.m_max.y});
                }
            if (l.rects.empty()) {
                error = tr("Give the parts as geometry: an outline, bays, storeys, openings or other parts (their boxes in the plane are read).");
                return false;
            }
            l.metersPerUnit = a.ctx.model ? ON::UnitScale(a.ctx.model->units(), ON::LengthUnitSystem::Meters) : 0.001;
            if (!(l.metersPerUnit > 0)) l.metersPerUnit = 0.001;
            l.source = std::to_string(l.rects.size()) + " parts";
            json::Value args = json::Value::object();
            args.set("systems", json::Value::string(words(a.in[6]).empty() ? "all" : words(a.in[6])));
            if (!a.in[7].empty() && !words(a.in[7]).empty()) args.set("style", json::Value::string(words(a.in[7])));
            args.set("tolerance", json::Value::number(number(a.in[8])));
            args.set("trials", json::Value::number(double(integerOf(a.in[9]))));
            pr::Options o;
            std::string why;
            std::vector<std::string> notes;
            if (!pr::optionsFrom(args, o, why, &notes)) return error = why, false;
            pr::Analysis r = pr::analyze(l, o);
            if (!r.ok) return error = r.why, false;
            for (const std::string& n : notes) r.notes.insert(r.notes.begin(), n);
            const bool zh = languageStore().current && languageStore().current() == "zh_CN";
            a.out[0].push_back(Value::text(pr::reportText(r, zh)));
            for (const pr::Relation& x : r.relations) {
                a.out[1].push_back(Value::text(x.text));
                a.out[2].push_back(Value::number(x.error * 100));
                for (const auto& [p, q] : x.lines)
                    a.out[3].push_back(geometry(std::make_unique<ON_LineCurve>(ON_Line(l.plane.PointAt(p.x, p.y), l.plane.PointAt(q.x, q.y)))));
            }
            a.out[4].push_back(Value::integer((long long)r.relations.size()));
            a.out[5].push_back(Value::number(r.baseline.mean));
            a.out[6].push_back(Value::text(json::write(pr::analysisJson(r), 1)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Reads parts seen in a plane (outline, bays, storeys, openings, other parts) for proportions: shapes against the systems' ratios, equal lengths, ratios between parts, rows of bays, key points on diagonals, parallel diagonals, series and modules, each with its error, and how many relations random layouts of the same parts find, so what is above chance can be told from numerology"));
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("proportion.lines", "Control Lines", "Architecture");
        k.inputs = {in("System", Type::Text, text("golden")), in("Plane", Type::Plane, plane(front)), in("Width", Type::Number, num(16180)),
                    in("Height", Type::Number, num(10000)),   in("Levels", Type::Integer, integer(0)),
                    // card 48D: the dynamic system's root rectangle, armature, picks and parameters
                    maybe(in("Root", Type::Text)), maybe(in("Armature", Type::Text)), maybe(in("Pick", Type::Text)), maybe(in("Options", Type::Text))};
        Port curves = out("Curves", Type::Geometry), frame = out("Frame", Type::Geometry);
        Port picked = out("Picked", Type::Geometry), points = out("Points", Type::Point), names = out("Names", Type::Text);
        curves.list = frame.list = picked.list = points.list = names.list = true;
        k.outputs = {curves, frame, out("Steps", Type::Text), picked, points, names};
        k.run = [](RunArgs& a, std::string& error) {
            const auto ref = pr::resolveSystemName(words(a.in[0]));
            if (!ref) return error = tr("No such proportion system (golden, root2, root3, whole, ad-quadratum, ad-triangulum, regulating-lines, figure-series, cai-fen, tatami, dynamic)."), false;
            ON_Plane pl = planeOf(a.in[1]);
            if (!pl.IsValid()) pl = ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
            if (ref->system->id == "dynamic") {
                // card 48D: Root (empty: phi; "frame": Width x Height as given), Armature, Pick, Options "n=5 mad=6 increment=2
                // eye=UL crop=left show=picked portrait=yes grid=no"
                pr::dynamic::Spec sp;
                const std::string root = a.in[5].empty() ? std::string() : words(a.in[5]);
                if (root == "frame" || root == "Frame") sp.width = number(a.in[2]), sp.height = number(a.in[3]);
                else sp.root = root.empty() ? "phi" : root, sp.width = number(a.in[2]);
                if (!a.in[6].empty() && !words(a.in[6]).empty()) sp.armature = words(a.in[6]);
                if (!a.in[7].empty()) sp.pick = words(a.in[7]);
                if (!a.in[8].empty()) {
                    std::istringstream opts(words(a.in[8]));
                    for (std::string w; opts >> w;) {
                        const auto eq = w.find('=');
                        if (eq == std::string::npos) return error = tr("Options are name=value words: n=5 mad=6 increment=2 eye=UL crop=left show=picked portrait=yes grid=no."), false;
                        const std::string n = w.substr(0, eq), v = w.substr(eq + 1);
                        auto yes = [&] { return v == "yes" || v == "Yes" || v == "true" || v == "1"; };
                        try {
                            if (n == "n") sp.n = std::stoi(v);
                            else if (n == "mad") sp.mad = std::stoi(v);
                            else if (n == "increment") sp.increment = std::stoi(v);
                            else if (n == "eye") sp.eye = v;
                            else if (n == "crop") sp.crop = v;
                            else if (n == "show") sp.show = v;
                            else if (n == "portrait") sp.portrait = yes();
                            else if (n == "grid") sp.grid = yes();
                            else return error = tr("Options: n, mad, increment, eye, crop, show, portrait, grid."), false;
                        } catch (...) {
                            return error = tr("Options: n, mad and increment are whole numbers."), false;
                        }
                    }
                }
                std::string why;
                auto set = pr::dynamic::build(sp, "Armature", &why);
                if (!set) return error = why, false;
                set->graph.plane = pl;
                const tracery::Evaluation e = tracery::evaluate(set->graph);
                if (!e.ok()) a.warnings.push_back("step " + e.firstFailure + " failed");
                for (const tracery::ProductResult& p : e.products) {
                    const auto it = set->role.find(p.name);
                    const std::string role = it == set->role.end() ? "line" : it->second;
                    const int to = role == "frame" ? 1 : (role == "picked" || role == "mark") ? 3 : 0;
                    if (role == "mark") continue;  // the rings round the picked points: the points come out as points
                    for (const tracery::ProductCurve& c : p.curves) a.out[size_t(to)].push_back(geometry(std::make_unique<ON_NurbsCurve>(tracery::toNurbs(set->graph, c))));
                }
                for (const std::string& n : set->picked) {
                    a.out[5].push_back(Value::text(n));
                    if (const pr::dynamic::Point* p = set->point(n)) a.out[4].push_back(Value::point(pl.PointAt(p->p.x, p->p.y)));
                }
                for (const std::string& n : set->pickNotes) a.warnings.push_back(n);
                a.out[2].push_back(Value::text(tracery::toText(set->graph)));
                return true;
            }
            pr::Frame f;
            f.width = number(a.in[2]), f.height = number(a.in[3]), f.levels = int(std::clamp<long long>(integerOf(a.in[4]), 0, 8)), f.ratio = ref->ratio;
            f.metersPerUnit = a.ctx.model ? ON::UnitScale(a.ctx.model->units(), ON::LengthUnitSystem::Meters) : 0.001;
            std::string why;
            auto g = pr::controlGraph(*ref->system, f, "ControlLines", &why);
            if (!g) return error = why, false;
            g->plane = pl;
            const tracery::Evaluation e = tracery::evaluate(*g);
            if (!e.ok()) a.warnings.push_back("step " + e.firstFailure + " failed");
            for (const tracery::ProductResult& p : e.products) {
                const bool isFrame = p.name.rfind("frame", 0) == 0;
                for (const tracery::ProductCurve& c : p.curves) a.out[isFrame ? 1 : 0].push_back(geometry(std::make_unique<ON_NurbsCurve>(tracery::toNurbs(*g, c))));
            }
            a.out[2].push_back(Value::text(tracery::toText(*g)));
            return true;
        };
        addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A proportion system's control lines on a frame (golden cut, root rectangles, whole-number grid, ad quadratum, ad triangulum, regulating lines, a figure series, cai-fen or tatami modules), worked out as exact construction steps; Steps is the step text TraceryGraph reads. System dynamic: a root rectangle's armature (Root, Armature, Pick, Options), the picked lines on Picked, the picked points on Points, their names on Names"));
        ks.push_back(std::move(k));
    }
    return ks;
}

[[maybe_unused]] const bool proportionKindsAdded = addKindSource([] { return proportionKinds(); });

}  // namespace

// The words the Proportion nodes' names, ports and category use (for tools/i18n; the editor translates each).
const std::vector<std::string>& proportionWords()
{
    static const std::vector<std::string> w = {
        QT_TRANSLATE_NOOP("DNURBS", "Architecture"), QT_TRANSLATE_NOOP("DNURBS", "Proportion Analysis"), QT_TRANSLATE_NOOP("DNURBS", "Outline"),
        QT_TRANSLATE_NOOP("DNURBS", "Bays"),         QT_TRANSLATE_NOOP("DNURBS", "Storeys"),             QT_TRANSLATE_NOOP("DNURBS", "Openings"),
        QT_TRANSLATE_NOOP("DNURBS", "Parts"),        QT_TRANSLATE_NOOP("DNURBS", "Plane"),               QT_TRANSLATE_NOOP("DNURBS", "Systems"),
        QT_TRANSLATE_NOOP("DNURBS", "Style"),        QT_TRANSLATE_NOOP("DNURBS", "Tolerance"),           QT_TRANSLATE_NOOP("DNURBS", "Trials"),
        QT_TRANSLATE_NOOP("DNURBS", "Report"),       QT_TRANSLATE_NOOP("DNURBS", "Relations"),           QT_TRANSLATE_NOOP("DNURBS", "Errors"),
        QT_TRANSLATE_NOOP("DNURBS", "Lines"),        QT_TRANSLATE_NOOP("DNURBS", "Found"),               QT_TRANSLATE_NOOP("DNURBS", "Random"),
        QT_TRANSLATE_NOOP("DNURBS", "Data"),         QT_TRANSLATE_NOOP("DNURBS", "Control Lines"),       QT_TRANSLATE_NOOP("DNURBS", "System"),
        QT_TRANSLATE_NOOP("DNURBS", "Width"),        QT_TRANSLATE_NOOP("DNURBS", "Height"),              QT_TRANSLATE_NOOP("DNURBS", "Levels"),
        QT_TRANSLATE_NOOP("DNURBS", "Curves"),       QT_TRANSLATE_NOOP("DNURBS", "Frame"),               QT_TRANSLATE_NOOP("DNURBS", "Steps"),
        // card 48D
        QT_TRANSLATE_NOOP("DNURBS", "Root"),         QT_TRANSLATE_NOOP("DNURBS", "Armature"),            QT_TRANSLATE_NOOP("DNURBS", "Pick"),
        QT_TRANSLATE_NOOP("DNURBS", "Options"),      QT_TRANSLATE_NOOP("DNURBS", "Picked"),              QT_TRANSLATE_NOOP("DNURBS", "Points"),
        QT_TRANSLATE_NOOP("DNURBS", "Names"),
    };
    return w;
}

}  // namespace dn::nodes::kindlib
