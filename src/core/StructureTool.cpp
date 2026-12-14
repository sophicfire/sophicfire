// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52E: MCP's structure tool on the document (core/StructureTool.h).
#include "core/StructureTool.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/StructureDiagram.h"
#include "core/StructureFunicular.h"
#include "core/StructureLayout.h"
#include "core/StructureLayoutDoc.h"
#include "core/StructureQuick.h"
#include "core/arch/Floors.h"

namespace dn::structure {

namespace {

using json::Value;

std::string fmt(const char* f, double a)
{
    char b[128];
    std::snprintf(b, sizeof b, f, a);
    return b;
}

Value strings(const std::vector<std::string>& v)
{
    Value a = Value::array();
    for (const auto& s : v) a.push(Value::string(s));
    return a;
}

Value refJson(const Reference& r)
{
    Value x = Value::object();
    x.set("name", Value::string(r.name));
    x.set("author", Value::string(r.author));
    x.set("year", Value::number(r.year));
    if (!r.note.empty()) x.set("note", Value::string(r.note));
    if (!r.why.empty()) x.set("why", Value::string(r.why));
    if (!r.whyZh.empty()) x.set("why_zh", Value::string(r.whyZh));
    return x;
}

std::string refLine(const Reference& r)
{
    std::string s = r.name + " (" + r.author + ", " + std::to_string(r.year) + ")";
    if (!r.why.empty()) s += ": " + r.why;
    return s;
}

struct Forms {
    std::vector<std::shared_ptr<const ON_Geometry>> geos;
    std::vector<ObjectId> ids;
    double mpu = 1;
    std::string error;
};

Forms formsOf(Document& doc, const std::vector<ObjectId>& given)
{
    Forms f;
    f.mpu = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
    std::vector<ObjectId> ids = given;
    if (ids.empty())
        for (ObjectId id : doc.selected()) ids.push_back(id);
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) {
            f.error = "structure: no object " + std::to_string(id) + ".";
            return f;
        }
        const ON_Geometry* g = o->geometry.get();
        if (!(ON_Brep::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g) || ON_Extrusion::Cast(g) || ON_Surface::Cast(g))) {
            f.error = "structure: object " + std::to_string(id) + " is not a surface, polysurface, SubD or mesh.";
            return f;
        }
        f.geos.push_back(o->geometry);
        f.ids.push_back(id);
    }
    if (f.ids.empty()) f.error = "structure: give ids=[the form's ids] (surfaces, polysurfaces, SubD or meshes) or select the form first.";
    // A form kilometres across is almost always drawn in the wrong units (15000 meant as millimetres in a metre model);
    // laying a grid of metre members over it would take minutes and gigabytes.
    ON_BoundingBox box;
    for (const auto& g : f.geos) g->GetBoundingBox(box, true);
    if (f.error.empty() && box.IsValid()) {
        const double plan = std::max(box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y) * f.mpu;
        if (plan > 2000) {
            char b[240];
            std::snprintf(b, sizeof b, "structure: the form is %.1f km across in this model's units; check the units (get_state) before reading it "
                                       "for a structure.", plan / 1000);
            f.error = b;
        }
    }
    return f;
}

Use useOf(const std::string& u) { return u == "roof" ? Use::Roof : u == "floors" ? Use::Floors : Use::Unknown; }

Request readRequest(const Forms& f, const ToolRequest& rq)
{
    Request r;
    r.forms = f.geos;
    r.groundZ = rq.ground;
    r.supports = rq.supports;
    r.use = useOf(rq.use);
    r.metersPerUnit = f.mpu;
    r.material = rq.material;
    r.count = rq.count;
    r.add = rq.systems;
    return r;
}

