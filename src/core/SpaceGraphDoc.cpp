// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72F: the space graph of what is in the document (SpaceGraph.h, graphOf): card 35C's rooms, card 45C's buildings
// (BuildingFromMass runs made again in memory, or baked Building Rules pieces), or masses.
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/ArchRecognize.h"
#include "core/ArchSemantics.h"
#include "core/Document.h"
#include "core/SpaceGraph.h"
#include "core/arch/ArchObject.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/MassBuilding.h"
#include "core/nodes/Attributes.h"

namespace dn::space {

namespace {

namespace at = dn::nodes::attr;
namespace bld = dn::arch::building;

SpaceSource& source()
{
    static SpaceSource s;
    return s;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool shown(const Document& doc, const Object& o)
{
    if (o.hidden || !o.geometry) return false;
    const auto& L = doc.layers();
    return o.layer < 0 || o.layer >= int(L.size()) || L[size_t(o.layer)].visible;
}

bool hasUserString(const Object& o, const std::string& prefix)
{
    for (const auto& [k, v] : o.userStrings)
        if (k.rfind(prefix, 0) == 0) return true;
    return false;
}

std::string textOf(const at::AttrPtr& a, const char* name)
{
    if (!a) return {};
    const at::Column* c = a->find(name);
    if (!c || c->size() == 0) return {};
    if (c->type == at::AType::Text) return c->txt[0];
    if (c->type == at::AType::Integer) return std::to_string(c->ints[0]);
    if (c->type == at::AType::Number) return std::to_string(c->num[0]);
    return {};
}

// Adds b's cells and openings after a's (the openings' cells moved on).
void append(std::vector<CellIn>& cells, std::vector<OpeningIn>& openings, std::vector<CellIn>&& more, std::vector<OpeningIn>&& moreOpenings)
{
    const int off = int(cells.size());
    for (OpeningIn& o : moreOpenings) {
        if (o.a >= 0) o.a += off;
        if (o.b >= 0) o.b += off;
        openings.push_back(o);
    }
    for (CellIn& c : more) cells.push_back(std::move(c));
}

// ---- card 35C's rooms
bool fromRooms(const Document& doc, const DocOptions& o, std::vector<CellIn>& cells, std::vector<OpeningIn>& openings, std::vector<std::string>& notes)
{
    arch::RecognizeOptions ro;
    const arch::BuildingModel m = arch::recognize(doc, ro);
    if (m.rooms.empty()) return false;
    std::set<ObjectId> want(o.ids.begin(), o.ids.end());
    bool anyGiven = false;
    for (const arch::Room& r : m.rooms) anyGiven = anyGiven || want.count(r.id);
    std::map<ObjectId, int> index;
    for (const arch::Room& r : m.rooms) {
        if (anyGiven && !want.count(r.id)) continue;
        CellIn c;
        c.name = r.label.empty() ? r.name : r.label;
        c.kind = "room";
        if (const Object* obj = doc.find(r.id))
            if (auto d = arch::dataOf(*obj)) c.function = d->params.str("use");
        Region g;
        if (r.plan.size() >= 3) g.outer = r.plan;
        else g.outer = {Pt(r.box.m_min.x, r.box.m_min.y), Pt(r.box.m_max.x, r.box.m_min.y), Pt(r.box.m_max.x, r.box.m_max.y), Pt(r.box.m_min.x, r.box.m_max.y)};
        c.plan = {g};
        c.z0 = r.box.m_min.z, c.z1 = r.box.m_max.z;
        c.level = r.level;
        c.area = r.area;
        c.source = r.id;
        index[r.id] = int(cells.size());
        cells.push_back(std::move(c));
    }
    auto cellOf = [&](const std::vector<ObjectId>& side) {
        for (ObjectId id : side)
            if (index.count(id)) return index[id];
        return -1;
    };
    for (const arch::Opening& op : m.openings) {
        const int lo = cellOf(op.low), hi = cellOf(op.high);
        if (lo < 0 && hi < 0) continue;
        if ((lo < 0 && !op.low.empty()) || (hi < 0 && !op.high.empty())) continue;  // to a room left out
        OpeningIn x;
        x.kind = op.door ? OpeningKind::Door : OpeningKind::Window;
        x.at = ON_3dPoint(op.centre.x, op.centre.y, op.centre.z - 0.5 * op.height);
        x.width = op.width, x.height = op.height;
        x.a = lo >= 0 ? lo : hi;
        x.b = lo >= 0 ? hi : -1;
        x.source = op.object ? op.object : op.wall;
        openings.push_back(x);
    }
    for (const arch::StairLink& s : arch::stairLinks(m)) {
        if (!index.count(s.from) || !index.count(s.to)) continue;
        OpeningIn x;
        x.kind = OpeningKind::Stair;
        x.a = index[s.from], x.b = index[s.to];
        x.at = s.foot, x.to = s.top, x.walk = s.walk;
        x.source = s.stair;
        openings.push_back(x);
    }
    for (const std::string& n : m.notes) notes.push_back(n);
    return true;
}

// ---- card 45C's buildings
bool fromRules(const Document& doc, const DocOptions& o, std::vector<CellIn>& cells, std::vector<OpeningIn>& openings, std::vector<std::string>& notes)
{
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    bool any = false;
    // BuildingFromMass runs: their flats and floors are not baked, so each is made again in memory.
    std::set<ObjectId> taken;
    for (const auto& R : arch::massbuilding::remake(doc, o.ids)) {
        std::vector<PieceIn> pieces;
        for (const bld::Piece& p : R.building->pieces) {
            if (!p.brep) continue;
            PieceIn x;
            x.part = bld::partName(p.part), x.kind = p.kind, x.storey = p.storey, x.function = p.function, x.unit = p.unit, x.geometry = p.brep.get();
            pieces.push_back(x);
        }
        std::vector<CellIn> cs;
        std::vector<OpeningIn> os;
        fromPieces(pieces, M, R.wall, cs, os, notes);
        if (cs.empty()) continue;
        if (any) {
            const std::string tag = "B" + (R.run.size() > 4 ? R.run.substr(0, 4) : R.run) + " ";
            for (CellIn& c : cs) c.name = tag + c.name;
        }
        append(cells, openings, std::move(cs), std::move(os));
        for (ObjectId id : R.pieces) taken.insert(id);
        any = true;
    }
    // Baked Building Rules pieces (their attributes say part, storey, function, unit), building by building.
    std::map<long long, std::vector<PieceIn>> byBuilding;
    std::vector<at::AttrPtr> keep;
    const std::set<ObjectId> want(o.ids.begin(), o.ids.end());
    for (const Object& obj : doc.objects()) {
        if (taken.count(obj.id) || !obj.geometry) continue;
        if (!want.empty() && !want.count(obj.id)) continue;
        at::AttrPtr a = at::loadFromGeometry(*obj.geometry);
        const std::string part = textOf(a, "part");
        if (part.empty()) continue;
        keep.push_back(a);
        PieceIn x;
        x.part = part;
        x.storey = std::atoi(textOf(a, "storey").c_str());
        x.function = textOf(a, "function"), x.unit = textOf(a, "unit"), x.kind = textOf(a, "kind");
        x.geometry = obj.geometry.get();
        x.source = obj.id;
        byBuilding[std::atoll(textOf(a, "building").c_str())].push_back(x);
    }
    for (auto& [b, pieces] : byBuilding) {
        std::vector<CellIn> cs;
        std::vector<OpeningIn> os;
        fromPieces(pieces, M, 0.3 * M, cs, os, notes);
        if (cs.empty()) continue;
        if (byBuilding.size() > 1 || any)
            for (CellIn& c : cs) c.name = "Building " + std::to_string(b + 1) + " " + c.name;
        append(cells, openings, std::move(cs), std::move(os));
        any = true;
    }
    return any;
}

// ---- masses
bool fromMasses(const Document& doc, const DocOptions& o, std::vector<CellIn>& cells, std::vector<OpeningIn>& openings, std::vector<std::string>& notes)
{
    const double tol = doc.absoluteTolerance();
    const std::set<ObjectId> want(o.ids.begin(), o.ids.end());
    auto openingWordOf = [](const Object& obj, OpeningKind& k) {
        const std::string n = lower(obj.name);
        for (const char* w : {"door", "window", "stair", "opening", "lift", "elevator"})
            if (n.rfind(w, 0) == 0) return readOpeningKind(w, k);
        return false;
    };
    int skipped = 0;
    for (const Object& obj : doc.objects()) {
        if (!want.empty() ? !want.count(obj.id) : !shown(doc, obj)) continue;
        if (!obj.geometry || arch::isArch(obj)) continue;
        if (want.empty() && (hasUserString(obj, "mass.building.") || hasUserString(obj, "struct.") || at::loadFromGeometry(*obj.geometry))) continue;
        ON_BoundingBox bb;
        obj.geometry->GetBoundingBox(bb, false);
        if (!bb.IsValid()) continue;
        OpeningKind k;
        if (openingWordOf(obj, k)) {
            OpeningIn x;
            x.kind = k;
            const ON_3dPoint c = bb.Center();
            x.at = ON_3dPoint(c.x, c.y, bb.m_min.z);
            if (k == OpeningKind::Stair) x.to = ON_3dPoint(c.x, c.y, bb.m_max.z);
            x.width = std::max(bb.m_max.x - bb.m_min.x, bb.m_max.y - bb.m_min.y);
            x.height = bb.m_max.z - bb.m_min.z;
            x.source = obj.id, x.name = obj.name;
            openings.push_back(x);
            continue;
        }
        if (!arch::massbuilding::isMass(obj)) {
            if (!want.empty()) ++skipped;
            continue;
        }
        CellIn c;
        c.plan = planAtFoot(*obj.geometry, tol, c.z0, c.z1);
        if (c.plan.empty()) continue;
        c.name = obj.name.empty() ? "Mass " + std::to_string(obj.id) : obj.name;
        c.kind = "mass";
        if (at::AttrPtr a = at::loadFromGeometry(*obj.geometry)) {
            c.function = textOf(a, "function");
            if (c.function.empty()) c.function = textOf(a, "use");
        }
        for (const auto& [key, v] : obj.userStrings)
            if (c.function.empty() && (lower(key) == "function" || lower(key) == "use" || lower(key) == "programme" || lower(key) == "program")) c.function = v;
        c.source = obj.id;
        cells.push_back(std::move(c));
    }
    if (skipped) notes.push_back(std::to_string(skipped) + " of the objects given are no closed solids and no doors or windows: left out");
    return !cells.empty();
}

}  // namespace

void setSpaceSource(SpaceSource s) { source() = std::move(s); }

Graph graphOf(const Document& doc, const DocOptions& o, std::string& error)
{
    std::vector<CellIn> cells;
    std::vector<OpeningIn> openings;
    std::vector<std::string> notes;
    std::string from = lower(o.from.empty() ? std::string("auto") : o.from);
    std::string used;
    if (from != "auto" && from != "rooms" && from != "rules" && from != "masses" && from != "objects") {
        error = "from is one of auto, objects, rooms, rules, masses (not " + o.from + ")";
        return {};
    }
    // Batch 53E: "objects" is the hook's only (core/arch/ArchSpace53.cpp).
    if (source() && (from == "auto" || from == "objects") && source()(doc, o, cells, openings, used, notes)) {
    } else {
        cells.clear(), openings.clear(), notes.clear();
        if ((from == "auto" || from == "rooms") && fromRooms(doc, o, cells, openings, notes)) used = "rooms";
        else if ((from == "auto" || from == "rules") && fromRules(doc, o, cells, openings, notes)) used = "rules";
        else if ((from == "auto" || from == "masses") && fromMasses(doc, o, cells, openings, notes)) used = "masses";
    }
    if (cells.empty()) {
        error = from == "objects" ? "no architecture objects to read (rooms with columns, beams, railings or curtain walls, or rooms ArchFromBuilding made)"
                : from == "rooms" ? "no rooms in the model (rooms are card 35A's room objects or closed solids named \"Room ...\")"
                : from == "rules" ? "no Building Rules building in the model (BuildingFromMass, or the Building Rules node baked)"
                                  : "nothing to make cells of: no rooms, no Building Rules building and no closed solids";
        return {};
    }
    Options opt = o.options;
    if (!(opt.mm > 0)) opt.mm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, doc.units());
    Graph g = build(cells, openings, opt);
    g.source = used;
    g.notes.insert(g.notes.begin(), notes.begin(), notes.end());
    return g;
}

}  // namespace dn::space
