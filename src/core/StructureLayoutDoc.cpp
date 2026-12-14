// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 52C: StructureLayout in the document: drawing a run, side by side candidates, live redrawing. See
// StructureLayoutDoc.h. Our own code.
#include "core/StructureLayoutDoc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include "core/Annotation.h"
#include "core/DesignOptions.h"  // card 51C
#include "core/StructureFunicular.h"
#include "core/arch/Floors.h"
#include "core/nodes/ModelContent.h"

namespace dn::structure {

namespace {

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}
std::string pointText(const ON_3dPoint& p) { return num(p.x) + "," + num(p.y) + "," + num(p.z); }
std::optional<ON_3dPoint> parsePointText(const std::string& s)
{
    double x = 0, y = 0, z = 0;
    if (std::sscanf(s.c_str(), "%lf,%lf,%lf", &x, &y, &z) == 3) return ON_3dPoint(x, y, z);
    return std::nullopt;
}
std::string uuidText(const ON_UUID& u)
{
    char b[64];
    ON_UuidToString(u, b);
    return b;
}
std::string thousands(double v)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.0f", v);
    std::string s = b, out;
    for (size_t i = 0; i < s.size(); ++i) {
        out += s[i];
        if ((s.size() - 1 - i) % 3 == 0 && i + 1 < s.size()) out += ',';
    }
    return out;
}
std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

std::string formsText(const Document& doc, const std::vector<ObjectId>& forms)
{
    std::string s;
    for (ObjectId id : forms)
        if (const Object* o = doc.find(id)) s += (s.empty() ? "" : ";") + uuidText(o->uuid);
    return s;
}

std::vector<ObjectId> formsOf(const Document& doc, const std::string& text)
{
    std::vector<ObjectId> out;
    std::stringstream ss(text);
    for (std::string item; std::getline(ss, item, ';');) {
        const ON_UUID u = ON_UuidFromString(item.c_str());
        if (u == ON_nil_uuid) continue;
        if (const Object* o = doc.findUuid(u)) out.push_back(o->id);
    }
    return out;
}

const ON_Color kPrimary(34, 36, 40), kSecondary(128, 132, 138), kEdge(92, 96, 102), kSupport(18, 18, 20), kCantilever(232, 71, 43), kBracket(165, 169, 175),
    kShell(222, 218, 210), kFormCopy(232, 234, 237), kInk(23, 25, 28), kPrimarySolid(112, 117, 125), kSecondarySolid(176, 180, 186),
    kSupportSolid(70, 73, 78);

ON_Color colorOf(Role r)
{
    switch (r) {
    case Role::Primary: return kPrimary;
    case Role::Secondary: return kSecondary;
    case Role::Edge: return kEdge;
    case Role::Support: return kSupport;
    case Role::Cantilever: return kCantilever;
    case Role::Bracket: return kBracket;
    }
    return kPrimary;
}

const char* kSub[3] = {"Primary", "Secondary", "Supports"};

void removeKey(Document& doc, const std::string& key, std::string* runId)
{
    std::vector<ObjectId> ids;
    for (const Object& o : doc.objects())
        if (userString(o, "struct.layout.key") == key) {
            ids.push_back(o.id);
            if (runId && runId->empty()) *runId = userString(o, "struct.layout.run");
        }
    for (ObjectId id : ids) doc.remove(id);
}

std::vector<double> floorLevels(const Document& doc)
{
    std::set<double> z;
    for (const auto& f : arch::floors::floorAreas(doc)) z.insert(f.elevation);
    return {z.begin(), z.end()};
}

}  // namespace

// ---------------------------------------------------------------- the options kept

std::string LayoutArgs::toText() const
{
    std::string s = "System=" + system + " Grid=" + grid + " Spacing=" + num(spacing) + " Material=" + (material.empty() ? "default" : material) +
                    " Ground=" + (ground ? num(*ground) : std::string("auto")) + " Storeys=" + std::to_string(storeys) + " Direction=" + direction +
                    " Shell=" + (shell ? "yes" : "no") + " Solids=" + (solids ? "yes" : "no") + " Offset=" + pointText(ON_3dPoint(offset)) +
                    " FormCopy=" + (formCopy ? "yes" : "no") + " Live=" + (live ? "yes" : "no");
    if (!supports.empty()) {
        s += " Supports=";
        for (size_t i = 0; i < supports.size(); ++i) s += (i ? ";" : "") + pointText(supports[i]);
    }
    return s;
}

