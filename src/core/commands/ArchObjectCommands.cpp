// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35A (docs/commands/arch_objects_semantics.md): the commands making and changing architecture objects
// (core/arch/ArchObject.h): ArchLevel, ArchGrid, ArchWall, ArchDoor, ArchWindow, ArchRoom, ArchSlab, ArchStair, ArchRoof,
// ArchSet and ArchRelease. Options are typed Name=Value (or the name, then the value); sizes are in the model's units.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Tr.h"
#include "core/SketchModel.h"
#include "core/arch/ArchObject.h"
#include "core/arch/ComponentBuild.h"
#include "core/arch/Placement.h"
#include "core/commands/ArchCommandBase.h"

namespace dn {

namespace {

using arch::Kind;
using namespace archcmd;  // the options and the command base (shared with batch 53's commands)

// ======================================================================================================== ArchLevel

class ArchLevelCommand : public ArchCommand {
public:
    ArchLevelCommand() : ArchCommand("ArchLevel")
    {
        addOpt(text("Name", "name"));
        addOpt(Opt{"Elevation", Opt::Number, "elevation", {}, {}, false});  // unset: on top of the highest level
        addOpt(num("Height", "storey_height"));
        addOpt(Opt{"Count", Opt::Number, "", "1", {}, false});
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        Prompt p = prompt();
        if (ctx.optionsWaiting) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        if (in.kind == Input::Kind::Text)
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        return cont(prompt(), tr("Type options (Name=Value), then press Enter."));
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Press Enter to add the level");
        p.options = states();
        return p;
    }
    Step finish(CommandContext& ctx)
    {
        const int count = std::clamp(int(parseNumber(opt("Count")->value).value_or(1)), 1, 200);
        json::Value base = params();
        std::string msg, why;
        std::optional<double> elev;
        if (const json::Value* e = base.get("elevation")) elev = e->n;
        for (int i = 0; i < count; ++i) {
            json::Value p = base;
            if (i > 0 || count > 1) {
                json::Value q = json::Value::object();
                for (const auto& [k, v] : p.fields)
                    if (k != "name" && k != "elevation") q.set(k, v);
                p = q;
                if (elev) p.set("elevation", json::Value::number(*elev + i * base.num("storey_height", arch::mm(ctx.doc, 3000))));
            }
            const ObjectId id = arch::create(ctx.doc, Kind::Level, p, {}, &why);
            if (!id) return cont(prompt(), why);
            const Object* o = ctx.doc.find(id);
            const auto d = o ? arch::dataOf(*o) : std::nullopt;
            if (o && d)
                msg += (msg.empty() ? "" : " ") + tr("%1 at %2, storey height %3.", o->name, number(d->params.num("elevation", 0)),
                                                     number(d->params.num("storey_height", 0)));
        }
        return done(msg);
    }
};

// ======================================================================================================== ArchGrid

class ArchGridCommand : public ArchCommand {
public:
    ArchGridCommand() : ArchCommand("ArchGrid") { addOpt(text("Name", "name")); }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (auto p = pointOf(ctx, in)) {
            if (!m_a) {
                m_a = *p;
                ctx.lastPoint = *p;
                return cont(prompt());
            }
            std::string why;
            const ObjectId id = arch::create(ctx.doc, Kind::Grid, params(), {*m_a, *p}, &why);
            if (!id) return cont(prompt(), why);
            return done(tr("Grid line %1 made.", ctx.doc.find(id)->name));
        }
        if (in.kind == Input::Kind::Text)
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        return cont(prompt(), tr("Pick a point."));
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_a && cursor.IsValid()) pv.shapes.push_back({*m_a, cursor});
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_a ? tr("End of the grid line") : tr("Start of the grid line");
        p.options = states();
        return p;
    }
    std::optional<ON_3dPoint> m_a;
};

// ======================================================================================================== ArchWall

