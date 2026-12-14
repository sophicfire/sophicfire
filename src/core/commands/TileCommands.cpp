// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// TileFaces and SaveTile (docs/commands/subd_nodes_tiles.md; batch 23 card F): every face of a SubD's control net or a
// mesh given a tile unit (core/TileFaces.h), and a mesh saved as a unit of one's own.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/SubD.h"
#include "core/TileFaces.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}
std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
const char* yesNo(bool b) { return b ? "Yes" : "No"; }  // i18n: not shown (an option's value, typed as it is)
std::optional<bool> readYesNo(const std::string& t)
{
    const std::string l = lower(t);
    if (l == "yes" || l == "y" || l == "true" || l == "1" || l == "on") return true;
    if (l == "no" || l == "n" || l == "false" || l == "0" || l == "off") return false;
    return std::nullopt;
}

std::vector<ObjectId> selectedCages(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id))
            if (ON_SubD::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get())) ids.push_back(id);
    return ids;
}

struct TileSettings {
    std::string tile = "honeycomb";
    TileOptions o = [] {
        TileOptions t;
        t.level = 2;  // welded and smoothed as one (card TILE-LIB)
        return t;
    }();
    bool deleteInput = false;
};
TileSettings& remembered()
{
    static TileSettings s;
    return s;
}

TileCage cageOf(const ON_Geometry* g, bool smooth)
{
    if (const ON_SubD* s = ON_SubD::Cast(g)) return tileCageOfSubD(*s, smooth);
    if (const ON_Mesh* m = ON_Mesh::Cast(g)) return tileCageOfMesh(*m);
    return {};
}