LayoutArgs LayoutArgs::parse(const std::string& text)
{
    LayoutArgs a;
    std::stringstream ss(text);
    for (std::string item; ss >> item;) {
        const size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = item.substr(0, eq), v = item.substr(eq + 1);
        if (k == "System") a.system = v;
        else if (k == "Grid") a.grid = v;
        else if (k == "Spacing") a.spacing = std::atof(v.c_str());
        else if (k == "Material") a.material = v == "default" ? std::string() : v;
        else if (k == "Ground") {
            if (v != "auto") a.ground = std::atof(v.c_str());
        } else if (k == "Storeys") a.storeys = std::atoi(v.c_str());
        else if (k == "Direction") a.direction = v;
        else if (k == "Shell") a.shell = v == "yes";
        else if (k == "Solids") a.solids = v == "yes";
        else if (k == "Offset") {
            if (const auto p = parsePointText(v)) a.offset = ON_3dVector(p->x, p->y, p->z);
        } else if (k == "FormCopy") a.formCopy = v == "yes";
        else if (k == "Live") a.live = v == "yes";
        else if (k == "Supports") {
            std::stringstream ps(v);
            for (std::string pt; std::getline(ps, pt, ';');)
                if (const auto p = parsePointText(pt)) a.supports.push_back(*p);
        }
    }
    return a;
}

std::string formFingerprint(const Document& doc, const std::vector<ObjectId>& forms)
{
    std::string s;
    for (ObjectId id : forms) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        char b[40];
        std::snprintf(b, sizeof b, "%08x", unsigned(o->geometry->DataCRC(0)));
        s += (s.empty() ? "" : ";") + std::string(b);
    }
    return s;
}

// ---------------------------------------------------------------- one run