class ArchWallCommand : public ArchCommand {
public:
    ArchWallCommand() : ArchCommand("ArchWall")
    {
        addOpt(num("Thickness", "thickness"));
        addOpt(num("Height", "height"));
        addOpt(choice("Location", "location", {"Center", "Inside", "Outside"}, "Center"));
        addOpt(text("Level", "level"));
        addOpt(num("BaseOffset", "base_offset"));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_curves = selectedCurves(ctx.doc, false);
        m_rooms = selectedOf(ctx.doc, {Kind::Room});
        if (!m_curves.empty() || !m_rooms.empty()) {
            m_fromSelection = true;
            Prompt p = prompt();
            if (ctx.optionsWaiting) p.enterAfterOptions = true;
            return cont(p);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text && lower(in.text).rfind("location", 0) == 0) m_locationTyped = true;
        if (m_fromSelection) {
            if (in.kind == Input::Kind::Enter) return fromSelection(ctx);
            if (in.kind == Input::Kind::Text)
                if (auto m = typedOption(in.text)) return cont(prompt(), *m);
            return cont(prompt(), tr("Press Enter to make the walls."));
        }
        if (in.kind == Input::Kind::Enter) return m_pts.size() >= 2 ? finish(ctx, false) : cancelled();
        if (in.kind == Input::Kind::Text) {
            const std::string t = lower(in.text);
            if ((t == "close" || t == "c") && m_pts.size() >= 3) return finish(ctx, true);
            if (t == "undo" || t == "u") {
                if (!m_pts.empty()) m_pts.pop_back();
                return cont(prompt());
            }
            if (!parsePoint(in.text, ctx.cplane, ctx.lastPoint))
                if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        }
        if (auto p = pointOf(ctx, in)) {
            m_pts.push_back(*p);
            ctx.lastPoint = *p;
            return cont(prompt());
        }
        return cont(prompt(), tr("Pick the wall's points; Enter when done, Close to close it."));
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_pts.empty()) return pv;
        PreviewPolyline l = m_pts;
        if (cursor.IsValid()) l.push_back(cursor);
        pv.shapes.push_back(l);
        pv.markers = m_pts;
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_fromSelection) p.text = tr("Press Enter to make walls along the selected curves and rooms");
        else if (m_pts.empty()) p.text = tr("Start of the wall");
        else p.text = tr("Next point of the wall. Press Enter when done");
        p.options = states();
        if (!m_fromSelection && m_pts.size() >= 3) p.options.push_back({"Close", {}});
        if (!m_fromSelection && !m_pts.empty()) p.options.push_back({"Undo", {}});
        if (!m_pts.empty()) p.orthoFrom = m_pts.back();
        return p;
    }
    Step report(CommandContext& ctx, const std::vector<ObjectId>& made, const std::string& why)
    {
        if (made.empty()) return cont(prompt(), why.empty() ? tr("No wall made.") : why);
        ctx.doc.setSelection(made);
        return done(made.size() == 1 ? tr("1 wall made.") : tr("%1 walls made (joined at their corners).", std::to_string(made.size())));
    }
    Step finish(CommandContext& ctx, bool closed)
    {
        std::string why;
        return report(ctx, arch::addWalls(ctx.doc, m_pts, closed, params(), &why), why);
    }
    Step fromSelection(CommandContext& ctx)
    {
        std::vector<ObjectId> made;
        std::string why;
        for (ObjectId id : m_curves)
            if (const Object* o = ctx.doc.find(id))
                if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) {
                    std::vector<ON_3dPoint> pts;
                    bool closed = false;
                    if (!cornersOf(*c, pts, closed)) continue;
                    // A closed outline goes counterclockwise, so Inside is inside it.
                    if (closed) {
                        double a = 0;
                        for (size_t i = 0; i < pts.size(); ++i) a += pts[i].x * pts[(i + 1) % pts.size()].y - pts[(i + 1) % pts.size()].x * pts[i].y;
                        if (a < 0) std::reverse(pts.begin(), pts.end());
                    }
                    const auto ids = arch::addWalls(ctx.doc, pts, closed, params(), &why);
                    made.insert(made.end(), ids.begin(), ids.end());
                }
        for (ObjectId id : m_rooms) {
            json::Value p = params();
            // Round a room the walls stand outside it (the room keeps its size) unless Location was typed.
            if (!m_locationTyped) p.set("location", json::Value::string("outside"));
            const auto ids = arch::addWallsRound(ctx.doc, id, p, &why);
            made.insert(made.end(), ids.begin(), ids.end());
        }
        return report(ctx, made, why);
    }
    std::vector<ON_3dPoint> m_pts;
    bool m_fromSelection = false, m_locationTyped = false;
    std::vector<ObjectId> m_curves, m_rooms;
};

// ======================================================================================================== ArchDoor, ArchWindow

