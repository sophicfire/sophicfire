// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35B (docs/commands/arch_objects_semantics.md): card 35A's architecture objects read straight into card 35C's
// BuildingModel (core/ArchRecognize.h's provider), so read_building, check building and the judge read what the objects
// say instead of recognising their geometry:
//   - rooms: a room object's outline (its area, its box from its floor up to its clear height), named "Room <name>";
//   - walls: the wall objects' solids (the facades read their faces); their openings from the door and window objects
//     (wall, width, height, sill, Opening::object the door's or window's id) with the rooms either side as 35A works
//     them out (the wall's left and right);
//   - levels: the level objects (name, elevation, storey height);
//   - slabs, stairs and roofs (and plain solids) as the other solids; door and window objects are left out (their frames
//     are not shades or masses).
// Plain geometry in the same model is read as 35C reads it (a wall solid with holes, a closed solid named "Room ...").
// A plain "Room <name>" solid with a room object of the same name is that room's volume (intent room / layout
// volumes=true) and is not read twice. When ids are given (the judge's walls=[...] rooms=[...]), those are read.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

#include "core/ArchRecognize.h"
#include "core/arch/ArchFromBuilding.h"  // card 53E: installSpaceSource53
#include "core/arch/ArchObject.h"
#include "core/arch/ArchObjectModel.h"

