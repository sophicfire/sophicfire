// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// VoxelEdit, VoxelFromImage, VoxelFromObjects, VoxelHollow, VoxelFill and VoxelToMesh (docs/commands/voxel.md, batch
// 18): DNURBS's own commands for voxel objects (core/Voxel.h).
//
// VoxelEdit asks for drags (Prompt::brushDrag, and rightDrag for the right button): each press-drag-release is one undo
// step of its own, so it keeps its own undo (recordsUndo false), as TerrainSculpt does. While dragging, the object is
// replaced at each change without recording; when the button comes up it is put back as it was and the result recorded
// as one change.
#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/QuadRemesh.h"
#include "core/Voxel.h"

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
std::string hex(const ON_Color& c)
{
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return buf;
}
// "#ff8800", "ff8800" or "255,136,0".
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
std::string unquoted(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}
std::string blocks(size_t n) { return std::to_string(n) + (n == 1 ? " block" : " blocks"); }

std::vector<ObjectId> selectedVoxels(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && isVoxel(*o->geometry)) ids.push_back(id);
    return ids;
}

// Settings kept while the program runs.
struct VoxelEditSettings {
    int mode = 0;  // Place, Remove, Paint, Box, Move
    ON_Color colour = ON_Color(214, 120, 72);
    bool colourChosen = false;  // picked by the user (VoxelFill fills with it; otherwise with the object's commonest)
    double cellSize = 1;
    int gridSize = 24;
    double gap = 0.06;  // DONG VOXEL's manual mode: 6 %
    int boxAction = 0;  // Add, Remove, Paint
    int boxHeight = 1;
    std::vector<ON_Color> own;  // colours the user added (the Voxel panel's own swatches)
};
VoxelEditSettings& remembered()
{
    static VoxelEditSettings s;
    return s;
}
const char* const kModes[] = {"Place", "Remove", "Paint", "Box", "Move"};

VoxelEditState& editState()
{
    static VoxelEditState s;
    return s;
}
bool samePlainColour(const ON_Color& a, const ON_Color& b)
{
    return a.Red() == b.Red() && a.Green() == b.Green() && a.Blue() == b.Blue();
}
// A colour the user chose: the current one, and kept among their own when the object's palette does not have it.
void chooseColour(const ON_Color& c, const std::vector<ON_Color>& palette)
{
    auto& s = remembered();
    s.colour = ON_Color(c.Red(), c.Green(), c.Blue());
    s.colourChosen = true;
    const auto has = [&](const std::vector<ON_Color>& v) {
        return std::any_of(v.begin(), v.end(), [&](const ON_Color& x) { return samePlainColour(x, c); });
    };
    if (!has(palette) && !has(s.own)) s.own.push_back(s.colour);
}
const char* const kBoxActions[] = {"Add", "Remove", "Paint"};

// A cell's 12 edges in the model.
void cubeEdges(const VoxelGrid& g, const int lo[3], const int hi[3], std::vector<PreviewPolyline>& out)
{
    auto P = [&](int c) {
        return g.toModel(ON_3dPoint(c & 1 ? hi[0] + 1 : lo[0], c & 2 ? hi[1] + 1 : lo[1], c & 4 ? hi[2] + 1 : lo[2]));
    };
    out.push_back({P(0), P(1), P(3), P(2), P(0)});
    out.push_back({P(4), P(5), P(7), P(6), P(4)});
    for (int c = 0; c < 4; ++c) out.push_back({P(c), P(c + 4)});
}

// ---------------------------------------------------------------- VoxelEdit

class VoxelEditCommand : public Command {
public:
    const char* name() const override { return "VoxelEdit"; }
    bool recordsUndo() const override { return false; }  // one undo step per drag, made here
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(ctx, w);
        const auto ids = selectedVoxels(ctx.doc);
        if (ids.size() == 1) return take(ctx, ids[0]);
        if (ids.size() > 1) ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (!m_asking.empty()) return answer(ctx, in);
        if (!m_editing) {
            if (in.kind == Input::Kind::Escape) return cancelled();
            if (in.kind == Input::Kind::Text) return option(ctx, in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            const auto ids = selectedVoxels(ctx.doc);
            if (ids.size() > 1) return cont(prompt(), "Select one voxel object.");
            if (ids.size() == 1) return take(ctx, ids[0]);
            return startNew(ctx);
        }
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) {
            finishDrag(ctx);
            reload(ctx.doc);
            return done(m_strokes ? std::to_string(m_strokes) + (m_strokes == 1 ? " change, " : " changes, ") + blocks(m_grid.size()) + "."
                                  : std::string());
        }
        if (in.kind == Input::Kind::Text) {
            if (!m_down) reload(ctx.doc);  // undone or redone since: the object as it is now
            if (!option(ctx, in.text)) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            if (m_toMesh) return endForMesh(ctx);
            if (!m_said.empty()) return cont(prompt(), std::exchange(m_said, std::string()));
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Drag) return drag(ctx, in);
        if (in.kind == Input::Kind::Point) return cont(prompt(), "Click or drag in the viewport.");
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_editing || !m_asking.empty()) return pv;
        if (!m_down) reload(ctx.doc);
        const VoxelGrid& g = m_grid;
        // The base plate's grid on the floor.
        const int G = remembered().gridSize, half = G / 2;
        for (int i = -half; i <= G - half; ++i) {
            // Drawn with the model (hidden behind the blocks; the user, 2026-11-17: the grid showing through was distracting).
            pv.groundGuides.push_back({g.toModel(ON_3dPoint(i, -half, 0)), g.toModel(ON_3dPoint(i, G - half, 0))});
            pv.groundGuides.push_back({g.toModel(ON_3dPoint(-half, i, 0)), g.toModel(ON_3dPoint(G - half, i, 0))});
        }
        pv.readout = std::string(kModes[mode()]) + ", " + hex(remembered().colour) + ", " + blocks(g.size());
        if (mode() == 4 && !m_selection.empty()) {
            // The blocks chosen to move: their box.
            int lo[3] = {INT_MAX, INT_MAX, INT_MAX}, hi[3] = {INT_MIN, INT_MIN, INT_MIN};
            for (auto k : m_selection) {
                int p[3];
                VoxelGrid::unkey(k, p[0], p[1], p[2]);
                for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
            }
            cubeEdges(g, lo, hi, pv.shapes);
            pv.highlight = true;
        }
        if (m_down && m_boxA) {
            int lo[3], hi[3];
            boxCorners(*m_boxA, m_boxB ? *m_boxB : *m_boxA, lo, hi);
            cubeEdges(g, lo, hi, pv.shapes);
            return pv;
        }
        const auto h = hitAt(ctx, cursor);
        if (!h) return pv;
        int c[3];
        if (targetsNew() && !h->onPlate) h->placeCell(c);
        else if (targetsNew()) h->placeCell(c);
        else if (h->onPlate) return pv;
        else std::copy(h->cell, h->cell + 3, c);
        cubeEdges(g, c, c, pv.shapes);
        return pv;
    }