class ArchOpeningCommand : public ArchCommand {
public:
    explicit ArchOpeningCommand(Kind kind) : ArchCommand(kind == Kind::Door ? "ArchDoor" : "ArchWindow"), m_kind(kind)
    {
        addOpt(num("Width", "width"));
        addOpt(num("Height", "height"));
        if (kind == Kind::Window) addOpt(num("Sill", "sill"));
        addOpt(Opt{"Along", Opt::Number, "along", {}, {}, false});
        // Card 50C (docs/commands/batch50_components.md "50C"): the component type (any door or window type, a
        // document's own, a 49B style window by id or alias) and how it is placed on a host that is no 35A wall:
        // Facade (S and Z read where it is clicked), Plan (straight down onto a roof: a skylight) or Free (a point and
        // its normal). On a 35A wall it is a 35A door or window as ever (Facade).
        addOpt(text("Type", "", true));
        addOpt(choice("Place", "", {"Facade", "Plan", "Free"}, "Facade"));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const auto walls = selectedOf(ctx.doc, {Kind::Wall});
        if (walls.size() == 1) {
            m_wall = walls[0];
            Prompt p = prompt();
            if (ctx.optionsWaiting) p.enterAfterOptions = true;
            return cont(p);
        }
        if (ctx.doc.selected().size() == 1)  // card 50C: one host selected (a solid, an extrusion, a Sketch solid)
            if (const Object* o = ctx.doc.find(ctx.doc.selected()[0]); o && canHost(*o)) m_host = o->id;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) {
            if (m_wall) return place(ctx, std::nullopt);
            if (m_host) return cont(prompt(), tr("Click where it goes on the host (or type a point)."));
            return cancelled();
        }
        if (in.kind == Input::Kind::Face) {
            const Object* o = ctx.doc.find(in.object);
            if (o && arch::kindOf(*o) == Kind::Wall) {
                m_wall = in.object, m_host = 0;
                return place(ctx, in.point);
            }
            if (o && canHost(*o)) {  // card 50C
                m_host = in.object, m_wall = 0;
                return placeOn(ctx, in.point);
            }
            return cont(prompt(), tr("Click a wall made with ArchWall, or a solid, extrusion or Sketch solid to place it on."));
        }
        if (in.kind == Input::Kind::Text && !parsePoint(in.text, ctx.cplane, ctx.lastPoint))
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        if (m_wall)
            if (auto p = pointOf(ctx, in)) return place(ctx, *p);
        if (m_host)
            if (auto p = pointOf(ctx, in)) return placeOn(ctx, *p);
        return cont(prompt(), m_wall || m_host ? tr("Pick a point on the wall, or press Enter.") : tr("Click the wall."));
    }