namespace dn::arch {

namespace {

using namespace detail;

std::string lowerText(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// "Office 1" -> ("Room Office 1", "Office 1"); "Room Office 1" stays.
std::pair<std::string, std::string> roomNames(const std::string& name)
{
    if (isRoomName(name)) {
        std::string rest = name.substr(4);
        const size_t start = rest.find_first_not_of(" _-:");
        return {name, start == std::string::npos ? std::string() : rest.substr(start)};
    }
    return {"Room " + name, name};
}

bool has(const std::vector<ObjectId>& ids, ObjectId id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

bool provide(const Document& doc, const RecognizeOptions& o, BuildingModel& m)
{
    // Only when the model has walls or rooms of 35A (and, with ids given, when some of them are).
    bool any = false;
    for (const Object& obj : doc.objects()) {
        const Kind k = kindOf(obj);
        if (k == Kind::Wall || k == Kind::Room) {
            if (o.walls.empty() && o.rooms.empty()) {
                any = true;
                break;
            }
            if (has(o.walls, obj.id) || has(o.rooms, obj.id)) {
                any = true;
                break;
            }
        }
    }
    if (!any) return false;

    Model am = readModel(doc, false);
    resolve(am);
    const double openingTol = o.openingTol.value_or(2 * m.mm);

    // ---- levels
    std::map<std::string, int> levelIndex;
    for (const LevelR& L : am.levels) {
        Level l;
        l.index = int(m.levels.size());
        l.name = L.name.empty() ? "Level " + std::to_string(l.index + 1) : L.name;
        l.z = L.elev;
        l.height = L.storey;
        levelIndex[L.key] = l.index;
        m.levels.push_back(l);
    }

    // ---- rooms
    std::map<int, ObjectId> roomOfItem;  // 35A room item -> its id when read
    std::set<std::string> objectRoomLabels;
    for (const RoomR& r : am.rooms) objectRoomLabels.insert(lowerText(roomNames(label(am, r.item)).second));
    // Card OPT-AREA: another design option's objects are not read.
    auto left = [&](ObjectId id) {
        if (!o.counts) return false;
        const Object* x = doc.find(id);
        return x && !o.counts(*x);
    };
    auto addObjectRoom = [&](const RoomR& r) {
        const Item& it = am.items[r.item];
        if (r.outline.size() < 3) {
            m.notes.push_back(label(am, r.item) + ": no outline (its walls do not close round it)");
            return;
        }
        Room rm;
        rm.id = it.id;
        std::tie(rm.name, rm.label) = roomNames(label(am, r.item));
        double clear = it.d.facts.num("clear_height", 0);
        if (clear <= 0) {
            const LevelR* L = levelByKey(am, r.level);
            clear = L ? L->storey : 3000 * m.mm;
        }
        for (const auto& q : r.outline) {
            rm.box.Set(ON_3dPoint(q.x, q.y, r.z), rm.box.IsValid());
        }
        rm.box.Set(ON_3dPoint(rm.box.m_min.x, rm.box.m_min.y, r.z + clear), true);
        rm.area = std::abs(signedArea(r.outline));
        rm.plan.assign(r.outline.begin(), r.outline.end());  // card 36A
        const double sx = rm.box.m_max.x - rm.box.m_min.x, sy = rm.box.m_max.y - rm.box.m_min.y;
        rm.shortSide = std::min(sx, sy);
        rm.longSide = std::max(sx, sy);
        rm.height = clear;
        if (auto li = levelIndex.find(r.level); li != levelIndex.end()) rm.level = li->second;
        if (!r.enclosed) m.notes.push_back(rm.name + ": its walls no longer close round it (its last outline is read)");
        roomOfItem[int(r.item)] = rm.id;
        m.rooms.push_back(rm);
    };
    auto addPlainRoom = [&](const Object& obj) {
        Solid s = solidOf(doc, obj, false);
        if (!s.box.IsValid()) return;
        Room rm = roomOfSolid(s);
        // Its level: the one whose floor is nearest its bottom.
        double best = 1e300;
        for (const Level& l : m.levels)
            if (std::abs(l.z - rm.box.m_min.z) < best) best = std::abs(l.z - rm.box.m_min.z), rm.level = l.index;
        m.rooms.push_back(rm);
    };
    if (!o.rooms.empty()) {
        for (ObjectId id : o.rooms) {
            const Object* obj = doc.find(id);
            if (!obj) {
                m.notes.push_back("no object with id " + std::to_string(id) + " (rooms)");
                continue;
            }
            if (kindOf(*obj) == Kind::Room) {
                for (const RoomR& r : am.rooms)
                    if (am.items[r.item].id == id) addObjectRoom(r);
            } else {
                addPlainRoom(*obj);
            }
        }
    } else if (o.findRooms) {
        for (const RoomR& r : am.rooms)
            if (!left(am.items[r.item].id)) addObjectRoom(r);
        for (const Object& obj : doc.objects()) {
            if (!obj.geometry || obj.hidden || !ON_UuidIsNil(obj.space) || isArch(obj) || !isRoomName(obj.name)) continue;
            if (left(obj.id)) continue;
            const std::string lab = lowerText(roomNames(obj.name).second);
            if (objectRoomLabels.count(lab)) continue;  // a room object's volume
            addPlainRoom(obj);
        }
    }
    auto roomInModel = [&](int item) -> ObjectId {
        if (item < 0) return 0;
        auto it = roomOfItem.find(item);
        return it == roomOfItem.end() ? 0 : it->second;
    };

    // ---- walls and their openings
    std::vector<ObjectId> wallIds, plainWalls;
    std::vector<ObjectId> others;
    if (!o.walls.empty()) {
        for (ObjectId id : o.walls) {
            const Object* obj = doc.find(id);
            if (!obj) {
                m.notes.push_back("no object with id " + std::to_string(id) + " (walls)");
                continue;
            }
            const Kind k = kindOf(*obj);
            if (k == Kind::Wall) wallIds.push_back(id);
            else if (k == Kind::None) plainWalls.push_back(id);
            // a door, window, slab ... given as a wall: it is none
        }
    }
    const bool findWalls = o.findWalls && o.walls.empty();
    for (const Object& obj : doc.objects()) {
        if (!obj.geometry || has(o.walls, obj.id) || has(o.rooms, obj.id)) continue;
        if (obj.hidden || !ON_UuidIsNil(obj.space) || left(obj.id)) continue;
        const Kind k = kindOf(obj);
        if (k == Kind::Door || k == Kind::Window || k == Kind::Level || k == Kind::Grid || k == Kind::Room) continue;
        if (k == Kind::Wall) {
            if (findWalls) wallIds.push_back(obj.id);
            continue;
        }
        if (k != Kind::None) {
            others.push_back(obj.id);
            continue;
        }
        if (isRoomName(obj.name)) continue;  // read as a room above (or a room object's volume)
        if (!ON_Brep::Cast(obj.geometry.get()) && !ON_Extrusion::Cast(obj.geometry.get()) && !ON_Mesh::Cast(obj.geometry.get())) continue;
        const bool polysurface = ON_Brep::Cast(obj.geometry.get()) || ON_Extrusion::Cast(obj.geometry.get());
        if (findWalls && polysurface) {
            Solid s = solidOf(doc, obj, true);
            const bool named = lowerText(obj.name).rfind("wall", 0) == 0;
            if (named || !openingsOf(s, openingTol).empty() || !angledOpeningsOf(doc, obj, s, openingTol).empty()) {
                plainWalls.push_back(obj.id);
                continue;
            }
        }
        others.push_back(obj.id);
    }
    std::set<ObjectId> wallSet(wallIds.begin(), wallIds.end());
    for (ObjectId id : wallIds) {
        Wall w;
        w.solid = solidOf(doc, *doc.find(id), true);
        m.walls.push_back(std::move(w));
    }
    auto wallIndex = [&](ObjectId id) -> int {
        for (size_t i = 0; i < m.walls.size(); ++i)
            if (m.walls[i].solid.id == id) return int(i);
        return -1;
    };
    // The plain rooms (when any): the box sides as 35C finds them, added to 35A's left and right.
    std::vector<Room> plainRooms;
    for (const Room& r : m.rooms)
        if (std::none_of(roomOfItem.begin(), roomOfItem.end(), [&](const auto& p) { return p.second == r.id; }))
            plainRooms.push_back(r);
    for (const OpeningR& op : am.openings) {
        if (op.wall < 0) continue;
        const WallR& W = am.walls[size_t(op.wall)];
        const Item& wallItem = am.items[W.item];
        if (!wallSet.count(wallItem.id)) continue;
        const Item& it = am.items[op.item];
        if (!op.fits) {
            m.notes.push_back(label(am, op.item) + " is not cut: " + op.why);
            continue;
        }
        Opening x;
        x.wall = wallItem.id;
        x.object = it.id;
        x.door = op.door;
        x.axis = std::abs(W.n.y) >= std::abs(W.n.x) ? 1 : 0;
        const int a = x.axis, bb = 1 - a;
        const ON_2dPoint c = W.at(op.along);
        const ON_2dPoint inL = c + W.offL * W.n, inR = c - W.offR * W.n;
        x.through[0] = std::min(inL[a], inR[a]);
        x.through[1] = std::max(inL[a], inR[a]);
        const ON_2dPoint e0 = c - (op.w / 2) * W.d, e1 = c + (op.w / 2) * W.d;
        x.along[0] = std::min(e0[bb], e1[bb]);
        x.along[1] = std::max(e0[bb], e1[bb]);
        x.width = x.along[1] - x.along[0];
        if (x.width < op.w * 0.5) x.width = op.w;  // a wall far off the axes: its own width
        x.sill = W.z0 + op.sill;
        x.head = x.sill + op.h;
        x.height = op.h;
        x.area = op.w * op.h;
        x.centre = ON_3dPoint(0, 0, (x.sill + x.head) / 2);
        x.centre[a] = (x.through[0] + x.through[1]) / 2;
        x.centre[bb] = (x.along[0] + x.along[1]) / 2;
        // Its sides: 35A's rooms left and right of the wall (low along the axis first) ...
        const auto [left, right] = roomsBeside(am, op);
        // Card 36A: a wall off the axes keeps its own normal (its left): high is its left side, low its right; it then
        // looks NE, SW ... by that normal rather than by the nearest axis.
        const bool onAxis = std::abs(W.n.x) < 1e-6 || std::abs(W.n.y) < 1e-6;
        const bool leftHigh = onAxis ? W.n[a] > 0 : true;
        x.normal = onAxis ? (a == 0 ? ON_2dVector(1, 0) : ON_2dVector(0, 1)) : W.n;
        x.angled = !onAxis;
        if (x.angled) x.centre = ON_3dPoint(c.x, c.y, x.centre.z);
        const ObjectId lowRoom = roomInModel(leftHigh ? right : left), highRoom = roomInModel(leftHigh ? left : right);
        if (lowRoom) x.low.push_back(lowRoom);
        if (highRoom) x.high.push_back(highRoom);
        // ... and plain rooms beside it found by their boxes.
        if (!plainRooms.empty()) {
            Opening y = x;
            roomSides(y, plainRooms, m.tol);
            for (ObjectId id : y.low)
                if (!has(x.low, id)) x.low.push_back(id);
            for (ObjectId id : y.high)
                if (!has(x.high, id)) x.high.push_back(id);
        }
        const int wi = wallIndex(wallItem.id);
        if (wi >= 0) m.walls[size_t(wi)].openings.push_back(int(m.openings.size()));
        m.openings.push_back(x);
    }
    for (ObjectId id : plainWalls) {
        Wall w;
        w.solid = solidOf(doc, *doc.find(id), true);
        std::vector<Opening> found = openingsOf(w.solid, openingTol);
        if (found.empty()) found = angledOpeningsOf(doc, *doc.find(id), w.solid, openingTol);  // card 36A
        for (Opening& op : found) {
            w.openings.push_back(int(m.openings.size()));
            m.openings.push_back(op);
        }
        m.walls.push_back(std::move(w));
    }
    if (o.readOthers)
        for (ObjectId id : others) {
            const Object* obj = doc.find(id);
            const bool faces = kindOf(*obj) == Kind::Stair || kindOf(*obj) == Kind::Slab || has(o.facesOf, id);
            m.others.push_back(solidOf(doc, *obj, faces));
        }
    completeModel(m, !m.levels.empty());
    if (!m.levels.empty()) {
        for (Level& l : m.levels) l.rooms.clear();
        for (Room& r : m.rooms) {
            if (r.level < 0) continue;
            m.levels[size_t(r.level)].rooms.push_back(r.id);
            if (size_t(r.level) + 1 < m.levels.size() && r.box.m_max.z > m.levels[size_t(r.level) + 1].z + 20 * m.mm) r.spansLevels = true;
        }
    }
    if (m.rooms.empty()) m.notes.push_back("no rooms: ArchRoom (or intent room) makes them; or name a closed solid 'Room <name>'");
    if (m.walls.empty()) m.notes.push_back("no walls");
    return true;
}

}  // namespace

void installBuildingProvider()
{
    setBuildingProvider(provide);
    installSpaceSource53();  // card 53E: the space graph from the objects
}

}  // namespace dn::arch