class TileFacesCommand : public Command {
public:
    const char* name() const override { return "TileFaces"; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        m_asking = !selectedCages(ctx.doc).empty();
        return {Step::State::Continue, prompt(), {}};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_pending.empty()) {
                m_pending.clear();
                return {Step::State::Continue, prompt(), {}};
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (!m_asking) {
            if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), {}};
            if (selectedCages(ctx.doc).empty()) return {Step::State::Cancelled, {}, tr("No SubD or meshes selected.")};
            m_asking = true;
            return {Step::State::Continue, prompt(), {}};
        }
        if (in.kind == Input::Kind::Enter) {
            if (!m_pending.empty()) {
                m_pending.clear();
                return {Step::State::Continue, prompt(), {}};
            }
            return run(ctx);
        }
        if (in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(), {}};
        if (!m_pending.empty()) {
            const std::string what = m_pending;
            m_pending.clear();
            return set(ctx, what, in.text);
        }
        const auto eq = in.text.find('=');
        if (eq != std::string::npos) return set(ctx, in.text.substr(0, eq), in.text.substr(eq + 1));
        return option(ctx, in.text);
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        // Each face's cell: its roof drawn over the faces, and its posts.
        Preview pv;
        if (!m_asking) return pv;
        size_t drawn = 0;
        for (ObjectId id : selectedCages(ctx.doc)) {
            const TileCage cage = cageOf(ctx.doc.find(id)->geometry.get(), m_s.o.smooth);
            for (const auto& f : cage.faces) {
                if (++drawn > 4000) return pv;
                if (f.size() != 4 && !(f.size() == 3 && m_s.o.triangles)) continue;
                const TileCell c = tileCell(cage, f, 0, false, m_s.o.offset, m_s.o.thickness);
                pv.guides.push_back({c.c[4], c.c[5], c.c[6], c.c[7], c.c[4]});
            }
        }
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking) {
            p.text = tr("Select SubD objects or meshes to tile. Press Enter when done");
            p.selectObjects = true;
            p.selectKinds = SelectSubD | SelectMeshes;
            return p;
        }
        if (m_pending == "Thickness") p.text = tr("Tile thickness <%1>", number(m_s.o.thickness));
        else if (m_pending == "Offset") p.text = tr("Offset from the faces <%1>", number(m_s.o.offset));
        else if (m_pending == "Tile") p.text = tr("Tile unit name <%1>", m_s.tile);
        else if (m_pending == "Level") p.text = tr("Smoothing level, 0 to 4 <%1>", std::to_string(m_s.o.level));
        else p.text = tr("Tile unit %1. Press Enter to tile the faces", m_s.tile);
        if (!m_pending.empty()) return p;
        p.options = {{"Tile", m_s.tile},
                     {"Thickness", number(m_s.o.thickness)},
                     {"Offset", number(m_s.o.offset)},
                     {"Rotate", std::to_string(m_s.o.rotate)},
                     {"RotateAlternate", yesNo(m_s.o.rotateAlternate)},
                     {"FlipAlternate", yesNo(m_s.o.flipAlternate)},
                     {"Smooth", yesNo(m_s.o.smooth)},
                     {"Weld", yesNo(m_s.o.weld)},
                     {"Triangles", yesNo(m_s.o.triangles)},
                     {"SplitQuads", yesNo(m_s.o.splitQuads)},
                     {"Align", yesNo(m_s.o.align)},
                     {"RandomRotate", yesNo(m_s.o.randomRotate)},
                     {"Level", std::to_string(m_s.o.level)},
                     {"Output", m_s.o.asSubD ? "SubD" : "Mesh"},
                     {"DeleteInput", yesNo(m_s.deleteInput)}};
        return p;
    }

    Step cont(std::string msg = {}) { return {Step::State::Continue, prompt(), std::move(msg)}; }

    // An option typed on its own: switches flip, Rotate turns on 90 degrees, the rest ask for their value.
    Step option(CommandContext& ctx, const std::string& t)
    {
        bool* flags[] = {&m_s.o.rotateAlternate, &m_s.o.flipAlternate, &m_s.o.smooth,        &m_s.o.weld,   &m_s.o.triangles,
                         &m_s.o.splitQuads,      &m_s.o.align,         &m_s.o.randomRotate, &m_s.deleteInput};
        const char* flagNames[] = {"RotateAlternate", "FlipAlternate", "Smooth",       "Weld",       "Triangles",
                                   "SplitQuads",      "Align",         "RandomRotate", "DeleteInput"};
        if (isOption(t, "Tile")) return askTile(ctx);
        if (isOption(t, "Thickness") || isOption(t, "Offset") || isOption(t, "Level")) {
            m_pending = isOption(t, "Thickness") ? "Thickness" : isOption(t, "Offset") ? "Offset" : "Level";
            return cont();
        }
        if (isOption(t, "Rotate")) {
            m_s.o.rotate = (m_s.o.rotate + 90) % 360;
            return cont();
        }
        for (size_t i = 0; i < std::size(flags); ++i)
            if (isOption(t, flagNames[i])) {
                *flags[i] = !*flags[i];
                return cont();
            }
        if (isOption(t, "Output")) {
            m_s.o.asSubD = !m_s.o.asSubD;
            return cont();
        }
        if (parseNumber(t)) return set(ctx, "Thickness", t);
        if (tileUnit(t)) return set(ctx, "Tile", t);
        return cont(tr("Unknown option: \"%1\"", t));
    }

    Step askTile(CommandContext& ctx)
    {
        if (ctx.askTile && ctx.windows()) {
            if (const auto chosen = ctx.askTile(m_s.tile)) return set(ctx, "Tile", *chosen);
            return cont();
        }
        m_pending = "Tile";
        return cont();
    }

    Step set(CommandContext&, const std::string& option, const std::string& value)
    {
        const std::string v = value;
        if (isOption(option, "Tile")) {
            if (!tileUnit(v)) return cont(tr("There is no tile unit \"%1\".", v));
            // Its name as the library spells it; a unit that wants its faces alternated or turned at random gets that.
            for (const std::string& n : tileAllNames())
                if (lower(n) == lower(v)) m_s.tile = n;
            if (const TileUnitInfo* info = tileBuiltInInfoOf(m_s.tile)) {
                if (info->alternate) m_s.o.rotateAlternate = true;
                if (info->random) m_s.o.randomRotate = true;
            }
            return cont();
        }
        if (isOption(option, "Thickness") || isOption(option, "Offset")) {
            const auto d = parseNumber(v);
            if (!d) return cont(tr("Type a number."));
            if (isOption(option, "Thickness")) {
                if (std::fabs(*d) < 1e-12) return cont(tr("The thickness must not be 0."));
                m_s.o.thickness = *d;
            } else {
                m_s.o.offset = *d;
            }
            return cont();
        }
        if (isOption(option, "Level")) {
            const auto d = parseNumber(v);
            const int l = d ? int(std::lround(*d)) : -1;
            if (!d || l < 0 || l > 4) return cont(tr("Level is 0 to 4."));
            m_s.o.level = l;
            return cont();
        }
        if (isOption(option, "Rotate")) {
            const auto d = parseNumber(v);
            const int r = d ? int(std::lround(*d)) : -1;
            if (!d || r % 90 != 0) return cont(tr("Rotate is 0, 90, 180 or 270."));
            m_s.o.rotate = ((r % 360) + 360) % 360;
            return cont();
        }
        if (isOption(option, "Output")) {
            if (lower(v) == "subd") m_s.o.asSubD = true;
            else if (lower(v) == "mesh") m_s.o.asSubD = false;
            else return cont(tr("Output is Mesh or SubD."));
            return cont();
        }
        bool* flags[] = {&m_s.o.rotateAlternate, &m_s.o.flipAlternate, &m_s.o.smooth,        &m_s.o.weld,   &m_s.o.triangles,
                         &m_s.o.splitQuads,      &m_s.o.align,         &m_s.o.randomRotate, &m_s.deleteInput};
        const char* flagNames[] = {"RotateAlternate", "FlipAlternate", "Smooth",       "Weld",       "Triangles",
                                   "SplitQuads",      "Align",         "RandomRotate", "DeleteInput"};
        for (size_t i = 0; i < std::size(flags); ++i)
            if (isOption(option, flagNames[i])) {
                const auto b = readYesNo(v);
                if (!b) return cont(tr("Type Yes or No."));
                *flags[i] = *b;
                return cont();
            }
        return cont(tr("Unknown option: \"%1\"", option));
    }

    Step run(CommandContext& ctx)
    {
        const std::vector<ObjectId> ids = selectedCages(ctx.doc);
        if (ids.empty()) return {Step::State::Cancelled, {}, tr("No SubD or meshes selected.")};
        const auto unit = tileUnit(m_s.tile);
        if (!unit) return cont(tr("There is no tile unit \"%1\".", m_s.tile));
        std::vector<ObjectId> made;
        int tiles = 0, skipped = 0;
        std::string failed;
        for (ObjectId id : ids) {
            const Object o = *ctx.doc.find(id);
            const TileCage cage = cageOf(o.geometry.get(), m_s.o.smooth);
            if (double(cage.faces.size()) * unit->m_V.Count() > 5e6) {
                failed = tr("Too many tiles: at most 5 million points in all.");
                continue;
            }
            // A SubD is smoothed by its own levels: its control net is the welded tiles.
            TileOptions to = m_s.o;
            if (to.asSubD) to.level = 0;
            if (double(cage.faces.size()) * unit->m_F.Count() * std::pow(4.0, to.level) > 4e6) {
                failed = tr("Too many faces: at most 4 million after smoothing (lower Level).");
                continue;
            }
            TileResult r = tileFaces(cage, *unit, to);
            tiles += r.tiles;
            skipped += r.skipped;
            if (r.tiles == 0) continue;
            ObjectId nid = 0;
            if (m_s.o.asSubD) {
                std::string why;
                std::unique_ptr<ON_SubD> s = subdFromMesh(r.mesh, false, &why);
                if (!s) {
                    failed = why.empty() ? tr("The SubD could not be made.") : tr(why.c_str());
                    continue;
                }
                nid = ctx.doc.add(*s, o.layer, &o.frame);
            } else {
                nid = ctx.doc.add(r.mesh, o.layer, &o.frame);
            }
            if (!nid) continue;
            ctx.doc.copyAttributes(nid, o.linetype, o.name, o.color);
            made.push_back(nid);
            if (m_s.deleteInput) ctx.doc.remove(id);
        }
        remembered() = m_s;
        if (made.empty()) return {Step::State::Cancelled, {}, failed.empty() ? tr("No face could take a tile (only four-sided faces, and three-sided ones with Triangles).") : failed};
        ctx.doc.setSelection(made);
        std::string msg = tr("%1 tiles of %2 made.", std::to_string(tiles), m_s.tile);
        if (skipped) msg += " " + tr("%1 faces with more than four sides were left without a tile.", std::to_string(skipped));
        if (!failed.empty()) msg += " " + failed;
        return {Step::State::Done, {}, msg};
    }

    TileSettings m_s = remembered();
    bool m_asking = false;
    std::string m_pending;
};