FunicularRequest funRequest(const Forms& f, const ToolRequest& rq)
{
    FunicularRequest r;
    r.forms = f.geos;
    r.groundZ = rq.ground;
    r.supports = rq.supports;
    r.metersPerUnit = f.mpu;
    if (rq.density > 0) r.nodes = std::clamp(rq.density, kFunicularNodesMin, kFunicularNodesMax);
    r.mode = rq.mode == "compression" ? FunicularMode::Compression : rq.mode == "tension" ? FunicularMode::Tension : FunicularMode::Auto;
    r.use = useOf(rq.use);
    r.material = rq.material;
    r.count = rq.count;
    r.add = rq.systems;
    return r;
}

std::vector<double> floorsOf(const Document& doc)
{
    std::set<double> z;
    for (const auto& f : arch::floors::floorAreas(doc)) z.insert(f.elevation);
    return {z.begin(), z.end()};
}

LayoutRequest layRequest(Document& doc, const Forms& f, const ToolRequest& rq, const std::string& system, const Result* read, double dev)
{
    LayoutRequest r;
    r.forms = f.geos;
    r.groundZ = rq.ground;
    r.supports = rq.supports;
    r.metersPerUnit = f.mpu;
    r.tolerance = doc.absoluteTolerance();
    r.system = system;
    r.grid = gridNamed(rq.grid.empty() ? "auto" : rq.grid).value_or(Grid::Auto);
    r.spacing = rq.spacing;
    r.material = rq.material;
    r.floors = floorsOf(doc);
    r.storeys = rq.storeys;
    r.direction = rq.direction;
    r.shell = rq.shell;
    r.deviation = dev;
    r.read = read;
    return r;
}

// The candidate of a reading for a system id (nullptr: not ranked).
const Candidate* candidateOf(const Result& r, const std::string& id)
{
    for (const Candidate& c : r.ranked)
        if (c.system && c.system->id == id) return &c;
    return nullptr;
}

Value candidatesJson(const Result& r, bool all)
{
    Value cs = Value::array();
    std::vector<size_t> list = r.shown;
    if (all) {
        list.clear();
        for (size_t i = 0; i < r.ranked.size(); ++i) list.push_back(i);
    }
    int rank = 0;
    for (size_t i : list) {
        const Candidate& c = r.ranked[i];
        Value x = Value::object();
        x.set("rank", Value::number(++rank));
        x.set("system", Value::string(c.system->id));
        x.set("name", Value::string(c.system->name));
        x.set("name_zh", Value::string(c.system->nameZh));
        x.set("family", Value::string(c.system->family));
        x.set("score", Value::number(std::round(c.score)));
        if (c.system->always) x.set("always_listed", Value::boolean(true));
        if (c.added) x.set("added", Value::boolean(true));
        x.set("reasons", strings(c.reasons));
        x.set("risks", strings(c.risks));
        x.set("material", Value::string(c.material));
        x.set("sizes", strings(c.sizes));
        Value refs = Value::array();
        for (size_t k = 0; k < c.system->references.size() && k < 2; ++k) refs.push(refJson(c.system->references[k]));
        x.set("references", refs);
        cs.push(x);
    }
    return cs;
}

// "steel_gridshell ranks above thin_concrete_shell (82 vs 71): ..." for the first two shown.
std::string whyFirst(const Result& r, double deviation)
{
    if (r.shown.size() < 2) return {};
    const Candidate& a = r.ranked[r.shown[0]];
    const Candidate& b = r.ranked[r.shown[1]];
    std::string s = a.system->id + " ranks above " + b.system->id + " (" + fmt("%.0f", a.score) + " vs " + fmt("%.0f", b.score) + ")";
    if (!a.reasons.empty()) s += ": " + a.reasons.front();
    if (!b.risks.empty()) s += "; " + b.system->id + "'s risk: " + b.risks.front();
    if (deviation >= 0) {
        const DeviationLevel l = deviationLevel(deviation);
        s += std::string("; the form is ") + (l == DeviationLevel::Small ? "close to" : l == DeviationLevel::Medium ? "somewhat off" : "far from") +
             " a compression-only shape (p90 " + fmt("%.0f", deviation * 100) + "%)";
        if (l == DeviationLevel::Large) s += ": it bends, so a shell is not honest here: a regular frame + skin, trusses, or a changed form";
    }
    return s + ".";
}