LayoutRun layoutAndBake(Document& doc, const std::vector<ObjectId>& forms, const LayoutArgs& args, const Result* read, double deviation)
{
    LayoutRun run;
    LayoutRequest rq;
    for (ObjectId id : forms)
        if (const Object* o = doc.find(id)) rq.forms.push_back(o->geometry);
    if (rq.forms.empty()) {
        run.result.error = "StructureLayout: the form is gone.";
        return run;
    }
    rq.groundZ = args.ground;
    rq.supports = args.supports;
    rq.metersPerUnit = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
    rq.tolerance = doc.absoluteTolerance();
    rq.system = args.system;
    rq.grid = gridNamed(args.grid).value_or(Grid::Auto);
    rq.spacing = args.spacing;
    rq.material = args.material;
    rq.floors = floorLevels(doc);
    rq.storeys = args.storeys;
    rq.direction = args.direction;
    rq.shell = args.shell;
    rq.deviation = deviation;
    rq.read = read;
    run.result = layout(rq);
    LayoutResult& r = run.result;
    if (!r.ok) return run;
    // ---- what it replaces
    const std::string formKey = formsText(doc, forms);
    const std::string key = formKey + "|" + r.system->id + "|" + pointText(ON_3dPoint(args.offset));
    removeKey(doc, key, &run.runId);
    if (run.runId.empty()) {
        ON_UUID u;
        ON_CreateUuid(u);
        run.runId = uuidText(u).substr(0, 8);
    }
    LayoutArgs kept = args;
    kept.system = r.system->id;
    const std::string argsText = kept.toText();
    const std::string fp = formFingerprint(doc, forms);
    const double mpu = r.metersPerUnit;
    run.layer = std::string(kLayoutRoot) + "::" + r.system->name;
    ON_Xform move = ON_Xform::IdentityTransformation;
    const bool moved = args.offset.Length() > 0;
    if (moved) move = ON_Xform::TranslationTransformation(args.offset);
    auto record = [&](ObjectId id, std::vector<std::pair<std::string, std::string>> extra) {
        std::vector<std::pair<std::string, std::string>> s = {{"struct.layout.run", run.runId},       {"struct.layout.key", key},
                                                              {"struct.layout.system", r.system->id}, {"struct.layout.forms", formKey},
                                                              {"struct.layout.form_crc", fp},         {"struct.layout.args", argsText}};
        s.insert(s.end(), extra.begin(), extra.end());
        doc.setObjectUserStrings(id, s);
        run.objects.push_back(id);
    };
    auto layerFor = [&](const std::string& sub, const ON_Color& c) {
        const std::string path = run.layer + "::" + sub;
        const bool fresh = nodes::model::findLayer(doc, path) < 0;
        const int l = nodes::model::ensureLayer(doc, path);
        if (fresh && l >= 0) {
            Layer L = doc.layers()[size_t(l)];
            L.color = c;
            doc.setLayer(l, L);
        }
        return l;
    };
    const int layers[3] = {layerFor(kSub[0], kPrimary), layerFor(kSub[1], kSecondary), layerFor(kSub[2], kSupport)};
    // ---- members as curves
    for (const Member& m : r.members) {
        ON_PolylineCurve c(m.line);
        if (moved) c.Transform(move);
        const ObjectId id = doc.add(c, layers[roleLayer(m.role)]);
        if (!id) continue;
        doc.setObjectColor(id, colorOf(m.role));
        doc.setObjectName(id, m.what);
        char size[48], len[48];
        const Section* s = sectionNamed(m.section);
        if (s && s->shape == "line") std::snprintf(size, sizeof size, "-");
        else if (s && s->shape == "plate") std::snprintf(size, sizeof size, "%.0f x %.0f", m.depth * mpu * 1000, m.width * mpu * 1000);
        else std::snprintf(size, sizeof size, "%.0f", m.depth * mpu * 1000);
        std::snprintf(len, sizeof len, "%.2f", m.line.Length() * mpu);
        record(id, {{"struct.layout.role", roleKey(m.role)},
                    {"struct.layout.what", m.what},
                    {"struct.layout.section", m.section},
                    {"struct.layout.size_mm", size},
                    {"struct.layout.length_m", len}});
    }
    // ---- the members as solids, one mesh a layer
    if (args.solids)
        for (int L = 0; L < 3; ++L) {
            std::vector<Role> roles;
            for (int k = 0; k < 6; ++k)
                if (roleLayer(Role(k)) == L) roles.push_back(Role(k));
            ON_Mesh mesh = memberMesh(r.members, roles);
            if (!mesh.m_F.Count()) continue;
            if (moved) mesh.Transform(move);
            const ObjectId id = doc.add(mesh, layers[L]);
            if (!id) continue;
            // Card 52E (52C's leftover): the solids a mid grey, lighter than the member lines over them, so a grid shell of
            // many members does not read as a black mass; the lines keep the ink.
            doc.setObjectColor(id, L == 0 ? kPrimarySolid : L == 1 ? kSecondarySolid : kSupportSolid);
            doc.setObjectName(id, std::string(kSub[L]) + " members (solid)");
            record(id, {{"struct.layout.role", std::string("solids:") + kSub[L]}});
        }
    // Cantilever members drawn red: their own mesh over the primary one.
    if (args.solids && r.roleCount[int(Role::Cantilever)]) {
        ON_Mesh mesh = memberMesh(r.members, {Role::Cantilever});
        if (mesh.m_F.Count()) {
            if (moved) mesh.Transform(move);
            if (const ObjectId id = doc.add(mesh, layers[0])) {
                doc.setObjectColor(id, kCantilever);
                doc.setObjectName(id, "Cantilever members (solid)");
                record(id, {{"struct.layout.role", "solids:cantilever"}});
            }
        }
    }
    // ---- shells (and a core)
    for (const auto& g : r.shells) {
        std::unique_ptr<ON_Geometry> c(g->Duplicate());
        if (!c) continue;
        if (moved) c->Transform(move);
        const ObjectId id = doc.add(*c, layers[0]);
        if (!id) continue;
        const bool isCore = ON_Mesh::Cast(c.get()) && (r.grid == Grid::CoreTruss || r.grid == Grid::Suspended);
        doc.setObjectColor(id, isCore ? ON_Color(150, 152, 156) : kShell);
        doc.setObjectName(id, isCore ? "core" : "shell");
        char t[32];
        std::snprintf(t, sizeof t, "%.0f", r.shellThickness * mpu * 1000);
        record(id, {{"struct.layout.role", isCore ? "core" : "shell"}, {"struct.layout.shell_mm", isCore ? "" : t}});
    }
    // ---- a copy of the form beside it
    // A frame inside the form would be hidden by a solid copy of it: there the brackets out to the skin show the form.
    const bool inside = r.grid == Grid::Frame || r.grid == Grid::CoreTruss || r.grid == Grid::Suspended;
    if (args.formCopy && moved && !inside) {
        const int l = layerFor("Form", kFormCopy);
        for (ObjectId f : forms) {
            const Object* o = doc.find(f);
            if (!o || !o->geometry) continue;
            std::unique_ptr<ON_Geometry> c(o->geometry->Duplicate());
            if (!c) continue;
            c->Transform(move);
            if (const ObjectId id = doc.add(*c, l)) {
                doc.setObjectColor(id, kFormCopy);
                doc.setObjectName(id, "form (copy)");
                record(id, {{"struct.layout.role", "form"}});
            }
        }
    }
    // ---- marks: the summary dot (the run's numbers), umbilics, where the skin is farthest from the frame
    {
        const int l = layerFor("Marks", kInk);
        ON_BoundingBox box;
        for (const Member& m : r.members) box.Union(m.line.BoundingBox());
        for (const auto& g : r.shells) box.Union(g->BoundingBox());
        ON_3dPoint top(box.Center().x, box.Center().y, box.m_max.z);
        top.z += 0.08 * std::max(r.read.f.size, 1e-9);
        top.Transform(move);
        char line[256];
        // A short label: a dot is drawn at screen size, a long one covers the structure.
        std::string shortName = r.system->name.substr(0, r.system->name.find(" ("));
        if (shortName.size() > 26) {
            shortName = r.system->id;
            std::replace(shortName.begin(), shortName.end(), '_', ' ');
        }
        std::snprintf(line, sizeof line, "%s %s m", shortName.c_str(), thousands(r.totalLength * mpu).c_str());
        if (auto dot = makeDot(top, line)) {
            if (const ObjectId id = doc.add(*dot, l)) {
                doc.setObjectColor(id, kInk);
                char len[32], warp[32], sp[32], dev[32], shell[32];
                std::snprintf(len, sizeof len, "%.1f", r.totalLength * mpu);
                std::snprintf(warp, sizeof warp, "%.0f", r.maxWarp * mpu * 1000);
                std::snprintf(sp, sizeof sp, "%.2f", r.spacing * mpu);
                std::snprintf(dev, sizeof dev, "%.1f", deviation * 100);
                std::snprintf(shell, sizeof shell, "%.0f", r.shellThickness * mpu * 1000);
                std::vector<std::pair<std::string, std::string>> s = {{"struct.layout.role", "summary"},
                                                                      {"struct.layout.name", r.system->name},
                                                                      {"struct.layout.material", r.material},
                                                                      {"struct.layout.grid", gridKey(r.grid)},
                                                                      {"struct.layout.spacing_m", sp},
                                                                      {"struct.layout.total_length_m", len},
                                                                      {"struct.layout.members", std::to_string(r.members.size())},
                                                                      {"struct.layout.nodes", std::to_string(r.nodes.size())},
                                                                      {"struct.layout.panels", std::to_string(r.panels)},
                                                                      {"struct.layout.panels_not_flat", std::to_string(r.nonPlanar)},
                                                                      {"struct.layout.max_warp_mm", warp},
                                                                      {"struct.layout.umbilics", std::to_string(r.umbilics.size())},
                                                                      {"struct.layout.concept", conceptNote()}};
                if (r.shellThickness > 0) s.push_back({"struct.layout.shell_mm", shell});
                if (deviation >= 0) s.push_back({"struct.layout.deviation_pct", dev});
                {  // card 52D: the quick numbers (what to leave, the checks, the panels), for the card and MCP
                    const Quick q = quick(r);
                    s.push_back({"struct.quick", json::write(quickJson(q))});
                    if (const QuickSize* z = q.zone()) s.push_back({"struct.quick.leave_mm", std::to_string(int(std::lround(z->mm)))});
                    s.push_back({"struct.quick.out_of_range", std::to_string(q.failing)});
                }
                if (!r.farthest.empty()) {
                    char far[32];
                    std::snprintf(far, sizeof far, "%.2f", r.farthest.front().distance * mpu);
                    s.push_back({"struct.layout.skin_farthest_m", far});
                }
                record(id, s);
            }
        }
        for (const UmbilicPoint& u : r.umbilics) {
            ON_3dPoint p = u.at;
            p.Transform(move);
            if (auto dot = makeDot(p, "U"))
                if (const ObjectId id = doc.add(*dot, l)) {
                    doc.setObjectColor(id, kCantilever);
                    record(id, {{"struct.layout.role", "umbilic"}});
                }
        }
        for (const auto& f : r.farthest) {
            if (&f != &r.farthest.front()) break;  // the farthest one marked; the others are in the report
            ON_3dPoint p = f.skin;
            p.Transform(move);
            char t[64];
            std::snprintf(t, sizeof t, "%.1f m to frame", f.distance * mpu);
            if (auto dot = makeDot(p, t))
                if (const ObjectId id = doc.add(*dot, l)) {
                    doc.setObjectColor(id, kCantilever);
                    char d[32];
                    std::snprintf(d, sizeof d, "%.2f", f.distance * mpu);
                    record(id, {{"struct.layout.role", "skin_farthest"}, {"struct.layout.distance_m", d}});
                }
        }
    }
    return run;
}