private:
    static bool canHost(const Object& o)
    {
        if (arch::isArch(o) || place::isPlaced(o)) return false;
        const ON_Geometry* g = o.geometry.get();
        if (const ON_Brep* b = ON_Brep::Cast(g)) return b->IsSolid() || SketchModel::isSketch(*g);
        return ON_Extrusion::Cast(g) != nullptr;
    }
    Prompt prompt() const
    {
        Prompt p;
        const bool door = m_kind == Kind::Door;
        if (m_wall) {
            p.text = door ? tr("Point on the wall for the door's middle. Press Enter for Along= (or the middle)")
                          : tr("Point on the wall for the window's middle. Press Enter for Along= (or the middle)");
        } else if (m_host) {
            p.text = door ? tr("Click the host where the door goes") : tr("Click the host where the window goes");
            p.pickFaces = true;
        } else {
            p.text = door ? tr("Click the wall where the door goes") : tr("Click the wall where the window goes");
            p.pickFaces = true;
        }
        p.options = states();
        return p;
    }
    // The type typed (an id or a 49B alias), "" for the kind's own, "?" when there is none such (`why`).
    std::string typeId(const Document& doc, std::string& why) const
    {
        const Opt* o = opt("Type");
        const std::string v = o ? o->value : std::string();
        if (v.empty() || lower(v) == "default") return {};
        if (component::find(&doc, v)) return v;
        if (const std::string a = component::typeIdFor(&doc, v); !a.empty()) return a;
        why = tr("There is no component type %1 (ComponentType List shows them).", v);
        return "?";
    }
    Step place(CommandContext& ctx, const std::optional<ON_3dPoint>& at)
    {
        const Opt* pl = opt("Place");
        if (pl && !pl->value.empty() && pl->value != "Facade")
            return cont(prompt(), tr("On a 35A wall a door or window is placed on its facade (Place=Facade); Plan and Free are for other hosts."));
        std::string why;
        const std::string type = typeId(ctx.doc, why);
        if (type == "?") return cont(prompt(), why);
        json::Value p = params();
        if (!type.empty()) p.set("type", json::Value::string(type));
        if (at) {
            json::Value q = json::Value::object();
            for (const auto& [k, v] : p.fields)
                if (k != "along") q.set(k, v);
            p = q;
        }
        const ObjectId id = arch::addOpening(ctx.doc, m_kind, m_wall, p, at, &why);
        if (!id) return cont(prompt(), why);
        ctx.doc.setSelection({id});
        const Object* o = ctx.doc.find(id);
        const Info d = o ? arch::details(ctx.doc, *o) : Info();
        std::string connects;
        if (const Info* c = d.get("connects"); c && c->list.size() == 2) connects = c->list[0].text + " - " + c->list[1].text;
        const auto data = o ? arch::dataOf(*o) : std::nullopt;
        const double along = data ? data->params.num("along", 0) : 0;
        return done(m_kind == Kind::Door ? tr("Door made %1 along its wall, between %2.", number(along), connects)
                                         : tr("Window made %1 along its wall, between %2.", number(along), connects));
    }
    // Card 50C: on any other host, a placed component (core/arch/Placement.h).
    Step placeOn(CommandContext& ctx, const ON_3dPoint& at)
    {
        std::string why;
        std::string type = typeId(ctx.doc, why);
        if (type == "?") return cont(prompt(), why);
        if (type.empty()) type = component::defaultArchType(m_kind == Kind::Door);
        place::Request r;
        r.type = type;
        r.host = m_host;
        const Opt* pl = opt("Place");
        const std::string mode = pl ? lower(pl->value) : std::string();
        r.at.mode = mode == "plan" ? place::Mode::Plan : mode == "free" ? place::Mode::Point : place::Mode::Facade;
        r.near = at;
        const json::Value p = params();
        if (p.get("width")) r.sizes.set("width", json::Value::number(p.num("width")));
        if (p.get("height")) r.sizes.set("height", json::Value::number(p.num("height")));
        if (r.at.mode == place::Mode::Facade) {
            if (m_kind == Kind::Door) r.at.z = 0, r.haveZ = true;
            else if (p.get("sill")) r.at.z = p.num("sill"), r.haveZ = true;
        }
        const place::Result res = place::place(ctx.doc, r);
        if (!res.ok)
            return cont(prompt(), tr("Refused: %1.", res.why) + (res.nearest.empty() ? std::string() : " " + tr("Nearest that fits: %1.", res.nearest)));
        ctx.doc.setSelection({res.id});
        return done(res.said);
    }
    Kind m_kind;
    ObjectId m_wall = 0;
    ObjectId m_host = 0;  // card 50C: a host that is no 35A wall
};

// ======================================================================================================== ArchRoom

class ArchRoomCommand : public ArchCommand {
public:
    ArchRoomCommand() : ArchCommand("ArchRoom")
    {
        addOpt(text("Name", "name"));
        addOpt(text("Use", "use"));
        addOpt(text("Level", "level"));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_curves = selectedCurves(ctx.doc, true);
        if (!m_curves.empty()) {
            Prompt p = prompt();
            if (ctx.optionsWaiting) p.enterAfterOptions = true;
            return cont(p);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return m_curves.empty() ? cancelled() : fromCurves(ctx);
        if (in.kind == Input::Kind::Text && !parsePoint(in.text, ctx.cplane, ctx.lastPoint))
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        if (auto p = pointOf(ctx, in)) {
            std::string why;
            const ObjectId id = arch::addRoomAt(ctx.doc, *p, params(), &why);
            if (!id) return cont(prompt(), why);
            return said(ctx, id);
        }
        return cont(prompt(), tr("Pick a point inside the walls."));
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_curves.empty() ? tr("Point inside the walls for the room") : tr("Press Enter to make rooms of the selected closed curves");
        p.options = states();
        p.noSnap = m_curves.empty();
        return p;
    }
    Step said(CommandContext& ctx, ObjectId id)
    {
        ctx.doc.setSelection({id});
        const Object* o = ctx.doc.find(id);
        const auto d = o ? arch::dataOf(*o) : std::nullopt;
        return done(tr("Room %1 made: %2 square units, clear height %3.", o ? o->name : std::string(), number(d ? d->facts.num("area", 0) : 0),
                       number(d ? d->facts.num("clear_height", 0) : 0)));
    }
    Step fromCurves(CommandContext& ctx)
    {
        std::vector<ObjectId> made;
        std::string why;
        for (ObjectId cid : m_curves)
            if (const Object* o = ctx.doc.find(cid))
                if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) {
                    std::vector<ON_3dPoint> pts;
                    bool closed = false;
                    if (!cornersOf(*c, pts, closed) || !closed) continue;
                    json::Value p = params();
                    if (m_curves.size() > 1) {
                        json::Value q = json::Value::object();
                        for (const auto& [k, v] : p.fields)
                            if (k != "name") q.set(k, v);
                        p = q;
                    }
                    if (const ObjectId id = arch::addRoomOutline(ctx.doc, pts, p, &why)) made.push_back(id);
                }
        if (made.empty()) return cont(prompt(), why.empty() ? tr("No room made.") : why);
        if (made.size() == 1) return said(ctx, made[0]);
        ctx.doc.setSelection(made);
        return done(tr("%1 rooms made.", std::to_string(made.size())));
    }
    std::vector<ObjectId> m_curves;
};

