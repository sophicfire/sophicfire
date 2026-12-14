// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CAGE (docs/commands/section_cage.md): the cage from a table of sections (core/SectionCage.h), and MeshFromData
// (a mesh or SubD from its points and faces, the line the "All actions" page writes for one made from data).
//   SectionCage Axis=X Mirror=Yes Cap=Both Table=0:0,640;420,620;.../600:... Crease=shoulder@p3 Recess=wf@s1-3:p5-7:round
//   SectionCage File=/path/cage.json         the JSON form (Data={...} the same, typed with no spaces)
//   SectionCage Points=7                     the selected curves as the stations (sorted along the axis), with history
//   SectionCage Id=5 Station=2 Move=0,30     the cage made again in place with station 2 moved (At= Points= Scale=), or
//   SectionCage Id=5 Bulge=60 Crease=...     with options changed
//   MeshFromData SubD=Yes Vertices=x,y,z;... Faces=0,1,2,3;... Creases=0-1;... Corners=4;...
// One undo step each. The SectionCage line written to the actions page is always its whole spec (cageSpecWords), so it
// runs again as it is; the spec is also kept on the object (user text SectionCage) and in its history record.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "core/ActionLog.h"
#include "core/Command.h"
#include "core/CageStations.h"
#include "core/Likeness.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Modifiers.h"
#include "core/SectionCage.h"
#include "core/SubD.h"
#include "core/SubDNet.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
std::vector<double> numbers(const std::string& s)
{
    std::vector<double> out;
    std::string t = s;
    for (char& c : t)
        if (c == ',' || c == ';' || c == '[' || c == ']') c = ' ';
    std::istringstream in(t);
    double v;
    while (in >> v) out.push_back(v);
    return out;
}
bool isYes(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "true" || l == "1" || l == "on";
}
std::vector<std::string> splitWords(const std::string& s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else if (c != ' ') {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step refuse(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }

const char* const kSpecKey = "SectionCage";

// Options as Name=Value words, given with the name or one by one; Enter runs.
class OptionsCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        if (ctx.optionsWaiting) return cont(prompt(), {});
        return run(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text) take(in.text);
        return cont(prompt(), {});
    }

protected:
    std::vector<std::pair<std::string, std::string>> m_opt;  // in the order given
    virtual Step run(CommandContext& ctx) = 0;
    virtual Prompt prompt() const = 0;
    void take(const std::string& text)
    {
        std::istringstream in(text);
        std::string w;
        while (in >> w) {
            const size_t eq = w.find('=');
            if (eq != std::string::npos && eq > 0) set(w.substr(0, eq), w.substr(eq + 1));
            else if (!w.empty()) set(w, "Yes");
        }
    }
    void set(const std::string& k, const std::string& v)
    {
        for (auto& [a, b] : m_opt)
            if (lower(a) == lower(k)) {
                b = v;
                return;
            }
        m_opt.emplace_back(k, v);
    }
    bool has(const char* k) const
    {
        for (const auto& [a, b] : m_opt)
            if (lower(a) == lower(k)) return true;
        return false;
    }
    std::string opt(const char* k) const
    {
        for (const auto& [a, b] : m_opt)
            if (lower(a) == lower(k)) return b;
        return {};
    }
};