// ---------------------------------------------------------------- candidates side by side

CandidatesRun layoutCandidates(Document& doc, const std::vector<ObjectId>& forms, const LayoutArgs& base, int count, bool deviation,
                               bool asOptions)
{
    CandidatesRun out;
    std::vector<std::shared_ptr<const ON_Geometry>> geos;
    for (ObjectId id : forms)
        if (const Object* o = doc.find(id)) geos.push_back(o->geometry);
    if (geos.empty()) {
        out.error = "StructureLayout: select the form first.";
        return out;
    }
    const double mpu = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
    if (deviation) {
        FunicularRequest fr;
        fr.forms = geos;
        fr.groundZ = base.ground;
        fr.supports = base.supports;
        fr.metersPerUnit = mpu;
        fr.count = count;
        const FunicularResult f = funicular(fr);
        if (f.ok) {
            out.deviation = f.p90Share;
            out.read = f.read;
        }
    }
    if (!out.read.ok) {
        Request sr;
        sr.forms = geos;
        sr.groundZ = base.ground;
        sr.supports = base.supports;
        sr.metersPerUnit = mpu;
        sr.count = count;
        out.read = suggest(sr);
    }
    if (!out.read.ok) {
        out.error = out.read.error;
        return out;
    }
    if (out.read.needSupports) {
        out.needSupports = true;
        out.error = "StructureLayout: nothing touches the ground; pick the support points (Supports=Pick).";
        return out;
    }
    std::vector<size_t> list = out.read.shown;
    if (count == 0) {
        list.clear();
        for (size_t i = 0; i < out.read.ranked.size(); ++i) list.push_back(i);
    }
    ON_BoundingBox box;
    for (const auto& g : geos) box.Union(g->BoundingBox());
    // Card 52E (52C's leftover): far enough apart that the summary labels and the forms do not run into one another.
    const double step = 1.75 * std::max(box.m_max.x - box.m_min.x, 1e-9);
    int k = 0;
    for (size_t i : list) {
        const Candidate& c = out.read.ranked[i];
        LayoutArgs a = base;
        a.system = c.system->id;
        a.offset = asOptions ? ON_3dVector::ZeroVector : ON_3dVector(k * step, 0, 0);
        a.formCopy = !asOptions && k > 0;
        LayoutRun run = layoutAndBake(doc, forms, a, &out.read, out.deviation);
        // Card 51C: an option of the group "Structure" named after the system, the first primary (the others hidden).
        if (asOptions && !run.objects.empty()) {
            options::put(doc, kOptionGroup, c.system->name, run.objects);
            if (k == 0) options::setPrimary(doc, kOptionGroup, c.system->name);
        }
        CompareRow row = compareRow(run.result, c.score);
        if (!run.result.ok) row.name = c.system->name, row.nameZh = c.system->nameZh, row.system = c.system->id;
        row.deviation = out.deviation;
        out.rows.push_back(row);
        out.runs.push_back(std::move(run));
        ++k;
    }
    return out;
}

