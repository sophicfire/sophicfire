// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 53D: a building by rule made into architecture objects. See ArchFromBuilding.h.
#include "core/arch/ArchFromBuilding.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <sstream>

#include "core/SpaceGraph.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"
#include "core/arch/BuildingRules.h"
#include "core/arch/FacadeWalls.h"
#include "core/arch/MassBuilding.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/ModelContent.h"

namespace dn::arch::frombuilding {

namespace {

namespace bld = dn::arch::building;
namespace at = dn::nodes::attr;
using Region = dn::urban::Region;
using Ring = std::vector<ON_2dPoint>;

constexpr const char* kArgs = "mass.building.args";
constexpr const char* kSummary = "mass.building.summary";
constexpr const char* kFrom = "arch.from_building";  // on the objects made: the run (or "baked")

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
std::string userString(const Object& o, const std::string& k)
{
    for (const auto& [a, b] : o.userStrings)
        if (a == k) return b;
    return {};
}
std::string attrText(const at::AttrPtr& a, const char* name)
{
    if (!a) return {};
    const at::Column* c = a->find(name);
    if (!c || c->size() == 0) return {};
    if (c->type == at::AType::Text) return c->txt[0];
    if (c->type == at::AType::Integer) return std::to_string(c->ints[0]);
    if (c->type == at::AType::Number) return std::to_string(int(std::lround(c->num[0])));
    return {};
}
std::set<std::string> uuidSet(const std::string& text)
{
    std::set<std::string> out;
    std::stringstream ss(text);
    for (std::string item; std::getline(ss, item, ';');)
        if (!item.empty()) out.insert(lower(item));
    return out;
}

// A piece of a building, in memory (BuildingFromMass made again) or in the document (baked).
struct Piece {
    std::string part, kind, function, unit, record;
    int storey = 0;
    const ON_Geometry* g = nullptr;
    ObjectId source = 0;
};

struct Building {
    std::string run;                            // BuildingFromMass run ("" baked pieces)
    std::string tag;                            // "" or "B2 " when there are several
    std::shared_ptr<const bld::Building> made;  // keeps the pieces alive
    std::vector<Piece> pieces;
    std::vector<ObjectId> docPieces;            // the document's objects of it
    std::vector<ObjectId> masses;
    double wall = 0;
};

// The document's pieces of a BuildingFromMass run by part / kind / storey.
std::string pieceKey(const std::string& part, const std::string& kind, int storey) { return part + "|" + kind + "|" + std::to_string(storey); }

ON_BoundingBox boxOf(const ON_Geometry& g)
{
    ON_BoundingBox bb;
    g.GetBoundingBox(bb, false);
    return bb;
}

double ringLength(const Ring& r)
{
    double L = 0;
    for (size_t i = 0; i < r.size(); ++i) L += (r[(i + 1) % r.size()] - r[i]).Length();
    return L;
}

bool inRegion(const Region& r, const ON_2dPoint& p)
{
    if (!dn::urban::inRing(r.outer, p)) return false;
    for (const Ring& h : r.holes)
        if (dn::urban::inRing(h, p)) return false;
    return true;
}
double edgeDistance(const Region& r, const ON_2dPoint& p)
{
    double d = dn::urban::distToRing(r.outer, p);
    for (const Ring& h : r.holes) d = std::min(d, dn::urban::distToRing(h, p));
    return d;
}

const Region* biggest(const std::vector<Region>& rs)
{
    const Region* best = nullptr;
    double a = 0;
    for (const Region& r : rs) {
        const double x = std::abs(dn::urban::signedArea(r.outer));
        if (x > a) a = x, best = &r;
    }
    return best;
}

// A region with holes as one ring (a room's outline has no holes): each hole joined to the outline by a slit from its
// nearest corner, so the room keeps its true area and its walls round the hole (a lobby round its core).
Ring keyhole(const Region& r)
{
    Ring out = r.outer;
    if (dn::urban::signedArea(out) < 0) std::reverse(out.begin(), out.end());
    for (Ring h : r.holes) {
        if (h.size() < 3) continue;
        if (dn::urban::signedArea(h) > 0) std::reverse(h.begin(), h.end());  // clockwise inside a counterclockwise ring
        size_t bi = 0, bj = 0;
        double best = 1e300;
        for (size_t i = 0; i < out.size(); ++i)
            for (size_t j = 0; j < h.size(); ++j)
                if (const double d = (out[i] - h[j]).Length(); d < best) best = d, bi = i, bj = j;
        Ring merged(out.begin(), out.begin() + long(bi) + 1);
        for (size_t k = 0; k <= h.size(); ++k) merged.push_back(h[(bj + k) % h.size()]);
        merged.insert(merged.end(), out.begin() + long(bi), out.end());
        out = std::move(merged);
    }
    return out;
}

json::Value N(double v) { return json::Value::number(v); }
json::Value S(const std::string& v) { return json::Value::string(v); }
json::Value ref(int index) { return S("#" + std::to_string(index)); }

// A level as given to createMany: an object of the document (its id) or one of the list ("#k").
struct LevelRef {
    double elev = 0;
    ObjectId id = 0;
    std::string key;  // the document's level's lasting id
    int index = -1;
    json::Value value() const { return id ? S(key) : ref(index); }
};

}  // namespace

Result convert(Document& doc, const std::vector<ObjectId>& among, const Options& opt)
{
    const auto t0 = std::chrono::steady_clock::now();
    Result R;
    const double M = ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units());
    const double tol = doc.absoluteTolerance();
    std::set<std::string> parts;
    {
        std::string t = lower(opt.parts);
        std::replace(t.begin(), t.end(), ',', ' ');
        std::stringstream ss(t);
        for (std::string w; ss >> w;) parts.insert(w == "storeys" ? "levels" : w == "columns" || w == "beams" ? "structure" : w == "curtainwall" || w == "curtains" ? "curtain"
                                                               : w == "wall" || w == "windows" || w == "doors" ? "walls" : w);
        if (parts.empty() || parts.count("all")) parts = {"levels", "slabs", "rooms", "stairs", "structure", "curtain", "walls"};
        for (const std::string& w : parts)
            if (!(w == "levels" || w == "slabs" || w == "rooms" || w == "stairs" || w == "structure" || w == "curtain" || w == "walls")) {
                R.why = tr("Parts takes all, or some of levels, slabs, rooms, stairs, structure, curtain, walls (not %1).", w);
                return R;
            }
    }
    auto has = [&](const char* p) { return parts.count(p) > 0; };
    const std::string columns = lower(opt.columns);
    if (!(columns == "structure" || columns == "grid" || columns == "none")) {
        R.why = tr("Columns is Structure, Grid or None.");
        return R;
    }
    const double spacing = opt.spacing > 0 ? opt.spacing : 8.4 * M;