// ======================================================================================================== ArchSlab

class ArchSlabCommand : public ArchCommand {
public:
    ArchSlabCommand() : ArchCommand("ArchSlab")
    {
        addOpt(num("Thickness", "thickness"));
        addOpt(text("Level", "level"));
        addOpt(num("TopOffset", "top_offset"));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_sources = selectedCurves(ctx.doc, true);
        for (ObjectId id : selectedOf(ctx.doc, {Kind::Room})) m_sources.push_back(id);
        if (!m_sources.empty()) {
            Prompt p = prompt();
            if (ctx.optionsWaiting) p.enterAfterOptions = true;
            return cont(p);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return m_sources.empty() ? cancelled() : make(ctx, m_sources);
        if (in.kind == Input::Kind::Curve) return make(ctx, {ObjectId(in.object)});
        if (in.kind == Input::Kind::Text)
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        return cont(prompt(), tr("Pick a closed curve or a room."));
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_sources.empty()) {
            p.text = tr("Closed curve or room for the slab");
            p.pickCurve = true;
        } else {
            p.text = tr("Press Enter to make slabs of the selected curves and rooms");
        }
        p.options = states();
        return p;
    }
    Step make(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        std::vector<ObjectId> made;
        std::string why;
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            json::Value p = params();
            std::vector<ON_3dPoint> pts;
            if (arch::kindOf(*o) == Kind::Room) {
                p.set("room", json::Value::number(double(id)));
            } else if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) {
                bool closed = false;
                if (!cornersOf(*c, pts, closed) || !closed) {
                    why = tr("A slab needs a closed polyline or a room.");
                    continue;
                }
            }
            if (const ObjectId s = arch::create(ctx.doc, Kind::Slab, p, pts, &why)) made.push_back(s);
        }
        if (made.empty()) return cont(prompt(), why.empty() ? tr("No slab made.") : why);
        ctx.doc.setSelection(made);
        return done(made.size() == 1 ? tr("1 slab made.") : tr("%1 slabs made.", std::to_string(made.size())));
    }
    std::vector<ObjectId> m_sources;
};

// ======================================================================================================== ArchStair

class ArchStairCommand : public ArchCommand {
public:
    ArchStairCommand() : ArchCommand("ArchStair")
    {
        addOpt(text("From", "from_level"));
        addOpt(text("To", "to_level"));
        addOpt(num("Width", "width"));
        addOpt(choice("Shape", "shape", {"Straight", "U"}, "Straight"));
        addOpt(yesNo("Rails", "rails", true));
        addOpt(num("MaxRiser", "max_riser"));
    }
    Step start(CommandContext&, const std::string&) override { return cont(prompt()); }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text && !parsePoint(in.text, ctx.cplane, ctx.lastPoint))
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        if (auto p = pointOf(ctx, in)) {
            if (!m_a) {
                m_a = *p;
                ctx.lastPoint = *p;
                return cont(prompt());
            }
            std::string why;
            const ObjectId id = arch::create(ctx.doc, Kind::Stair, params(), {*m_a, *p}, &why);
            if (!id) return cont(prompt(), why);
            ctx.doc.setSelection({id});
            const auto d = arch::dataOf(*ctx.doc.find(id));
            return done(tr("Stair made: %1 risers of %2, going %3, run %4.", number(d->facts.num("risers", 0)), number(d->facts.num("riser", 0)),
                           number(d->facts.num("going", 0)), number(d->facts.num("run", 0))));
        }
        return cont(prompt(), tr("Pick a point."));
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_a && cursor.IsValid()) pv.guides.push_back({*m_a, cursor});
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = m_a ? tr("Direction going up") : tr("Start of the stair (the first riser's left end)");
        p.options = states();
        if (m_a) p.orthoFrom = *m_a;
        return p;
    }
    std::optional<ON_3dPoint> m_a;
};