private:
    bool m_editing = false;
    ObjectId m_id = 0;  // 0: a new object not added yet
    mutable VoxelGrid m_grid;
    mutable const ON_Geometry* m_seen = nullptr;
    ON_Xform m_newPlace = ON_Xform::IdentityTransformation;
    // The drag under way.
    bool m_down = false, m_right = false, m_changed = false;
    std::optional<Object> m_before;  // the object as it was when the drag began (none: there was none)
    VoxelGrid m_gridBefore;
    std::optional<std::array<int, 3>> m_last;     // the last cell changed (Shift-drag placing)
    int m_layerAxis = -1, m_layerLevel = 0;      // the layer a Shift-drag or a box keeps to
    std::optional<std::array<int, 3>> m_boxA, m_boxB;
    int m_boxNormal[3] = {0, 0, 1};
    std::vector<std::uint64_t> m_selection;      // Move: the blocks chosen
    bool m_moving = false;
    ON_3dPoint m_moveFrom;
    int m_moveAxis = 2;
    int m_strokes = 0;
    std::string m_asking;
    bool m_toMesh = false;
    std::string m_said;  // a line for the history from an option (Hollow, Fill)

    int mode() const { return remembered().mode; }
    // Hollow or Fill on the object being edited, one undo step.
    void wholeEdit(CommandContext& ctx, bool fill)
    {
        finishDrag(ctx);
        reload(ctx.doc);
        if (!m_id || !ctx.doc.find(m_id) || m_grid.empty()) {
            m_said = "There are no blocks yet.";
            return;
        }
        const size_t n = fill ? voxelFill(m_grid, colour()) : voxelHollow(m_grid);
        if (!n) {
            m_said = fill ? "Nothing to fill: no closed-in space." : "Nothing to hollow: no block is closed in on all six sides.";
            return;
        }
        ctx.doc.beginUndo(fill ? "VoxelFill" : "VoxelHollow");
        ctx.doc.replace(m_id, voxelObjectMesh(m_grid));
        ctx.doc.endUndo();
        m_seen = ctx.doc.find(m_id)->geometry.get();
        m_said = (fill ? "Filled " : "Hollowed: removed ") + blocks(n) + "; " + blocks(m_grid.size()) + " now.";
    }
    // ToMesh: the edit ends with the object selected (the window then starts VoxelToMesh).
    Step endForMesh(CommandContext& ctx)
    {
        finishDrag(ctx);
        reload(ctx.doc);
        if (!m_id || !ctx.doc.find(m_id)) return done("There are no blocks to make a mesh of.");
        ctx.doc.setSelection({m_id});
        return done(blocks(m_grid.size()) + ", selected for VoxelToMesh.");
    }
    // Place and Box (adding) put blocks in front of the face hit; the rest work on the block hit.
    bool targetsNew() const { return !m_right && (mode() == 0 || (mode() == 3 && remembered().boxAction == 0)); }

    void reload(const Document& doc) const
    {
        if (!m_id) return;
        const Object* o = doc.find(m_id);
        if (!o || !o->geometry) {  // undone away
            if (m_seen) {
                const ON_Xform place = m_grid.toWorld;
                m_grid = VoxelGrid();
                m_grid.toWorld = place;
                m_grid.gap = remembered().gap;
                m_seen = nullptr;
            }
            return;
        }
        if (o->geometry.get() == m_seen) return;
        if (auto g = voxelOf(*o->geometry)) {
            m_grid = std::move(*g);
            m_seen = o->geometry.get();
        }
    }
    Step take(CommandContext& ctx, ObjectId id)
    {
        m_id = id;
        m_editing = true;
        ctx.doc.clearSelection();  // drawn plainly while it is edited
        reload(ctx.doc);
        if (!m_seen) return cancelled("That is not a voxel object.");
        // Its commonest colour to start with, unless the user has picked one (the panel shows the current colour ringed
        // among the object's own; the user, 2026-11-17).
        if (!remembered().colourChosen && !m_grid.empty()) remembered().colour = m_grid.colourOf(m_grid.mostUsed());
        return cont(prompt());
    }
    Step startNew(CommandContext& ctx)
    {
        m_editing = true;
        m_id = 0;
        m_grid = VoxelGrid();
        m_grid.toWorld = voxelPlacement(ctx.cplane, remembered().cellSize);
        m_grid.gap = remembered().gap;
        return cont(prompt(), "A new voxel object: click on the base plate to place the first block.");
    }

    // What the Voxel panel shows (voxelEditState).
    void publish() const
    {
        const auto& s = remembered();
        VoxelEditState& e = editState();
        e.mode = s.mode;
        e.colour = s.colour;
        e.palette.clear();
        const auto n = m_grid.counts();
        for (size_t i = 0; i < m_grid.palette.size(); ++i)
            if (n[i] || samePlainColour(m_grid.palette[i], s.colour)) e.palette.push_back(m_grid.palette[i]);
        e.own = s.own;
        e.cellSize = m_grid.empty() ? s.cellSize : m_grid.cellSize();
        e.cellSizeFixed = !m_grid.empty();
        e.gridSize = s.gridSize;
        e.gap = m_grid.gap;
        e.blocks = m_grid.size();
    }
    Prompt prompt() const
    {
        publish();
        Prompt p;
        if (!m_asking.empty()) {
            const auto& s = remembered();
            if (m_asking == "Color") p.text = "Colour: #rrggbb, red,green,blue, or a palette number 1 to " + std::to_string(m_grid.palette.size()) + " <" + hex(s.colour) + ">";
            else p.text = m_asking + " <" + num(m_asking == "CellSize" ? s.cellSize : m_asking == "GridSize" ? s.gridSize : m_asking == "Gap" ? m_grid.gap : s.boxHeight) + ">";
            return p;
        }
        if (!m_editing) {
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            p.text = "Select a voxel object to edit, or press Enter for a new one";
            return p;
        }
        p.brushDrag = true;
        p.rightDrag = true;
        p.noSnap = true;
        static const char* const texts[] = {
            "Click to place a block (Shift-drag places a row; right click removes). Press Enter when done",
            "Click or drag over blocks to remove them. Press Enter when done",
            "Click or drag over blocks to paint them. Press Enter when done",
            "Drag from one block to another to fill the box (right-drag removes). Press Enter when done",
            "Drag over blocks to choose them, then drag them to move. Press Enter when done"};
        p.text = texts[mode()];
        if (mode() == 4 && !m_selection.empty()) p.text = std::to_string(m_selection.size()) + " chosen: drag one of them to move them. Press Enter when done";
        p.options = {{"Mode", kModes[mode()]}, {"Color", hex(remembered().colour)}};
        if (m_grid.empty()) p.options.push_back({"CellSize", num(remembered().cellSize)});
        p.options.push_back({"GridSize", std::to_string(remembered().gridSize)});
        p.options.push_back({"Gap", num(m_grid.gap)});
        if (mode() == 3) p.options.push_back({"BoxAction", kBoxActions[remembered().boxAction]});
        if (mode() == 3 || mode() == 4) p.options.push_back({"BoxHeight", std::to_string(remembered().boxHeight)});
        if (mode() == 4 && !m_selection.empty()) {
            p.options.push_back({"Up", ""});
            p.options.push_back({"Down", ""});
            p.options.push_back({"Deselect", ""});
        }
        if (!m_grid.palette.empty()) p.options.push_back({"NextColor", std::to_string(m_grid.palette.size()) + " in palette"});
        if (!m_grid.empty()) {
            p.options.push_back({"Hollow", ""});
            p.options.push_back({"Fill", ""});
            p.options.push_back({"ToMesh", ""});
        }
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text)
    {
        auto& s = remembered();
        const auto [name, value] = splitOption(text);
        for (int m = 0; m < 5; ++m)
            if (lower(name) == lower(kModes[m])) return s.mode = m, m_selection.clear(), true;
        if (isOption(name, "Mode") && name.size() >= 2) {
            if (value.empty()) return s.mode = (s.mode + 1) % 5, m_selection.clear(), true;
            for (int m = 0; m < 5; ++m)
                if (isOption(value, kModes[m])) return s.mode = m, m_selection.clear(), true;
            return false;
        }
        if ((isOption(name, "Color") || isOption(name, "Colour")) && name.size() >= 2) {
            if (value.empty()) return m_asking = "Color", true;
            return setColour(value);
        }
        if (isOption(name, "NextColor") && name.size() >= 2) {
            if (m_grid.palette.empty()) return false;
            size_t i = 0;
            for (; i < m_grid.palette.size(); ++i)
                if (m_grid.palette[i] == s.colour) break;
            s.colour = m_grid.palette[(i + 1) % m_grid.palette.size()];
            s.colourChosen = true;
            return true;
        }
        // The Voxel panel's buttons (also typed): the whole object hollowed or filled (a step each), the edit ended with
        // the object selected for VoxelToMesh, a colour added to the user's own.
        if (lower(name) == "hollow" || lower(name) == "fill") return wholeEdit(ctx, lower(name) == "fill"), true;
        if (lower(name) == "tomesh") return m_toMesh = true, true;
        if (isOption(name, "AddColor") && name.size() >= 4) {
            const auto c = parseColour(value);
            if (!c) return false;
            chooseColour(*c, {});
            return true;
        }
        if (isOption(name, "BoxAction") && name.size() >= 4) {
            if (value.empty()) return s.boxAction = (s.boxAction + 1) % 3, true;
            for (int a = 0; a < 3; ++a)
                if (isOption(value, kBoxActions[a])) return s.boxAction = a, true;
            return false;
        }
        for (const char* o : {"CellSize", "GridSize", "Gap", "BoxHeight"})
            if (isOption(name, o) && name.size() >= 2) {
                if (value.empty()) return m_asking = o, true;
                return setNumber(ctx, o, value);
            }
        if (mode() == 4 && !m_selection.empty()) {
            if (isOption(name, "Up") && name.size() >= 1) return moveChosen(ctx, 1), true;
            if (isOption(name, "Down") && name.size() >= 2) return moveChosen(ctx, -1), true;
            if (isOption(name, "Deselect") && name.size() >= 2) return m_selection.clear(), true;
        }
        return false;
    }
    bool setColour(const std::string& value)
    {
        auto& s = remembered();
        if (const auto c = parseColour(value)) return chooseColour(*c, m_grid.palette), true;
        char* end = nullptr;
        const long k = std::strtol(value.c_str(), &end, 10);
        if (end && *end == 0 && k >= 1 && size_t(k) <= m_grid.palette.size()) return s.colour = m_grid.palette[size_t(k - 1)], s.colourChosen = true, true;
        return false;
    }
    bool setNumber(CommandContext& ctx, const std::string& which, const std::string& text)
    {
        auto& s = remembered();
        const auto v = parseNumber(text);
        if (!v) return false;
        if (which == "CellSize") {
            if (*v <= 0) return false;
            if (!m_grid.empty()) return false;  // the cells keep their size (Scale the object instead)
            s.cellSize = *v;
            if (m_editing && !m_id) m_grid.toWorld = voxelPlacement(ctx.cplane, s.cellSize);
            return true;
        }
        if (which == "GridSize") {
            if (*v < 1 || *v > 1000) return false;
            s.gridSize = int(std::lround(*v));
            return true;
        }
        if (which == "BoxHeight") {
            if (*v < 1 || *v > 1000) return false;
            s.boxHeight = int(std::lround(*v));
            return true;
        }
        if (*v < 0 || *v > 0.5) return false;  // Gap
        s.gap = *v;
        if (!m_editing) return true;
        reload(ctx.doc);
        m_grid.gap = *v;
        if (m_id && ctx.doc.find(m_id)) {
            ctx.doc.beginUndo(name());
            ctx.doc.replace(m_id, voxelObjectMesh(m_grid));
            ctx.doc.endUndo();
            m_seen = ctx.doc.find(m_id)->geometry.get();
        }
        return true;
    }
    Step answer(CommandContext& ctx, const Input& in)
    {
        const std::string which = m_asking;
        if (in.kind == Input::Kind::Enter || in.kind == Input::Kind::Escape) return m_asking.clear(), cont(prompt());
        const bool ok = in.kind == Input::Kind::Text && (which == "Color" ? setColour(in.text) : setNumber(ctx, which, in.text));
        if (!ok)
            return cont(prompt(), which == "Color"      ? "Type #rrggbb, three numbers 0 to 255 (red,green,blue), or a palette number."
                                  : which == "Gap"      ? "The gap is from 0 to 0.5 of a cell."
                                  : which == "CellSize" ? "The cell size is more than 0 (and is kept once there are blocks)."
                                                        : "Type a whole number from 1.");
        m_asking.clear();
        return cont(prompt());
    }

    // The line of sight: the mouse's, else (typed or tested) straight down onto the point.
    std::optional<ON_Line> sight(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        if (ctx.cursorRay) return *ctx.cursorRay;
        if (!p.IsValid()) return std::nullopt;
        const ON_3dVector up = m_grid.toWorld * ON_3dVector(0, 0, 1);
        return ON_Line(p + up * 1000, p);
    }
    std::optional<VoxelHit> hitAt(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        const auto ray = sight(ctx, p);
        if (!ray) return std::nullopt;
        return voxelRayHit(m_grid, *ray, remembered().gridSize);
    }
    // Where the line of sight crosses the layer `axis` = level + 0.5 (the middles of that layer's cells).
    std::optional<std::array<int, 3>> onLayer(const CommandContext& ctx, const ON_3dPoint& p, int axis, int level) const
    {
        const auto ray = sight(ctx, p);
        if (!ray) return std::nullopt;
        const ON_3dPoint o = m_grid.toLocal(ray->from);
        const ON_3dVector d = m_grid.toLocal(ray->to) - o;
        if (std::abs(d[axis]) < 1e-12) return std::nullopt;
        const double t = (level + 0.5 - o[axis]) / d[axis];
        if (t <= 0) return std::nullopt;
        const ON_3dPoint q = o + d * t;
        std::array<int, 3> c = {int(std::floor(q.x)), int(std::floor(q.y)), int(std::floor(q.z))};
        c[size_t(axis)] = level;
        return c;
    }
    void boxCorners(const std::array<int, 3>& a, const std::array<int, 3>& b, int lo[3], int hi[3]) const
    {
        // The box between the two cells, BoxHeight deep: away from the face for adding, into the blocks otherwise.
        const int H = remembered().boxHeight - 1;
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(a[size_t(k)], b[size_t(k)]), hi[k] = std::max(a[size_t(k)], b[size_t(k)]);
            const int n = m_boxNormal[k] * (targetsNew() ? 1 : -1);
            if (n > 0) hi[k] += H;
            if (n < 0) lo[k] -= H;
        }
    }

    // ---- drags
    Step drag(CommandContext& ctx, const Input& in)
    {
        if (in.part == 2) {
            if (m_down) release(ctx, in);
            finishDrag(ctx);
            return cont(prompt());
        }
        if (in.part == 0) {
            reload(ctx.doc);
            m_down = true;
            m_right = in.text == "right";
            m_changed = false;
            m_last.reset();
            m_boxA.reset();
            m_boxB.reset();
            m_moving = false;
            m_layerAxis = -1;
            m_before.reset();
            if (m_id)
                if (const Object* o = ctx.doc.find(m_id)) m_before = *o;
            m_gridBefore = m_grid;
            press(ctx, in);
        } else if (m_down) {
            moveTo(ctx, in);
        }
        return cont(prompt());
    }
    std::uint16_t colour() { return m_grid.colourIndex(remembered().colour); }
    void press(CommandContext& ctx, const Input& in)
    {
        const auto h = hitAt(ctx, in.point);
        if (!h) return;
        int axis = 0;
        for (int a = 0; a < 3; ++a)
            if (h->normal[a]) axis = a;
        std::copy(h->normal, h->normal + 3, m_boxNormal);
        if (m_right && mode() != 3 && mode() != 4) {
            if (!h->onPlate && m_grid.erase(h->cell[0], h->cell[1], h->cell[2])) changed(ctx);
            return;
        }
        switch (mode()) {
        case 0: {  // Place
            int c[3];
            h->placeCell(c);
            if (m_grid.has(c[0], c[1], c[2])) return;
            m_grid.set(c[0], c[1], c[2], colour());
            m_last = std::array<int, 3>{c[0], c[1], c[2]};
            m_layerAxis = axis, m_layerLevel = c[axis];
            changed(ctx);
            return;
        }
        case 1:  // Remove
            if (!h->onPlate && m_grid.erase(h->cell[0], h->cell[1], h->cell[2])) changed(ctx);
            return;
        case 2:  // Paint
            paint(ctx, *h);
            return;
        case 3: {  // Box: its first corner
            int c[3];
            if (targetsNew()) h->placeCell(c);
            else if (h->onPlate) return;
            else std::copy(h->cell, h->cell + 3, c);
            m_boxA = std::array<int, 3>{c[0], c[1], c[2]};
            m_layerAxis = axis, m_layerLevel = c[axis];
            return;
        }
        case 4: {  // Move: on a chosen block, drag them; else choose with a box
            if (h->onPlate) return;
            const auto k = VoxelGrid::key(h->cell[0], h->cell[1], h->cell[2]);
            if (std::find(m_selection.begin(), m_selection.end(), k) != m_selection.end()) {
                m_moving = true;
                m_moveAxis = axis;
                m_layerAxis = axis, m_layerLevel = h->cell[axis];
                m_boxA = std::nullopt;
                m_moveFrom = ON_3dPoint(h->cell[0], h->cell[1], h->cell[2]);
                return;
            }
            m_boxA = std::array<int, 3>{h->cell[0], h->cell[1], h->cell[2]};
            m_layerAxis = axis, m_layerLevel = h->cell[axis];
            return;
        }
        }
    }
    void paint(CommandContext& ctx, const VoxelHit& h)
    {
        if (h.onPlate) return;
        auto it = m_grid.cells.find(VoxelGrid::key(h.cell[0], h.cell[1], h.cell[2]));
        const auto c = colour();
        if (it == m_grid.cells.end() || it->second == c) return;
        it->second = c;
        changed(ctx);
    }
    void moveTo(CommandContext& ctx, const Input& in)
    {
        const bool shift = (ctx.held() & CommandContext::HeldShift) != 0;
        if (m_right && mode() != 3 && mode() != 4) {
            if (const auto h = hitAt(ctx, in.point); h && !h->onPlate && m_grid.erase(h->cell[0], h->cell[1], h->cell[2])) changed(ctx);
            return;
        }
        switch (mode()) {
        case 0: {  // Shift-drag: a row of blocks on the first block's layer
            if (!shift || m_layerAxis < 0) return;
            const auto c = onLayer(ctx, in.point, m_layerAxis, m_layerLevel);
            if (!c || (m_last && *m_last == *c) || m_grid.has((*c)[0], (*c)[1], (*c)[2])) return;
            m_grid.set((*c)[0], (*c)[1], (*c)[2], colour());
            m_last = *c;
            changed(ctx);
            return;
        }
        case 1:
            if (const auto h = hitAt(ctx, in.point); h && !h->onPlate && m_grid.erase(h->cell[0], h->cell[1], h->cell[2])) changed(ctx);
            return;
        case 2:
            if (const auto h = hitAt(ctx, in.point)) paint(ctx, *h);
            return;
        case 3:
        case 4:
            if (m_moving) {
                const auto c = onLayer(ctx, in.point, m_layerAxis, m_layerLevel);
                if (!c) return;
                int dd[3] = {(*c)[0] - int(m_moveFrom.x), (*c)[1] - int(m_moveFrom.y), (*c)[2] - int(m_moveFrom.z)};
                dd[m_moveAxis] = 0;
                m_grid = m_gridBefore;
                m_selectionMoved = voxelMove(m_grid, m_selection, dd[0], dd[1], dd[2]);
                changed(ctx);
                return;
            }
            if (m_boxA && m_layerAxis >= 0)
                if (const auto c = onLayer(ctx, in.point, m_layerAxis, m_layerLevel)) m_boxB = c;
            return;
        }
    }
    std::vector<std::uint64_t> m_selectionMoved;
    void release(CommandContext& ctx, const Input& in)
    {
        if (mode() == 3 && m_boxA) {
            if (m_layerAxis >= 0)
                if (const auto c = onLayer(ctx, in.point, m_layerAxis, m_layerLevel)) m_boxB = c;
            int lo[3], hi[3];
            boxCorners(*m_boxA, m_boxB ? *m_boxB : *m_boxA, lo, hi);
            const auto action = m_right ? VoxelBoxAction::Remove : VoxelBoxAction(remembered().boxAction);
            if (voxelBox(m_grid, lo, hi, action, colour())) changed(ctx);
        } else if (mode() == 4 && m_moving) {
            if (!m_selectionMoved.empty()) m_selection = m_selectionMoved;
            m_selectionMoved.clear();
        } else if (mode() == 4 && m_boxA) {
            if (m_layerAxis >= 0)
                if (const auto c = onLayer(ctx, in.point, m_layerAxis, m_layerLevel)) m_boxB = c;
            int lo[3], hi[3];
            boxCorners(*m_boxA, m_boxB ? *m_boxB : *m_boxA, lo, hi);
            m_selection.clear();
            for (int k = lo[2]; k <= hi[2]; ++k)
                for (int j = lo[1]; j <= hi[1]; ++j)
                    for (int i = lo[0]; i <= hi[0]; ++i)
                        if (m_grid.has(i, j, k)) m_selection.push_back(VoxelGrid::key(i, j, k));
        }
        m_boxA.reset();
        m_boxB.reset();
    }
    void moveChosen(CommandContext& ctx, int dk)
    {
        reload(ctx.doc);
        m_before.reset();
        if (const Object* o = ctx.doc.find(m_id)) m_before = *o;
        m_gridBefore = m_grid;
        m_down = true;
        m_changed = false;
        m_selection = voxelMove(m_grid, m_selection, 0, 0, dk);
        changed(ctx);
        finishDrag(ctx);
    }
    // The object shown as it is now (not recorded: finishDrag records the drag as one step).
    void changed(CommandContext& ctx)
    {
        m_changed = true;
        Document& d = ctx.doc;
        if (m_grid.empty()) {
            if (m_id && d.find(m_id)) d.remove(m_id);
            m_seen = nullptr;
            return;
        }
        const ON_Mesh mesh = voxelObjectMesh(m_grid);
        if (m_id && d.find(m_id)) d.replace(m_id, mesh);
        else if (m_before && m_id) {  // emptied earlier in this drag: back as it was, then changed
            d.restore(*m_before);
            d.replace(m_id, mesh);
        } else m_id = d.add(mesh);
        m_seen = d.find(m_id) ? d.find(m_id)->geometry.get() : nullptr;
    }
    // The drag's result as one undo step.
    void finishDrag(CommandContext& ctx)
    {
        if (!m_down) return;
        m_down = false;
        if (!m_changed) return;
        Document& d = ctx.doc;
        // Put back as it was (unrecorded) ...
        if (m_before) {
            if (d.find(m_id)) d.replace(m_id, *m_before->geometry);
            else d.restore(*m_before);
        } else if (m_id && d.find(m_id)) {
            d.remove(m_id);
        }
        // ... then changed in one step.
        d.beginUndo(name());
        if (m_grid.empty()) {
            if (m_before) d.remove(m_id);
            m_id = m_before ? m_id : 0;
        } else if (m_before) {
            d.replace(m_id, voxelObjectMesh(m_grid));
        } else {
            m_id = d.add(voxelObjectMesh(m_grid));
        }
        d.endUndo();
        if (m_grid.empty()) m_id = 0;
        m_seen = m_id && d.find(m_id) ? d.find(m_id)->geometry.get() : nullptr;
        ++m_strokes;
    }
};