    // ---------------------------------------------------------------- the buildings
    std::vector<Building> buildings;
    std::set<ObjectId> taken;
    for (const auto& Rm : massbuilding::remake(doc, among)) {
        Building b;
        b.run = Rm.run;
        b.made = Rm.building;
        b.docPieces = Rm.pieces;
        b.masses = Rm.masses;
        b.wall = Rm.wall;
        for (const bld::Piece& p : Rm.building->pieces) {
            if (!p.brep) continue;
            Piece x;
            x.part = bld::partName(p.part), x.kind = p.kind, x.function = p.function, x.unit = p.unit, x.record = p.record, x.storey = p.storey;
            x.g = p.brep.get();
            b.pieces.push_back(x);
        }
        for (ObjectId id : Rm.pieces) taken.insert(id);
        buildings.push_back(std::move(b));
    }
    {
        // Baked Building Rules pieces (attributes part, storey ...), building by building.
        std::map<std::string, Building> baked;
        std::set<std::string> chosen;
        const std::set<ObjectId> wantIds(among.begin(), among.end());
        for (const Object& o : doc.objects()) {
            if (taken.count(o.id) || !o.geometry || isArch(o)) continue;
            at::AttrPtr a = at::loadFromGeometry(*o.geometry);
            const std::string part = attrText(a, "part");
            if (part.empty()) continue;
            const std::string bk = attrText(a, "building");
            Building& b = baked[bk];
            Piece x;
            x.part = part, x.kind = attrText(a, "kind"), x.function = attrText(a, "function"), x.unit = attrText(a, "unit"), x.record = attrText(a, "component");
            x.storey = std::atoi(attrText(a, "storey").c_str());
            x.g = o.geometry.get();
            x.source = o.id;
            b.pieces.push_back(x);
            b.docPieces.push_back(o.id);
            b.wall = 0.3 * M;
            if (wantIds.empty() || wantIds.count(o.id)) chosen.insert(bk);
        }
        for (auto& [k, b] : baked)
            if (chosen.count(k)) buildings.push_back(std::move(b));
    }
    if (buildings.empty()) {
        R.why = among.empty() ? tr("There is no building made by BuildingFromMass or baked from Building Rules in the model.")
                              : tr("Select a building made by BuildingFromMass (any of its pieces, or its mass) or baked from Building Rules.");
        return R;
    }
    if (buildings.size() > 1)
        for (size_t i = 0; i < buildings.size(); ++i) buildings[i].tag = "B" + std::to_string(i + 1) + " ";

    // The document's levels (card 35A objects, 51A's among them) and mass slabs.
    struct DocLevel {
        ObjectId id = 0;
        std::string key, name;
        double elev = 0;
        int layer = 0;
    };
    std::vector<DocLevel> docLevels;
    std::set<std::string> levelNames;
    std::map<std::string, std::vector<ObjectId>> massSlabs;  // by level key
    for (const Object& o : doc.objects()) {
        const auto d = dataOf(o);
        if (!d) continue;
        if (d->kind == Kind::Level) {
            docLevels.push_back({o.id, key(o.uuid), o.name, d->params.num("elevation", d->pts.empty() ? 0 : d->pts[0].z), o.layer});
            levelNames.insert(lower(o.name));
        } else if (d->kind == Kind::Slab && lower(d->params.str("mode")) == "mass") {
            massSlabs[d->params.str("level")].push_back(o.id);
        }
    }

    std::vector<NewObject> list;
    std::vector<std::string> listWhat;  // per item: level, slab, room, stair, column, beam, curtain
    std::vector<ON_Color> listColour;   // per item: its piece's colour (walls, windows), else unset
    std::vector<std::string> listFrom;  // per item: the building it came from (its run, or "baked")
    std::string from;                   // the building being read
    std::vector<ObjectId> remove;
    std::vector<ObjectId> keptSlabs, keptLevels;
    std::set<ObjectId> structDone;
    int layerLevels = -1, layerSlabs = -1, layerRooms = -1, layerStairs = -1, layerColumns = -1, layerBeams = -1, layerCurtain = -1, layerWalls = -1, layerWindows = -1, layerDoors = -1;
    // The objects' layers under the building's ("Building::Slabs" ...), coloured as its pieces are when new.
    auto layer = [&](int& l, const char* path) {
        if (l >= 0) return l;
        const bool fresh = nodes::model::findLayer(doc, path) < 0;
        l = nodes::model::ensureLayer(doc, path);
        if (fresh && l >= 0) {
            const std::string p = path;
            Layer La = doc.layers()[size_t(l)];
            La.color = p.find("Slabs") != std::string::npos     ? ON_Color(214, 210, 200)
                       : p.find("Rooms") != std::string::npos   ? ON_Color(0, 150, 160)
                       : p.find("Stairs") != std::string::npos  ? ON_Color(180, 176, 168)
                       : p.find("Curtain") != std::string::npos ? ON_Color(120, 160, 200)
                       : p.find("Walls") != std::string::npos   ? ON_Color(236, 232, 224)
                       : p.find("Windows") != std::string::npos ? ON_Color(96, 112, 124)
                       : p.find("Doors") != std::string::npos   ? ON_Color(120, 92, 66)
                       : p.find("Levels") != std::string::npos  ? ON_Color(238, 230, 211)
                                                                : ON_Color(150, 150, 155);  // columns, beams
            doc.setLayer(l, La);
        }
        return l;
    };
    auto push = [&](Kind k, json::Value p, std::vector<ON_3dPoint> pts, int lay, const char* what) {
        NewObject n;
        n.kind = k, n.params = std::move(p), n.pts = std::move(pts), n.layer = lay;
        list.push_back(std::move(n));
        listWhat.push_back(what);
        listFrom.push_back(from);
        listColour.push_back(ON_Color::UnsetColor);
        return int(list.size()) - 1;
    };

