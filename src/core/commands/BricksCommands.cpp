// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Bricks, BricksParts and BricksSteps (docs/commands/bricks.md, batch 23): an object turned into studded building blocks
// (core/Bricks.h), the parts list of bricks made so, and their build steps one layer at a time.
//
// Bricks: pick objects, Enter: the layout is worked out and shown (one shaded mesh a colour, weak spots and floating parts
// marked); options change it; Enter again builds it, all in one undo step: a solid (or, for big models, a light mesh a
// layer and colour) on the layers "Bricks::Layer 01" ..., each carrying what it is made of (user strings kBrickPartsKey,
// kBrickStepKey, kBrickModelKey), the whole model one group.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "core/Bricks.h"
#include "core/Command.h"
#include "core/Meshing.h"
#include "core/PointInput.h"
#include "core/QuadRemesh.h"
#include "core/Tr.h"

namespace dn {

namespace {

// Card 58E: the colour a source gives its result. A new object shows the default layer's black, and bricks or voxels
// in black read as a silhouette: an object with no colour of its own whose layer colour is (near) black gives a light
// grey instead; a colour the user chose (black too) is kept.
ON_Color readableSourceColour(const Document& doc, const Object& o)
{
    const ON_Color c = doc.displayColor(o);
    if (o.color != ON_Color::UnsetColor) return c;
    const double lum = 0.299 * c.Red() + 0.587 * c.Green() + 0.114 * c.Blue();
    return lum < 48 ? ON_Color(206, 206, 200) : c;
}


Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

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
std::string num(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::optional<ON_Color> parseColour(std::string t)
{
    if (!t.empty() && t[0] == '#') t = t.substr(1);
    if (t.size() == 6 && std::all_of(t.begin(), t.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) {
        const unsigned long v = std::strtoul(t.c_str(), nullptr, 16);
        return ON_Color(int((v >> 16) & 0xff), int((v >> 8) & 0xff), int(v & 0xff));
    }
    int r = 0, g = 0, b = 0;
    if (std::sscanf(t.c_str(), "%d,%d,%d", &r, &g, &b) == 3 && std::min({r, g, b}) >= 0 && std::max({r, g, b}) <= 255)
        return ON_Color(r, g, b);
    return std::nullopt;
}
std::string userString(const Object& o, const char* key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}
bool isBrickObject(const Object& o) { return !userString(o, kBrickPartsKey).empty(); }

// Settings kept while the program runs.
struct BricksSettings {
    BrickMode mode = BrickMode::Bricks;
    double units = 0;     // 0: real size (millimetres, in the document's unit); else the stud pitch in document units
    int studs = 0;        // 0: as modelled; else the longest side across fitted to this many studs
    int iterations = 1000;
    int palette = 2;      // 0 Standard, 1 Own, 2 All
    int output = 0;       // 0 Auto, 1 Solid, 2 Mesh
    bool deleteInput = false;
    std::vector<BrickColour> own;
};
BricksSettings& remembered()
{
    static BricksSettings s;
    return s;
}
// Auto makes solids up to this many bricks, light meshes beyond (each solid is an object of its own).
constexpr size_t kAutoSolids = 1500;
// More objects than this are left unselected (selecting many is slow).
constexpr size_t kSelectAtMost = 1000;

std::vector<BrickColour> paletteOf(const BricksSettings& s)
{
    std::vector<BrickColour> p;
    if (s.palette != 1) p = standardBrickColours();
    if (s.palette != 0) p.insert(p.end(), s.own.begin(), s.own.end());
    return p;
}

std::string partsLine(const std::vector<BrickPart>& parts, size_t most = 6)
{
    std::string out;
    for (size_t i = 0; i < parts.size() && i < most; ++i) {
        if (!out.empty()) out += ", ";
        BrickColour c{parts[i].colour, parts[i].rgb, false};
        out += std::to_string(parts[i].w) + "x" + std::to_string(parts[i].d) + " " + brickColourShown(c) + " ×" + std::to_string(parts[i].count);
    }
    if (parts.size() > most) out += ", …";
    return out;
}

// ---------------------------------------------------------------- Bricks

class BricksCommand : public Command {
public:
    const char* name() const override { return "Bricks"; }
    ~BricksCommand() override { unhide(); }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_doc = &ctx.doc;
        m_s = remembered();
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!picked(ctx.doc).empty()) return work(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return unhide(), cancelled();
        if (in.kind == Input::Kind::Text) {
            std::string why;
            if (!option(in.text, &why)) return cont(prompt(), why.empty() ? tr("Unknown input: \"%1\"", in.text) : why);
            remembered() = m_s;
            return m_laid || !m_ids.empty() ? work(ctx) : cont(prompt());  // a layout that failed is tried again
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (!m_laid) return work(ctx);
        return build(ctx);
    }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview p;
        if (!m_laid) return p;
        for (const auto& [c, m] : m_meshes) p.meshes.push_back({m, c});
        PreviewMarks weak, floating;
        weak.color = ON_Color(230, 0, 140);
        floating.color = ON_Color(255, 120, 0);
        weak.width = floating.width = 6;
        for (const auto& [a, b] : m_stab.weakLinks) {
            const Brick& lo = m_bricks[size_t(a)];
            const Brick& hi = m_bricks[size_t(b)];
            const double x = (std::max(lo.x, hi.x) + std::min(lo.x + lo.w, hi.x + hi.w)) / 2.0;
            const double y = (std::max(lo.y, hi.y) + std::min(lo.y + lo.d, hi.y + hi.d)) / 2.0;
            weak.dots.push_back(m_place.origin + ON_3dVector(x * m_place.pitch, y * m_place.pitch, hi.z * m_place.layer));
        }
        for (int f : m_stab.floatingBricks) {
            const Brick& b = m_bricks[size_t(f)];
            floating.dots.push_back(m_place.origin + ON_3dVector((b.x + b.w / 2.0) * m_place.pitch, (b.y + b.d / 2.0) * m_place.pitch,
                                                                 (b.z + 0.5) * m_place.layer));
        }
        if (!weak.dots.empty()) p.marks.push_back(std::move(weak));
        if (!floating.dots.empty()) p.marks.push_back(std::move(floating));
        p.readout = tr("%1 bricks", std::to_string(m_bricks.size()));
        return p;
    }

private:
    Document* m_doc = nullptr;
    BricksSettings m_s;
    bool m_laid = false;
    // While the layout shows, the objects it is made from are hidden (not in the undo history), so they do not cover it.
    void unhide()
    {
        if (m_doc && m_laid) m_doc->setStepView({}, {});
    }
    std::vector<ObjectId> m_ids;
    BrickGrid m_grid;
    std::vector<Brick> m_bricks;
    std::vector<BrickColour> m_palette;
    BrickPlacement m_place;
    BrickDims m_dims;
    BrickStability m_stab;
    std::vector<std::pair<ON_Color, std::shared_ptr<const DisplayMesh>>> m_meshes;

    static unsigned kinds() { return SelectMeshes | SelectSubD | SelectSurfaces | SelectPolysurfaces; }
    static std::vector<ObjectId> picked(const Document& doc)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry && selectKindAllows(kinds(), *o->geometry) && !isBrickObject(*o))
                ids.push_back(id);
        return ids;
    }
    Prompt prompt() const
    {
        const auto& s = m_s;
        Prompt p;
        if (m_laid) {
            p.text = tr("Press Enter to build %1 bricks on %2 layers (%3), or change the options", std::to_string(m_bricks.size()), std::to_string(m_grid.nz), holdText());
        } else {
            p.selectObjects = true;
            p.selectKinds = kinds();
            p.text = tr("Select meshes, SubD, surfaces or polysurfaces to build in bricks. Press Enter when done");
        }
        p.options = {{"Mode", brickModeName(s.mode)},
                     {"Units", s.units > 0 ? num(s.units) : std::string("Real")},
                     {"Studs", s.studs > 0 ? std::to_string(s.studs) : std::string("Model")},
                     {"Iterations", std::to_string(s.iterations)},
                     {"Palette", s.palette == 0 ? "Standard" : s.palette == 1 ? "Own" : "All"},
                     {"AddColor", {}},
                     {"Output", s.output == 0 ? "Auto" : s.output == 1 ? "Solid" : "Mesh"},
                     {"DeleteInput", s.deleteInput ? "Yes" : "No"}};
        if (!s.own.empty()) p.options.insert(p.options.begin() + 6, OptionState{"ClearColors", {}});
        return p;
    }
    std::string holdText() const
    {
        std::string t = m_stab.parts == 1 ? tr("one piece") : tr("%1 separate pieces", std::to_string(m_stab.parts));
        if (m_stab.floating) t += ", " + tr("%1 floating", std::to_string(m_stab.floating));
        t += ", " + (m_stab.weak == 1 ? tr("1 weak spot") : tr("%1 weak spots", std::to_string(m_stab.weak)));
        return t;
    }
    bool option(const std::string& text, std::string* why = nullptr)
    {
        auto& s = m_s;
        const auto [name, value] = splitOption(text);
        const std::string l = lower(name);
        if (l == "bricks") return s.mode = BrickMode::Bricks, true;
        if (l == "plates") return s.mode = BrickMode::Plates, true;
        if (isOption(name, "Mode") && name.size() >= 2) {
            if (value.empty()) return s.mode = s.mode == BrickMode::Bricks ? BrickMode::Plates : BrickMode::Bricks, true;
            if (isOption(value, "Bricks")) return s.mode = BrickMode::Bricks, true;
            if (isOption(value, "Plates")) return s.mode = BrickMode::Plates, true;
            return false;
        }
        if (isOption(name, "Units") && name.size() >= 2) {
            if (value.empty() || isOption(value, "Real")) return s.units = 0, true;
            const auto v = parseNumber(value);
            if (!v || *v <= 0) {
                if (why) *why = tr("Units: Real, or the stud pitch in the document's unit (more than 0).");
                return false;
            }
            return s.units = *v, true;
        }
        if (isOption(name, "Studs") && name.size() >= 2) {
            if (value.empty() || isOption(value, "Model")) return s.studs = 0, true;
            const auto v = parseNumber(value);
            if (!v || *v < 1 || *v > 400) {
                if (why) *why = tr("Studs: Model, or how many studs the longest side across gets (1 to 400).");
                return false;
            }
            return s.studs = int(std::lround(*v)), true;
        }
        if (isOption(name, "Iterations") && name.size() >= 2) {
            const auto v = parseNumber(value);
            if (!v || *v < 0 || *v > 1000000) {
                if (why) *why = tr("Iterations: 0 (the first layout only) to 1000000.");
                return false;
            }
            return s.iterations = int(std::lround(*v)), true;
        }
        if (isOption(name, "Palette") && name.size() >= 2) {
            if (value.empty()) return s.palette = (s.palette + 1) % 3, true;
            if (isOption(value, "Standard")) return s.palette = 0, true;
            if (isOption(value, "Own")) return s.palette = 1, true;
            if (isOption(value, "All")) return s.palette = 2, true;
            return false;
        }
        if ((isOption(name, "AddColor") || isOption(name, "AddColour")) && name.size() >= 2) {
            // "#ff8800" or "#ff8800:Sunset_Orange" (underscores read as spaces).
            const auto colon = value.find(':');
            const auto c = parseColour(value.substr(0, colon));
            if (!c) {
                if (why) *why = tr("AddColor: a colour as #rrggbb or r,g,b, a name after a colon if wanted (#ff8800:Sunset).");
                return false;
            }
            std::string label = colon == std::string::npos ? std::string() : value.substr(colon + 1);
            std::replace(label.begin(), label.end(), '_', ' ');
            if (label.empty()) label = tr("Own %1", std::to_string(s.own.size() + 1));
            s.own.push_back({label, *c, true});
            if (s.palette == 0) s.palette = 2;
            return true;
        }
        if ((isOption(name, "ClearColors") || isOption(name, "ClearColours")) && name.size() >= 2) {
            s.own.clear();
            if (s.palette == 1) s.palette = 2;
            return true;
        }
        if (isOption(name, "Output") && name.size() >= 2) {
            if (value.empty()) return s.output = (s.output + 1) % 3, true;
            if (isOption(value, "Auto")) return s.output = 0, true;
            if (isOption(value, "Solid")) return s.output = 1, true;
            if (isOption(value, "Mesh")) return s.output = 2, true;
            return false;
        }
        if (isOption(name, "DeleteInput") && name.size() >= 2) {
            s.deleteInput = value.empty() ? !s.deleteInput : isOption(value, "Yes");
            return true;
        }
        return false;
    }
    // The cells and the layout for the objects picked (or picked before).
    Step work(CommandContext& ctx)
    {
        if (!m_laid) m_ids = picked(ctx.doc);
        if (m_ids.empty()) return cancelled(tr("Nothing selected to build in bricks."));
        const auto& s = m_s;
        m_palette = paletteOf(s);
        if (m_palette.empty()) return cont(prompt(), tr("The palette has no colours: add some with AddColor, or use Palette=All."));
        // Sizes: real millimetres in the document's unit, or the pitch typed.
        const double mm = ON::UnitScale(ON::LengthUnitSystem::Millimeters, ctx.doc.units());
        m_dims = BrickDims().scaled(s.units > 0 ? s.units / BrickDims().pitch : mm);
        const bool plates = s.mode == BrickMode::Plates;
        std::vector<ON_Mesh> meshes;
        std::vector<BrickSource> sources;
        ON_BoundingBox box;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            ON_Mesh m = meshForRemesh(*o->geometry);
            if (m.FaceCount() == 0) continue;
            box.Union(m.BoundingBox());
            meshes.push_back(std::move(m));
            sources.push_back({nullptr, readableSourceColour(ctx.doc, *o)});
        }
        if (meshes.empty()) return cancelled(tr("The selected objects have no faces to fill."));
        // Studs: the model scaled about the middle of its bottom so its longest side across is that many studs.
        if (s.studs > 0) {
            const double across = std::max(box.Diagonal().x, box.Diagonal().y);
            if (across > 0) {
                const ON_3dPoint base((box.m_min.x + box.m_max.x) / 2, (box.m_min.y + box.m_max.y) / 2, box.m_min.z);
                const ON_Xform scale = ON_Xform::ScaleTransformation(base, s.studs * m_dims.pitch / across);
                for (auto& m : meshes) m.Transform(scale);
            }
        }
        for (size_t i = 0; i < meshes.size(); ++i) sources[i].mesh = &meshes[i];
        m_place.pitch = m_dims.pitch;
        m_place.layer = plates ? m_dims.plateH : m_dims.brickH;
        std::string why;
        if (ctx.progress) ctx.progress(tr("Filling with bricks"), 0);
        m_grid = bricksFromMeshes(sources, m_palette, m_place, &why);
        if (m_grid.cells.empty()) {
            unhide();
            m_laid = false;
            return cont(prompt(), why);
        }
        BrickLayoutSettings ls;
        ls.iterations = s.iterations;
        if (ctx.progress) {
            auto progress = ctx.progress;
            ls.progress = [progress](double f) { return progress(tr("Laying bricks"), 0.1 + 0.9 * f); };
        }
        m_bricks = layoutBricks(m_grid, ls);
        if (ctx.progress) ctx.progress(tr("Laying bricks"), 1);
        m_stab = brickStability(m_grid, m_bricks);
        m_meshes = brickPreviewMeshes(m_bricks, m_palette, m_dims, m_place, plates);
        m_laid = true;
        ctx.doc.setStepView(std::set<ObjectId>(m_ids.begin(), m_ids.end()), {});
        std::string msg = tr("%1 bricks on %2 layers, %3 × %4 studs: %5.", std::to_string(m_bricks.size()), std::to_string(m_grid.nz), std::to_string(m_grid.nx),
                                  std::to_string(m_grid.ny), holdText());
        if (m_grid.nx < 2 && m_grid.ny < 2) msg += " " + tr("Very small: use Studs= to make it larger.");
        if (m_stab.weak || m_stab.floating) msg += " " + tr("Weak spots are marked in magenta, floating parts in orange.");
        return cont(prompt(), msg);
    }
    // The layer "Bricks::Layer NN" (made when missing).
    static int brickLayer(Document& doc, int step, int steps)
    {
        int parent = -1;
        for (size_t i = 0; i < doc.layers().size(); ++i)
            if (doc.layers()[i].name == "Bricks" && doc.layers()[i].parent == -1) parent = int(i);  // i18n: not shown
        if (parent < 0) {
            Layer l;
            l.name = "Bricks";  // i18n: not shown
            l.color = ON_Color(200, 60, 40);
            parent = doc.addLayer(l);
        }
        char buf[32];
        std::snprintf(buf, sizeof buf, steps > 99 ? "Layer %03d" : "Layer %02d", step);  // i18n: not shown
        for (size_t i = 0; i < doc.layers().size(); ++i)
            if (doc.layers()[i].name == buf && doc.layers()[i].parent == parent) return int(i);
        Layer l;
        l.name = buf;
        l.color = ON_Color(120, 120, 120);
        l.parent = parent;
        return doc.addLayer(l);
    }
    Step build(CommandContext& ctx)
    {
        unhide();
        m_doc = nullptr;
        const auto& s = m_s;
        const bool plates = s.mode == BrickMode::Plates;
        const bool solids = s.output == 1 || (s.output == 0 && m_bricks.size() <= kAutoSolids);
        // The window is told once, at the end (not for every brick's every setting).
        struct Hold {
            Document& doc;
            explicit Hold(Document& d) : doc(d) { doc.holdNotify(true); }
            ~Hold() { doc.holdNotify(false); }
        } hold(ctx.doc);
        const GroupRef group{ctx.doc.newGroupId(), ctx.doc.newGroupName()};
        const std::string model = std::to_string(group.id);
        std::vector<ObjectId> made;
        std::vector<int> layers(size_t(m_grid.nz), -1);
        auto layerOf = [&](int z) {
            if (layers[size_t(z)] < 0) layers[size_t(z)] = brickLayer(ctx.doc, z + 1, m_grid.nz);
            return layers[size_t(z)];
        };
        auto tag = [&](ObjectId id, const std::vector<BrickPart>& parts, int z, const ON_Color& colour, const std::string& name) {
            ctx.doc.setObjectColor(id, colour);
            ctx.doc.setObjectName(id, name);
            ctx.doc.setObjectUserStrings(id, {{kBrickPartsKey, encodeParts(parts)},
                                              {kBrickStepKey, std::to_string(z + 1)},
                                              {kBrickModelKey, model}});
            made.push_back(id);
        };
        if (solids) {
            for (const Brick& b : m_bricks) {
                auto brep = brickSolid(b.w, b.d, plates, m_dims, brickCorner(b, m_place));
                const ObjectId id = ctx.doc.add(*brep, layerOf(b.z));
                if (!id) continue;
                // Its display mesh made here, the same for every brick of a size (meshing hundreds of solids is slow).
                if (const Object* o = ctx.doc.find(id))
                    seedDisplayMesh(o->geometry, brickDisplayMesh(b.w, b.d, plates, m_dims, brickCorner(b, m_place)));
                const auto parts = countParts({b}, m_palette, plates);
                const BrickColour& c = m_palette[size_t(b.colour)];
                tag(id, parts, b.z, c.colour, std::to_string(parts[0].w) + "x" + std::to_string(parts[0].d) + " " + c.name);
            }
        } else {
            // A light mesh a layer and colour.
            std::map<std::pair<int, int>, std::vector<Brick>> pieces;
            for (const Brick& b : m_bricks) pieces[{b.z, b.colour}].push_back(b);
            for (const auto& [key, list] : pieces) {
                ON_Mesh all;
                for (const Brick& b : list) all.Append(brickMesh(b.w, b.d, plates, m_dims, brickCorner(b, m_place)));
                const ObjectId id = ctx.doc.add(all, layerOf(key.first));
                if (!id) continue;
                const BrickColour& c = m_palette[size_t(key.second)];
                tag(id, countParts(list, m_palette, plates), key.first, c.colour, c.name);
            }
        }
        if (made.empty()) return cancelled(tr("No bricks were made."));
        for (ObjectId id : made) ctx.doc.setGroups(id, {group});
        if (s.deleteInput)
            for (ObjectId id : m_ids) ctx.doc.remove(id);
        if (made.size() <= kSelectAtMost) ctx.doc.setSelection(made);
        else ctx.doc.clearSelection();
        remembered() = m_s;
        std::string msg = tr("Built %1 bricks on %2 layers (Bricks::Layer 01 up), as %3: %4.", std::to_string(m_bricks.size()), std::to_string(m_grid.nz),
                                  solids ? tr("solids") : tr("light meshes, one a layer and colour"), holdText());
        msg += " " + tr("BricksParts lists the parts; BricksSteps shows the build steps.");
        return done(msg);
    }
};