// ======================================================================================================== ArchRoof

class ArchRoofCommand : public ArchCommand {
public:
    ArchRoofCommand() : ArchCommand("ArchRoof")
    {
        addOpt(choice("Type", "type", {"Gable", "Hip", "Flat", "Mono", "Sawtooth"}, "Gable"));
        addOpt(num("Pitch", "pitch"));
        addOpt(num("Overhang", "overhang"));
        addOpt(choice("Ridge", "ridge", {"Long", "Short"}, "Long"));
        addOpt(num("Parapet", "parapet_height"));
        addOpt(num("Teeth", "teeth"));
    }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (ready(ctx)) {
            Prompt p = prompt();
            if (ctx.optionsWaiting) p.enterAfterOptions = true;
            return cont(p);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return ready(ctx) ? make(ctx) : cancelled();
        if (in.kind == Input::Kind::Text)
            if (auto m = typedOption(in.text)) return cont(prompt(), *m);
        return cont(prompt(), tr("Select walls or a closed curve, then press Enter."));
    }

private:
    bool ready(CommandContext& ctx) const
    {
        return !selectedOf(ctx.doc, {Kind::Wall}).empty() || !selectedCurves(ctx.doc, true).empty();
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Select the walls (or a closed outline) for the roof. Press Enter when done");
        p.selectObjects = true;
        p.options = states();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        json::Value p = params();
        std::string why;
        ObjectId id = 0;
        const auto walls = selectedOf(ctx.doc, {Kind::Wall});
        if (!walls.empty()) {
            json::Value list = json::Value::array();
            for (ObjectId w : walls) list.push(json::Value::number(double(w)));
            p.set("walls", std::move(list));
            id = arch::create(ctx.doc, Kind::Roof, p, {}, &why);
        } else {
            for (ObjectId cid : selectedCurves(ctx.doc, true))
                if (const ON_Curve* c = ON_Curve::Cast(ctx.doc.find(cid)->geometry.get())) {
                    std::vector<ON_3dPoint> pts;
                    bool closed = false;
                    if (cornersOf(*c, pts, closed) && closed) {
                        id = arch::create(ctx.doc, Kind::Roof, p, pts, &why);
                        break;
                    }
                }
        }
        if (!id) return cont(prompt(), why.empty() ? tr("No roof made.") : why);
        ctx.doc.setSelection({id});
        const auto d = arch::dataOf(*ctx.doc.find(id));
        return done(tr("Roof made: %1, top at %2.", d->params.str("type", ""), number(d->facts.num("ridge_height", 0))));
    }
};

// ======================================================================================================== ArchSet

class ArchSetCommand : public ArchCommand {
public:
    ArchSetCommand() : ArchCommand("ArchSet") {}
    Step start(CommandContext& ctx, const std::string&) override
    {
        m_ids = selectedArch(ctx.doc);
        addPlaced(ctx);
        Prompt p = prompt(ctx);
        if (ctx.optionsWaiting && !m_ids.empty()) p.enterAfterOptions = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_ids.empty()) {
            if (in.kind == Input::Kind::Enter) {
                m_ids = selectedArch(ctx.doc);
                addPlaced(ctx);
                if (m_ids.empty()) return cancelled(tr("No architecture object selected."));
                return cont(prompt(ctx));
            }
            if (in.kind == Input::Kind::Text) return take(ctx, in.text);
            return cont(prompt(ctx));
        }
        if (in.kind == Input::Kind::Enter) return apply(ctx);
        if (in.kind == Input::Kind::Text) return take(ctx, in.text);
        return cont(prompt(ctx), tr("Type Name=Value, then press Enter."));
    }