    for (Building& B : buildings) {
        from = B.run.empty() ? std::string("baked") : B.run;
        // The document's pieces of a run by part / kind / storey (BuildingFromMass); baked pieces carry their ids.
        std::map<std::string, std::vector<ObjectId>> docByKey;
        if (!B.run.empty())
            for (ObjectId id : B.docPieces)
                if (const Object* o = doc.find(id)) {
                    const std::string part = userString(*o, "building.part");
                    if (!part.empty()) docByKey[pieceKey(part, userString(*o, "building.kind"), std::atoi(userString(*o, "building.storey").c_str()))].push_back(id);
                }
        auto docOf = [&](const Piece& p) -> std::vector<ObjectId> {
            if (p.source) return {p.source};
            auto it = docByKey.find(pieceKey(p.part, p.kind, p.storey));
            return it == docByKey.end() ? std::vector<ObjectId>{} : it->second;
        };

        // ---- storeys: each one's foot and its floor's top (the level), from its slab and its floor piece
        int ns = 0;
        for (const Piece& p : B.pieces)
            if (p.part == "floor" || p.part == "unit" || p.part == "core") ns = std::max(ns, p.storey + 1);
        if (ns == 0) {
            R.left.push_back(tr("%1a building without storeys", B.tag));
            continue;
        }
        std::vector<double> foot(size_t(ns + 1), ON_UNSET_VALUE), top(size_t(ns + 1), ON_UNSET_VALUE);
        std::vector<const Piece*> slabOf(size_t(ns + 1), nullptr), floorOf(size_t(ns + 1), nullptr);
        ON_BoundingBox all;
        for (const Piece& p : B.pieces) {
            if (p.storey < 0 || p.storey > ns) continue;
            const ON_BoundingBox bb = boxOf(*p.g);
            if (p.part == "slab" && p.kind == "floor") {
                slabOf[size_t(p.storey)] = &p;
                top[size_t(p.storey)] = bb.m_max.z;
                foot[size_t(p.storey)] = foot[size_t(p.storey)] == ON_UNSET_VALUE ? bb.m_min.z : std::min(foot[size_t(p.storey)], bb.m_min.z);
            }
            if (p.part == "floor" && p.storey < ns) {
                floorOf[size_t(p.storey)] = &p;
                foot[size_t(p.storey)] = foot[size_t(p.storey)] == ON_UNSET_VALUE ? bb.m_min.z : std::min(foot[size_t(p.storey)], bb.m_min.z);
                if (foot[size_t(p.storey + 1)] == ON_UNSET_VALUE) foot[size_t(p.storey + 1)] = bb.m_max.z;
                all.Union(bb);
            }
        }
        for (int k = 0; k <= ns; ++k) {
            if (foot[size_t(k)] == ON_UNSET_VALUE) foot[size_t(k)] = k > 0 ? foot[size_t(k - 1)] + 3 * M : 0;
            if (top[size_t(k)] == ON_UNSET_VALUE) top[size_t(k)] = foot[size_t(k)] + (k < ns ? 0.3 * M : 0);
        }
        if (!all.IsValid())
            for (const Piece& p : B.pieces) all.Union(boxOf(*p.g));
        std::vector<Region> plans(static_cast<size_t>(ns));
        for (int k = 0; k < ns; ++k) {
            const Piece* p = floorOf[size_t(k)] ? floorOf[size_t(k)] : slabOf[size_t(k)];
            if (!p) continue;
            double z0 = 0, z1 = 0;
            const auto rs = dn::space::planAtFoot(*p->g, tol, z0, z1);
            if (const Region* r = biggest(rs)) plans[size_t(k)] = *r;
        }

        // ---- levels: one at each floor's top and the roof's (those of the document at that height kept)
        std::vector<LevelRef> L(size_t(ns + 1));
        int levelLayer = -1;
        for (int k = 0; k <= ns; ++k) {
            const double e = top[size_t(k)];
            L[size_t(k)].elev = e;
            const DocLevel* best = nullptr;
            for (const DocLevel& d : docLevels)
                if (std::abs(d.elev - e) <= 0.05 * M && (!best || std::abs(d.elev - e) < std::abs(best->elev - e))) best = &d;
            if (best) {
                L[size_t(k)].id = best->id;
                L[size_t(k)].key = best->key;
                if (levelLayer < 0) levelLayer = best->layer;
                if (std::find(keptLevels.begin(), keptLevels.end(), best->id) == keptLevels.end()) keptLevels.push_back(best->id);
            }
        }
        for (int k = 0; k <= ns; ++k) {
            if (L[size_t(k)].id) continue;
            if (!has("levels")) continue;
            std::string name = B.tag + (k < ns ? std::to_string(k + 1) + "F" : std::string("RF"));
            for (int n = 2; levelNames.count(lower(name)); ++n) name = B.tag + (k < ns ? std::to_string(k + 1) + "F" : std::string("RF")) + " (" + std::to_string(n) + ")";
            levelNames.insert(lower(name));
            json::Value p = json::Value::object();
            p.set("name", S(name));
            p.set("elevation", N(L[size_t(k)].elev));
            p.set("storey_height", N(k < ns ? top[size_t(k + 1)] - top[size_t(k)] : 3 * M));
            const double e = L[size_t(k)].elev;
            L[size_t(k)].index = push(Kind::Level, p, {ON_3dPoint(all.m_min.x - 2 * M, all.m_min.y - 2 * M, e), ON_3dPoint(all.m_max.x + 2 * M, all.m_max.y + 2 * M, e)},
                                      levelLayer >= 0 ? levelLayer : layer(layerLevels, "Building::Levels"), "level");
        }
        auto levelOk = [&](int k) { return k >= 0 && k <= ns && (L[size_t(k)].id || L[size_t(k)].index >= 0); };
        if (!levelOk(0)) {
            R.left.push_back(tr("%1the building's levels (Parts leaves them out and there are none): nothing made", B.tag));
            continue;
        }
        // The level whose floor is nearest a height.
        auto levelAt = [&](double z) {
            int best = 0;
            for (int k = 0; k <= ns; ++k)
                if (levelOk(k) && std::abs(L[size_t(k)].elev - z) < std::abs(L[size_t(best)].elev - z)) best = k;
            return best;
        };
        auto levelKeyOf = [&](int k) -> std::string {
            if (!L[size_t(k)].id) return {};
            const Object* o = doc.find(L[size_t(k)].id);
            return o ? key(o->uuid) : std::string();
        };

        // ---- slabs: 51A's mass floor on the level where there is one, else the slab piece's plan
        if (has("slabs"))
            for (int k = 0; k <= ns; ++k) {
                const Piece* sp = slabOf[size_t(k)];
                if (!sp || !levelOk(k)) continue;
                const std::string lk = levelKeyOf(k);
                if (!lk.empty() && massSlabs.count(lk) && k < ns) {
                    for (ObjectId id : massSlabs[lk]) {
                        doc.setObjectLayer(id, layer(layerSlabs, "Building::Slabs"));
                        keptSlabs.push_back(id);
                    }
                } else {
                    double z0 = 0, z1 = 0;
                    const auto rs = dn::space::planAtFoot(*sp->g, tol, z0, z1);
                    const ON_BoundingBox bb = boxOf(*sp->g);
                    for (const Region& r : rs) {
                        if (r.outer.size() < 3) continue;
                        const double e = L[size_t(k)].elev;
                        std::vector<ON_3dPoint> pts;
                        json::Value loops = json::Value::array();
                        auto add = [&](const Ring& ring) {
                            for (const auto& q : ring) pts.emplace_back(q.x, q.y, e);
                            loops.push(N(double(ring.size())));
                        };
                        add(r.outer);
                        for (const Ring& h : r.holes) add(h);
                        json::Value p = json::Value::object();
                        p.set("level", L[size_t(k)].value());
                        p.set("thickness", N(std::max(bb.m_max.z - bb.m_min.z, 0.05 * M)));
                        if (std::abs(bb.m_max.z - e) > tol) p.set("top_offset", N(bb.m_max.z - e));
                        p.set("loops", std::move(loops));
                        if (k == ns) p.set("name", S(B.tag + "Roof slab"));
                        push(Kind::Slab, p, pts, layer(layerSlabs, "Building::Slabs"), "slab");
                    }
                }
                for (ObjectId id : docOf(*sp)) remove.push_back(id);
            }

        // ---- rooms: the cells card 72F reads from the building (flats, corridors, lobbies, cores)
        if (has("rooms")) {
            std::vector<dn::space::PieceIn> pin;
            for (const Piece& p : B.pieces) {
                dn::space::PieceIn x;
                x.part = p.part, x.kind = p.kind, x.storey = p.storey, x.function = p.function, x.unit = p.unit, x.geometry = p.g, x.source = p.source;
                pin.push_back(x);
            }
            std::vector<dn::space::CellIn> cells;
            std::vector<dn::space::OpeningIn> openings;
            std::vector<std::string> notes;
            dn::space::fromPieces(pin, M, B.wall > 0 ? B.wall : 0.3 * M, cells, openings, notes);
            int dropped = 0;
            for (const dn::space::CellIn& c : cells) {
                const Region* r = biggest(c.plan);
                if (!r || r->outer.size() < 3) continue;
                dropped += int(c.plan.size()) - 1;
                int k = 0;
                for (int j = 0; j < ns; ++j)
                    if (std::abs(foot[size_t(j)] - c.z0) < std::abs(foot[size_t(k)] - c.z0)) k = j;
                if (!levelOk(k)) continue;
                const Ring ring = keyhole(*r);
                std::vector<ON_3dPoint> pts;
                for (const auto& q : ring) pts.emplace_back(q.x, q.y, L[size_t(k)].elev);
                json::Value p = json::Value::object();
                p.set("name", S(B.tag + c.name));
                p.set("level", L[size_t(k)].value());
                p.set("mode", S("outline"));
                p.set("use", S(c.kind == "unit" ? (c.function.empty() ? std::string("residential") : c.function) : c.kind));
                push(Kind::Room, p, pts, layer(layerRooms, "Building::Rooms"), "room");
            }
            if (dropped > 0) R.left.push_back(tr("%1%2 parts of rooms in more than one piece (each room is its largest piece)", B.tag, std::to_string(dropped)));
        }

        // ---- stairs: each core stair a U stair from its storey's level to the next
        if (has("stairs"))
            for (const Piece& p : B.pieces) {
                if (p.part != "stair") continue;
                const int k = p.storey;
                if (!levelOk(k) || !levelOk(k + 1) || k >= ns) continue;
                const ON_BoundingBox bb = boxOf(*p.g);
                const double dx = bb.m_max.x - bb.m_min.x, dy = bb.m_max.y - bb.m_min.y;
                const double longSide = std::max(dx, dy), shortSide = std::min(dx, dy);
                const double gap = 0.1 * M;
                const double w = std::clamp((shortSide - gap) / 2, 0.8 * M, 1.6 * M);
                const double rise = L[size_t(k + 1)].elev - L[size_t(k)].elev;
                const int risers = std::max(2, int(std::ceil(rise / (0.175 * M) - 1e-9)));
                const int n1 = (risers + 1) / 2;
                const double going = std::clamp((longSide - w) / n1, 0.22 * M, 0.3 * M);
                const double e = L[size_t(k)].elev;
                ON_3dPoint a, b;
                if (dx >= dy) a = ON_3dPoint(bb.m_min.x, bb.m_max.y, e), b = ON_3dPoint(bb.m_max.x, bb.m_max.y, e);  // up along +x, the width to -y
                else a = ON_3dPoint(bb.m_min.x, bb.m_min.y, e), b = ON_3dPoint(bb.m_min.x, bb.m_max.y, e);          // up along +y, the width to +x
                json::Value q = json::Value::object();
                q.set("name", S(B.tag + "Stair " + std::to_string(k + 1) + "F"));
                q.set("from_level", L[size_t(k)].value());
                q.set("to_level", L[size_t(k + 1)].value());
                q.set("shape", S("u"));
                q.set("width", N(w));
                q.set("gap", N(gap));
                q.set("going", N(going));
                push(Kind::Stair, q, {a, b}, layer(layerStairs, "Building::Stairs"), "stair");
                for (ObjectId id : docOf(p)) remove.push_back(id);
            }

        // ---- the structure: 52C's columns and beams, else a grid
        if (has("structure") && columns != "none") {
            struct Line {
                ObjectId id;
                ON_3dPoint a, b;
                double size;
            };
            std::vector<Line> cols, beams;
            std::vector<ObjectId> solids, rest;
            if (columns == "structure" && !B.masses.empty()) {
                std::set<std::string> mine;
                for (ObjectId m : B.masses)
                    if (const Object* o = doc.find(m)) mine.insert(lower(key(o->uuid)));
                for (const Object& o : doc.objects()) {
                    const std::string forms = userString(o, "struct.layout.forms");
                    if (forms.empty() || uuidSet(forms) != mine) continue;
                    const std::string role = userString(o, "struct.layout.role"), what = lower(userString(o, "struct.layout.what"));
                    const ON_Curve* c = ON_Curve::Cast(o.geometry.get());
                    const double size = std::atof(userString(o, "struct.layout.size_mm").c_str()) * M / 1000;
                    if (role.rfind("solids:", 0) == 0) solids.push_back(o.id);
                    else if (c && what == "column") cols.push_back({o.id, c->PointAtStart(), c->PointAtEnd(), size});
                    else if (c && what.size() >= 4 && what.compare(what.size() - 4, 4, "beam") == 0 && c->IsLinear(tol)) beams.push_back({o.id, c->PointAtStart(), c->PointAtEnd(), size});
                    else rest.push_back(o.id);
                }
            }
            std::map<std::string, int> colAt;  // "level|x|y" -> list index
            auto colKey = [&](int k, double x, double y) {
                char b[96];
                std::snprintf(b, sizeof b, "%d|%.0f|%.0f", k, x / (0.05 * M), y / (0.05 * M));
                return std::string(b);
            };
            auto findCol = [&](int k, double x, double y) -> int {
                for (double ox : {-1.0, 0.0, 1.0})
                    for (double oy : {-1.0, 0.0, 1.0}) {
                        auto it = colAt.find(colKey(k, x + ox * 0.05 * M, y + oy * 0.05 * M));
                        if (it != colAt.end()) return it->second;
                    }
                return -1;
            };
            auto column = [&](int k, double x, double y, double size, double base) {
                json::Value p = json::Value::object();
                p.set("level", L[size_t(k)].value());
                p.set("width", N(size)), p.set("depth", N(size));
                if (std::abs(base) > tol) p.set("base_offset", N(base));
                const int i = push(Kind::Column, p, {ON_3dPoint(x, y, L[size_t(k)].elev)}, layer(layerColumns, "Building::Columns"), "column");
                colAt[colKey(k, x, y)] = i;
                return i;
            };
            auto beam = [&](int k, const ON_3dPoint& a, const ON_3dPoint& b, double depth, double z) {
                json::Value p = json::Value::object();
                p.set("level", L[size_t(k)].value());
                p.set("depth", N(depth));
                p.set("width", N(std::max(0.25 * M, std::round(depth * 0.5 / (0.05 * M)) * 0.05 * M)));
                if (std::abs(z - L[size_t(k)].elev) > tol) p.set("top_offset", N(z - L[size_t(k)].elev));
                if (k > 0) {
                    if (int c = findCol(k - 1, a.x, a.y); c >= 0) p.set("start_column", ref(c));
                    if (int c = findCol(k - 1, b.x, b.y); c >= 0) p.set("end_column", ref(c));
                }
                const double e = L[size_t(k)].elev;
                push(Kind::Beam, p, {ON_3dPoint(a.x, a.y, e), ON_3dPoint(b.x, b.y, e)}, layer(layerBeams, "Building::Beams"), "beam");
            };
            if (!cols.empty() || !beams.empty()) {
                for (const Line& c : cols) {
                    const double z0 = std::min(c.a.z, c.b.z), z1 = std::max(c.a.z, c.b.z);
                    bool first = true;
                    for (int k = 0; k < ns; ++k) {
                        if (!levelOk(k) || !levelOk(k + 1)) continue;
                        if (L[size_t(k)].elev < z0 - 0.35 * M || L[size_t(k)].elev > z1 - 1.0 * M) continue;
                        column(k, c.a.x, c.a.y, c.size > 0 ? c.size : 0.4 * M, first ? std::min(0.0, z0 - L[size_t(k)].elev) : 0);
                        first = false;
                    }
                    structDone.insert(c.id);
                }
                for (const Line& b : beams) {
                    const double z = 0.5 * (b.a.z + b.b.z);
                    const int k = levelAt(z);
                    if (!levelOk(k)) continue;
                    beam(k, b.a, b.b, b.size > 0 ? b.size : 0.6 * M, z);
                    structDone.insert(b.id);
                }
                for (ObjectId id : solids) structDone.insert(id);
                // What stays of the structure's run (its skin, its summary): no longer redrawn with the form.
                for (ObjectId id : rest)
                    if (const Object* o = doc.find(id)) {
                        auto us = o->userStrings;
                        bool changed = false;
                        for (auto& [k, v] : us)
                            if (k == "struct.layout.args" && v.find("Live=yes") != std::string::npos) {
                                v.replace(v.find("Live=yes"), 8, "Live=no");
                                changed = true;
                            }
                        if (changed) doc.setObjectUserStrings(id, us);
                    }
            } else {
                // A grid at the spacing over each storey's plan, columns where it is inside (half a metre in), beams
                // between neighbours under the floor above.
                for (int k = 0; k < ns; ++k) {
                    const Region& plan = plans[size_t(k)];
                    if (plan.outer.size() < 3 || !levelOk(k) || !levelOk(k + 1)) continue;
                    ON_2dPoint lo(1e300, 1e300), hi(-1e300, -1e300);
                    for (const auto& q : plan.outer) lo.x = std::min(lo.x, q.x), lo.y = std::min(lo.y, q.y), hi.x = std::max(hi.x, q.x), hi.y = std::max(hi.y, q.y);
                    const int nx = std::max(1, int(std::floor((hi.x - lo.x - 1.0 * M) / spacing))), ny = std::max(1, int(std::floor((hi.y - lo.y - 1.0 * M) / spacing)));
                    const double x0 = 0.5 * (lo.x + hi.x) - 0.5 * nx * spacing, y0 = 0.5 * (lo.y + hi.y) - 0.5 * ny * spacing;
                    std::map<std::pair<int, int>, ON_2dPoint> at;
                    for (int i = 0; i <= nx; ++i)
                        for (int j = 0; j <= ny; ++j) {
                            const ON_2dPoint q(x0 + i * spacing, y0 + j * spacing);
                            if (inRegion(plan, q) && edgeDistance(plan, q) >= 0.4 * M) at[{i, j}] = q;
                        }
                    for (const auto& [ij, q] : at) column(k, q.x, q.y, 0.5 * M, 0);
                    const double e = L[size_t(k + 1)].elev;
                    for (const auto& [ij, q] : at)
                        for (const auto& d : {std::pair<int, int>{1, 0}, std::pair<int, int>{0, 1}}) {
                            auto it = at.find({ij.first + d.first, ij.second + d.second});
                            if (it == at.end()) continue;
                            beam(k + 1, ON_3dPoint(q.x, q.y, e), ON_3dPoint(it->second.x, it->second.y, e), std::max(0.45 * M, spacing / 15), e);
                        }
                }
            }
        }

        // ---- curtain walls: 59F's record, storeys over storeys on the same plan lines in one object
        if (has("curtain")) {
            struct Band {
                std::vector<ON_2dPoint> line;
                bool closed = false;
                std::string sig;
                double module = 0, fins = 0, mullion = 0;
                std::string system;
            };
            std::vector<std::vector<Band>> perStorey(static_cast<size_t>(ns));
            std::vector<bool> storeyOk(size_t(ns), false), storeyHas(size_t(ns), false);
            std::map<int, std::string> recordOf;
            for (const Piece& p : B.pieces)
                if (!p.record.empty() && p.storey >= 0 && p.storey < ns) recordOf[p.storey] = p.record;
            for (const auto& [k, text] : recordOf) {
                storeyHas[size_t(k)] = true;
                const auto rec = json::parse(text);
                if (!rec || !rec->isObject()) continue;
                const json::Value* dbl = rec->get("double_skin");
                if (dbl && dbl->b) {
                    R.left.push_back(tr("%1%2F's curtain wall: a double skin (left as pieces)", B.tag, std::to_string(k + 1)));
                    continue;
                }
                // The storey's plan lines in order (the outer ring, then the courtyards'), as the record counts facades.
                const Region* plan = plans[size_t(k)].outer.size() >= 3 ? &plans[size_t(k)] : nullptr;
                if (!plan) continue;
                std::vector<const Ring*> rings = {&plan->outer};
                for (const Ring& h : plan->holes) rings.push_back(&h);
                std::map<int, double> facadeLen;
                if (const json::Value* fs = rec->get("facades"); fs && fs->isArray())
                    for (const json::Value& f : fs->items)
                        if (f.str("mode", "facade") == "facade") facadeLen[int(f.num("facade", -1))] = f.num("length_mm", 0) * M / 1000;
                // Upright: the glass stands on the plan (its box no wider than the plan's by more than 0.3 m).
                ON_BoundingBox glass;
                for (const Piece& p : B.pieces)
                    if (p.storey == k && !p.record.empty() && p.part == "glass") glass.Union(boxOf(*p.g));
                ON_BoundingBox pb;
                for (const auto& q : plan->outer) pb.Set(ON_3dPoint(q.x, q.y, 0), pb.IsValid());
                const bool upright = glass.IsValid() && glass.m_min.x > pb.m_min.x - 0.3 * M && glass.m_min.y > pb.m_min.y - 0.3 * M && glass.m_max.x < pb.m_max.x + 0.3 * M &&
                                     glass.m_max.y < pb.m_max.y + 0.3 * M;
                int fidx = 0, matched = 0;
                std::vector<Band> bands;
                for (const Ring* ring : rings) {
                    const size_t n = ring->size();
                    std::vector<bool> on(n, false);
                    for (size_t e = 0; e < n; ++e) {
                        const double len = ((*ring)[(e + 1) % n] - (*ring)[e]).Length();
                        if (!(len > tol)) continue;
                        auto it = facadeLen.find(fidx++);
                        if (it != facadeLen.end() && std::abs(it->second - len) <= std::max(0.01 * len, 0.05 * M)) on[e] = true, ++matched;
                    }
                    const bool allOn = std::all_of(on.begin(), on.end(), [](bool b) { return b; });
                    if (allOn) {
                        Band b;
                        b.line = *ring, b.closed = true;
                        bands.push_back(b);
                        continue;
                    }
                    // Runs of covered edges, each an open line.
                    size_t start = 0;
                    while (start < n && on[start]) ++start;  // a gap to begin after
                    for (size_t s = 0; s < n; ++s) {
                        const size_t e = (start + s) % n;
                        if (!on[e]) continue;
                        Band b;
                        b.line.push_back((*ring)[e]);
                        size_t q = e;
                        while (on[q] && s < n) {
                            b.line.push_back((*ring)[(q + 1) % n]);
                            q = (q + 1) % n;
                            ++s;
                        }
                        bands.push_back(b);
                    }
                }
                if (matched == 0 || !upright || int(facadeLen.size()) > 40) {
                    R.left.push_back(tr("%1%2F's curtain wall: not upright straight facades on the storey's plan (left as pieces)", B.tag, std::to_string(k + 1)));
                    continue;
                }
                for (Band& b : bands) {
                    b.module = rec->num("module_mm", 1500) * M / 1000;
                    b.fins = rec->num("fins_mm", 0) * M / 1000;
                    b.mullion = rec->num("mullion_mm", 0) * M / 1000;
                    b.system = rec->str("system", "unitized");
                    char s[64];
                    for (const auto& q : b.line) {
                        std::snprintf(s, sizeof s, "%.0f,%.0f;", q.x / (0.01 * M), q.y / (0.01 * M));
                        b.sig += s;
                    }
                    std::snprintf(s, sizeof s, "|%d|%.0f|%.0f|%.0f|", int(b.closed), b.module / (0.001 * M), b.fins / (0.001 * M), b.mullion / (0.001 * M));
                    b.sig += s + b.system;
                }
                perStorey[size_t(k)] = bands;
                storeyOk[size_t(k)] = true;
            }
            // Storeys over storeys: a band runs up while the storey above has the same one.
            for (int k = 0; k < ns; ++k) {
                if (!storeyOk[size_t(k)]) continue;
                for (const Band& b : perStorey[size_t(k)]) {
                    if (k > 0 && storeyOk[size_t(k - 1)] &&
                        std::any_of(perStorey[size_t(k - 1)].begin(), perStorey[size_t(k - 1)].end(), [&](const Band& x) { return x.sig == b.sig; }))
                        continue;  // made with the one below
                    int k1 = k;
                    while (k1 + 1 < ns && storeyOk[size_t(k1 + 1)] &&
                           std::any_of(perStorey[size_t(k1 + 1)].begin(), perStorey[size_t(k1 + 1)].end(), [&](const Band& x) { return x.sig == b.sig; }))
                        ++k1;
                    if (!levelOk(k) || !levelOk(k1 + 1)) continue;
                    const double e = L[size_t(k)].elev;
                    std::vector<ON_3dPoint> pts;
                    for (const auto& q : b.line) pts.emplace_back(q.x, q.y, e);
                    json::Value p = json::Value::object();
                    p.set("name", S(B.tag + "Curtain wall " + std::to_string(k + 1) + "F" + (k1 > k ? "-" + std::to_string(k1 + 1) + "F" : std::string())));
                    p.set("level", L[size_t(k)].value());
                    p.set("to_level", L[size_t(k1 + 1)].value());
                    if (std::abs(foot[size_t(k)] - e) > tol) p.set("base_offset", N(foot[size_t(k)] - e));
                    p.set("module", N(b.module));
                    p.set("system", S(b.system));
                    if (b.fins > 0) p.set("fins", N(b.fins));
                    if (b.mullion > 0) p.set("mullion", N(b.mullion));
                    p.set("closed", json::Value::boolean(b.closed));
                    push(Kind::CurtainWall, p, pts, layer(layerCurtain, "Building::Curtain walls"), "curtain");
                }
                for (const Piece& p : B.pieces)
                    if (p.storey == k && !p.record.empty())
                        for (ObjectId id : docOf(p)) remove.push_back(id);
            }
        }

        // ---- the outside walls with their windows and doors, storey by storey, as wall, window and door objects
        if (has("walls")) {
            std::vector<std::pair<std::string, std::vector<int>>> stay;  // why, the storeys
            for (int k = 0; k < ns; ++k) {
                std::vector<const ON_Brep*> solids;
                std::vector<const Piece*> wallPieces, others;
                const Piece* canopy = nullptr;
                for (const Piece& p : B.pieces) {
                    if (p.storey != k) continue;
                    if (p.part == "canopy" && !canopy) canopy = &p;
                    const ON_Brep* b = ON_Brep::Cast(p.g);
                    if (p.part == "wall" && b && (p.kind == "wall" || p.kind == "base" || p.kind.rfind("wall-", 0) == 0)) solids.push_back(b), wallPieces.push_back(&p);
                    else if ((p.part == "glass" && p.kind == "glass") || (p.part == "frame" && p.kind == "frame")) others.push_back(&p);
                }
                if (solids.empty()) continue;
                std::string why;
                std::vector<FacadeWall> walls;
                if (!levelOk(k) || !levelOk(k + 1)) why = tr("no levels");
                else if (plans[size_t(k)].outer.size() >= 3) walls = readFacades(plans[size_t(k)], solids, M, tol, why);
                if (walls.empty()) {
                    auto it = std::find_if(stay.begin(), stay.end(), [&](const auto& x) { return x.first == why; });
                    if (it == stay.end()) stay.push_back({why, {}}), it = stay.end() - 1;
                    it->second.push_back(k + 1);
                    continue;
                }
                auto colourOf = [&](const Piece& p) {
                    const auto ids = docOf(p);
                    const Object* o = ids.empty() ? nullptr : doc.find(ids[0]);
                    return o ? o->color : ON_Color(ON_Color::UnsetColor);
                };
                ON_Color glass = ON_Color::UnsetColor;
                for (const Piece* p : others)
                    if (p->part == "glass") glass = colourOf(*p);
                const double e = L[size_t(k)].elev;
                const ON_BoundingBox cb = canopy ? boxOf(*canopy->g) : ON_BoundingBox();
                const double thick = B.wall > 0 ? B.wall : 0.3 * M;
                // Where a wall "storey" high reaches: its level's own storey height (a level kept may not say the same as
                // the next level's height: the top storey's).
                double storeyTop = L[size_t(k + 1)].elev;
                if (const Object* lo = L[size_t(k)].id ? doc.find(L[size_t(k)].id) : nullptr)
                    if (const auto ld = dataOf(*lo)) storeyTop = e + ld->params.num("storey_height", storeyTop - e);
                for (size_t wi = 0; wi < walls.size(); ++wi) {
                    const FacadeWall& w = walls[wi];
                    const std::string at = std::to_string(k + 1) + "F-" + std::to_string(wi + 1);
                    json::Value p = json::Value::object();
                    p.set("name", S(B.tag + "Wall " + at));
                    p.set("level", L[size_t(k)].value());
                    p.set("thickness", N(w.thickness > 0 ? w.thickness : thick));
                    p.set("location", S("inside"));
                    if (std::abs(w.z0 - e) > tol) p.set("base_offset", N(w.z0 - e));
                    // Up to the next level, less the slab it stands under: it follows a storey made higher.
                    p.set("height", S("storey"));
                    if (std::abs(w.z1 - storeyTop) > tol) p.set("top_offset", N(w.z1 - storeyTop));
                    const int host = push(Kind::Wall, p, {ON_3dPoint(w.a.x, w.a.y, e), ON_3dPoint(w.b.x, w.b.y, e)}, layer(layerWalls, "Building::Walls"), "wall");
                    listColour.back() = colourOf(*wallPieces[size_t(w.solid)]);
                    ON_2dVector u = w.b - w.a;
                    u.Unitize();
                    int n = 0;
                    for (const FacadeOpening& o : w.openings) {
                        const double mid = 0.5 * (o.s0 + o.s1);
                        const ON_2dPoint q = w.a + mid * u;
                        // The way in: the opening to the ground under the canopy. Other openings to the floor are French windows.
                        const bool door = k == 0 && o.z0 <= w.z0 + 0.02 * M && cb.IsValid() && q.x > cb.m_min.x - 0.1 * M && q.x < cb.m_max.x + 0.1 * M &&
                                          q.y > cb.m_min.y - 0.1 * M && q.y < cb.m_max.y + 0.1 * M && o.s1 - o.s0 < cb.Diagonal().Length();
                        json::Value h = json::Value::object();
                        h.set("host", ref(host));
                        h.set("along", N(mid));
                        h.set("width", N(o.s1 - o.s0));
                        h.set("height", N(o.z1 - o.z0));
                        if (!door) {
                            h.set("sill", N(o.z0 - w.z0));
                            // As many panes side by side as the piece's glass has there.
                            std::vector<double> at;
                            for (const Piece* g : others) {
                                const ON_Brep* gb = g->part == "glass" ? ON_Brep::Cast(g->g) : nullptr;
                                for (int f = 0; gb && f < gb->m_F.Count(); ++f) {
                                    const ON_BoundingBox fb = gb->m_F[f].BoundingBox();
                                    const ON_3dPoint c = fb.Center();
                                    const ON_2dVector d = ON_2dPoint(c.x, c.y) - w.a;
                                    const double s = d * u, off = std::abs(d.x * u.y - d.y * u.x);
                                    const double wide = std::abs((fb.m_max.x - fb.m_min.x) * u.x) + std::abs((fb.m_max.y - fb.m_min.y) * u.y);
                                    if (off > 1.0 * M || s < o.s0 || s > o.s1 || c.z < o.z0 || c.z > o.z1 || wide < 0.15 * M) continue;
                                    if (std::none_of(at.begin(), at.end(), [&](double x) { return std::abs(x - s) < 0.1 * M; })) at.push_back(s);
                                }
                            }
                            if (at.size() > 1) h.set("panes", N(double(std::min<size_t>(at.size(), 40))));
                        }
                        h.set("name", S(B.tag + (door ? "Door " : "Window ") + at + "-" + std::to_string(++n)));
                        push(door ? Kind::Door : Kind::Window, h, {ON_3dPoint(q.x, q.y, o.z0)},
                             door ? layer(layerDoors, "Building::Doors") : layer(layerWindows, "Building::Windows"), door ? "door" : "window");
                        if (!door) listColour.back() = glass;
                    }
                }
                for (const Piece* p : wallPieces)
                    for (ObjectId id : docOf(*p)) remove.push_back(id);
                for (const Piece* p : others)
                    for (ObjectId id : docOf(*p)) remove.push_back(id);
            }
            for (const auto& [why, at] : stay) {
                std::string s;
                for (size_t i = 0; i < at.size(); ++i) {  // 2F-7F, 9F
                    size_t j = i;
                    while (j + 1 < at.size() && at[j + 1] == at[j] + 1) ++j;
                    s += (s.empty() ? "" : ", ") + std::to_string(at[i]) + "F" + (j > i ? "-" + std::to_string(at[j]) + "F" : std::string());
                    i = j;
                }
                R.left.push_back(tr("%1%2's walls and windows: %3 (left as pieces)", B.tag, s, why));
            }
        }
        ++R.buildings;
    }