// ---------------------------------------------------------------- live

std::vector<std::string> staleLayouts(const Document& doc)
{
    std::map<std::string, const Object*> runs;
    for (const Object& o : doc.objects()) {
        const std::string run = userString(o, "struct.layout.run");
        if (!run.empty() && !runs.count(run)) runs[run] = &o;
    }
    std::vector<std::string> out;
    for (const auto& [run, o] : runs) {
        const auto forms = formsOf(doc, userString(*o, "struct.layout.forms"));
        if (forms.empty()) continue;  // the form is gone: left as it is
        if (!LayoutArgs::parse(userString(*o, "struct.layout.args")).live) continue;
        if (formFingerprint(doc, forms) != userString(*o, "struct.layout.form_crc")) out.push_back(run);
    }
    return out;
}

int refreshLayouts(Document& doc, std::string* said)
{
    const auto stale = staleLayouts(doc);
    int n = 0;
    for (const std::string& run : stale) {
        const Object* o = nullptr;
        for (const Object& x : doc.objects())
            if (userString(x, "struct.layout.run") == run) {
                o = &x;
                break;
            }
        if (!o) continue;
        const auto forms = formsOf(doc, userString(*o, "struct.layout.forms"));
        const LayoutArgs args = LayoutArgs::parse(userString(*o, "struct.layout.args"));
        // Card 51C: the run's design option (if any), so the redrawn run stays in it.
        const options::Set opts = options::read(doc);
        const options::Where w = opts.groups.empty() ? options::Where{} : options::whereIs(doc, opts, *o);
        const LayoutRun r = layoutAndBake(doc, forms, args);
        if (!w.shared() && !r.objects.empty())
            options::put(doc, opts.groups[size_t(w.group)].name, opts.groups[size_t(w.group)].options[size_t(w.option)].name, r.objects);
        if (said) {
            if (r.result.ok)
                *said += "Structure redrawn: " + r.result.system->name + " (" + thousands(r.result.totalLength * r.result.metersPerUnit) + " m, " +
                         std::to_string(r.result.nodes.size()) + " nodes).\n";
            else
                *said += "Structure not redrawn: " + r.result.error + "\n";
        }
        if (r.result.ok) ++n;
        else {
            // Not redrawn: the record follows the form anyway, so it is not tried again every second.
            const std::string fp = formFingerprint(doc, forms);
            std::vector<ObjectId> ids;
            for (const Object& x : doc.objects())
                if (userString(x, "struct.layout.run") == run) ids.push_back(x.id);
            for (ObjectId id : ids) {
                auto s = doc.find(id)->userStrings;
                for (auto& [k, v] : s)
                    if (k == "struct.layout.form_crc") v = fp;
                doc.setObjectUserStrings(id, s);
            }
        }
    }
    return n;
}

