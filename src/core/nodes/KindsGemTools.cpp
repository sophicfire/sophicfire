// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N item 11): gem tools as nodes, category "Jewelry". They work
// on gems (by their GemData) and on any other piece (by its box), so the same node sorts and grades stones on a ring and
// discs or studs on a facade.
//
//   gem.tools     Pieces, Mode, Cut, Min, Max, Amount, Order -> Pieces, Others, Sizes, Report, Count
//   gem.from_srf  Outline, Crown, Pavilion, Table, Girdle, Facets, Material -> Gem, Carats, Volume
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>

#include "core/Document.h"
#include "core/Jewelry.h"
#include "core/MakeTools66n.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace mk = dn::maketools;
constexpr const char* kCat = "Jewelry";

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Gem Tools"), QT_TRANSLATE_NOOP("DNURBS", "Gem From Surface"), QT_TRANSLATE_NOOP("DNURBS", "Pieces"),
    QT_TRANSLATE_NOOP("DNURBS", "Mode"),      QT_TRANSLATE_NOOP("DNURBS", "Min"),              QT_TRANSLATE_NOOP("DNURBS", "Max"),
    QT_TRANSLATE_NOOP("DNURBS", "Amount"),    QT_TRANSLATE_NOOP("DNURBS", "Order"),            QT_TRANSLATE_NOOP("DNURBS", "Others"),
    QT_TRANSLATE_NOOP("DNURBS", "Sizes"),     QT_TRANSLATE_NOOP("DNURBS", "Report"),           QT_TRANSLATE_NOOP("DNURBS", "Count"),
    QT_TRANSLATE_NOOP("DNURBS", "Outline"),   QT_TRANSLATE_NOOP("DNURBS", "Crown"),            QT_TRANSLATE_NOOP("DNURBS", "Pavilion"),
    QT_TRANSLATE_NOOP("DNURBS", "Table"),     QT_TRANSLATE_NOOP("DNURBS", "Girdle"),           QT_TRANSLATE_NOOP("DNURBS", "Facets"),
    QT_TRANSLATE_NOOP("DNURBS", "Material"),
};

std::vector<std::pair<std::string, std::string>> listChoices(std::initializer_list<const char*> words)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const char* w : words) out.push_back({w, w});
    return out;
}

double mmPerUnit(const RunArgs& a) { return ON::UnitScale(a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters, ON::LengthUnitSystem::Millimeters); }

NodeKind gemToolsKind()
{
    NodeKind k = kind("gem.tools", "Gem Tools", kCat);
    k.group = "Gem Tools";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {whole("Pieces", Type::Geometry), in("Mode", Type::Text, text("Sort")), in("Cut", Type::Text, text("All")), in("Min", Type::Number, num(0)),
                in("Max", Type::Number, num(0)),     in("Amount", Type::Number, num(0)), in("Order", Type::Text, text("Size Up"))};
    k.inputs[1].choices = [] { return listChoices({"Pick", "Sort", "Count", "Colour", "Flip", "Raise", "Size", "Beads"}); };
    k.inputs[2].choices = [] {
        std::vector<std::pair<std::string, std::string>> v{{"All", "All"}, {"Piece", "Piece"}};
        for (auto c : dn::allGemCuts()) v.push_back({dn::gemCutName(c), dn::gemCutName(c)});
        return v;
    };
    k.inputs[6].choices = [] { return listChoices({"Size Up", "Size Down", "Along X", "Along Y"}); };
    k.outputs = {out("Pieces", Type::Geometry), out("Others", Type::Geometry), out("Sizes", Type::Number), out("Report", Type::Text), out("Count", Type::Integer)};
    k.outputs[0].list = k.outputs[1].list = k.outputs[2].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::vector<const ON_Geometry*> gs;
        for (const Value& v : a.in[0])
            if (const ON_Geometry* g = geometryOf(v)) gs.push_back(g);
        if (gs.empty()) return error = tr("Pieces: no gems or pieces."), false;
        std::vector<mk::PieceInfo> info;
        for (const ON_Geometry* g : gs) info.push_back(mk::pieceInfo(*g));
        const std::string mode = words(a.in[1]), cut = words(a.in[2]);
        const double lo = number(a.in[3]), hi = number(a.in[4]), amount = number(a.in[5]);
        // which pieces the mode works on: those of the cut and in Min..Max (Max 0: no upper limit)
        std::vector<size_t> on, off;
        for (size_t i = 0; i < gs.size(); ++i) {
            const bool cutOk = cut.empty() || cut == "All" || info[i].cut == cut;
            const bool sizeOk = info[i].size >= lo - 1e-12 && (hi <= 0 || info[i].size <= hi + 1e-12);
            (cutOk && sizeOk ? on : off).push_back(i);
        }
        auto put = [&](size_t port, std::unique_ptr<ON_Geometry> g) {
            if (g) a.out[port].push_back(geometry(std::move(g)));
        };
        auto copy = [](const ON_Geometry* g) { return std::unique_ptr<ON_Geometry>(static_cast<ON_Geometry*>(g->Duplicate())); };
        const std::string order = words(a.in[6]);
        auto sorted = [&](std::vector<size_t> idx) {
            std::stable_sort(idx.begin(), idx.end(), [&](size_t x, size_t y) {
                if (order == "Size Down") return info[x].size > info[y].size;
                if (order == "Along X") return info[x].frame.origin.x < info[y].frame.origin.x;
                if (order == "Along Y") return info[x].frame.origin.y < info[y].frame.origin.y;
                return info[x].size < info[y].size;
            });
            return idx;
        };
        if (mode == "Pick" || mode == "Count") {
            for (size_t i : on) put(0, copy(gs[i]));
            for (size_t i : off) put(1, copy(gs[i]));
        } else if (mode == "Sort") {
            for (size_t i : sorted(on)) put(0, copy(gs[i]));
            for (size_t i : off) put(1, copy(gs[i]));
        } else if (mode == "Colour") {
            double smin = 1e300, smax = -1e300;
            for (size_t i : on) smin = std::min(smin, info[i].size), smax = std::max(smax, info[i].size);
            for (size_t i : on) {
                auto c = copy(gs[i]);
                model::Attrs at = model::attrsOf(*c);
                at.colour = mk::sizeColour(smax > smin ? (info[i].size - smin) / (smax - smin) : 0.5);
                model::putAttrs(*c, at);
                put(0, std::move(c));
            }
            for (size_t i : off) put(1, copy(gs[i]));
        } else if (mode == "Flip" || mode == "Raise" || mode == "Size" || mode == "Beads") {
            for (size_t i : on) {
                if (mode == "Flip") put(0, mk::flipped(*gs[i]));
                else if (mode == "Raise") put(0, mk::raised(*gs[i], amount));
                else if (mode == "Size") {
                    auto r = mk::resized(*gs[i], amount);
                    if (!r) return error = tr("Size: Amount would make a piece vanish."), false;
                    put(0, std::move(r));
                } else if (auto b = mk::bead(*gs[i])) put(0, std::unique_ptr<ON_Geometry>(b.release()));
            }
            for (size_t i : off) put(1, copy(gs[i]));
        } else {
            return error = tr("Mode is Pick, Sort, Count, Colour, Flip, Raise, Size or Beads."), false;
        }
        std::vector<mk::PieceInfo> chosen;
        for (size_t i : (mode == "Sort" ? sorted(on) : on)) {
            chosen.push_back(info[i]);
            a.out[2].push_back(Value::number(info[i].size));
        }
        a.out[3].push_back(Value::text(mk::countText(chosen, mmPerUnit(a))));
        a.out[4].push_back(Value::integer((long long)on.size()));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Gem tools on gems and on any piece (by its box): Pick those of Cut and between Min and Max (Max 0: no limit), Sort them (Order: by size or along x or y), Count them (Report: one line per cut and size), Colour them by size (blue small, red large; the colour is baked), Flip them over, Raise them Amount along their own z, Size them Amount wider (a gem made again with its proportions), or turn them into Beads as wide. The pieces left out come out as Others. Grading stones on a ring and discs on a facade are the same"));
    return k;
}