// ---------------------------------------------------------------- VoxelFromImage

VoxelImageSettings& rememberedImage()
{
    static VoxelImageSettings s;
    return s;
}
double& rememberedImageCell()
{
    static double c = 1;
    return c;
}

class VoxelFromImageCommand : public Command {
public:
    const char* name() const override { return "VoxelFromImage"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.readColourImage) return cancelled("Pictures cannot be read here.");
        // Options first, then a file name (quoted when it has spaces).
        std::istringstream words(args);
        std::string path;
        for (std::string w; words >> w;) {
            if (w.find('=') != std::string::npos && option(w)) continue;
            path = args.substr(args.find(w));
            break;
        }
        path = unquoted(path);
        if (!path.empty()) return open(ctx, path);
        if (ctx.askImageToOpen && ctx.windows()) {
            const auto p = ctx.askImageToOpen();
            if (!p) return cancelled();
            return open(ctx, *p);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        if (!m_image) {
            if (in.kind == Input::Kind::Text) return open(ctx, unquoted(in.text));
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt());
        }
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
            if (in.kind != Input::Kind::Text || !setNumber(m_asking, in.text)) return cont(prompt(), "Type a number more than 0.");
            m_asking.clear();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt());
        ON_3dPoint at = ctx.cplane.origin;
        if (in.kind == Input::Kind::Point) at = in.point;
        else if (in.kind == Input::Kind::Text) {
            const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            at = *p;
        } else if (in.kind != Input::Kind::Enter) {
            return cont(prompt());
        }
        std::string why;
        VoxelGrid g = voxelsFromImage(*m_image, rememberedImage(), &why);
        if (g.empty()) return cont(prompt(), why);
        ON_Plane plane = ctx.cplane;
        plane.origin = at;
        plane.UpdateEquation();
        g.toWorld = voxelPlacement(plane, rememberedImageCell());
        const ObjectId id = ctx.doc.add(voxelObjectMesh(g));
        if (!id) return cancelled("The voxel object could not be made.");
        ctx.doc.setSelection({id});
        int lo[3], hi[3];
        g.bounds(lo, hi);
        return done("Voxel object made from the picture: " + blocks(g.size()) + ", " + std::to_string(hi[0] - lo[0] + 1) + " x " +
                    std::to_string(hi[2] - lo[2] + 1) + " x " + std::to_string(hi[1] - lo[1] + 1) + " cells, " +
                    std::to_string(g.palette.size()) + (g.palette.size() == 1 ? " colour." : " colours."));
    }