std::vector<LayoutTotals> layoutTotals(const Document& doc) { return layoutTotals(doc, {}); }

std::vector<LayoutTotals> layoutTotals(const Document& doc, const std::function<bool(const Object&)>& counts)
{
    std::vector<LayoutTotals> out;
    for (const Object& o : doc.objects()) {
        if (userString(o, "struct.layout.role") != "summary") continue;
        if (counts && !counts(o)) continue;  // card 51C: another design option
        LayoutTotals t;
        t.runId = userString(o, "struct.layout.run");
        t.system = userString(o, "struct.layout.system");
        t.name = userString(o, "struct.layout.name");
        if (o.layer >= 0 && o.layer < int(doc.layers().size())) t.layer = doc.layers()[size_t(o.layer)].name;
        t.lengthM = std::atof(userString(o, "struct.layout.total_length_m").c_str());
        t.nodes = std::atoi(userString(o, "struct.layout.nodes").c_str());
        t.panels = std::atoi(userString(o, "struct.layout.panels").c_str());
        t.nonPlanar = std::atoi(userString(o, "struct.layout.panels_not_flat").c_str());
        t.members = std::atoi(userString(o, "struct.layout.members").c_str());
        if (const std::string qt = userString(o, "struct.quick"); !qt.empty())  // card 52D
            if (auto v = json::parse(qt))
                if (auto q = quickFromJson(*v)) {
                    if (const QuickSize* z = q->zone()) t.leaveMm = z->mm;
                    t.outOfRange = q->failing;
                    t.quickLine = quickLine(*q, false);
                    t.quickLineZh = quickLine(*q, true);
                }
        out.push_back(t);
    }
    return out;
}

std::vector<Quick> layoutQuicks(const Document& doc, const std::string& system)
{
    std::vector<Quick> out;
    std::string want = system;
    for (char& c : want) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (const Object& o : doc.objects()) {
        if (userString(o, "struct.layout.role") != "summary") continue;
        const std::string qt = userString(o, "struct.quick");
        if (qt.empty()) continue;
        auto v = json::parse(qt);
        if (!v) continue;
        auto q = quickFromJson(*v);
        if (!q) continue;
        if (!want.empty()) {
            std::string id = q->system, name = q->name;
            for (char& c : id) c = char(std::tolower(static_cast<unsigned char>(c)));
            for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
            if (id != want && name.rfind(want, 0) != 0 && q->nameZh != system) continue;
        }
        out.push_back(std::move(*q));
    }
    return out;
}

}  // namespace dn::structure