// SaveTile: a mesh (or a SubD's smooth surface) saved as a tile unit of one's own.
class SaveTileCommand : public Command {
public:
    const char* name() const override { return "SaveTile"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string&) override
    {
        m_asking = pick(ctx);
        return {Step::State::Continue, prompt(), {}};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (!m_asking) {
            if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), {}};
            if (!pick(ctx)) return {Step::State::Cancelled, {}, tr("Select one mesh or SubD to save as a tile.")};
            m_asking = true;
            return {Step::State::Continue, prompt(), {}};
        }
        std::string name = in.kind == Input::Kind::Enter ? suggested() : in.text;
        if (in.kind != Input::Kind::Enter && in.kind != Input::Kind::Text) return {Step::State::Continue, prompt(), {}};
        std::string why;
        TileSeam seam;
        if (!saveUserTile(name, m_mesh, why, &seam)) return {Step::State::Continue, prompt(), why};
        std::string msg = tr("Tile \"%1\" saved; TileFaces can use it now.", name);
        // How it joins its neighbours (the seamless rule, TileFaces.h).
        if (seam.kind == "any") msg += " " + tr("Its cuts match on all four sides: it joins on any cage.");
        else if (seam.kind == "grid") msg += " " + tr("Its opposite sides match: it joins where the faces run one way.");
        else if (seam.kind == "standalone") msg += " " + tr("It does not reach the sides: each face gets a piece of its own.");
        else msg += " " + tr("Its sides do not match, so tiles will not join: %1", seam.why);
        if (seam.loose > 0) msg += " " + tr("It has %1 open edges inside the box (holes).", std::to_string(seam.loose));
        return {Step::State::Done, {}, msg};
    }