private:
    std::optional<RgbaImage> m_image;
    std::string m_asking;

    Step open(CommandContext& ctx, const std::string& path)
    {
        auto img = ctx.readColourImage(path);
        if (!img || img->width < 1 || img->height < 1) return cont(prompt(), "The picture could not be read: " + path);
        m_image = std::move(img);
        return cont(prompt(), "Picture: " + std::to_string(m_image->width) + " x " + std::to_string(m_image->height) + " pixels.");
    }
    Prompt prompt() const
    {
        Prompt p;
        const auto& s = rememberedImage();
        if (!m_image) {
            p.text = "Picture file to read (PNG, JPG)";
            return p;
        }
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + num(m_asking == "Resolution" ? s.resolution : m_asking == "Thickness" ? s.thickness
                                       : m_asking == "Colors"   ? s.colours
                                       : m_asking == "Gap"      ? s.gap
                                                                : rememberedImageCell()) + ">";
            return p;
        }
        p.text = "Where the picture's bottom middle goes <" + std::string("CPlane origin") + ">";
        p.options = {{"Resolution", std::to_string(s.resolution)}, {"Thickness", std::to_string(s.thickness)},
                     {"Colors", std::to_string(s.colours)},        {"Shape", voxelImageShapeName(s.shape)},
                     {"Centered", s.centered ? "Yes" : "No"},       {"CellSize", num(rememberedImageCell())},
                     {"Gap", num(s.gap)}};
        return p;
    }
    bool option(const std::string& text)
    {
        auto& s = rememberedImage();
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Shape") && name.size() >= 2) {
            if (value.empty()) return s.shape = VoxelImageShape((int(s.shape) + 1) % 3), true;
            for (int k = 0; k < 3; ++k)
                if (isOption(value, voxelImageShapeName(VoxelImageShape(k)))) return s.shape = VoxelImageShape(k), true;
            return false;
        }
        for (int k = 0; k < 3; ++k)
            if (lower(name) == lower(voxelImageShapeName(VoxelImageShape(k)))) return s.shape = VoxelImageShape(k), true;
        if (isOption(name, "Centered") && name.size() >= 2) {
            s.centered = value.empty() ? !s.centered : isOption(value, "Yes") || value == "1" || isOption(value, "True");
            return true;
        }
        for (const char* o : {"Resolution", "Thickness", "Colors", "CellSize", "Gap"})
            if (isOption(name, o) && name.size() >= 2) {
                if (value.empty()) return m_asking = o, true;
                return setNumber(o, value);
            }
        return false;
    }
    bool setNumber(const std::string& which, const std::string& text)
    {
        auto& s = rememberedImage();
        const auto v = parseNumber(text);
        if (!v) return false;
        if (which == "Gap") {
            if (*v < 0 || *v > 0.5) return false;
            s.gap = *v;
            return true;
        }
        if (*v <= 0) return false;
        if (which == "CellSize") return rememberedImageCell() = *v, true;
        const int n = int(std::lround(*v));
        if (n < 1 || n > 1000) return false;
        (which == "Resolution" ? s.resolution : which == "Thickness" ? s.thickness : s.colours) = n;
        return true;
    }
};

