// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45E (docs/commands/procedural_architecture.md, 地图导入): ImportOSM, an OpenStreetMap XML file (.osm) the user
// downloaded themselves read into the model as site context (never fetched from the network). Buildings are extruded to
// their height (height, building:levels x StoreyHeight, or DefaultLevels), roads are centre lines with surfaces by their
// type's width, water and green areas are flat surfaces; each class on its own layer (Buildings, Roads, Road Areas,
// Water, Green) in quiet colours, each object with its name and user text (class, type, name, levels, height, width,
// osm:id and every tag as osm:<key>). Coordinates are metres east and north of the map's middle (or Latitude,
// Longitude) in the model's unit; the model's earth location is set to that origin. When the model already has one the
// command asks first: Replace it, or Keep it (the map is then placed round the model's earth anchor point, turned to its
// north). Clip=Radius or Box keeps what lies round the origin. Lengths in the options are metres.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

#include "core/Command.h"
#include "core/DocSettings.h"
#include "core/Tr.h"
#include "core/arch/Osm.h"
#include "core/nodes/ModelContent.h"

namespace dn {

namespace {

namespace osm = dn::arch::osm;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step finished(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmed(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    s = s.substr(a);
    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

std::optional<double> number(const std::string& s)
{
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::string fmt(double v, int decimals = 2)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

std::optional<bool> yesNo(const std::string& v)
{
    const std::string l = lower(v);
    if (l == "yes" || l == "y" || l == "true" || l == "1" || l == "on") return true;
    if (l == "no" || l == "n" || l == "false" || l == "0" || l == "off") return false;
    return std::nullopt;
}

class ImportOsmCommand : public Command {
public:
    const char* name() const override { return "ImportOSM"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        // Options and a path given with the command ("ImportOSM Clip=Radius Radius=300 /maps/site.osm").
        std::string path, why;
        if (!takeWords(args, path, why)) return cancelled(why);
        if (!path.empty()) {
            m_path = path;
            if (ctx.optionsWaiting) {  // more options follow: run on the Enter after them
                Prompt p = filePrompt();
                p.enterAfterOptions = true;
                return cont(p);
            }
            return read(ctx);
        }
        if (ctx.windows() && ctx.askFileToOpen) {
            const auto f = ctx.askFileToOpen(tr("Import an OpenStreetMap file"), ".osm");
            if (!f) return cancelled();
            m_path = *f;
            return read(ctx);
        }
        return cont(filePrompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_stage == Stage::Location) {
            if (in.kind == Input::Kind::Enter) return place(ctx, false);
            if (in.kind == Input::Kind::Text) {
                const std::string l = lower(trimmed(in.text));
                if (l.rfind("re", 0) == 0) return place(ctx, true);
                if (l.rfind("ke", 0) == 0) return place(ctx, false);
            }
            return cont(locationPrompt(ctx), tr("Replace the model's earth location with the map's, or Keep it."));
        }
        if (in.kind == Input::Kind::Enter) {
            if (!m_path.empty()) return read(ctx);
            return cancelled();
        }
        if (in.kind != Input::Kind::Text) return cont(filePrompt());
        const std::string t = trimmed(in.text);
        if (lower(t) == "browse") {
            if (!ctx.askFileToOpen || !ctx.windows()) return cont(filePrompt(), tr("Type the file's path."));
            const auto f = ctx.askFileToOpen(tr("Import an OpenStreetMap file"), ".osm");
            if (!f) return cont(filePrompt());
            m_path = *f;
            return read(ctx);
        }
        std::string path, why;
        if (!takeWords(t, path, why)) return cont(filePrompt(), why);
        if (path.empty()) return cont(filePrompt());
        m_path = path;
        if (ctx.optionsWaiting) return cont(filePrompt());
        return read(ctx);
    }

private:
    enum class Stage { File, Location };

    Prompt filePrompt() const
    {
        Prompt p;
        p.text = tr("OpenStreetMap file (.osm) to import");
        const char* clips[] = {"None", "Radius", "Box"};
        p.options = {{"Browse", {}},
                     {"Clip", clips[int(m_opt.clip)]},
                     {"Radius", fmt(m_opt.radius, 0)},
                     {"Width", fmt(m_opt.boxX, 0)},
                     {"Depth", fmt(m_opt.boxY, 0)},
                     {"StoreyHeight", fmt(m_opt.storey, 2)},
                     {"DefaultLevels", std::to_string(m_opt.defaultLevels)},
                     {"Roads", m_opt.roads ? "Yes" : "No"},
                     {"RoadAreas", m_opt.roadAreas ? "Yes" : "No"},
                     {"Buildings", m_opt.buildings ? "Yes" : "No"},
                     {"Water", m_opt.water ? "Yes" : "No"},
                     {"Green", m_opt.green ? "Yes" : "No"}};
        return p;
    }

    Prompt locationPrompt(const CommandContext& ctx) const
    {
        const EarthLocation& e = ctx.doc.settings().extras.location;
        Prompt p;
        p.text = tr("The model is already on earth at %1, %2: replace that with the map's middle? (Enter keeps it)", fmt(e.latitude, 6),
                    fmt(e.longitude, 6));
        p.options = {{"Replace", {}}, {"Keep", {}}};
        return p;
    }

    // Words of the command line: options ("Clip=Radius", "Latitude=31.2") set, the rest joined as the path.
    bool takeWords(const std::string& text, std::string& path, std::string& why)
    {
        std::string rest;
        size_t i = 0;
        const std::string s = text;
        while (i < s.size()) {
            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            if (i >= s.size()) break;
            size_t j = i;
            if (s[i] == '"') {
                j = s.find('"', i + 1);
                j = j == std::string::npos ? s.size() : j + 1;
            } else
                while (j < s.size() && !std::isspace(static_cast<unsigned char>(s[j]))) ++j;
            const std::string w = s.substr(i, j - i);
            i = j;
            const auto eq = w.find('=');
            if (eq != std::string::npos && w.front() != '"' && w.find('/') == std::string::npos) {
                if (!option(w.substr(0, eq), w.substr(eq + 1), why)) return false;
                continue;
            }
            if (!rest.empty()) rest += ' ';
            rest += w;
        }
        path = trimmed(rest);
        return true;
    }

    bool option(const std::string& nameIn, const std::string& value, std::string& why)
    {
        const std::string n = lower(nameIn);
        auto num = [&](double& out, double lo, double hi) {
            const auto v = number(value);
            if (!v || *v < lo || *v > hi) {
                why = tr("%1 takes a number from %2 to %3.", nameIn, fmt(lo, 0), fmt(hi, 0));
                return false;
            }
            out = *v;
            return true;
        };
        auto flag = [&](bool& out) {
            const auto v = yesNo(value);
            if (!v) {
                why = tr("%1 is Yes or No.", nameIn);
                return false;
            }
            out = *v;
            return true;
        };
        if (n == "clip") {
            const std::string v = lower(value);
            if (v == "none" || v == "no") m_opt.clip = osm::Clip::None;
            else if (v == "radius" || v == "circle") m_opt.clip = osm::Clip::Radius;
            else if (v == "box") m_opt.clip = osm::Clip::Box;
            else return why = tr("Clip is None, Radius or Box."), false;
            return true;
        }
        if (n == "radius") return num(m_opt.radius, 1, 100000);
        if (n == "width") return num(m_opt.boxX, 1, 100000);
        if (n == "depth") return num(m_opt.boxY, 1, 100000);
        if (n == "storeyheight") return num(m_opt.storey, 1, 20);
        if (n == "defaultlevels") {
            double v = 0;
            if (!num(v, 1, 200)) return false;
            m_opt.defaultLevels = int(std::lround(v));
            return true;
        }
        if (n == "latitude") {
            double v = 0;
            if (!num(v, -90, 90)) return false;
            m_opt.lat0 = v, m_latGiven = true;
            return true;
        }
        if (n == "longitude") {
            double v = 0;
            if (!num(v, -180, 180)) return false;
            m_opt.lon0 = v, m_lonGiven = true;
            return true;
        }
        if (n == "roads") return flag(m_opt.roads);
        if (n == "roadareas") return flag(m_opt.roadAreas);
        if (n == "buildings") return flag(m_opt.buildings);
        if (n == "water") return flag(m_opt.water);
        if (n == "green") return flag(m_opt.green);
        if (n == "location") {
            const std::string v = lower(value);
            if (v == "replace") m_location = 1;
            else if (v == "keep") m_location = 2;
            else return why = tr("Location is Replace or Keep."), false;
            return true;
        }
        why = tr("ImportOSM has no option %1.", nameIn);
        return false;
    }

    Step read(CommandContext& ctx)
    {
        std::string why;
        if (!osm::readFile(m_path, m_data, why)) return cancelled(tr("Cannot import the map: %1.", why));
        if (m_latGiven != m_lonGiven) return cancelled(tr("Give both Latitude and Longitude (or neither: the map's middle)."));
        const EarthLocation& e = ctx.doc.settings().extras.location;
        if (e.set && m_location == 0) {
            m_stage = Stage::Location;
            return cont(locationPrompt(ctx));
        }
        return place(ctx, !e.set || m_location == 1);
    }

    Step place(CommandContext& ctx, bool replace)
    {
        const EarthLocation old = ctx.doc.settings().extras.location;
        osm::Options o = m_opt;
        ON_Xform x = ON_Xform::IdentityTransformation;
        if (!replace && old.set) {
            // Keep: the map round the model's own place on earth, turned to its north, at its anchor point.
            o.originGiven = true, o.lat0 = old.latitude, o.lon0 = old.longitude;
            ON_Xform turn;
            turn.Rotation((old.north - 90) * ON_PI / 180, ON_3dVector::ZAxis, ON_3dPoint::Origin);
            x = ON_Xform::TranslationTransformation(ON_3dVector(old.modelPoint)) * turn;
        } else
            o.originGiven = m_latGiven && m_lonGiven;
        osm::Result r;
        std::string why;
        if (!osm::features(m_data, o, r, why)) return cancelled(tr("Nothing to import: %1.", why));
        osm::GeometryOptions g;
        g.unitScale = ON::UnitScale(ON::LengthUnitSystem::Meters, ctx.doc.units());
        g.place = x;
        g.tolerance = ctx.doc.absoluteTolerance();
        g.roads = m_opt.roads;
        g.roadAreas = m_opt.roadAreas;
        auto placed = osm::geometry(r, g);
        if (placed.empty()) return cancelled(tr("Nothing to import: no object could be made."));
        // The layers, in quiet colours when they are new.
        for (osm::Class c : {osm::Class::Green, osm::Class::Water, osm::Class::RoadArea, osm::Class::Road, osm::Class::Building}) {
            bool used = false;
            for (const auto& p : placed) used = used || p.cls == c;
            if (!used || nodes::model::findLayer(ctx.doc, osm::layerName(c)) >= 0) continue;
            Layer l = ctx.doc.newLayer();
            l.name = osm::layerName(c);
            l.color = osm::layerColour(c);
            ctx.doc.addLayer(l);
        }
        int added = 0;
        for (auto& p : placed) {
            nodes::model::Attrs at;
            at.layer = p.layer;
            if (!p.name.empty()) at.name = p.name;
            at.userText = p.userText;
            nodes::model::putAttrs(*p.geometry, at);
            if (nodes::model::addWithAttrs(ctx.doc, *p.geometry)) ++added;
        }
        // The model's place on earth: the map's origin at the model's origin, north up (+y).
        std::string where;
        if (replace || !old.set) {
            DocSettings s = ctx.doc.settings();
            s.extras.location.set = true;
            s.extras.location.latitude = r.lat0;
            s.extras.location.longitude = r.lon0;
            s.extras.location.elevation = 0;
            s.extras.location.north = 90;
            s.extras.location.modelPoint = ON_3dPoint::Origin;
            ctx.doc.changeSettings(s);
            where = tr(" The model's earth location is now %1, %2 at its origin.", fmt(r.lat0, 6), fmt(r.lon0, 6));
        } else
            where = tr(" Placed round the model's earth location (%1, %2).", fmt(old.latitude, 6), fmt(old.longitude, 6));
        std::string msg = tr("Imported %1 buildings, %2 roads, %3 water and %4 green areas (%5 objects).", r.buildings, r.roads, r.water, r.green, added) + where;
        if (r.clippedOut) msg += tr(" %1 outside the clip left out.", r.clippedOut);
        for (const auto& w : r.warnings) msg += " " + w + ".";
        return finished(msg);
    }

    std::string m_path;
    osm::Data m_data;
    osm::Options m_opt;
    bool m_latGiven = false, m_lonGiven = false;
    int m_location = 0;  // 0 ask, 1 replace, 2 keep
    Stage m_stage = Stage::File;
};

}  // namespace

}  // namespace dn

DN_COMMAND("ImportOSM", dn::ImportOsmCommand())