private:
    bool pick(CommandContext& ctx)
    {
        const std::vector<ObjectId> ids = selectedCages(ctx.doc);
        if (ids.size() != 1) return false;
        const ON_Geometry* g = ctx.doc.find(ids[0])->geometry.get();
        if (const ON_Mesh* m = ON_Mesh::Cast(g)) m_mesh = *m;
        else if (const ON_SubD* s = ON_SubD::Cast(g)) m_mesh = subdSurfaceMesh(*s, 2);
        return m_mesh.m_F.Count() > 0;
    }
    std::string suggested() const
    {
        const auto have = tileUserNames();
        for (int i = 1;; ++i) {
            std::string n = "Tile " + std::to_string(i);
            if (std::find(have.begin(), have.end(), n) == have.end()) return n;
        }
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking) {
            p.text = tr("Select one mesh or SubD to save as a tile. Press Enter when done");
            p.selectObjects = true;
            p.selectKinds = SelectSubD | SelectMeshes;
            return p;
        }
        p.text = tr("Name of the tile <%1>", suggested());
        return p;
    }

    bool m_asking = false;
    ON_Mesh m_mesh;
};

}  // namespace

}  // namespace dn

DN_COMMAND("TileFaces", dn::TileFacesCommand())
DN_COMMAND("SaveTile", dn::SaveTileCommand())