// ---------------------------------------------------------------- BricksParts

class BricksPartsCommand : public Command {
public:
    const char* name() const override { return "BricksParts"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!picked(ctx.doc).empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return run(ctx);
    }

private:
    static std::vector<ObjectId> picked(const Document& doc)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && isBrickObject(*o)) ids.push_back(id);
        return ids;
    }
    static Prompt prompt()
    {
        Prompt p;
        p.selectObjects = true;
        p.text = tr("Select bricks made by Bricks to list their parts. Press Enter when done");
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const auto ids = picked(ctx.doc);
        if (ids.empty()) return cancelled(tr("No bricks selected (bricks made by the Bricks command)."));
        std::vector<BrickPart> parts;
        for (ObjectId id : ids) addParts(parts, decodeParts(userString(*ctx.doc.find(id), kBrickPartsKey)));
        int total = 0;
        for (const auto& p : parts) total += p.count;
        const std::string csv = partsCsv(parts);
        if (ctx.showTable) {
            std::vector<std::vector<std::string>> rows;
            for (const auto& p : parts) {
                BrickColour c{p.colour, p.rgb, false};
                rows.push_back({std::to_string(p.count), std::to_string(p.w) + " x " + std::to_string(p.d), p.plate ? tr("Plate") : tr("Brick"),
                                brickColourShown(c), brickHex(p.rgb)});
            }
            rows.push_back({std::to_string(total), tr("Total"), {}, {}, {}});
            ctx.showTable(tr("Bricks parts list"), {tr("Count"), tr("Size"), tr("Kind"), tr("Color"), tr("Hex")}, rows, csv);
        } else if (ctx.showText) {
            ctx.showText(tr("Bricks parts list"), csv);
        }
        return done(tr("%1 parts in %2 kinds: %3", std::to_string(total), std::to_string(parts.size()), partsLine(parts)));
    }
};