private:
    Step take(CommandContext& ctx, const std::string& text)
    {
        std::string name = text, value;
        if (m_waiting) {
            name = *m_waiting;
            value = text;
            m_waiting.reset();
        } else if (const size_t eq = text.find('='); eq != std::string::npos) {
            name = text.substr(0, eq);
            value = text.substr(eq + 1);
        } else {
            if (keyFor(ctx, name).empty()) return cont(prompt(ctx), tr("No parameter %1 here.", text));
            m_waiting = name;
            return cont(prompt(ctx), tr("%1:", name));
        }
        const std::string k = keyFor(ctx, name);
        if (k.empty()) return cont(prompt(ctx), tr("No parameter %1 here.", name));
        json::Value v;
        const std::string l = lower(value);
        if (auto n = parseNumber(value)) v = json::Value::number(*n);
        else if (l == "yes" || l == "true" || l == "on") v = json::Value::boolean(true);
        else if (l == "no" || l == "false" || l == "off") v = json::Value::boolean(false);
        else {
            std::string s = value;
            if (k == "name" || k == "use") std::replace(s.begin(), s.end(), '_', ' ');
            v = json::Value::string(k == "name" || k == "use" || k == "level" || k == "from_level" || k == "to_level" ? s : lower(s));
        }
        m_patch.set(k, v);
        return cont(prompt(ctx));
    }
    // Card 50C: placed components (a Sketch window, a window on a solid, a baked Building Rules window) are changed
    // here too: Type= (any placeable type, by id or 49B alias), Width=, Height= and their type's parameters.
    void addPlaced(CommandContext& ctx)
    {
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && place::isPlaced(*o) && std::find(m_ids.begin(), m_ids.end(), id) == m_ids.end())
                m_ids.push_back(id);
    }
    static std::vector<std::string> placedKeys(const Document& doc, const Object& o)
    {
        std::vector<std::string> keys{"type", "width", "height"};
        const Info d = place::details(doc, o);
        if (const Info* t = d.get("type"))
            if (component::TypePtr ty = component::find(&doc, t->text))
                for (const auto& p : ty->params)
                    if (std::find(keys.begin(), keys.end(), p.key) == keys.end()) keys.push_back(p.key);
        return keys;
    }
    // The parameter key a typed name means for the selected objects ("" none).
    std::string keyFor(CommandContext& ctx, const std::string& name) const
    {
        if (squash(name) == "name") return "name";
        for (ObjectId id : m_ids)
            if (const Object* o = ctx.doc.find(id); o && place::isPlaced(*o))
                for (const std::string& k : placedKeys(ctx.doc, *o))
                    if (squash(k) == squash(name)) return k;
        for (ObjectId id : m_ids)
            if (const Object* o = ctx.doc.find(id))
                for (const auto& [k, w] : arch::paramKeys(arch::kindOf(*o)))
                    if (squash(k) == squash(name)) return k;
        return {};
    }
    Prompt prompt(CommandContext& ctx) const
    {
        Prompt p;
        if (m_ids.empty()) {
            p.text = tr("Select architecture objects to change. Press Enter when done");
            p.selectObjects = true;
            return p;
        }
        p.text = tr("Parameters to change (Name=Value). Press Enter to apply");
        const Object* o = ctx.doc.find(m_ids[0]);
        if (o && place::isPlaced(*o)) {  // card 50C
            const Info d = place::details(ctx.doc, *o);
            for (const std::string& k : placedKeys(ctx.doc, *o)) {
                std::string s = "-";
                if (const json::Value* v = m_patch.get(k)) s = v->isNumber() ? number(v->n) : v->isString() ? v->s : v->isBool() ? (v->b ? "Yes" : "No") : "-";
                else if (const Info* x = d.get(k)) s = x->kind == Info::Kind::Number ? number(x->number) : x->text;
                p.options.push_back({camel(k), s});
            }
            return p;
        }
        const auto d = o ? arch::dataOf(*o) : std::nullopt;
        if (!d) return p;
        p.options.push_back({"Name", m_patch.get("name") ? m_patch.str("name") : (o->name.empty() ? "-" : o->name)});
        for (const auto& [k, w] : arch::paramKeys(d->kind)) {
            if (k == "loops" || k == "walls" || k == "grid_start" || k == "grid_end" || k == "host" || k == "room" || k == "grid_at" || k == "start_column" ||
                k == "end_column" || k == "edges")
                continue;
            const json::Value* v = m_patch.get(k) ? m_patch.get(k) : d->params.get(k);
            std::string s = "-";
            if (v && v->isNumber()) s = number(v->n);
            else if (v && v->isBool()) s = v->b ? "Yes" : "No";
            else if (v && v->isString()) {
                if (const Object* t = arch::byKey(ctx.doc, v->s)) s = t->name.empty() ? std::to_string(t->id) : t->name;
                else s = v->s.empty() ? "-" : v->s;
                std::replace(s.begin(), s.end(), ' ', '_');
            }
            p.options.push_back({camel(k), s});
        }
        return p;
    }
    Step apply(CommandContext& ctx)
    {
        if (m_patch.fields.empty()) return cancelled(tr("Nothing changed."));
        std::vector<std::string> changes, notes;
        int changed = 0;
        std::string firstWhy;
        size_t followed = 0;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (place::isPlaced(*o)) {  // card 50C: its type and own values
                std::string type;
                json::Value values = json::Value::object();
                for (const auto& [key, v] : m_patch.fields) {
                    if (key == "type") type = v.isString() ? v.s : std::string();
                    else if (key != "name") values.set(key, v);
                }
                if (const json::Value* n = m_patch.get("name"); n && n->isString()) ctx.doc.setObjectName(id, n->s);
                const place::Result r = place::setType(ctx.doc, id, type, values);
                if (!r.ok) {
                    if (firstWhy.empty()) firstWhy = r.why;
                    continue;
                }
                ++changed, ++followed;
                notes.push_back(r.said);
                continue;
            }
            const Kind k = arch::kindOf(*o);
            json::Value patch = json::Value::object();
            for (const auto& [key, v] : m_patch.fields) {
                bool has = key == "name";
                for (const auto& [n, w] : arch::paramKeys(k)) has = has || n == key;
                if (has) patch.set(key, v);
            }
            if (patch.fields.empty()) continue;
            std::string why;
            arch::Report r;
            if (!arch::setParams(ctx.doc, id, patch, &why, &r)) {
                if (firstWhy.empty()) firstWhy = why;
                continue;
            }
            ++changed;
            followed += r.rebuilt.size();
            for (const auto& c : r.changes)
                if (std::find(changes.begin(), changes.end(), c) == changes.end()) changes.push_back(c);
            for (const auto& n : r.notes) notes.push_back(n);
        }
        if (!changed) return cont(prompt(ctx), firstWhy.empty() ? tr("None of the selected objects has those parameters.") : firstWhy);
        std::string msg = tr("%1 changed, %2 made again.", std::to_string(changed), std::to_string(followed));
        for (size_t i = 0; i < changes.size() && i < 12; ++i) msg += " " + changes[i] + ".";
        if (changes.size() > 12) msg += " ...";
        for (const auto& n : notes) msg += " " + n;
        return done(msg);
    }
    std::vector<ObjectId> m_ids;
    json::Value m_patch = json::Value::object();
};