// ---------------------------------------------------------------- VoxelFromObjects

class VoxelFromObjectsCommand : public Command {
public:
    const char* name() const override { return "VoxelFromObjects"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!picked(ctx.doc).empty()) return cont(prompt(), "Press Enter to fill the selected objects with blocks.");
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_asking) return m_asking = false, cont(prompt());
            return cancelled();
        }
        if (m_asking) {
            if (in.kind == Input::Kind::Enter) return m_asking = false, cont(prompt());
            if (in.kind != Input::Kind::Text || !option("CellSize=" + in.text)) return cont(prompt(), "Type a size more than 0, or Auto.");
            m_asking = false;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) return option(in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return run(ctx);
    }

private:
    bool m_asking = false;
    bool m_delete = false;
    static double& cell()
    {
        static double c = 0;  // 0: Auto
        return c;
    }
    static unsigned kinds() { return SelectMeshes | SelectSubD | SelectSurfaces | SelectPolysurfaces; }
    static std::vector<ObjectId> picked(const Document& doc)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry && selectKindAllows(kinds(), *o->geometry)) ids.push_back(id);
        return ids;
    }
    Prompt prompt() const
    {
        Prompt p;
        if (m_asking) {
            p.text = "Cell size (Auto: the objects' longest side over 40) <" + (cell() > 0 ? num(cell()) : std::string("Auto")) + ">";
            return p;
        }
        p.selectObjects = true;
        p.selectKinds = kinds();
        p.text = "Select meshes, SubD, surfaces or polysurfaces to fill with blocks. Press Enter when done";
        p.options = {{"CellSize", cell() > 0 ? num(cell()) : std::string("Auto")}, {"DeleteInput", m_delete ? "Yes" : "No"}};
        return p;
    }
    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        if (isOption(name, "CellSize") && name.size() >= 2) {
            if (value.empty()) return m_asking = true, true;
            if (isOption(value, "Auto")) return cell() = 0, true;
            const auto v = parseNumber(value);
            if (!v || *v <= 0) return false;
            cell() = *v;
            return true;
        }
        if (isOption(name, "DeleteInput") && name.size() >= 2) {
            m_delete = value.empty() ? !m_delete : isOption(value, "Yes");
            return true;
        }
        return false;
    }
    Step run(CommandContext& ctx)
    {
        const auto ids = picked(ctx.doc);
        if (ids.empty()) return cancelled("Nothing selected to fill.");
        std::vector<ON_Mesh> owned;
        std::vector<ON_Color> colours;
        ON_BoundingBox box;
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            ON_Mesh m = meshForRemesh(*o->geometry);
            if (m.FaceCount() == 0) continue;
            box.Union(m.BoundingBox());
            owned.push_back(std::move(m));
            colours.push_back(readableSourceColour(ctx.doc, *o));
        }
        if (owned.empty()) return cancelled("The selected objects have no faces to fill.");
        double h = cell();
        if (!(h > 0)) {
            const ON_3dVector d = box.Diagonal();
            h = std::max({d.x, d.y, d.z}) / 40;
            if (!(h > 0)) return cancelled("The objects have no size.");
        }
        std::vector<std::pair<const ON_Mesh*, ON_Color>> in;
        for (size_t i = 0; i < owned.size(); ++i) in.emplace_back(&owned[i], colours[i]);
        std::string why;
        VoxelGrid g = voxelsFromMeshes(in, h, &why);
        if (g.empty()) return cancelled(why.empty() ? "No blocks came out." : why);
        g.gap = remembered().gap;
        const ObjectId id = ctx.doc.add(voxelObjectMesh(g));
        if (!id) return cancelled("The voxel object could not be made.");
        if (m_delete)
            for (ObjectId old : ids) ctx.doc.remove(old);
        ctx.doc.setSelection({id});
        return done("Voxel object made: " + blocks(g.size()) + " of " + lengthText(ctx.doc, h) + ".");
    }
};