// ---------------------------------------------------------------- BricksSteps

class BricksStepsCommand : public Command {
public:
    const char* name() const override { return "BricksSteps"; }
    bool recordsUndo() const override { return false; }  // it only changes what is shown
    ~BricksStepsCommand() override
    {
        if (m_doc) m_doc->setStepView({}, {});
    }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_doc = &ctx.doc;
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        // The model: the one the selected bricks belong to, else the last one built.
        std::set<std::string> models;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && isBrickObject(*o)) models.insert(userString(*o, kBrickModelKey));
        if (models.empty()) {
            ObjectId last = 0;
            std::string model;
            for (const auto& o : ctx.doc.objects())
                if (isBrickObject(o) && o.id > last) last = o.id, model = userString(o, kBrickModelKey);
            if (!last) return cancelled(tr("No bricks to show: build some with the Bricks command first."));
            models.insert(model);
        }
        for (const auto& o : ctx.doc.objects()) {
            if (!isBrickObject(o) || !models.count(userString(o, kBrickModelKey))) continue;
            const int step = std::atoi(userString(o, kBrickStepKey).c_str());
            m_objects.emplace_back(o.id, step);
            if (std::find(m_steps.begin(), m_steps.end(), step) == m_steps.end()) m_steps.push_back(step);
        }
        std::sort(m_steps.begin(), m_steps.end());
        if (m_steps.empty()) return cancelled(tr("No bricks to show."));
        ctx.doc.clearSelection();
        return show(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return finish(ctx);
        if (in.kind == Input::Kind::Enter) {
            if (m_at + 1 >= m_steps.size()) return finish(ctx);
            ++m_at;
            return show(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            if (!option(in.text)) return cont(prompt(), tr("Unknown input: \"%1\"", in.text));
            return show(ctx);
        }
        return cont(prompt());
    }

private:
    Document* m_doc = nullptr;
    std::vector<std::pair<ObjectId, int>> m_objects;  // (object, step)
    std::vector<int> m_steps;
    size_t m_at = 0;
    bool m_ghost = true;
    std::optional<int> m_wanted;  // Step=n typed before the steps were known

    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        const size_t last = m_steps.empty() ? 0 : m_steps.size() - 1;
        if (isOption(name, "Next")) return m_at = std::min(last, m_at + 1), true;
        if (isOption(name, "Previous")) return m_at = m_at > 0 ? m_at - 1 : 0, true;
        if (isOption(name, "First")) return m_at = 0, true;
        if (isOption(name, "Last")) return m_at = last, true;
        if (isOption(name, "Ghost") && name.size() >= 1) {
            m_ghost = value.empty() ? !m_ghost : isOption(value, "Yes");
            return true;
        }
        if (isOption(name, "Step") && name.size() >= 2) {
            const auto v = parseNumber(value);
            if (!v || *v < 1) return false;
            m_wanted = int(std::lround(*v));
            return true;
        }
        return false;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = tr("Build step %1 of %2. Press Enter for the next step", std::to_string(m_at + 1), std::to_string(m_steps.size()));
        p.options = {{"Next", {}}, {"Previous", {}}, {"First", {}}, {"Last", {}},
                     {"Step", std::to_string(m_at + 1)}, {"Ghost", m_ghost ? "Yes" : "No"}};
        return p;
    }
    Step show(CommandContext& ctx)
    {
        if (m_wanted) {
            m_at = size_t(std::clamp(*m_wanted, 1, int(m_steps.size())) - 1);
            m_wanted.reset();
        }
        const int step = m_steps[m_at];
        std::set<ObjectId> hidden, faded;
        std::vector<BrickPart> parts;
        for (const auto& [id, s] : m_objects) {
            if (s > step) hidden.insert(id);
            else if (s < step && m_ghost) faded.insert(id);
            if (s == step)
                if (const Object* o = ctx.doc.find(id)) addParts(parts, decodeParts(userString(*o, kBrickPartsKey)));
        }
        ctx.doc.setStepView(std::move(hidden), std::move(faded));
        int count = 0;
        for (const auto& p : parts) count += p.count;
        return cont(prompt(), tr("Step %1 of %2: %3 bricks: %4", std::to_string(m_at + 1), std::to_string(m_steps.size()), std::to_string(count), partsLine(parts, 8)));
    }
    Step finish(CommandContext& ctx)
    {
        ctx.doc.setStepView({}, {});
        m_doc = nullptr;
        return done(tr("Build steps closed; every layer is shown again."));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Bricks", dn::BricksCommand())
DN_COMMAND("BricksParts", dn::BricksPartsCommand())
DN_COMMAND("BricksSteps", dn::BricksStepsCommand())