std::string userText(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

// The user texts a cage leaves on its object: the spec, and each named loop as a FormHandle set (vertex ids) and its
// edges (list_edges numbers). Other texts kept, old loops dropped.
std::vector<std::pair<std::string, std::string>> cageTexts(const Object* old, const CageSpec& spec, const CageResult& r)
{
    std::vector<std::pair<std::string, std::string>> out;
    if (old)
        for (const auto& [k, v] : old->userStrings)
            if (k != kSpecKey && k.rfind("base.handle.", 0) != 0 && k.rfind("cage.loop.", 0) != 0) out.emplace_back(k, v);
    out.emplace_back(kSpecKey, cageSpecWords(spec));
    for (const auto& [name, L] : r.loops) {
        std::string vs, es;
        for (unsigned v : L.vertexIds) vs += (vs.empty() ? "" : ",") + std::to_string(v);
        for (int e : L.edges) es += (es.empty() ? "" : ",") + std::to_string(e);
        out.emplace_back("base.handle." + lower(name), vs);
        out.emplace_back("cage.loop." + name, es);
    }
    return out;
}

// ---------------------------------------------------------------- SectionCage

class SectionCageCommand : public OptionsCommand {
public:
    const char* name() const override { return "SectionCage"; }

protected:
    Prompt prompt() const override
    {
        Prompt p;
        p.text = "Base mesh: a quad SubD body cage (product, sculpture, organic body) from a table of sections (Table=at:across,up;.../..., Data=JSON, File=path, the selected section "
                 "curves, lengthwise lines Lines=id,id,... Stations=N, or the reference itself FromRef=id,id Stations=auto Points=auto; Axis= Mirror= Cap= CloseBottom= Crease= Recess= Opening=; caps Bulge= Round= Plan= Drop= "
                 "CapCorner= CapRows= StartEdge= EndEdge=; Fit=Limit puts the smooth surface through the table's soft parts; Id= with Station= Point= Loop= Move= Scale= Rotate= At= Points= to edit it, Absorb=Yes to fold moved points back "
                 "into the table). Press Enter to make it";
        p.enterAfterOptions = true;
        for (const char* o : {"Table", "Data", "File", "Lines", "Stations", "Axis", "Mirror", "Closed", "Cap", "CloseBottom", "BottomSegments", "Bulge", "Round", "Plan",
                              "Drop", "CapCorner", "CapRows", "StartEdge", "EndEdge", "Resample", "Points", "Crease", "Recess", "Opening", "Id", "Station", "Point",
                              "Loop", "Falloff", "At", "Move", "Scale", "Rotate", "Absorb", "Name", "Ref", "FromRef", "Fill", "Support", "Fit"})
            p.options.push_back({o, opt(o)});
        return p;
    }

    // A curve named by its id ("12" or "#12"), or null.
    static const ON_Curve* curveOf(const Document& doc, const std::string& word, ObjectId* id = nullptr)
    {
        std::string w = word;
        if (!w.empty() && w[0] == '#') w = w.substr(1);
        if (w.empty() || !std::all_of(w.begin(), w.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) return nullptr;
        const ObjectId oid = ObjectId(std::atoll(w.c_str()));
        const Object* o = doc.find(oid);
        if (!o || !o->geometry) return nullptr;
        if (id) *id = oid;
        return ON_Curve::Cast(o->geometry.get());
    }

    Step run(CommandContext& ctx) override
    {
        CageSpec spec;
        std::string why;
        const Object* old = nullptr;
        ObjectId editId = 0;
        if (has("id")) {
            editId = ObjectId(std::atoll(opt("id").c_str()));
            old = ctx.doc.find(editId);
            if (!old) return refuse("SectionCage: no object " + opt("id") + ".");
            const std::string kept = userText(*old, kSpecKey);
            if (kept.empty()) return refuse("SectionCage: object " + opt("id") + " was not made by SectionCage (it has no SectionCage text).");
            if (!parseCageWords(kept, spec, why)) return refuse("SectionCage: its kept table does not read: " + why + ".");
        }
        // The data: JSON (Data= / File=) first, then the words over it.
        std::string jsonText;
        if (has("file")) {
            std::ifstream f(opt("file"));
            if (!f) return refuse("SectionCage: cannot read " + opt("file") + ".");
            std::stringstream ss;
            ss << f.rdbuf();
            jsonText = ss.str();
        } else if (has("data")) {
            jsonText = opt("data");
        }
        if (!jsonText.empty() && !parseCageJson(jsonText, spec, why)) return refuse("SectionCage: " + why + ".");
        if (has("axis") && !cageOption(spec, "Axis", opt("axis"), why)) return refuse("SectionCage: " + why + ".");
        // Card CAGE2: a cap's edge given as a curve's id (StartEdge=#12): its points; the curve is a history parent.
        std::vector<ObjectId> edgeCurves(2, 0);
        for (int e = 0; e < 2; ++e) {
            const char* key = e ? "endedge" : "startedge";
            if (!has(key)) continue;
            ObjectId cid = 0;
            if (const ON_Curve* c = curveOf(ctx.doc, opt(key), &cid)) {
                spec.caps[e].edge = cageEdgePoints(*c);
                edgeCurves[size_t(e)] = cid;
            } else if (!cageOption(spec, key, opt(key), why)) {
                return refuse("SectionCage: " + why + " (or a curve's id: " + std::string(e ? "EndEdge" : "StartEdge") + "=#12).");
            }
        }
        static const std::set<std::string> notSpec = {"axis", "data", "file", "id", "station", "at", "move", "scale", "rotate", "name", "table", "point", "loop", "falloff",
                                                      "absorb", "lines", "stations", "startedge", "endedge", "ref", "fromref", "fill"};
        for (const auto& [k, v] : m_opt) {
            const std::string l = lower(k);
            if (notSpec.count(l)) continue;
            if (l == "points" && has("station")) continue;  // a station's points, below
            if (!cageOption(spec, k, v, why) && !why.empty()) return refuse("SectionCage: " + why + ".");
        }
        if (has("table") && !cageOption(spec, "Table", opt("table"), why)) return refuse("SectionCage: " + why + ".");
        std::vector<ObjectId> curves;
        std::string lineNotes;
        // Card CAGE2 (6), lines first: lengthwise curves, one per column, sampled where each station crosses them.
        std::vector<double> lineAt;
        if (has("lines")) {
            std::vector<const ON_Curve*> lines;
            for (const std::string& w : splitWords(opt("lines"), ',')) {
                ObjectId cid = 0;
                const ON_Curve* c = curveOf(ctx.doc, w, &cid);
                if (!c) return refuse("SectionCage: Lines= takes curves' ids in column order (the centre line first, round to the last); \"" + w + "\" is not a curve.");
                lines.push_back(c);
                curves.push_back(cid);
            }
            const std::string st = has("stations") ? opt("stations") : std::string("12");
            if (lower(st).rfind("auto", 0) == 0) {
                // Card CAGE3: the stations where the reference's outline turns (its ends, its arches' edges and middles,
                // the top, lower and plan outlines' turns), each with the reason it is there.
                std::vector<ObjectId> refIds;
                if (has("ref")) {
                    for (const std::string& w : splitWords(opt("ref"), ',')) {
                        std::string t = w;
                        if (!t.empty() && t[0] == '#') t = t.substr(1);
                        if (!t.empty() && std::all_of(t.begin(), t.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }))
                            refIds.push_back(ObjectId(std::atoll(t.c_str())));
                    }
                } else {
                    for (const Object& o : ctx.doc.objects())
                        if (o.reference && o.geometry) refIds.push_back(o.id);
                }
                if (refIds.empty())
                    return refuse("SectionCage: Stations=auto reads the stations off a reference: give Ref=id,id,... (its body's meshes, without separate wheels) or "
                                  "SetReference it.");
                StationPickOptions po;
                const size_t colon = st.find(':');
                if (colon != std::string::npos) {
                    const auto n = numbers(st.substr(colon + 1));
                    if (n.size() != 1 || n[0] < 3) return refuse("SectionCage: Stations=auto:N takes the most stations (3 or more).");
                    po.maxCount = int(std::lround(n[0]));
                }
                std::string pickNotes;
                auto picks = stationsFromOutline(triSoupOf(ctx.doc, refIds), spec.axis, po, pickNotes);
                if (picks.size() < 2) return refuse("SectionCage: Stations=auto found no outline on the reference (" + pickNotes + ").");
                // Card CAGE4: fill stations between the turn stations by the angle rule along the length (Fill=No: the turn
                // stations alone; Fill=DEG: degrees a gap may turn, 12 by default)
                const int turnCount = int(picks.size());
                double fillDeg = 12;
                bool fill = true;
                if (has("fill")) {
                    const std::string f = lower(opt("fill"));
                    if (f == "no" || f == "none" || f == "false" || f == "0") fill = false;
                    else if (const auto v = numbers(f); v.size() == 1 && v[0] > 0) fillDeg = v[0];
                }
                if (fill) {
                    const double len = picks.back().at - picks.front().at;
                    picks = fillStations(picks, [&](double a) {
                        std::vector<std::vector<ON_3dPoint>> one;
                        std::string n2, w2;
                        if (!cageTableFromLines(lines, {a}, spec.axis, one, n2, w2) || one.empty()) return std::vector<ON_3dPoint>();
                        return one.front();
                    }, fillDeg, len / 24, 64);
                    pickNotes += "; " + std::to_string(int(picks.size()) - turnCount) + " fill station(s) between them by the angle rule (about " + num(fillDeg) +
                                 " deg a gap, at most " + num(len / 24) + " long)";
                }
                std::string list;
                for (size_t i = 0; i < picks.size(); ++i) {
                    lineAt.push_back(picks[i].at);
                    char b[48];
                    std::snprintf(b, sizeof b, "s%d at %.0f: ", int(i), picks[i].at);
                    list += (list.empty() ? "" : "; ") + std::string(b) + picks[i].why;
                }
                lineNotes += "stations from the reference's outline (" + pickNotes + "): " + list + ". ";
            } else {
                const auto v = numbers(st);
                if (v.size() == 1) lineAt = cageStationsAlong(lines, spec.axis, int(std::lround(v[0])));
                else lineAt = v;
            }
            std::sort(lineAt.begin(), lineAt.end());
            if (!cageTableFromLines(lines, lineAt, spec.axis, spec.stations, lineNotes, why)) return refuse("SectionCage: " + why + ".");
            spec.flat = true;
        }
        // Card CAGE4: the table read off the reference itself (FromRef=id,id,...): its sections sliced at the stations (arches
        // and gaps filled between the good slices along the length), its corner lines found, each section resampled by
        // curvature, support pairs at the turns.
        bool fromRef = false;
        if (has("fromref")) {
            std::vector<ObjectId> refIds;
            for (const std::string& w : splitWords(opt("fromref"), ',')) {
                std::string t = w;
                if (!t.empty() && t[0] == '#') t = t.substr(1);
                if (t.empty() || !std::all_of(t.begin(), t.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }) || !ctx.doc.find(ObjectId(std::atoll(t.c_str()))))
                    return refuse("SectionCage: FromRef= takes the reference's meshes by id (FromRef=12,13: its body, without separate wheels); \"" + w + "\" is not one.");
                refIds.push_back(ObjectId(std::atoll(t.c_str())));
            }
            RefCageOptions ro;
            if (has("stations")) {
                const std::string st = lower(opt("stations"));
                if (st.rfind("auto", 0) == 0) {
                    const size_t colon = st.find(':');
                    if (colon != std::string::npos) {
                        const auto v = numbers(st.substr(colon + 1));
                        if (v.size() != 1 || v[0] < 3) return refuse("SectionCage: Stations=auto:N takes the most turn stations (3 or more).");
                        ro.maxTurnStations = int(std::lround(v[0]));
                    }
                } else {
                    const auto v = numbers(st);
                    if (v.size() < 2) return refuse("SectionCage: with FromRef, Stations= is auto (auto:N) or the places along the axis (two or more).");
                    ro.autoStations = false, ro.stations = v;
                    std::sort(ro.stations.begin(), ro.stations.end());
                }
            }
            if (has("fill")) {
                const std::string f = lower(opt("fill"));
                if (f == "no" || f == "none" || f == "false" || f == "0") ro.fill = false;
                else if (const auto v = numbers(f); v.size() == 1 && v[0] > 0) ro.fillDeg = v[0];
            }
            if (spec.autoPointsDeg > 0) ro.spanDeg = spec.autoPointsDeg, ro.maxSpan = spec.autoPointsSpan;
            if (has("support") && spec.support < 0) ro.support = false;
            if (!has("support")) spec.support = 0;  // every crease added later gets its pair too
            if (has("closebottom")) ro.read.closeBottom = isYes(opt("closebottom")), spec.closeBottom = false;
            ro.read.axis = spec.axis;
            std::vector<std::string> whys;
            std::string refNotes;
            const bool hadCreases = has("crease");
            const auto userCreases = spec.creases;
            if (!cageFromReference(triSoupOf(ctx.doc, refIds, 60000), ro, spec, whys, refNotes, why)) return refuse("SectionCage: FromRef: " + why + ".");
            if (hadCreases) spec.creases.insert(spec.creases.end(), userCreases.begin(), userCreases.end());
            spec.autoPointsDeg = 0, spec.autoPointsSpan = 0;
            std::string list;
            for (size_t i = 0; i < whys.size() && i < spec.stations.size(); ++i) {
                char b[48];
                std::snprintf(b, sizeof b, "s%d at %.0f: ", int(i), spec.stations[i].empty() ? 0.0 : spec.stations[i].front()[spec.axis]);
                std::string w = whys[i];
                if (w.rfind("fill", 0) == 0) w = w.substr(0, w.find(" ("));
                list += (list.empty() ? "" : "; ") + std::string(b) + w;
            }
            lineNotes += "FromRef: " + refNotes + "Stations: " + list + ". ";
            fromRef = true;
        }
        // Card CAGE4: Points=auto: each section resampled by curvature (the table then holds the result, so edits work on it).
        bool autoApplied = false;
        if (spec.autoPointsDeg > 0 && !spec.stations.empty()) {
            std::string an;
            if (!cageAutoPoints(spec, spec.autoPointsDeg, spec.autoPointsSpan, an, why)) return refuse("SectionCage: " + why + ".");
            lineNotes += an;
            autoApplied = true;
        }
        // Curves: the selected ones as the stations (when no table came).
        bool fromSections = false;
        if (spec.stations.empty()) {
            std::vector<std::pair<double, ObjectId>> found;
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id); o && o->geometry && ON_Curve::Cast(o->geometry.get())) {
                    const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
                    ON_BoundingBox b = c->BoundingBox();
                    found.emplace_back(b.Center()[spec.axis], id);
                }
            std::stable_sort(found.begin(), found.end());
            for (const auto& [at, id] : found) curves.push_back(id);
            if (curves.size() < 2)
                return refuse("SectionCage: give the table (Table=at:across,up;across,up/at:... a half section from the centre line round, the same count at each "
                              "station; or Data= / File= JSON), lengthwise lines (Lines=id,id,... Stations=N), or select two or more section curves. describe_command "
                              "SectionCage shows an example.");
            const int count = spec.points;
            for (ObjectId id : curves) {
                const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(id)->geometry.get());
                spec.stations.push_back(cageSectionFromCurve(*c, count, spec.axis, spec.closedLoops, spec.stations.empty() ? nullptr : &spec.stations.front()));
            }
            spec.flat = false;
            fromSections = true;
        }
        // Card CAGE2 (2): points moved on the cage itself (Move, the gumball, a fit) read back into the table first.
        std::string absorbed, outsideNote;
        if (old && old->geometry && ON_SubD::Cast(old->geometry.get())) {
            const ON_SubD* sd = (old->modifiers && old->modifiers->base) ? ON_SubD::Cast(old->modifiers->base.get()) : ON_SubD::Cast(old->geometry.get());
            CageSpec kept;
            std::string w2;
            if (sd && parseCageWords(userText(*old, kSpecKey), kept, w2)) {
                const SubDNet now = subdNet(*sd);
                CageSpec trial = kept;
                int moved = 0, outside = 0;
                if (has("absorb") && isYes(opt("absorb"))) {
                    if (!cageAbsorb(trial, now, w2, &moved, &outside)) return refuse("SectionCage: Absorb: " + w2 + ".");
                    spec.stations = trial.stations;
                    spec.flat = trial.flat;
                    spec.resample = false, spec.points = 0;
                    absorbed = std::to_string(moved) + " moved table point(s) folded back into the table";
                    if (outside) absorbed += "; " + std::to_string(outside) + " moved point(s) are not the table's (the caps' rows and grids, recess floors, support loops) and go back to where the table puts them (shape those with Bulge, Round, Plan, Drop and the openings' options)";
                } else if (cageAbsorb(trial, now, w2, &moved, &outside) && (moved || outside)) {
                    outsideNote = std::to_string(moved + outside) + " control point(s) had been moved on the cage itself, outside its table; this re-make put them back. "
                                  "Undo, then SectionCage Id=" + std::to_string(editId) + " Absorb=Yes folds them into the table first (or edit stations and named lines "
                                  "instead of single points).";
                }
            }
        }
        // One station edited.
        std::string edited;
        const int A = spec.axis, C = cageAcross(A), U = cageUp(A);
        auto moveBy = [&](ON_3dPoint& p, const std::vector<double>& v, double w) {
            if (v.size() == 3) {
                p += w * ON_3dVector(v[0], v[1], v[2]);
                if (!spec.closedLoops && std::abs(p[C] - w * v[size_t(C)]) < 1e-9) p[C] = 0;  // the plane's points stay on it
                return;
            }
            p[U] += w * v[1];
            if (spec.closedLoops) p[C] += w * v[0];
            else if (std::abs(p[C]) > 1e-9) p[C] += w * v[0] * (p[C] < 0 ? -1 : 1);  // a half section: away from the plane
        };
        if (has("loop")) {
            // Card CAGE2 (2): a named line moved as one, fading over Falloff= stations (or points, for a ring) beyond it.
            const std::string name = opt("loop");
            const CageCrease* c = nullptr;
            for (const auto& k : spec.creases)
                if (lower(k.name) == lower(name)) c = &k;
            if (!c) {
                std::string names;
                for (const auto& k : spec.creases) names += (names.empty() ? "" : ", ") + k.name;
                return refuse("SectionCage: no named line " + name + (names.empty() ? " (it has none: name lines with Crease=)" : " (its lines: " + names + ")") + ".");
            }
            if (!has("move")) return refuse("SectionCage: Loop= needs Move=across,up (or x,y,z).");
            const auto v = numbers(opt("move"));
            if (v.size() != 2 && v.size() != 3) return refuse("SectionCage: Move=across,up (or x,y,z).");
            const int n = int(spec.stations.size()), m = int(spec.stations[0].size());
            const int fall = has("falloff") ? std::max(0, std::atoi(opt("falloff").c_str())) : 1;
            auto fade = [&](int d) { return d <= 0 ? 1.0 : d > fall ? 0.0 : 0.5 * (1 + std::cos(ON_PI * d / (fall + 1))); };
            int count = 0;
            if (!c->station) {
                const int j = c->index;
                if (j < 0 || j >= m) return refuse("SectionCage: line " + name + " is at point " + std::to_string(j) + ", not in the sections.");
                int a = c->from < 0 ? 0 : c->from, b = c->to < 0 ? n - 1 : c->to;
                if (has("station")) a = b = std::atoi(opt("station").c_str());  // one place along it, fading both ways
                for (int i = 0; i < n; ++i) {
                    const int d = i < a ? a - i : i > b ? i - b : 0;
                    const double w = fade(d);
                    if (w <= 0) continue;
                    if (int(spec.stations[size_t(i)].size()) <= j) continue;
                    moveBy(spec.stations[size_t(i)][size_t(j)], v, w);
                    ++count;
                }
            } else {
                const int i = c->index;
                if (i < 0 || i >= n) return refuse("SectionCage: ring " + name + " is at station " + std::to_string(i) + ", not in the table.");
                const int a = c->from < 0 ? 0 : c->from, b = c->to < 0 ? m - 1 : c->to;
                for (int t = 0; t < n; ++t) {
                    const double w = fade(std::abs(t - i));
                    if (w <= 0) continue;
                    for (int j = a; j <= b && j < int(spec.stations[size_t(t)].size()); ++j) moveBy(spec.stations[size_t(t)][size_t(j)], v, w), ++count;
                }
            }
            edited = "line " + name + " moved by " + opt("move") + " (" + std::to_string(count) + " table points, fading over " + std::to_string(fall) + " beyond it)";
        } else if (has("station")) {
            const int i = std::atoi(opt("station").c_str());
            if (i < 0 || i >= int(spec.stations.size())) return refuse("SectionCage: no station " + opt("station") + " (0.." + std::to_string(spec.stations.size() - 1) + ").");
            auto& st = spec.stations[size_t(i)];
            if (has("point")) {
                // Card CAGE2 (2): one point of the station (its mirror image follows).
                const int j = std::atoi(opt("point").c_str());
                if (j < 0 || j >= int(st.size())) return refuse("SectionCage: station " + opt("station") + " has points 0.." + std::to_string(st.size() - 1) + ".");
                if (!has("move")) return refuse("SectionCage: Station= Point= needs Move=across,up (or x,y,z).");
                const auto v = numbers(opt("move"));
                if (v.size() != 2 && v.size() != 3) return refuse("SectionCage: Move=across,up (or x,y,z).");
                moveBy(st[size_t(j)], v, 1.0);
                edited = " point " + opt("point") + " moved by " + opt("move");
            } else if (has("rotate")) {
                // Card GENERAL: a closed section turned in its plane about its centre (a twist), the stations within
                // Falloff= on either side turned less and less (cosine), so a twist can be set or changed in one edit.
                if (!spec.closedLoops) return refuse("SectionCage: Rotate= turns a whole closed section (Closed=Yes); a half section stays on its mirror plane.");
                const auto v = numbers(opt("rotate"));
                if (v.size() != 1) return refuse("SectionCage: Rotate=DEGREES turns station " + opt("station") + " about its centre (anticlockwise looking down the axis).");
                const int fall = has("falloff") ? std::max(0, std::atoi(opt("falloff").c_str())) : 0;
                const int n2 = int(spec.stations.size());
                for (int t = std::max(0, i - fall); t <= std::min(n2 - 1, i + fall); ++t) {
                    const int dd = std::abs(t - i);
                    const double w = dd == 0 ? 1.0 : 0.5 * (1 + std::cos(ON_PI * dd / (fall + 1)));
                    auto& s2 = spec.stations[size_t(t)];
                    if (s2.empty()) continue;
                    ON_3dPoint c(0, 0, 0);
                    for (const auto& q : s2) c += q;
                    c /= double(s2.size());
                    ON_3dVector ax(0, 0, 0);
                    ax[A] = 1;
                    ON_Xform rot;
                    rot.Rotation(v[0] * w * ON_PI / 180, ax, c);
                    for (auto& q : s2) q = rot * q;
                }
                edited = " turned " + opt("rotate") + " degrees" + (fall ? " (fading over " + std::to_string(fall) + " stations each side)" : std::string());
            } else {
                if (has("points")) {
                    std::vector<std::vector<ON_3dPoint>> t;
                    bool flat = true;
                    const double at = st.empty() ? 0 : st.front()[A];
                    if (!parseCageTable(num(at) + ":" + opt("points"), A, t, flat, why) || t.size() != 1) return refuse("SectionCage: Points= " + why + ".");
                    st = t.front();
                    edited += " its points given";
                }
                if (has("at")) {
                    const auto v = numbers(opt("at"));
                    if (v.size() != 1) return refuse("SectionCage: At= is the station's place along the axis.");
                    const double d = v[0] - (st.empty() ? 0 : st.front()[A]);
                    for (auto& p : st) p[A] += d;
                    edited += " moved to " + num(v[0]);
                }
                if (has("scale")) {
                    const auto v = numbers(opt("scale"));
                    if (v.empty() || v.size() > 2) return refuse("SectionCage: Scale=across,up (or one number for both).");
                    const double sa = v[0], su = v.size() == 2 ? v[1] : v[0];
                    double bottom = 1e300;
                    for (const auto& p : st) bottom = std::min(bottom, p[U]);
                    for (auto& p : st) p[C] *= sa, p[U] = bottom + (p[U] - bottom) * su;
                    edited += " scaled " + num(sa) + " across, " + num(su) + " up (from its lowest point)";
                }
                if (has("move")) {
                    const auto v = numbers(opt("move"));
                    if (v.size() != 2 && v.size() != 3) return refuse("SectionCage: Move=across,up (or x,y,z).");
                    for (auto& p : st) {
                        if (v.size() == 2) p[U] += v[1], p[C] += (spec.closedLoops ? v[0] : 0);
                        else p += ON_3dVector(v[0], v[1], v[2]);
                    }
                    if (v.size() == 2 && !spec.closedLoops && v[0] != 0) {
                        // A half section moved across: its points off the plane only (the seam stays on it).
                        for (size_t j = 0; j < st.size(); ++j)
                            if (std::abs(st[j][C]) > 1e-9) st[j][C] += v[0] * (st[j][C] < 0 ? -1 : 1);
                    }
                    edited += " moved by " + opt("move");
                }
            }
            if (edited.empty()) return refuse("SectionCage: Station= needs Point= with Move=, or At=, Points=, Move=, Scale= or Rotate=.");
            edited = "station " + opt("station") + edited;
        } else if (has("point") || has("move") || has("scale")) {
            return refuse("SectionCage: Move= / Scale= / Point= edit a station (Station=K) or a named line (Loop=NAME).");
        }
        cageResolveHeights(spec, lineNotes);  // card CAGE4: Crease=NAME@up=Z kept as the point it found
        CageResult r = sectionCage(spec);
        if (!r.subd) return refuse("SectionCage: " + r.why + ".");
        // In place (Id=) or new.
        ObjectId id = editId;
        if (old) {
            if (old->modifiers && old->modifiers->base) {
                auto n = editedCopy(*old->modifiers, 0);
                n->base = std::shared_ptr<const ON_Geometry>(r.subd->Duplicate());
                n->cache.assign(n->layers.size(), {});
                if (!applyStack(ctx.doc, id, n, &why)) return refuse("SectionCage: " + why + ".");
            } else if (!ctx.doc.replace(id, *r.subd)) {
                return refuse("SectionCage: the cage could not be replaced.");
            }
        } else {
            id = ctx.doc.add(*r.subd);
            if (!id) return refuse("SectionCage: the cage could not be added.");
            ctx.doc.setObjectName(id, has("name") ? opt("name") : std::string("Section cage"));
        }
        ctx.doc.setObjectUserStrings(id, cageTexts(ctx.doc.find(id), spec, r));
        HistoryRecord rec;
        const bool fromLines = has("lines") && !autoApplied;  // card CAGE4: Points=auto makes the table its own
        if (has("lines") && autoApplied) lineNotes += "(Points=auto: the table is now its own; the cage no longer follows the lines.) ";
        (void)fromRef;
        std::vector<ObjectId> parents = curves;
        cageToRecord(spec, rec, fromSections || fromLines);
        rec.values["sample_points"] = spec.points;
        if (fromLines) {
            // Card CAGE2 (6): made again from the lines (and the caps' edge curves) when one changes.
            rec.values["from_curves"] = 0;
            rec.values["from_lines"] = double(curves.size());
            for (size_t k = 0; k < lineAt.size(); ++k) rec.values["line_at." + std::to_string(k)] = lineAt[k];
            rec.values["line_stations"] = double(lineAt.size());
            for (int e = 0; e < 2; ++e)
                if (edgeCurves[size_t(e)]) rec.values[e ? "end_edge_curve" : "start_edge_curve"] = 1, parents.push_back(edgeCurves[size_t(e)]);
        }
        recordHistory(ctx.doc, {id}, parents, rec, true);
        ctx.doc.setSelection({id});
        // The line that makes it again, whatever form the data came in. An edit of a made cage is written as the edit
        // (card CAGE2): replayed after a generator's re-run, it changes the new table the same way instead of putting the
        // old one back.
        const bool onlyEdit = old && jsonText.empty() && !has("table") && !has("lines") && !has("fromref") && !autoApplied;
        if (onlyEdit) {
            std::string line = "SectionCage Id=" + std::to_string(editId);
            for (const auto& [k, v] : m_opt)
                if (lower(k) != "id") line += " " + k + "=" + v;
            setActionLine(line);
        } else {
            setActionLine("SectionCage " + (editId ? "Id=" + std::to_string(editId) + " " : std::string()) + cageSpecWords(spec));
        }
        std::string msg = "SectionCage: " + std::string(old ? "object " + std::to_string(id) + " made again" + (edited.empty() ? "" : " (" + edited + ")")
                                                            : "a SubD cage, object " + std::to_string(id)) +
                          ": " + cageSummary(r) + ".";
        if (!absorbed.empty()) msg += " " + absorbed + ".";
        if (!outsideNote.empty()) msg += " " + outsideNote;
        if (!lineNotes.empty()) msg += " " + lineNotes;
        if (fromLines) msg += " Made from " + std::to_string(curves.size()) + " lines at " + std::to_string(lineAt.size()) + " stations: edit a line (its control points) and the cage follows.";
        if (!r.notes.empty()) msg += " " + r.notes;
        if (!r.loops.empty())
            msg += " Each named loop is a FormHandle set (FormHandle Name=NAME Move=...) and its edges are in the user text cage.loop.NAME (list_edges numbers).";
        msg += " Next: FitBase Target=REF KeepCreases=Yes KeepMirror=Yes, then check checks=[\"base_surface\"] ids=[" + std::to_string(id) +
               "]. Adjust in the table, not point by point: SectionCage Id=" + std::to_string(id) +
               " Station=N Move=across,up (Point=P for one point; At=, Points=, Scale=) or Loop=NAME Move=across,up (Falloff=N); points moved on the cage itself "
               "fold back with Absorb=Yes" +
               (fromSections || fromLines ? "; or move the curves: the cage follows them (history)" : "") + ".";
        if (old && outsideNote.empty() && absorbed.empty()) msg += " (A fit done on the old cage is gone: run FitBase again.)";
        return done(msg);
    }
};