// ---------------------------------------------------------------- VoxelHollow, VoxelFill

class VoxelWholeCommand : public Command {
public:
    explicit VoxelWholeCommand(bool fill) : m_fill(fill) {}
    const char* name() const override { return m_fill ? "VoxelFill" : "VoxelHollow"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!selectedVoxels(ctx.doc).empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) return option(in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return run(ctx);
    }

private:
    bool m_fill;
    std::optional<ON_Color> m_colour;
    Prompt prompt() const
    {
        Prompt p;
        p.selectObjects = true;
        p.selectKinds = SelectMeshes;
        p.text = m_fill ? "Select voxel objects to fill solid. Press Enter when done" : "Select voxel objects to hollow out. Press Enter when done";
        if (m_fill) p.options = {{"Color", m_colour ? hex(*m_colour) : std::string("Current")}};
        return p;
    }
    bool option(const std::string& text)
    {
        if (!m_fill) return false;
        const auto [name, value] = splitOption(text);
        if (!(isOption(name, "Color") || isOption(name, "Colour")) || name.size() < 2) return false;
        if (value.empty() || isOption(value, "Current")) return m_colour.reset(), true;
        const auto c = parseColour(value);
        if (!c) return false;
        m_colour = c;
        return true;
    }
    Step run(CommandContext& ctx)
    {
        const auto ids = selectedVoxels(ctx.doc);
        if (ids.empty()) return cancelled("No voxel object selected.");
        size_t changed = 0, total = 0;
        for (ObjectId id : ids) {
            auto g = voxelOf(*ctx.doc.find(id)->geometry);
            if (!g) continue;
            size_t n = 0;
            if (m_fill) {
                const auto& s = remembered();
                const ON_Color c = m_colour ? *m_colour : s.colourChosen ? s.colour : g->colourOf(g->mostUsed());
                n = voxelFill(*g, g->colourIndex(c));
            } else {
                n = voxelHollow(*g);
            }
            if (!n) continue;
            g->compactPalette();
            if (ctx.doc.replace(id, voxelObjectMesh(*g))) changed += n, total += g->size();
        }
        if (!changed) return done(m_fill ? "Nothing to fill: no closed-in space." : "Nothing to hollow: no block is closed in on all six sides.");
        return done((m_fill ? "Filled " : "Hollowed: removed ") + blocks(changed) + "; " + blocks(total) + " now.");
    }
};