NodeKind gemFromSrfKind()
{
    NodeKind k = kind("gem.from_srf", "Gem From Surface", kCat);
    k.group = "Gem Tools";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {in("Outline", Type::Geometry),   in("Crown", Type::Number, num(0.15)),  in("Pavilion", Type::Number, num(0.43)), in("Table", Type::Number, num(0.55)),
                in("Girdle", Type::Number, num(0.03)), in("Facets", Type::Integer, integer(24)), in("Material", Type::Text, text("Diamond"))};
    k.outputs = {out("Gem", Type::Geometry), out("Carats", Type::Number), out("Volume", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Outline: a closed planar curve or a flat surface."), false;
        std::unique_ptr<ON_Curve> loop;
        if (const auto* c = ON_Curve::Cast(g)) loop.reset(c->DuplicateCurve());
        else {
            std::unique_ptr<ON_Brep> b;
            if (const auto* br = ON_Brep::Cast(g)) b = std::make_unique<ON_Brep>(*br);
            else if (const auto* s = ON_Surface::Cast(g)) b.reset(s->BrepForm());
            if (b && b->m_F.Count() > 0 && b->m_F[0].OuterLoop()) {
                const ON_BrepLoop* l = b->m_F[0].OuterLoop();
                ON_SimpleArray<const ON_Curve*> in;
                for (int ti = 0; ti < l->TrimCount(); ++ti)
                    if (const ON_BrepTrim* t = l->Trim(ti); t && t->Edge()) in.Append(t->Edge());
                ON_SimpleArray<ON_Curve*> joined;
                ON_JoinCurves(in, joined, std::max(1e-6, tolerance(a.ctx)), false);
                if (joined.Count() > 0) loop.reset(joined[0]);
                for (int i = 1; i < joined.Count(); ++i) delete joined[i];
            }
        }
        if (!loop) return error = tr("Outline: a closed planar curve or a flat surface."), false;
        const double tol = tolerance(a.ctx);
        auto r = mk::gemFromOutline(*loop, number(a.in[1]), number(a.in[2]), number(a.in[3]), number(a.in[4]), int(integerOf(a.in[5])), tol);
        if (!r.brep) return error = r.why, false;
        const double mm = mmPerUnit(a), mm3 = r.volume * mm * mm * mm;
        const Density* d = findDensity(gemMaterials(), words(a.in[6]));
        const double density = d ? d->density : 3.52;
        a.out[0].push_back(geometry(std::unique_ptr<ON_Geometry>(r.brep.release())));
        a.out[1].push_back(Value::number(mm3 / 1000.0 * density / 0.2));
        a.out[2].push_back(Value::number(r.volume));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A fancy stone on any closed outline (Gem From Surface): a closed planar curve, or a flat surface's edge, walked round in Facets points; a girdle Girdle high, a table Table of the outline set Crown above, a pavilion to a culet Pavilion below (each a share of the outline's width). Carats by Material's density (millimetre weights whatever the model's unit). At a building's size the same rule gives a faceted crystal roof on a plan"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] { return std::vector<NodeKind>{gemToolsKind(), gemFromSrfKind()}; });

}  // namespace
}  // namespace dn::nodes::kindlib
