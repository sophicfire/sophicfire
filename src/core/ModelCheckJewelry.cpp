// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E (docs/commands/batch66_jewelry_language.md, "66E"): check jewelry_ready on a document's objects, taken as one
// piece (core/JewelryFit.h fromDocument reads its gems and the roles JewelryStyle and JewelryPiece wrote; a ring made by
// hand has its band found from its shape). One row a finding, each with its part's object id and where.
#include <cmath>

#include "core/Document.h"
#include "core/JewelryFit.h"
#include "core/JewelryReady.h"
#include "core/ModelCheck.h"

namespace dn {

std::vector<CheckRow> jewelryReadyChecks(const Document& doc, const CheckRequest& req, const std::vector<const Object*>& objs, std::string& error)
{
    std::vector<CheckRow> rows;
    std::vector<const Object*> solids;
    for (const Object* o : objs) {
        if (!o || !o->geometry) continue;
        const ON_Geometry* g = o->geometry.get();
        if (ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g)) solids.push_back(o);
    }
    if (solids.empty()) {
        error = "jewelry_ready: no solids among the objects (a piece's gems and metal parts)";
        return rows;
    }
    jewelry::Piece p = jewelry::fit::fromDocument(doc, solids);
    jewelry::ready::findBand(p);
    jewelry::ready::Options o;
    o.process = req.process;
    std::vector<ObjectId> ids;
    for (const Object* s : solids) {
        o.partNames.push_back("#" + std::to_string(s->id) + (s->name.empty() ? std::string() : " " + s->name));
        ids.push_back(s->id);
    }
    jewelry::ready::Report r;
    std::string why;
    if (!jewelry::ready::check(p, o, r, why)) {
        error = "jewelry_ready: " + why + ".";
        return rows;
    }
    for (const auto& it : r.items) {
        Info x = Info::mapOf();
        x.set("check", Info::of("jewelry_ready"));
        x.set("item", Info::of(it.check));
        x.set("level", Info::of(it.level));
        if (it.partIndex >= 0 && size_t(it.partIndex) < ids.size()) x.set("id", Info::of(double(ids[size_t(it.partIndex)])));
        if (!it.part.empty()) x.set("part", Info::of(it.part));
        if (std::isfinite(it.value)) x.set("value", Info::of(it.value)), x.set("unit", Info::of(it.unit));
        if (std::isfinite(it.limit)) x.set("limit", Info::of(it.limit));
        if (std::isfinite(it.by)) x.set("by", Info::of(it.by));
        if (it.hasAt) x.set("at", Info::of(it.at));
        x.set("summary", Info::of(it.text));
        rows.push_back({std::move(x), it.level != "fail", "jewelry_ready " + it.check + ": " + it.text});
    }
    // The piece as a whole: the process, the verdict, weight, carats and the sprues.
    Info all = Info::mapOf();
    all.set("check", Info::of("jewelry_ready"));
    all.set("item", Info::of("piece"));
    all.set("process", Info::of(r.standard.id));
    all.set("fabrication", Info::of(r.fabrication));  // card 66G
    all.set("ready", Info::of(r.ready()));
    all.set("fails", Info::of(double(r.fails)));
    all.set("warnings", Info::of(double(r.warns)));
    all.set("grams", Info::of(r.grams));
    all.set("carats", Info::of(r.carats));
    Info sp = Info::listOf({});
    for (const auto& s : r.sprues) {
        Info q = Info::mapOf();
        q.set("at", Info::of(s.at));
        q.set("out", Info::of(s.out));
        q.set("diameter", Info::of(s.diameter));
        q.set("part", Info::of(s.part));
        sp.list.push_back(std::move(q));
    }
    all.set("sprues", std::move(sp));
    all.set("summary", Info::of(r.summary()));
    rows.push_back({std::move(all), r.ready(), "jewelry_ready: " + r.summary()});
    return rows;
}

}  // namespace dn