// ---------------------------------------------------------------- VoxelToMesh
// The user, 2026-11-17: voxels become solids, not meshes; the styles are Cubes (a box for each cell, as modelled by hand)
// and Blocky (merged faces). Output=Solid (the default) or Mesh; Smooth is no longer offered.

struct ToMeshSettings {
    bool cubes = false;   // Style: Cubes, else Blocky
    bool mesh = false;    // Output: Mesh, else Solid
    bool layers = false;  // ByColor: Layers, else Objects
    bool deleteInput = false;
};
ToMeshSettings& rememberedToMesh()
{
    static ToMeshSettings s;
    return s;
}
// More separate box solids than this are asked about first (each is an object of its own: slow to draw and pick), and
// more than kCubesSelect are left unselected (the window's work for a selection grows with its size squared).
constexpr size_t kCubesAsk = 5000;
constexpr size_t kCubesSelect = 1000;

class VoxelToMeshCommand : public Command {
public:
    const char* name() const override { return "VoxelToMesh"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s = rememberedToMesh();  // the last run's settings; kept for the next run when this one makes something
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!selectedVoxels(ctx.doc).empty()) return cont(prompt(), "Press Enter to make the " + std::string(m_s.mesh ? "meshes." : "solids."));
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            m_confirm = false;
            return option(in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        return run(ctx);
    }

private:
    ToMeshSettings m_s;
    bool m_confirm = false;  // the many-cubes question was asked; Enter again goes on
    Prompt prompt() const
    {
        const auto& s = m_s;
        Prompt p;
        p.selectObjects = true;
        p.selectKinds = SelectMeshes;
        p.text = std::string("Select voxel objects to make ") + (s.mesh ? "meshes" : "solids") + " of. Press Enter when done";
        p.options = {{"Output", s.mesh ? "Mesh" : "Solid"},
                     {"Style", s.cubes ? "Cubes" : "Blocky"},
                     {"ByColor", s.layers ? "Layers" : "Objects"},
                     {"DeleteInput", s.deleteInput ? "Yes" : "No"}};
        return p;
    }
    bool option(const std::string& text)
    {
        auto& s = m_s;
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Output") && name.size() >= 2) {
            if (value.empty()) return s.mesh = !s.mesh, true;
            if (isOption(value, "Solid")) return s.mesh = false, true;
            if (isOption(value, "Mesh")) return s.mesh = true, true;
            return false;
        }
        if (isOption(name, "Style") && name.size() >= 2) {
            if (value.empty()) return s.cubes = !s.cubes, true;
            if (isOption(value, "Cubes")) return s.cubes = true, true;
            if (isOption(value, "Blocky")) return s.cubes = false, true;
            return false;  // Smooth is gone (the user, 2026-11-17)
        }
        if (lower(name) == "cubes") return s.cubes = true, true;
        if (lower(name) == "blocky") return s.cubes = false, true;
        if (lower(name) == "solid") return s.mesh = false, true;
        if (lower(name) == "mesh") return s.mesh = true, true;
        if (isOption(name, "ByColor") && name.size() >= 2) {
            if (value.empty()) return s.layers = !s.layers, true;
            if (isOption(value, "Layers")) return s.layers = true, true;
            if (isOption(value, "Objects")) return s.layers = false, true;
            return false;
        }
        if (isOption(name, "DeleteInput") && name.size() >= 2) {
            s.deleteInput = value.empty() ? !s.deleteInput : isOption(value, "Yes");
            return true;
        }
        return false;
    }
    // The layer "Voxel::<colour>" (made when missing), in that colour.
    static int colourLayer(Document& doc, const ON_Color& c)
    {
        int parent = -1;
        for (size_t i = 0; i < doc.layers().size(); ++i)
            if (doc.layers()[i].name == "Voxel" && doc.layers()[i].parent == -1) parent = int(i);
        if (parent < 0) {
            Layer l;
            l.name = "Voxel";
            l.color = ON_Color(120, 120, 120);
            parent = doc.addLayer(l);
        }
        const std::string name = hex(c);
        for (size_t i = 0; i < doc.layers().size(); ++i)
            if (doc.layers()[i].name == name && doc.layers()[i].parent == parent) return int(i);
        Layer l;
        l.name = name;
        l.color = c;
        l.parent = parent;
        return doc.addLayer(l);
    }
    Step run(CommandContext& ctx)
    {
        const auto& s = m_s;
        const auto ids = selectedVoxels(ctx.doc);
        if (ids.empty()) return cancelled("No voxel object selected.");
        size_t cells = 0;
        for (ObjectId id : ids)
            if (const auto g = voxelOf(*ctx.doc.find(id)->geometry)) cells += g->size();
        if (s.cubes && !s.mesh && cells > kCubesAsk && !m_confirm) {
            m_confirm = true;
            return cont(prompt(), "That makes " + std::to_string(cells) + " separate box solids (grouped), slow to draw and pick. "
                                  "Press Enter again to make them, or use Style=Blocky.");
        }
        rememberedToMesh() = m_s;
        std::vector<ObjectId> made;
        size_t faces = 0, open = 0;
        for (ObjectId id : ids) {
            const auto g = voxelOf(*ctx.doc.find(id)->geometry);
            if (!g) continue;
            auto place = [&](const ON_Geometry& geom, const ON_Color& colour) {
                const ObjectId m = ctx.doc.add(geom, s.layers ? colourLayer(ctx.doc, colour) : -1);
                if (!m) return ObjectId(0);
                if (!s.layers) ctx.doc.setObjectColor(m, colour);
                made.push_back(m);
                return m;
            };
            const size_t first = made.size();
            if (s.mesh) {
                if (s.cubes) {
                    // A mesh a colour of separate cubes (each block's six faces).
                    for (size_t c = 0; c < g->palette.size(); ++c) {
                        VoxelGrid one;
                        one.toWorld = g->toWorld;
                        ON_Mesh all;
                        for (const auto& [k, ci] : g->cells) {
                            if (ci != c) continue;
                            int p[3];
                            VoxelGrid::unkey(k, p[0], p[1], p[2]);
                            one.cells.clear();
                            one.set(p[0], p[1], p[2], 0);
                            all.Append(voxelBlockyMesh(one));
                        }
                        if (all.FaceCount()) faces += size_t(all.FaceCount()), place(all, g->palette[c]);
                    }
                } else {
                    for (auto& [colour, mesh] : voxelBlockyMeshes(*g)) faces += size_t(mesh.FaceCount()), place(mesh, colour);
                }
            } else {
                auto solids = s.cubes ? voxelCubeSolids(*g) : voxelBlockySolids(*g);
                for (auto& sol : solids) {
                    faces += size_t(sol.brep->m_F.Count());
                    if (!sol.brep->IsSolid()) ++open;
                    place(*sol.brep, sol.colour);
                }
                // Cubes kept together: one group for the object's boxes.
                if (s.cubes && made.size() - first > 1) {
                    const GroupRef grp{ctx.doc.newGroupId(), ctx.doc.newGroupName()};
                    for (size_t i = first; i < made.size(); ++i) ctx.doc.setGroups(made[i], {grp});
                }
            }
            if (s.deleteInput) ctx.doc.remove(id);
        }
        if (made.empty()) return cancelled("Nothing was made.");
        const bool selectMade = !(s.cubes && !s.mesh && made.size() > kCubesSelect);
        if (selectMade) ctx.doc.setSelection(made);
        else ctx.doc.clearSelection();
        const char* kind = s.mesh ? (made.size() == 1 ? " mesh" : " meshes") : (made.size() == 1 ? " solid" : " solids");
        std::string msg = "Made " + std::to_string(made.size()) + kind + " (" + std::to_string(faces) + " faces)";
        msg += s.layers ? ", on Voxel layers by colour." : s.cubes && !s.mesh ? ", grouped, one box a block." : ", one a colour.";
        if (open) msg += " " + std::to_string(open) + " of them could not be closed.";
        if (!selectMade) msg += " Left unselected: selecting this many is slow.";
        return done(msg);
    }
};

}  // namespace

const VoxelEditState& voxelEditState() { return editState(); }

}  // namespace dn

DN_COMMAND("VoxelEdit", dn::VoxelEditCommand())
DN_COMMAND("VoxelFromImage", dn::VoxelFromImageCommand())
DN_COMMAND("VoxelFromObjects", dn::VoxelFromObjectsCommand())
DN_COMMAND("VoxelHollow", dn::VoxelWholeCommand(false))
DN_COMMAND("VoxelFill", dn::VoxelWholeCommand(true))
DN_COMMAND("VoxelToMesh", dn::VoxelToMeshCommand())