// The history: made again from its record (and the curves, when it was made from curves).
std::vector<std::unique_ptr<ON_Geometry>> cageAgain(const HistoryRecord& rec, const std::vector<const ON_Geometry*>& parents, double, std::string& why)
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    CageSpec spec;
    if (!cageFromRecord(rec, spec, why)) return out;
    if (const int nl = int(rec.value("from_lines", 0)); nl > 0) {
        // Card CAGE2 (6): the lines (then the caps' edge curves) as the parents, in order.
        std::vector<const ON_Curve*> lines;
        for (int k = 0; k < nl; ++k) {
            const ON_Curve* c = size_t(k) < parents.size() && parents[size_t(k)] ? ON_Curve::Cast(parents[size_t(k)]) : nullptr;
            if (!c) {
                why = "a line is gone";
                return out;
            }
            lines.push_back(c);
        }
        size_t next = size_t(nl);
        for (int e = 0; e < 2; ++e)
            if (rec.value(e ? "end_edge_curve" : "start_edge_curve", 0) != 0 && next < parents.size()) {
                if (const ON_Curve* c = parents[next] ? ON_Curve::Cast(parents[next]) : nullptr) spec.caps[e].edge = cageEdgePoints(*c);
                ++next;
            }
        std::vector<double> at;
        for (int k = 0; k < int(rec.value("line_stations", 0)); ++k) at.push_back(rec.value("line_at." + std::to_string(k), 0));
        std::string notes;
        if (!cageTableFromLines(lines, at, spec.axis, spec.stations, notes, why)) return out;
    } else if (rec.value("from_curves", 0) != 0) {
        spec.stations.clear();
        for (const ON_Geometry* g : parents) {
            const ON_Curve* c = g ? ON_Curve::Cast(g) : nullptr;
            if (!c) {
                why = "a section curve is gone";
                return out;
            }
            spec.stations.push_back(cageSectionFromCurve(*c, int(rec.value("sample_points", 0)), spec.axis, spec.closedLoops,
                                                         spec.stations.empty() ? nullptr : &spec.stations.front()));
        }
        std::stable_sort(spec.stations.begin(), spec.stations.end(), [&](const auto& a, const auto& b) {
            ON_BoundingBox x, y;
            for (const auto& p : a) x.Set(p, x.IsValid());
            for (const auto& p : b) y.Set(p, y.IsValid());
            return x.Center()[spec.axis] < y.Center()[spec.axis];
        });
    }
    CageResult r = sectionCage(spec);
    if (!r.subd) {
        why = r.why;
        return out;
    }
    out.push_back(std::move(r.subd));
    return out;
}