    // ---------------------------------------------------------------- make them, take the pieces out
    std::vector<std::string> whys;
    const std::vector<ObjectId> ids = createMany(doc, list, &whys);
    std::map<std::string, int> refused;
    std::string firstWhy;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (!ids[i]) {
            ++refused[listWhat[i]];
            if (firstWhy.empty()) firstWhy = whys[i];
            continue;
        }
        R.objects.push_back(ids[i]);
        // Marked as made from the building (card 53E's space source reads its rooms as the building's cells).
        if (const Object* o = doc.find(ids[i])) {
            auto us = o->userStrings;
            us.push_back({kFrom, listFrom[i]});
            doc.setObjectUserStrings(ids[i], us);
        }
        if (listColour[i] != ON_Color(ON_Color::UnsetColor)) doc.setObjectColor(ids[i], listColour[i]);
        const std::string& w = listWhat[i];
        if (w == "level") ++R.levels;
        else if (w == "slab") ++R.slabs;
        else if (w == "room") ++R.rooms;
        else if (w == "stair") ++R.stairs;
        else if (w == "column") ++R.columns;
        else if (w == "beam") ++R.beams;
        else if (w == "curtain") ++R.curtainWalls;
        else if (w == "wall") ++R.walls;
        else if (w == "window") ++R.windows;
        else if (w == "door") ++R.doors;
    }
    for (const auto& [w, n] : refused) R.left.push_back(tr("%1 %2 refused (%3)", std::to_string(n), w, firstWhy));
    R.levelsKept = int(keptLevels.size());
    R.slabsKept = int(keptSlabs.size());
    for (ObjectId id : keptLevels) R.objects.push_back(id);
    for (ObjectId id : keptSlabs) R.objects.push_back(id);
    R.levels += R.levelsKept, R.slabs += R.slabsKept;

    // read_building's summary rides on the slabs: moved to a piece that stays.
    std::set<ObjectId> gone(remove.begin(), remove.end());
    gone.insert(structDone.begin(), structDone.end());
    for (const Building& B : buildings) {
        if (B.run.empty()) continue;
        std::string summary;
        for (ObjectId id : B.docPieces)
            if (gone.count(id))
                if (const Object* o = doc.find(id); o && summary.empty()) summary = userString(*o, kSummary);
        bool placed = summary.empty();
        for (ObjectId id : B.docPieces) {
            const Object* o = doc.find(id);
            if (!o || gone.count(id)) continue;
            auto us = o->userStrings;
            bool changed = false;
            for (auto& [k, v] : us)
                if (k == kArgs) {
                    massbuilding::Options mo = massbuilding::Options::parse(v);
                    if (mo.live) {
                        mo.live = false;
                        v = mo.toText();
                        changed = true;
                    }
                }
            if (!placed && !userString(*o, "building.part").empty()) {
                us.push_back({kSummary, summary});
                placed = changed = true;
            }
            if (changed) doc.setObjectUserStrings(id, us);
        }
    }
    for (ObjectId id : gone)
        if (doc.find(id)) {
            doc.remove(id);
            ++R.removed;
        }

    R.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    R.ok = !R.objects.empty();
    if (!R.ok) {
        R.why = firstWhy.empty() ? tr("Nothing could be made into objects.") : firstWhy;
        if (!R.left.empty()) R.why += " (" + R.left.front() + ")";
        return R;
    }
    char t[32];
    std::snprintf(t, sizeof t, "%.2f", R.seconds);
    R.said = tr("%1 made into objects in %2 s: %3 levels (%4 kept), %5 slabs (%6 kept), %7 rooms, %8 stairs,",
                R.buildings == 1 ? tr("The building") : tr("%1 buildings", std::to_string(R.buildings)), t, std::to_string(R.levels), std::to_string(R.levelsKept),
                std::to_string(R.slabs), std::to_string(R.slabsKept), std::to_string(R.rooms), std::to_string(R.stairs));
    R.said += " " + tr("%1 columns, %2 beams, %3 curtain walls, %4 walls, %5 windows, %6 doors; %7 pieces taken out.", std::to_string(R.columns), std::to_string(R.beams),
                       std::to_string(R.curtainWalls), std::to_string(R.walls), std::to_string(R.windows), std::to_string(R.doors), std::to_string(R.removed));
    bool anyRun = false;
    for (const Building& B : buildings) anyRun = anyRun || !B.run.empty();
    if (anyRun) R.said += " " + tr("It no longer follows its mass: to build on a changed mass, run BuildingFromMass again.");
    R.said += " " + tr("Balconies, partitions, trims and the roof stay pieces.");
    if (!R.left.empty()) {
        R.said += " " + tr("Not made into objects:") + " ";
        for (size_t i = 0; i < R.left.size(); ++i) R.said += (i ? "; " : "") + R.left[i];
        R.said += ".";
    }
    return R;
}

}  // namespace dn::arch::frombuilding