std::string readSummary(const Result& r)
{
    const Features& f = r.f;
    const double m = r.metersPerUnit;
    std::string s = "form: dome " + fmt("%.0f", f.share[0] * 100) + "%, saddle " + fmt("%.0f", f.share[1] * 100) + "%, single curvature " +
                    fmt("%.0f", f.share[2] * 100) + "%, flat " + fmt("%.0f", f.share[3] * 100) + "%; span " + fmt("%.1f", f.span * m) + " m, rise " +
                    fmt("%.1f", f.rise * m) + " m (rise/span " + ratioText(f.riseSpan) + ")";
    if (f.cantilever > 0) s += ", cantilever " + fmt("%.1f", f.cantilever * m) + " m (ratio " + fmt("%.2f", f.cantileverRatio) + ")";
    s += std::string("; supports: ") + supportKey(f.support) + " (" + std::to_string(r.supports.size()) + " group(s))";
    if (f.centralOpening) s += "; a large opening in the middle";
    return s;
}

const System* pickSystem(const Library& lib, const std::string& name)
{
    if (name.empty()) return nullptr;
    if (const System* s = lib.find(name)) return s;
    std::string v = name;
    std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const System& x : lib.systems)
        if (x.id.rfind(v, 0) == 0) return &x;
    return nullptr;
}

}  // namespace

const std::vector<std::string>& structureToolOps()
{
    static const std::vector<std::string> ops = {"systems", "suggest", "funicular", "layout", "compare", "diagram"};
    return ops;
}

Value systemJson(const System& s, bool references)
{
    Value x = Value::object();
    x.set("system", Value::string(s.id));
    x.set("name", Value::string(s.name));
    x.set("name_zh", Value::string(s.nameZh));
    x.set("family", Value::string(s.family));
    x.set("summary", Value::string(s.summary));
    x.set("why", Value::string(s.why));
    if (s.always) x.set("always_listed", Value::boolean(true));
    Value mats = Value::array();
    for (const MaterialRule& m : s.materials) mats.push(Value::string(m.id + (m.isDefault ? " (default)" : "")));
    x.set("materials", mats);
    Value un = Value::array();
    for (const auto& [en, zh] : s.unsuited) un.push(Value::string(en));
    x.set("unsuited", un);
    if (references) {
        Value refs = Value::array();
        for (const Reference& r : s.references) refs.push(refJson(r));
        x.set("references", refs);
    }
    return x;
}