// ---------------------------------------------------------------- MeshFromData

class MeshFromDataCommand : public OptionsCommand {
public:
    const char* name() const override { return "MeshFromData"; }

protected:
    Prompt prompt() const override
    {
        Prompt p;
        p.text = "Mesh or SubD from its points and faces (Vertices=x,y,z;... Faces=0,1,2,3;... SubD=Yes Creases=a-b;... Corners=i;...). Press Enter to make it";
        p.enterAfterOptions = true;
        for (const char* o : {"Vertices", "Faces", "SubD", "Creases", "Corners"}) p.options.push_back({o, opt(o)});
        return p;
    }
    Step run(CommandContext& ctx) override
    {
        SubDNet net;
        for (const std::string& v : splitOn(opt("vertices"), ';')) {
            const auto x = numbers(v);
            if (x.size() != 3) return refuse("MeshFromData: \"" + v + "\" is not a point x,y,z.");
            net.pts.emplace_back(x[0], x[1], x[2]);
        }
        for (const std::string& f : splitOn(opt("faces"), ';')) {
            std::vector<int> F;
            for (double x : numbers(f)) {
                if (x < 0 || x >= double(net.pts.size())) return refuse("MeshFromData: face \"" + f + "\" names a point that is not there.");
                F.push_back(int(x));
            }
            if (F.size() < 3) return refuse("MeshFromData: face \"" + f + "\" needs three points or more.");
            net.faces.push_back(std::move(F));
        }
        if (net.pts.empty() || net.faces.empty()) return refuse("MeshFromData: give Vertices=x,y,z;... and Faces=0,1,2;...");
        const std::string s = lower(opt("subd"));
        const bool subd = s == "yes" || s == "true";
        ObjectId id = 0;
        if (subd) {
            for (const std::string& e : splitOn(opt("creases"), ';')) {
                const size_t d = e.find('-');
                if (d == std::string::npos) continue;
                const int a = std::atoi(e.substr(0, d).c_str()), b = std::atoi(e.substr(d + 1).c_str());
                if (net.facesOf(a, b).size() == 2) net.creases.insert(SubDNet::key(a, b));
            }
            for (const std::string& c : splitOn(opt("corners"), ';'))
                if (!c.empty()) net.corners.insert(std::atoi(c.c_str()));
            std::string why;
            auto g = subdOfNet(net, nullptr, &why);
            if (!g) return refuse("MeshFromData: not a SubD (" + why + ").");
            id = ctx.doc.add(*g);
        } else {
            ON_Mesh m;
            for (const auto& p : net.pts) m.m_V.Append(ON_3fPoint(p));
            for (const auto& F : net.faces) {
                if (F.size() > 4) return refuse("MeshFromData: a mesh face has 3 or 4 points (SubD=Yes for more).");
                if (F.size() == 3) m.SetTriangle(m.m_F.Count(), F[0], F[1], F[2]);
                else m.SetQuad(m.m_F.Count(), F[0], F[1], F[2], F[3]);
            }
            m.ComputeVertexNormals();
            id = ctx.doc.add(m);
        }
        if (!id) return refuse("MeshFromData: it could not be added.");
        ctx.doc.setSelection({id});
        return done("MeshFromData: " + std::string(subd ? "a SubD" : "a mesh") + ", object " + std::to_string(id) + ": " + std::to_string(net.pts.size()) +
                    " points, " + std::to_string(net.faces.size()) + " faces.");
    }

private:
    static std::vector<std::string> splitOn(const std::string& s, char sep)
    {
        std::vector<std::string> out;
        std::string cur;
        for (char c : s) {
            if (c == sep) {
                if (!cur.empty()) out.push_back(cur);
                cur.clear();
            } else {
                cur += c;
            }
        }
        if (!cur.empty()) out.push_back(cur);
        return out;
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SectionCage", dn::SectionCageCommand())
DN_COMMAND("MeshFromData", dn::MeshFromDataCommand())
DN_HISTORY("SectionCage", dn::cageAgain)