// ======================================================================================================== ArchRelease

class ArchReleaseCommand : public ArchCommand {
public:
    ArchReleaseCommand() : ArchCommand("ArchRelease") {}
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (has(ctx)) return run(ctx);
        Prompt p;
        p.text = tr("Select architecture objects to make plain. Press Enter when done");
        p.selectObjects = true;
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return has(ctx) ? run(ctx) : cancelled();
        Prompt p;
        p.text = tr("Select architecture objects to make plain. Press Enter when done");
        p.selectObjects = true;
        return cont(p);
    }

private:
    bool has(CommandContext& ctx) const
    {
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && (arch::isArch(*o) || place::isPlaced(*o) || place::isHost(*o))) return true;
        return false;
    }
    Step run(CommandContext& ctx)
    {
        // Card 50C: placed components (Sketch windows and doors ...) with their host and the host's other components.
        int n = place::release(ctx.doc, ctx.doc.selected());
        n += arch::release(ctx.doc, ctx.doc.selected());
        return done(n == 1 ? tr("1 object is plain geometry now.") : tr("%1 objects are plain geometry now.", std::to_string(n)));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ArchLevel", dn::ArchLevelCommand())
DN_COMMAND("ArchGrid", dn::ArchGridCommand())
DN_COMMAND("ArchWall", dn::ArchWallCommand())
DN_COMMAND("ArchDoor", dn::ArchOpeningCommand(dn::arch::Kind::Door))
DN_COMMAND("ArchWindow", dn::ArchOpeningCommand(dn::arch::Kind::Window))
DN_COMMAND("ArchRoom", dn::ArchRoomCommand())
DN_COMMAND("ArchSlab", dn::ArchSlabCommand())
DN_COMMAND("ArchStair", dn::ArchStairCommand())
DN_COMMAND("ArchRoof", dn::ArchRoofCommand())
DN_COMMAND("ArchSet", dn::ArchSetCommand())
DN_COMMAND("ArchRelease", dn::ArchReleaseCommand())