ToolAnswer structureTool(Document& doc, const ToolRequest& rq)
{
    ToolAnswer out;
    const Library& lib = builtInLibrary();
    const auto& ops = structureToolOps();
    if (std::find(ops.begin(), ops.end(), rq.op) == ops.end()) {
        out.error = "structure: op is systems, suggest, funicular, layout, compare or diagram.";
        return out;
    }
    // ---- systems: the library itself
    if (rq.op == "systems") {
        Value list = Value::array();
        std::string text;
        const System* one = pickSystem(lib, rq.system);
        if (!rq.system.empty() && !one) {
            out.error = "structure op=systems: no system '" + rq.system + "' (op=systems lists them).";
            return out;
        }
        for (const System& s : lib.systems) {
            if (one && &s != one) continue;
            list.push(systemJson(s, true));
            text += s.id + ": " + s.name + " [" + s.family + "]" + (s.always ? " (always listed)" : "") + "\n  " + s.summary + "\n  why: " + s.why + "\n";
            for (const Reference& r : s.references) text += "  - " + refLine(r) + "\n";
        }
        out.data = Value::object();
        out.data.set("systems", list);
        out.text = text + "References only (names, years, one line each, our own words); no images or models of these works.";
        out.ok = true;
        return out;
    }
    const Forms f = formsOf(doc, rq.ids);
    if (!f.error.empty()) {
        out.error = f.error;
        return out;
    }
    Value ids = Value::array();
    for (ObjectId id : f.ids) ids.push(Value::number(double(id)));
    out.data = Value::object();
    out.data.set("ids", ids);

    // The reading, ranked with the deviation when asked (every op but systems starts from it).
    FunicularResult fun;
    Result read;
    double dev = -1;
    const bool wantFun = rq.op == "funicular" || rq.op == "diagram" || (rq.deviation && rq.op != "layout") || (rq.op == "layout" && rq.deviation);
    if (wantFun) {
        fun = funicular(funRequest(f, rq), lib);
        if (fun.needSupports) {
            out.needSupports = true;
            out.error = "structure: nothing of the form touches the ground; give supports=[[x,y,z], ...] (model units) or ground=<z>.";
            return out;
        }
        if (fun.ok) {
            read = fun.read;
            dev = fun.p90Share;
        }
    }
    if (!read.ok) {
        read = suggest(readRequest(f, rq), lib);
        if (read.needSupports) {
            out.needSupports = true;
            out.error = "structure: nothing of the form touches the ground; give supports=[[x,y,z], ...] (model units) or ground=<z>.";
            return out;
        }
        if (!read.ok) {
            out.error = read.error.empty() ? "structure: the form could not be read." : read.error;
            return out;
        }
    }
    for (const auto& u : read.unknownAdds) out.text += "note: no system '" + u + "' (op=systems lists them)\n";

    // ---- suggest
    if (rq.op == "suggest") {
        out.text += report(read, false);
        if (const std::string w = whyFirst(read, dev); !w.empty()) out.text += "\nWhy the first: " + w;
        Value j = resultJson(read);
        j.set("candidates", candidatesJson(read, rq.count == 0));
        if (dev >= 0) {
            j.set("deviation_p90_pct", Value::number(std::round(dev * 1000) / 10));
            j.set("deviation_reading", Value::string(deviationLevelKey(deviationLevel(dev))));
        }
        j.set("why_first", Value::string(whyFirst(read, dev)));
        out.data.set("suggest", j);
        out.ok = true;
        return out;
    }
    // ---- funicular
    if (rq.op == "funicular") {
        if (!fun.ok) {
            out.error = fun.error.empty() ? "structure op=funicular: the funicular could not be found." : fun.error;
            return out;
        }
        out.text += funicularReport(fun, false);
        out.data.set("funicular", funicularJson(fun));
        out.data.set("candidates", candidatesJson(fun.read, false));
        out.ok = true;
        return out;
    }
    // ---- layout (drawn) and the diagram (in memory) need one system
    auto firstSystem = [&]() -> std::string {
        if (!rq.system.empty()) {
            const System* s = pickSystem(lib, rq.system);
            return s ? s->id : std::string();
        }
        return read.shown.empty() ? std::string() : read.ranked[read.shown.front()].system->id;
    };
    if (rq.op == "layout") {
        const std::string sys = firstSystem();
        if (sys.empty()) {
            out.error = "structure op=layout: no system '" + rq.system + "' (op=systems lists them).";
            return out;
        }
        LayoutArgs a;
        a.system = sys;
        a.grid = rq.grid.empty() ? "auto" : rq.grid;
        a.spacing = rq.spacing;
        a.material = rq.material;
        a.ground = rq.ground;
        a.supports = rq.supports;
        a.storeys = rq.storeys;
        a.direction = rq.direction;
        a.shell = rq.shell;
        a.solids = rq.solids;
        a.live = rq.live;
        const LayoutRun run = layoutAndBake(doc, f.ids, a, &read, dev);
        if (!run.result.ok) {
            out.error = run.result.error.empty() ? "structure op=layout: the structure could not be laid out." : run.result.error;
            return out;
        }
        out.changed = true;
        const Quick q = quick(run.result);
        out.text += layoutReport(run.result, false) + "\n" + quickReport(q, false) + "\nDrawn on " + run.layer +
                    "::Primary, ::Secondary, ::Supports (the summary dot on ::Marks); it follows the form when the form changes.";
        Value j = layoutJson(run.result);
        j.set("layer", Value::string(run.layer));
        j.set("run", Value::string(run.runId));
        Value made = Value::array();
        for (ObjectId id : run.objects) made.push(Value::number(double(id)));
        j.set("objects", Value::number(double(run.objects.size())));
        out.data.set("layout", j);
        out.data.set("new_ids", made);
        out.ok = true;
        return out;
    }
    if (rq.op == "compare") {
        std::vector<std::string> list = rq.systems;
        if (list.empty())
            for (size_t i : read.shown) list.push_back(read.ranked[i].system->id);
        if (rq.draw) {
            LayoutArgs a;
            a.grid = rq.grid.empty() ? "auto" : rq.grid;
            a.material = rq.material;
            a.ground = rq.ground;
            a.supports = rq.supports;
            a.solids = rq.solids;
            a.live = rq.live;
            const CandidatesRun all = layoutCandidates(doc, f.ids, a, rq.count, rq.deviation);
            if (!all.error.empty()) {
                out.error = all.error;
                return out;
            }
            out.changed = true;
            out.text += compareTable(all.rows, false) + "\nEach system on its own layer Structure layout::<system>, side by side.";
            out.data.set("compare", compareJson(all.rows));
            out.ok = true;
            return out;
        }
        std::vector<CompareRow> rows;
        std::vector<LayoutResult> lays;
        std::vector<Quick> qs;
        lays.reserve(list.size());
        qs.reserve(list.size());
        Value quicks = Value::array();
        Value why = Value::array();
        std::string extra;
        for (const std::string& name : list) {
            const System* s = pickSystem(lib, name);
            if (!s) {
                extra += "note: no system '" + name + "' (op=systems lists them)\n";
                continue;
            }
            lays.push_back(layout(layRequest(doc, f, rq, s->id, &read, dev), lib));
            const LayoutResult& r = lays.back();
            qs.push_back(r.ok ? quick(r) : Quick{});
            const Candidate* c = candidateOf(read, s->id);
            CompareRow row = compareRow(r, c ? c->score : 0);
            row.deviation = dev;
            if (!r.ok) row.name = s->name, row.system = s->id;
            rows.push_back(row);
            Value x = Value::object();
            x.set("system", Value::string(s->id));
            if (r.ok) {
                const Quick q = quick(r);
                x.set("quick", quickJson(q));
                x.set("quick_line", Value::string(quickLine(q, false)));
            }
            if (c) {
                x.set("reasons", strings(c->reasons));
                x.set("risks", strings(c->risks));
            }
            if (!s->references.empty()) x.set("reference", refJson(s->references.front()));
            quicks.push(x);
            std::string line = s->id + ": ";
            if (c && !c->reasons.empty()) line += c->reasons.front();
            if (c && !c->risks.empty()) line += "; risk: " + c->risks.front();
            if (r.ok) line += "; " + quickLine(quick(r), false);
            why.push(Value::string(line));
            extra += "  " + line + "\n";
        }
        if (rows.empty()) {
            out.error = "structure op=compare: none of the systems given is known (op=systems lists them).";
            return out;
        }
        out.text += readSummary(read) + "\n" + compareTable(rows, false) + "\nEach one:\n" + extra;
        if (const std::string w = whyFirst(read, dev); !w.empty()) out.text += "Why the first: " + w + "\n";
        out.text += "Worked out in memory, nothing drawn (draw=true lays them out side by side).\n" + std::string(conceptNote());
        if (rq.picture) {
            StructureDiagramRequest dr;
            dr.forms = f.geos;
            dr.read = &read;
            dr.funicular = fun.ok ? &fun : nullptr;
            dr.kind = "compare";
            dr.metersPerUnit = f.mpu;
            dr.zh = rq.zh;
            dr.flow = false;
            for (size_t i = 0; i < lays.size(); ++i) {
                dr.layouts.push_back(&lays[i]);
                dr.quicks.push_back(lays[i].ok ? &qs[i] : nullptr);
            }
            out.sheet = structureDiagram(dr);
        }
        Value j = compareJson(rows);
        out.data.set("compare", j);
        out.data.set("systems", quicks);
        out.data.set("why", why);
        out.data.set("why_first", Value::string(whyFirst(read, dev)));
        if (dev >= 0) out.data.set("deviation_p90_pct", Value::number(std::round(dev * 1000) / 10));
        out.ok = true;
        return out;
    }
    // ---- diagram
    if (rq.kind == "compare") {
        ToolRequest c = rq;
        c.op = "compare";
        c.picture = true;
        c.draw = false;
        return structureTool(doc, c);
    }
    const std::string sys = firstSystem();
    if (!rq.system.empty() && sys.empty()) {
        out.error = "structure op=diagram: no system '" + rq.system + "' (op=systems lists them).";
        return out;
    }
    const auto& kinds = structureDiagramKinds();
    if (std::find(kinds.begin(), kinds.end(), rq.kind) == kinds.end()) {
        out.error = "structure op=diagram: kind is steps, axon, section, plan, views or compare.";
        return out;
    }
    LayoutResult lay;
    Quick q;
    if (!sys.empty()) {
        lay = layout(layRequest(doc, f, rq, sys, &read, dev), lib);
        if (lay.ok) q = quick(lay);
    }
    StructureDiagramRequest dr;
    dr.forms = f.geos;
    dr.read = &read;
    dr.funicular = fun.ok ? &fun : nullptr;
    dr.layout = lay.ok ? &lay : nullptr;
    dr.quick = lay.ok ? &q : nullptr;
    dr.kind = rq.kind;
    dr.metersPerUnit = f.mpu;
    dr.zh = rq.zh;
    dr.flow = rq.flow;
    dr.card = rq.card;
    StructureDiagramInfo info;
    out.sheet = structureDiagram(dr, &info);
    const auto problems = checkStructureDiagram(*out.sheet);
    char b[400];
    std::snprintf(b, sizeof b,
                  "structure diagram (%s) of %s: %zu tile(s); %d primary and %d secondary members, %d support group(s), %d force line(s) (%d in tension), "
                  "%d deviation mark(s).",
                  rq.kind.c_str(), sys.empty() ? "the form" : sys.c_str(), out.sheet->tiles.size(), info.primary, info.secondary, info.supports,
                  info.flowLines, info.tensionLines, info.marks);
    out.text += b;
    for (const auto& t : out.sheet->tiles)
        if (!t.title.empty()) out.text += "\n  " + t.title + (t.caption.empty() ? "" : ": " + t.caption);
    for (const auto& n : info.notes) out.text += "\nnote: " + n;
    for (const auto& p : problems) out.text += "\ncheck: " + p;
    out.text += "\n" + std::string(conceptNote());
    Value j = Value::object();
    j.set("kind", Value::string(rq.kind));
    j.set("system", Value::string(sys));
    j.set("tiles", Value::number(double(out.sheet->tiles.size())));
    j.set("primary", Value::number(info.primary));
    j.set("secondary", Value::number(info.secondary));
    j.set("force_lines", Value::number(info.flowLines));
    j.set("tension_lines", Value::number(info.tensionLines));
    j.set("marks", Value::number(info.marks));
    j.set("checks", strings(problems));
    out.data.set("diagram", j);
    out.ok = true;
    return out;
}

}  // namespace dn::structure
