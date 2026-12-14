// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66A: the jewelry comparison pictures (JewelryPreviews.h).
#include "core/JewelryPreviews.h"

#include <chrono>
#include <cmath>
#include <cstdio>

#include "core/JewelryFit.h"
#include "core/JewelryMoves.h"
#include "core/JewelryStyleLibrary.h"
#include "core/nodes/Json.h"

namespace dn::jewelry::previews {

const DiagramStyle& tileStyle()
{
    static const DiagramStyle s = [] {
        DiagramStyle d = diagramStyle();
        d.id = "jewelry-tile";
        d.hiddenEdges = "none";   // a ring's band behind its head would fill the tile with dashes
        d.groundPlate = 0;        // a piece stands on nothing
        d.band = 0;               // no text band: names are written by whoever shows the picture
        d.drawNumber = false;     // card 58A: nor its number
        d.tileWidth = 300, d.tileHeight = 300;
        d.marginSide = 10, d.marginTop = 10, d.marginBottom = 10;
        d.drawScale = 0.5;        // fine lines: small parts (beads, claws) stay readable
        d.ruleGhosts = false;
        d.colors["paper"] = DiagramColor::parse("#e9e9e5");  // a pale grey ground: openings read against the white faces
        return d;
    }();
    return s;
}

DiagramRequest requestFor(const Piece& p, bool turned)
{
    DiagramRequest rq;
    rq.style = &tileStyle();
    rq.metersPerUnit = 0.001 / (p.scale > 0 ? p.scale : 1);
    rq.columns = 1;
    rq.clipBelowGround = false;
    rq.materials = true;  // card 66C: a part's finish drawn as a light texture (only parts with a finish have one)
    // From the front, a little to the side and above: the face and its relief both read. A type's second tile from the
    // other side, lower (a ring's profile, an earring's side).
    rq.view.kind = DiagramViewKind::Axon;
    rq.view.from = turned ? ON_3dVector(-1.0, -0.35, 0.55) : ON_3dVector(0.55, -1.0, 1.15);
    DiagramStep step;
    step.legend = false;
    double zmin = 1e300;
    for (const Part& part : p.parts) {
        if (!part.geometry) continue;
        DiagramObject o;
        o.geometry = part.geometry;
        // Card 66C: stones a mid grey of their own hue (a clear step darker than the metal in a greyscale picture), a second
        // metal or a dark finish its tone, a finish its light texture (core/JewelryMoves.h).
        o.role = moves::drawingRole(part, p);
        o.material = moves::drawingMaterial(part);
        step.objects.push_back(std::move(o));
        zmin = std::min(zmin, part.geometry->BoundingBox().m_min.z);
    }
    rq.ground = zmin < 1e299 ? zmin : 0;
    rq.steps = {std::move(step)};
    return rq;
}

Tile makeTile(const std::string& entry, const std::string& piece, bool turned, const std::atomic<bool>* cancel, const Where& where)
{
    Tile t;
    t.piece = piece;
    Json st;
    std::string why;
    if (!styleLibrary().resolve(entry, st, why)) {
        t.why = why;
        return t;
    }
    t.id = st.str("id", "own");
    t.name = dn::style::text(st, "about", "name", t.id);
    t.nameZh = dn::style::text(st, "about", "name_zh");
    const auto t0 = std::chrono::steady_clock::now();
    if (!build(st, piece, t.built, why, where, cancel)) {
        t.why = why;
        return t;
    }
    t.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (cancel && cancel->load()) return t.why = "cancelled", t;
    t.notes = t.built.notes;
    t.fit = fit::fit(t.built, st);
    t.weight = weights(t.built);
    t.request = requestFor(t.built, turned);
    t.ok = true;
    return t;
}

std::vector<Tile> makeSheet(const std::string& entry, const std::atomic<bool>* cancel)
{
    std::vector<Tile> out;
    Json st;
    std::string why;
    if (!styleLibrary().resolve(entry, st, why)) {
        Tile t;
        t.why = why;
        out.push_back(std::move(t));
        return out;
    }
    const std::vector<std::string> pieces = piecesOf(st);
    if (pieces.size() == 1) {
        out.push_back(makeTile(entry, pieces.front(), false, cancel));
        if (cancel && cancel->load()) return out;
        out.push_back(makeTile(entry, pieces.front(), true, cancel));
        return out;
    }
    for (const std::string& p : pieces) {
        if (cancel && cancel->load()) break;
        out.push_back(makeTile(entry, p, false, cancel));
    }
    return out;
}

std::vector<std::string> previewIds() { return styleLibrary().libraryIds(); }  // card 66D: the whole style library

std::string entryHash(const std::string& id, std::string* why)
{
    Json st;
    std::string w;
    if (!styleLibrary().resolve(id, st, w)) {
        if (why) *why = w;
        return {};
    }
    const std::string text = json::write(st);
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : text) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

Meta metaOf(const std::string& id, const std::vector<Tile>& tiles, const std::string& hash)
{
    Meta m;
    m.id = id;
    m.hash = hash;
    m.kind = kindOfEntry(id);
    for (size_t i = 0; i < tiles.size(); ++i) {
        const Tile& t = tiles[i];
        if (m.name.empty()) m.name = t.name, m.nameZh = t.nameZh;
        m.seconds += t.seconds;
        // A type's second tile is the same piece from the other side: counted once.
        bool again = false;
        for (size_t j = 0; j < i; ++j) again = again || tiles[j].piece == t.piece;
        if (again || !t.ok) continue;
        PieceFit f;
        f.piece = t.piece;
        f.passed = t.fit.passed;
        f.total = t.fit.total();
        for (const auto& r : t.fit.rows)
            if (!r.pass) f.misses.push_back(r.measure + ": " + r.miss);
        f.grams = t.weight.grams;
        f.carats = t.weight.carats;
        f.stones = t.weight.gems;
        m.metal = t.weight.metalName;
        m.passed += f.passed;
        m.total += f.total;
        m.pieces.push_back(std::move(f));
    }
    return m;
}

std::string metaJson(const Meta& m)
{
    Json j = Json::object();
    j.set("id", Json::string(m.id));
    j.set("hash", Json::string(m.hash));
    j.set("name", Json::string(m.name));
    j.set("name_zh", Json::string(m.nameZh));
    j.set("kind", Json::string(m.kind));
    j.set("metal", Json::string(m.metal));
    j.set("passed", Json::number(m.passed));
    j.set("total", Json::number(m.total));
    Json ps = Json::array();
    for (const PieceFit& f : m.pieces) {
        Json o = Json::object();
        o.set("piece", Json::string(f.piece));
        o.set("passed", Json::number(f.passed));
        o.set("total", Json::number(f.total));
        Json mi = Json::array();
        for (const auto& s : f.misses) mi.push(Json::string(s));
        o.set("misses", mi);
        o.set("grams", Json::number(std::round(f.grams * 100) / 100));
        o.set("carats", Json::number(std::round(f.carats * 1000) / 1000));
        o.set("stones", Json::number(f.stones));
        ps.push(o);
    }
    j.set("pieces", ps);
    j.set("seconds", Json::number(std::round(m.seconds * 100) / 100));
    return json::write(j, 1) + "\n";
}

bool readMeta(const std::string& text, Meta& out, std::string& why)
{
    const auto j = json::parse(text, &why);
    if (!j || !j->isObject()) {
        if (why.empty()) why = "not a JSON object";
        return false;
    }
    out = Meta{};
    out.id = j->str("id");
    out.hash = j->str("hash");
    out.name = j->str("name");
    out.nameZh = j->str("name_zh");
    out.kind = j->str("kind");
    out.metal = j->str("metal");
    out.passed = int(j->num("passed"));
    out.total = int(j->num("total"));
    if (const Json* a = j->get("pieces"); a && a->isArray())
        for (const Json& o : a->items) {
            PieceFit f;
            f.piece = o.str("piece");
            f.passed = int(o.num("passed"));
            f.total = int(o.num("total"));
            if (const Json* mi = o.get("misses"); mi && mi->isArray())
                for (const Json& s : mi->items) f.misses.push_back(s.s);
            f.grams = o.num("grams");
            f.carats = o.num("carats");
            f.stones = int(o.num("stones"));
            out.pieces.push_back(std::move(f));
        }
    out.seconds = j->num("seconds");
    if (out.id.empty() || out.hash.empty()) return why = "no id or hash", false;
    return true;
}

}  // namespace dn::jewelry::previews
