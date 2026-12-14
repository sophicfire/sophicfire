// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49F: the style comparison sheet (StyleSheet.h).
#include "core/arch/StyleSheet.h"
#include "core/nodes/MassGroup.h"  // card 65F

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <cctype>
#include <sstream>

#include <opennurbs.h>

#include "core/Document.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchTypology.h"
#include "core/arch/MassFlow.h"
#include "core/UrbanPlan.h"
#include "core/nodes/Attributes.h"  // card 74C5
#include "core/nodes/Evaluator.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/NodeGraph.h"

namespace dn::arch::style {

namespace {

std::string upper(std::string s)
{
    for (char& c : s)
        if (static_cast<unsigned char>(c) < 128) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string beforeBracket(const std::string& s)
{
    size_t p = std::string::npos;
    for (const char* b : {" (", "(", "（"}) p = std::min(p, s.find(b));
    std::string out = p == std::string::npos ? s : s.substr(0, p);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// "modernist+chinese-courtyard:0.3": the base and what is mixed into it.
bool styleOfToken(const std::string& token, Json& out, std::string& why)
{
    if (!token.empty() && token[0] == '{') return resolve(token, out, why);  // card 65F: a composed style (the window's)
    std::vector<std::string> parts;
    std::string cur;
    for (char c : token) {
        if (c == '+') parts.push_back(cur), cur.clear();
        else cur += c;
    }
    parts.push_back(cur);
    if (!resolve(parts.front(), out, why)) return false;
    if (parts.size() == 1) return true;
    std::string mixText;
    for (size_t i = 1; i < parts.size(); ++i) mixText += (i > 1 ? "," : "") + parts[i];
    Mix m;
    Json mixed;
    if (!readMix(mixText, m, why) || !mix(out, m, mixed, why)) return false;
    out = mixed;
    return true;
}

// A tile's title (the style's names, cut to fit) and caption (when and where).
void titleTile(const Json& style, DiagramStep& step)
{
    const std::string en = beforeBracket(text(style, "about", "name", style.str("id"))), zh = beforeBracket(text(style, "about", "name_zh"));
    // A tile's title fits its width (about 33 cells, a Chinese character two): an English name cut at its comma,
    // then the Chinese left out.
    auto cells = [](const std::string& s) {
        size_t n = 0;
        for (size_t i = 0; i < s.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(s[i]);
            if ((c & 0xC0) == 0x80) continue;
            n += c >= 0xE0 ? 2 : 1;
        }
        return n;
    };
    std::string e = en, z = zh == en ? std::string() : zh;
    if (cells(e) + 2 + cells(z) > 33 && e.find(',') != std::string::npos) e = e.substr(0, e.find(','));
    if (cells(e) + 2 + cells(z) > 33) z.clear();
    step.title = upper(e) + (z.empty() ? std::string() : "  " + z);
    // a short caption (a tile's text band is narrow): when and where
    const std::string period = text(style, "about", "period"), region = text(style, "about", "region");
    step.caption = period + (period.empty() || region.empty() ? "" : " · ") + region;
    if (step.caption.size() > 44) step.caption = period.size() <= 44 ? period : std::string();
}

// Card 59D: a style's mass itself on each of the masses: its 59A ops and its massing.form (MassForm.h, MassFlow.h),
// each piece tinted by the style's materials (walls, glass; a pixel cell its own colour; crumpled panels shaded by kind).
bool massTile(const Json& style, const std::vector<std::shared_ptr<const ON_Geometry>>& masses, const Document* model, DiagramStep& step,
              long long& faces, std::string& why)
{
    const double m = model ? ON::UnitScale(ON::LengthUnitSystem::Meters, model->units()) : 1000;
    const double tol = model ? model->absoluteTolerance() : 0.001 * m;
    building::Rules r;
    toRules(style, r, [](const std::string&) { return false; });
    auto hex = [](const std::string& key, const Json& st, const char* fallback) {
        unsigned char c[3];
        if (!materialColour(st, key, c)) return std::string(fallback);
        char b[16];
        std::snprintf(b, sizeof b, "#%02x%02x%02x", c[0], c[1], c[2]);
        return std::string(b);
    };
    const std::string wall = hex("wall", style, "#f2f2f0"), glass = hex("glass", style, "#5a6a74");
    const std::string metal = hex("metal", style, wall.c_str()), core = hex("core", style, "#9a978f");
    auto shade = [](const std::string& h, double f) {
        const DiagramColor c = DiagramColor::parse(h);
        char b[16];
        std::snprintf(b, sizeof b, "#%02x%02x%02x", int(std::clamp(c.r * f, 0.0, 255.0)), int(std::clamp(c.g * f, 0.0, 255.0)), int(std::clamp(c.b * f, 0.0, 255.0)));
        return std::string(b);
    };
    const double storeyH = number(style, "proportion", "typical_height", 3.3) * m;
    for (const auto& g : masses) {
        if (!g) continue;
        dn::arch::mass::Request rq;
        std::string w;
        if (!dn::arch::mass::planFromGeometry(*g, tol, rq, w)) return why = w, false;
        rq.m = m, rq.tol = tol;
        rq.storeyHeight = storeyH;
        rq.storeys = std::max(1, int(std::lround(rq.height / storeyH)));
        for (const auto& op : r.massing)
            if (dn::arch::mass::isFormOp(op.op)) rq.ops.push_back(op);
        rq.form = r.form;
        const dn::arch::mass::Form f = dn::arch::mass::makeForm(rq);
        if (!f.ok) return why = "its mass: " + f.why, false;
        // Card 59D2: a curved form's lines weighted (silhouette heavy, folds and edges lighter, seams faint); a box
        // style's drawn as before.
        const std::string fk = r.form.kind;
        const bool curved = !fk.empty() && fk != "none";
        // Pieces of one kind and colour drawn as one object (thin panels one by one would each read as a flat tint
        // without an outline).
        std::map<std::string, std::shared_ptr<ON_Brep>> merged;
        std::map<std::string, std::shared_ptr<ON_Mesh>> sheets;  // panels: as a mesh (open planar breps are drawn as flat tints on top)
        std::vector<std::string> order;
        for (const auto& p : f.pieces) {
            if (!p.shown || !p.brep) continue;
            std::string c = wall;
            if (p.colour != ON_Color::UnsetColor) {
                char b[16];
                std::snprintf(b, sizeof b, "#%02x%02x%02x", p.colour.Red(), p.colour.Green(), p.colour.Blue());
                c = b;
            } else if (p.kind == "glass" || p.kind == "window") {
                c = glass;
            } else if (p.kind == "panel") {
                c = shade(metal, p.label == "fold" ? 0.8 : p.label == "bendable" ? 0.92 : 1.04);
            } else if (p.kind == "roof") {
                c = hex("roof", style, wall.c_str());
            } else if (p.kind == "skin") {
                c = wall;
            } else if (p.kind == "mass" && r.form.kind == "capsules") {
                c = core;
            } else if (p.kind == "mass" && r.form.kind == "cluster") {
                c = metal;  // card 59D2: the cluster's volumes are their metal skin
            }
            const std::string key = p.kind + "|" + c;
            faces += p.brep->m_F.Count();
            if (p.kind == "panel") {
                auto& mm = sheets[key];
                if (!mm) mm = std::make_shared<ON_Mesh>(), order.push_back(key);
                for (int fi = 0; fi < p.brep->m_F.Count(); ++fi) {
                    const ON_BrepLoop* lp = p.brep->m_F[fi].OuterLoop();
                    if (!lp) continue;
                    std::vector<ON_3dPoint> poly;
                    for (int ti = 0; ti < lp->TrimCount(); ++ti) {
                        const ON_BrepTrim* t = lp->Trim(ti);
                        if (t && t->Edge()) poly.push_back(p.brep->m_V[t->m_vi[0]].point);
                    }
                    if (poly.size() < 3) continue;
                    const int v0 = mm->m_V.Count();
                    for (const auto& q : poly) mm->m_V.Append(ON_3fPoint(q));
                    for (size_t k = 1; k + 1 < poly.size(); ++k) {
                        ON_MeshFace mf;
                        mf.vi[0] = v0, mf.vi[1] = v0 + int(k), mf.vi[2] = mf.vi[3] = v0 + int(k + 1);
                        mm->m_F.Append(mf);
                    }
                }
                continue;
            }
            auto& b = merged[key];
            if (!b) b = std::make_shared<ON_Brep>(), order.push_back(key);
            b->Append(*p.brep);
        }
        for (const std::string& key : order) {
            DiagramObject d;
            if (sheets.count(key)) {
                sheets[key]->ComputeVertexNormals();
                d.geometry = sheets[key];
            } else {
                d.geometry = merged[key];
            }
            d.role = "tint:" + key.substr(key.find('|') + 1);
            d.layer = key.substr(0, key.find('|'));
            if (curved) d.outline = "weighted";
            step.objects.push_back(std::move(d));
        }
        // A smooth form reads as a building by its storeys: a thin band round it at each floor (as the floor slabs' edges
        // would show), so its flow and turn are seen in a line drawing. Card 59D2: not on a sweep or a cluster (one
        // continuous skin, its folds the lines); on a peak they are its strata.
        if (fk == "flow" || fk == "ruled" || fk == "blob" || fk == "peak") {
            // A closed mesh a band (its rings' quads), not a brep: a brep band's flat faces with hundreds of points were
            // ear-clipped for seconds in the drawing.
            auto bands = std::make_shared<ON_Mesh>();
            const double d = 0.22 * m, bh = 0.45 * m;
            for (size_t k = 1; k + 1 < f.levels.size(); ++k) {
                const double z = rq.z0 + f.levels[k];
                dn::urban::Region sec;
                if (!f.planAt(z, sec) || sec.outer.size() < 8) continue;
                building::Ring ring;
                for (size_t i = 0, step = std::max<size_t>(1, (sec.outer.size() + 159) / 160); i < sec.outer.size(); i += step) ring.push_back(sec.outer[i]);
                if (urban::signedArea(ring) < 0) std::reverse(ring.begin(), ring.end());
                const int n = int(ring.size());
                if (n < 8) continue;
                // Four rings of points: outer bottom, outer top, inner top, inner bottom.
                const int v0 = bands->m_V.Count();
                for (int r4 = 0; r4 < 4; ++r4)
                    for (int i = 0; i < n; ++i) {
                        ON_2dVector t = ring[size_t((i + 1) % n)] - ring[size_t((i + n - 1) % n)];
                        if (!t.Unitize()) t = ON_2dVector(1, 0);
                        const ON_2dVector out(t.y, -t.x);
                        const ON_2dPoint p = ring[size_t(i)] + out * (r4 < 2 ? d : -d);
                        bands->m_V.Append(ON_3fPoint(ON_3dPoint(p.x, p.y, z + (r4 == 1 || r4 == 2 ? bh / 2 : -bh / 2))));
                    }
                for (int r4 = 0; r4 < 4; ++r4)
                    for (int i = 0; i < n; ++i) {
                        const int a = v0 + r4 * n + i, b = v0 + r4 * n + (i + 1) % n;
                        const int c = v0 + ((r4 + 1) % 4) * n + (i + 1) % n, e = v0 + ((r4 + 1) % 4) * n + i;
                        ON_MeshFace mf;
                        mf.vi[0] = a, mf.vi[1] = b, mf.vi[2] = c, mf.vi[3] = e;
                        bands->m_F.Append(mf);
                    }
                faces += 4;
            }
            if (bands->m_F.Count()) {
                bands->ComputeVertexNormals();
                DiagramObject d2;
                d2.geometry = bands;
                d2.role = "tint:" + hex("slab", style, wall.c_str());
                d2.layer = "bands";
                d2.outline = "weighted";
                step.objects.push_back(std::move(d2));
            }
        }
        for (const auto& l : f.lines) {
            ON_Polyline pl;
            for (const auto& q : l) pl.Append(q);
            DiagramObject d;
            d.geometry = std::make_shared<ON_PolylineCurve>(pl);
            d.role = "contour";
            step.objects.push_back(std::move(d));
        }
    }
    if (step.objects.empty()) return why = "nothing made", false;
    step.legend = false;
    return true;
}

}  // namespace

const DiagramStyle& sheetDiagramStyle()
{
    static const DiagramStyle s = [] {
        DiagramStyle d = diagramStyle();
        d.hiddenEdges = "none";  // a building's slabs and cores behind its walls would fill the tile with dashes
        return d;
    }();
    return s;
}

std::vector<std::string> defaultSheetStyles(double heightMetres)
{
    if (heightMetres > 20) return {"classical", "modernist", "brutalism", "chinese-courtyard"};
    return {"classical", "modernist", "chinese-courtyard", "huizhou"};
}

bool styleSheet(const std::vector<std::shared_ptr<const ON_Geometry>>& masses, const std::vector<std::string>& styles, const Document* model,
                SheetResult& out, std::string& why, const std::string& detail, const std::string& typologyMode)
{
    out = SheetResult{};
    if (masses.empty()) return why = "no masses (closed solids) to build", false;
    if (styles.empty()) return why = "no styles named", false;
    if (styles.size() > 8) return why = "at most 8 styles on one sheet (" + std::to_string(styles.size()) + " named)", false;
    for (const std::string& token : styles) {
        Json style;
        std::string w;
        if (!styleOfToken(token, style, w)) {
            out.notes.push_back(token + ": " + w);
            continue;
        }
        if (detail == "mass") {
            // Card 59D: the style's mass itself (its 59A ops and its massing.form), coloured by its materials.
            DiagramStep step;
            std::string w;
            if (!massTile(style, masses, model, step, out.faces, w)) {
                out.notes.push_back(token + ": " + w);
                continue;
            }
            titleTile(style, step);
            out.steps.push_back(std::move(step));
            out.styles.push_back(style.str("id", token));
            fit::Building fb;  // card 65A: the masses only (no building made)
            fb.masses = masses;
            fb.metre = model ? ON::UnitScale(ON::LengthUnitSystem::Meters, model->units()) : 1000;
            fb.tol = model ? model->absoluteTolerance() : 0.001 * fb.metre;
            out.buildings.push_back(std::move(fb));
            continue;
        }
        // Card 65C: Regroup lays the masses out by the style's type (a style with no typology keeps them).
        std::vector<std::shared_ptr<const ON_Geometry>> onMasses = masses;
        std::vector<int> groups;          // card 65F: a layout of separate halls is one building
        std::vector<std::string> roles;
        bool regrouped = false;
        if (typologyMode == "regroup") {
            const double um = model ? ON::UnitScale(ON::LengthUnitSystem::Meters, model->units()) : 1000;
            const double tl = model ? model->absoluteTolerance() : 0.001 * um;
            if (typology::read(style).has) {
                typology::Regrouped rg = typology::regroup(style, masses, um, tl);
                if (!rg.ok) {
                    out.notes.push_back(token + ": " + rg.why);
                    continue;
                }
                onMasses.assign(rg.masses.begin(), rg.masses.end());
                groups = rg.groups, roles = rg.roles;
                style = rg.style;
                regrouped = true;
                out.notes.push_back(token + ": regrouped: " + rg.said);
            } else {
                out.notes.push_back(token + ": no typology layer; the masses kept");
            }
        }
        nodes::Graph g;
        const nodes::NodeId id = g.add("arch.building");
        const nodes::Data in = nodes::groupedMasses(onMasses, groups, roles);
        g.setValue(id, "Masses", in);
        g.setValue(id, "Style", {nodes::Value::text(json::write(style))});
        g.setValue(id, "Unit Plans", {nodes::Value::text("off")});
        g.setValue(id, "Detail", {nodes::Value::text(detail == "full" ? "full" : "simple")});
        nodes::EvalContext ec;
        ec.model = model;
        nodes::Evaluator ev(g);
        ev.runAll(ec);
        const nodes::NodeState* state = g.state(id);
        const nodes::NodeKind* k = g.kindOf(id);
        if (!state || !k || !state->error.empty()) {
            out.notes.push_back(token + ": " + (state ? state->error : std::string("not made")));
            continue;
        }
        DiagramStep step;
        titleTile(style, step);
        // Card 59D2: a building on a curved form drawn with weighted lines too (its outline heavy, its slab and wall
        // edges lighter), so the form reads through its storeys.
        building::Rules fr;
        toRules(style, fr, [](const std::string&) { return false; });
        const bool curved = !fr.form.kind.empty() && fr.form.kind != "none";
        fit::Building fb;  // card 65A: the building's parts, for check style_fit
        fb.masses = onMasses;
        fb.metre = model ? ON::UnitScale(ON::LengthUnitSystem::Meters, model->units()) : 1000;
        fb.tol = model ? model->absoluteTolerance() : 0.001 * fb.metre;
        for (const char* o : {"Slabs", "Walls", "Glass", "Frames", "Balconies", "Canopies", "Roof", "Site"}) {  // card 74C4: the site elements drawn too
            const int oi = k->outputIndex(o);
            if (oi < 0 || size_t(oi) >= state->outputs.size()) continue;
            for (const nodes::Value& v : state->outputs[size_t(oi)])
                if (const auto* geo = v.asGeometry(); geo && *geo) {
                    DiagramObject d;
                    d.geometry = *geo;
                    d.layer = o;
                    if (curved) d.outline = "weighted-fine";
                    // Card 65D: walls, roofs and glass carry their material (Building Rules' user text), hatched on the
                    // drawing; slabs, frames and the small parts stay plain.
                    if (!std::strcmp(o, "Walls") || !std::strcmp(o, "Roof") || !std::strcmp(o, "Glass") || !std::strcmp(o, "Site"))
                        if (const auto ut = nodes::model::attrsOf(**geo).userText)
                            for (const auto& [k, v] : *ut)
                                if (k == kDiagramMaterialKey) d.material = v;
                    if (const ON_Brep* b = ON_Brep::Cast(geo->get())) out.faces += b->m_F.Count();
                    step.objects.push_back(std::move(d));
                    fit::Part fp;
                    fp.geometry = *geo;
                    fp.part = fit::partOfLayer(o);
                    // card 74C5: the piece's kind and storey (the measures read by kind: lantern_count, kind_count ...)
                    if (const auto attrs = nodes::attr::attributesOf(v)) {
                        const nodes::attr::Column* c = attrs->find("kind");
                        if (c && c->domain == nodes::attr::Domain::Detail && c->size() == 1 && c->type == nodes::attr::AType::Text) fp.kind = c->txt[0];
                        c = attrs->find("storey");
                        if (c && c->domain == nodes::attr::Domain::Detail && c->size() == 1) fp.storey = int(c->numberAt(0));
                    }
                    fb.parts.push_back(std::move(fp));
                }
        }
        for (const std::string& w : state->warnings) out.notes.push_back(token + ": " + w);
        if (regrouped && !step.objects.empty())
            for (const auto& m : masses) {  // the masses it was laid out on, dashed (the grammar's "previous step")
                DiagramObject d;
                d.geometry = m;
                d.role = "previous";
                d.layer = "original";
                step.objects.push_back(std::move(d));
            }
        if (step.objects.empty()) {
            out.notes.push_back(token + ": nothing made");
            continue;
        }
        step.legend = false;
        out.steps.push_back(std::move(step));
        out.styles.push_back(style.str("id", token));
        out.buildings.push_back(std::move(fb));
    }
    if (out.steps.empty()) return why = out.notes.empty() ? std::string("nothing made") : out.notes.front(), false;
    return true;
}

}  // namespace dn::arch::style
