// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Terrain, TerrainFromHeightmap, TerrainFromContours, TerrainFromPoints, TerrainSculpt, TerrainFlatten, TerrainPaint and
// TerrainToMesh (docs/commands/terrain.md, batch 15): DNURBS's own commands for a piece of ground, shaped with brushes.
//
// The brushes (TerrainSculpt, TerrainPaint) ask for drags (Prompt::brushDrag): each press-drag-release is one undo step of
// its own, so these commands keep their own undo (recordsUndo false). While dragging, the terrain object is replaced
// at each move without recording (only the points under the brush are worked out again); when the button comes up the
// object is put back as it was and the result recorded as one change.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/PatchDrape.h"
#include "core/PointInput.h"
#include "core/SoftEdit.h"
#include "core/Terrain.h"

namespace dn {

namespace {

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
// "Size=12" -> ("Size", "12"); "Size" -> ("Size", "").
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}

std::vector<ObjectId> selectedTerrains(const Document& doc)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && isTerrain(*o->geometry)) ids.push_back(id);
    return ids;
}

std::vector<ObjectId> selectedOfKind(const Document& doc, unsigned kinds)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && selectKindAllows(kinds, *o->geometry)) ids.push_back(id);
    return ids;
}

std::string sizeText(const Document& doc, const Terrain& t)
{
    return lengthText(doc, t.width()) + " x " + lengthText(doc, t.length()) + ", " + std::to_string(t.nx) + " x " +
           std::to_string(t.ny) + " points (" + std::to_string(t.cells()) + " cells)";
}

ObjectId addTerrain(Document& doc, const Terrain& t)
{
    const ObjectId id = doc.add(terrainMesh(t));
    if (id) doc.setSelection({id});
    return id;
}

PreviewPolyline rectangleXY(double x0, double y0, double x1, double y1, double z)
{
    return {ON_3dPoint(x0, y0, z), ON_3dPoint(x1, y0, z), ON_3dPoint(x1, y1, z), ON_3dPoint(x0, y1, z), ON_3dPoint(x0, y0, z)};
}

// Settings kept while the program runs.
double& rememberedResolution()
{
    static double r = 1;
    return r;
}

// ---------------------------------------------------------------- Terrain

class TerrainCommand : public Command {
public:
    const char* name() const override { return "Terrain"; }
    Step start(CommandContext&, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        if (!m_asking.empty()) return answer(in);
        if (in.kind == Input::Kind::Enter) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (option(in.text)) return cont(prompt());
            // The other corner as a side length: a square.
            if (m_first)
                if (const auto v = parseNumber(in.text); v && *v > 0) {
                    const ON_3dPoint c = *m_first + ON_3dVector(*v, *v, 0) * (m_center ? 0.5 : 1);
                    return make(ctx, c);
                }
        }
        std::optional<ON_3dPoint> p;
        if (in.kind == Input::Kind::Point) p = in.point;
        else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        ctx.lastPoint = p;
        if (!m_first) {
            m_first = p;
            return cont(prompt());
        }
        return make(ctx, *p);
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_first && cursor.IsValid()) {
            pv.markers = {*m_first};
            double x0, y0, x1, y1;
            corners(cursor, x0, y0, x1, y1);
            pv.shapes = {rectangleXY(x0, y0, x1, y1, height())};
        }
        return pv;
    }

private:
    std::optional<ON_3dPoint> m_first;
    bool m_center = false;
    std::optional<double> m_height;
    std::string m_asking;

    double height() const { return m_height ? *m_height : m_first ? m_first->z : 0; }
    void corners(const ON_3dPoint& p, double& x0, double& y0, double& x1, double& y1) const
    {
        const ON_3dPoint a = m_center ? *m_first - (p - *m_first) : *m_first;
        x0 = std::min(a.x, p.x), x1 = std::max(a.x, p.x), y0 = std::min(a.y, p.y), y1 = std::max(a.y, p.y);
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Resolution" ? "Cell size <" + num(rememberedResolution()) + ">"
                                              : "Height of the ground <" + num(height()) + ">";
            return p;
        }
        p.text = !m_first ? (m_center ? "Center of the terrain" : "First corner of the terrain")
                          : "Other corner of the terrain, or a side length";
        p.options = {{"Center", m_center ? "Yes" : "No"},
                     {"Resolution", num(rememberedResolution())},
                     {"Height", m_height ? num(*m_height) : std::string("Auto")}};
        return p;
    }
    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Center")) {
            m_center = value.empty() ? !m_center : isOption(value, "Yes");
            return true;
        }
        for (const char* o : {"Resolution", "Height"})
            if (isOption(name, o)) {
                if (value.empty()) return m_asking = o, true;
                return setNumber(o, value);
            }
        return false;
    }
    bool setNumber(const std::string& which, const std::string& text)
    {
        const auto v = parseNumber(text);
        if (!v) return false;
        if (which == "Resolution") {
            if (*v <= 0) return false;
            rememberedResolution() = *v;
        } else {
            m_height = *v;
        }
        return true;
    }
    Step answer(const Input& in)
    {
        const std::string which = m_asking;
        if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
        if (in.kind != Input::Kind::Text || !setNumber(which, in.text))
            return cont(prompt(), which == "Resolution" ? "The cell size is a number more than 0." : "The height is a number.");
        m_asking.clear();
        return cont(prompt());
    }
    Step make(CommandContext& ctx, const ON_3dPoint& p)
    {
        double x0, y0, x1, y1;
        corners(p, x0, y0, x1, y1);
        std::string why;
        const auto grid = terrainGrid(x1 - x0, y1 - y0, rememberedResolution(), &why);
        if (!grid) return cont(prompt(), why);
        const Terrain t = flatTerrain(x0, y0, *grid, height());
        if (!addTerrain(ctx.doc, t)) return cancelled("The terrain could not be made.");
        return done("Terrain made: " + sizeText(ctx.doc, t) + ".");
    }
};

// ---------------------------------------------------------------- TerrainFromHeightmap

class TerrainFromHeightmapCommand : public Command {
public:
    const char* name() const override { return "TerrainFromHeightmap"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.readImage) return cancelled("Pictures cannot be read here.");
        std::string path = args;
        while (!path.empty() && std::isspace(static_cast<unsigned char>(path.back()))) path.pop_back();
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
            if (in.kind == Input::Kind::Text) return open(ctx, in.text);
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt());
        }
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
            if (in.kind != Input::Kind::Text || !setNumber(m_asking, in.text)) return cont(prompt(), "Type a number.");
            m_asking.clear();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text && option(in.text)) return cont(prompt());
        ON_3dPoint corner = ON_3dPoint::Origin;
        if (in.kind == Input::Kind::Point) corner = in.point;
        else if (in.kind == Input::Kind::Text) {
            const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
            corner = *p;
        } else if (in.kind != Input::Kind::Enter) {
            return cont(prompt());
        }
        std::string why;
        const auto t = terrainFromImage(*m_image, corner.x, corner.y, m_width, m_length, m_low, m_high, &why);
        if (!t) return cont(prompt(), why);
        if (!addTerrain(ctx.doc, *t)) return cancelled("The terrain could not be made.");
        std::string msg = "Terrain made from the picture: " + sizeText(ctx.doc, *t) + ", heights " + num(m_low) + " to " +
                          num(m_high) + ".";
        if (t->nx != m_image->width) msg += " The picture was too big for one point a pixel; fewer points were used.";
        return done(msg);
    }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_image && m_asking.empty() && cursor.IsValid())
            pv.shapes = {rectangleXY(cursor.x, cursor.y, cursor.x + m_width, cursor.y + m_length, cursor.z)};
        return pv;
    }

private:
    std::optional<GrayImage> m_image;
    double m_width = 0, m_length = 0, m_low = 0, m_high = 50;
    std::string m_asking;

    Step open(CommandContext& ctx, const std::string& path)
    {
        auto img = ctx.readImage(path);
        if (!img || img->width < 2 || img->height < 2) return cont(prompt(), "The picture could not be read: " + path);
        m_image = std::move(img);
        // One metre (unit) a pixel to start with.
        m_width = double(m_image->width - 1), m_length = double(m_image->height - 1);
        return cont(prompt(), "Picture: " + std::to_string(m_image->width) + " x " + std::to_string(m_image->height) + " pixels.");
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_image) {
            p.text = "Picture file to read (PNG, JPG, TIFF)";
            return p;
        }
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + num(m_asking == "Width" ? m_width : m_asking == "Length" ? m_length : m_asking == "Low" ? m_low : m_high) + ">";
            return p;
        }
        p.text = "Corner of the terrain (black is Low, white is High) <0,0,0>";
        p.options = {{"Width", num(m_width)}, {"Length", num(m_length)}, {"Low", num(m_low)}, {"High", num(m_high)}};
        return p;
    }
    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        for (const char* o : {"Width", "Length", "Low", "High"})
            if (isOption(name, o)) {
                if (value.empty()) return m_asking = o, true;
                return setNumber(o, value);
            }
        return false;
    }
    bool setNumber(const std::string& which, const std::string& text)
    {
        const auto v = parseNumber(text);
        if (!v) return false;
        if ((which == "Width" || which == "Length") && *v <= 0) return false;
        (which == "Width" ? m_width : which == "Length" ? m_length : which == "Low" ? m_low : m_high) = *v;
        return true;
    }
};

// ---------------------------------------------------------------- TerrainFromContours, TerrainFromPoints

class TerrainFromSamplesCommand : public Command {
public:
    explicit TerrainFromSamplesCommand(bool contours) : m_contours(contours) {}
    const char* name() const override { return m_contours ? "TerrainFromContours" : "TerrainFromPoints"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        if (!selectedOfKind(ctx.doc, kinds()).empty()) {
            m_ids = selectedOfKind(ctx.doc, kinds());
            m_picked = true;
        }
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
            const auto v = in.kind == Input::Kind::Text ? parseNumber(in.text) : std::nullopt;
            if (!v || *v <= 0) return cont(prompt(), "The cell size is a number more than 0.");
            rememberedResolution() = *v;
            m_asking = false;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            if (option(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (!m_picked) {
            m_ids = selectedOfKind(ctx.doc, kinds());
            if (m_ids.empty()) return cancelled(m_contours ? "No curves selected." : "No points selected.");
            m_picked = true;
            return cont(prompt());
        }
        return make(ctx);
    }

private:
    bool m_contours;
    bool m_picked = false, m_asking = false;
    std::vector<ObjectId> m_ids;

    unsigned kinds() const { return m_contours ? unsigned(SelectCurves) : unsigned(SelectPoints); }
    Prompt prompt() const
    {
        Prompt p;
        if (m_asking) {
            p.text = "Cell size <" + num(rememberedResolution()) + ">";
            return p;
        }
        if (!m_picked) {
            p.selectObjects = true;
            p.selectKinds = kinds();
            p.text = m_contours ? "Select contour curves (each at its own height). Press Enter when done"
                                : "Select points or point clouds (survey points). Press Enter when done";
        } else {
            p.text = "Press Enter to make the terrain over the input's extent";
        }
        p.options = {{"Resolution", num(rememberedResolution())}};
        return p;
    }
    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        if (!isOption(name, "Resolution")) return false;
        if (value.empty()) return m_asking = true, true;
        const auto v = parseNumber(value);
        if (!v || *v <= 0) return false;
        rememberedResolution() = *v;
        return true;
    }
    Step make(CommandContext& ctx)
    {
        std::vector<ON_3dPoint> pts;
        std::vector<const ON_Curve*> curves;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) curves.push_back(c);
            else if (const auto* pt = ON_Point::Cast(o->geometry.get())) pts.push_back(pt->point);
            else if (const auto* pc = ON_PointCloud::Cast(o->geometry.get()))
                for (int k = 0; k < pc->m_P.Count(); ++k) pts.push_back(pc->m_P[k]);
        }
        const double cell = rememberedResolution();
        if (!curves.empty()) {
            // Points along the contours about a cell apart (fewer on very long ones).
            double total = 0;
            for (const ON_Curve* c : curves) total += curveLength(*c);
            const double spacing = std::max(cell, total / 100000.0);
            const auto s = curveSamples(curves, spacing);
            pts.insert(pts.end(), s.begin(), s.end());
        }
        std::string why;
        const auto t = terrainFromSamples(pts, cell, &why);
        if (!t) return cont(prompt(), why);
        if (!addTerrain(ctx.doc, *t)) return cancelled("The terrain could not be made.");
        return done(std::string("Terrain made from ") + (m_contours ? std::to_string(curves.size()) + (curves.size() == 1 ? " contour: " : " contours: ")
                                                                     : std::to_string(pts.size()) + (pts.size() == 1 ? " point: " : " points: ")) +
                    sizeText(ctx.doc, *t) + ".");
    }
};

// ---------------------------------------------------------------- TerrainSculpt, TerrainPaint

struct PaintChoice {
    int colour = 0;  // index into terrainPaintColours(); its size: Custom
    ON_Color custom = ON_Color(200, 90, 60);
};

BrushSettings& rememberedBrush()
{
    static BrushSettings s = [] {
        BrushSettings b;
        b.radius = 0;  // auto: worked out from the first terrain brushed
        return b;
    }();
    return s;
}
PaintChoice& rememberedPaint()
{
    static PaintChoice p;
    return p;
}
double& rememberedPaintSize()
{
    static double r = 0;
    return r;
}

// The brush's working mesh, made here (terrainMesh / updateTerrainMesh) so known to be sound: Document::replace checks
// the geometry it is given, and ON_Mesh's full check takes about 25 ms for half a million cells, longer than the rest of
// a move. The document keeps a plain ON_Mesh copy.
struct BrushMesh : ON_Mesh {
    bool IsValid(ON_TextLog* = nullptr) const override
    {
        return m_V.Count() >= 4 && m_F.Count() > 0 && m_N.Count() == m_V.Count();
    }
};

class TerrainBrushCommand : public Command {
public:
    explicit TerrainBrushCommand(bool paint) : m_paint(paint) {}
    const char* name() const override { return m_paint ? "TerrainPaint" : "TerrainSculpt"; }
    bool recordsUndo() const override { return false; }  // one undo step per drag, made here
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        const auto ids = selectedTerrains(ctx.doc);
        if (ids.size() == 1) return take(ctx, ids[0]);
        if (ids.size() > 1) ctx.doc.clearSelection();
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || (in.kind == Input::Kind::Enter && m_asking.empty() && m_id)) {
            if (!m_asking.empty() && in.kind == Input::Kind::Escape) return m_asking.clear(), cont(prompt());
            finishDrag(ctx);
            return m_id ? done(m_strokes ? std::to_string(m_strokes) + (m_strokes == 1 ? " stroke." : " strokes.") : std::string())
                        : cancelled();
        }
        if (!m_asking.empty()) return answer(in);
        if (!m_id) {
            if (in.kind == Input::Kind::Text) return option(in.text) ? cont(prompt()) : cont(prompt(), "Unknown input: \"" + in.text + "\"");
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            const auto ids = selectedTerrains(ctx.doc);
            if (ids.empty()) return cancelled("No terrain selected.");
            if (ids.size() > 1) return cont(prompt(), "Select one terrain.");
            return take(ctx, ids[0]);
        }
        if (in.kind == Input::Kind::Text) {
            if (option(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (in.kind == Input::Kind::Drag) return drag(ctx, in);
        if (in.kind == Input::Kind::Point) return cont(prompt(), "Press and drag on the terrain.");
        return cont(prompt());
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (!m_id || !m_asking.empty()) return pv;
        if (!m_down) reloadIfChanged(ctx.doc);
        if (!m_terrain) return pv;
        const auto at = place(ctx, cursor);
        const double r = radius();
        pv.readout = m_paint ? std::string(colourName()) + ", size " + lengthText(ctx.doc, r)
                             : std::string(terrainBrushName(brush().kind)) + ", size " + lengthText(ctx.doc, r) + ", strength " +
                                   num(brush().strength);
        if (!at) return pv;
        // The brush's circle lying on the ground (and its hard core for sculpting), a little above it.
        const double lift = 0.02 * r + 0.01 * std::min(m_terrain->dx, m_terrain->dy);
        auto ring = [&](double rr) {
            PreviewPolyline pl;
            for (int k = 0; k <= 64; ++k) {
                const double a = 2 * ON_PI * k / 64;
                const double x = at->x + rr * std::cos(a), y = at->y + rr * std::sin(a);
                pl.emplace_back(x, y, m_terrain->heightAt(x, y) + lift);
            }
            return pl;
        };
        pv.shapes.push_back(ring(r));
        if (!m_paint && brush().falloff > 0.05 && brush().falloff < 0.95) pv.guides.push_back(ring(r * (1 - brush().falloff)));
        pv.markers.push_back(*at);
        return pv;
    }

private:
    bool m_paint;
    ObjectId m_id = 0;
    mutable std::optional<Terrain> m_terrain;
    mutable const ON_Geometry* m_seen = nullptr;  // the object's geometry m_terrain was read from
    BrushMesh m_mesh;
    std::shared_ptr<const ON_Geometry> m_before;  // the object as it was when the drag began
    bool m_down = false;
    ON_2dPoint m_last;
    double m_target = 0;
    bool m_changed = false;  // the drag changed something
    int m_strokes = 0;
    std::string m_asking;

    BrushSettings& brush() const { return rememberedBrush(); }
    double radius() const { return m_paint ? rememberedPaintSize() : brush().radius; }
    void setRadius(double r) { (m_paint ? rememberedPaintSize() : brush().radius) = r; }
    const char* colourName() const
    {
        const auto& cs = terrainPaintColours();
        return rememberedPaint().colour < int(cs.size()) ? cs[size_t(rememberedPaint().colour)].name : "Custom";
    }
    ON_Color colour() const
    {
        const auto& cs = terrainPaintColours();
        return rememberedPaint().colour < int(cs.size()) ? cs[size_t(rememberedPaint().colour)].colour : rememberedPaint().custom;
    }

    void reloadIfChanged(const Document& doc) const
    {
        const Object* o = doc.find(m_id);
        if (!o || !o->geometry) {
            m_terrain.reset();
            m_seen = nullptr;
            return;
        }
        if (o->geometry.get() == m_seen && m_terrain) return;
        m_terrain = terrainOf(*o->geometry);
        m_seen = o->geometry.get();
    }

    Step take(CommandContext& ctx, ObjectId id)
    {
        m_id = id;
        ctx.doc.clearSelection();  // drawn plainly while it is brushed
        reloadIfChanged(ctx.doc);
        if (!m_terrain) return cancelled("That is not a terrain.");
        if (!(radius() > 0)) {
            const double cell = std::max(m_terrain->dx, m_terrain->dy);
            setRadius(std::max(4 * cell, 0.08 * std::min(m_terrain->width(), m_terrain->length())));
        }
        return cont(prompt());
    }

    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            if (m_asking == "Custom") p.text = "Colour as red,green,blue (0 to 255) <" + std::to_string(rememberedPaint().custom.Red()) + "," +
                                                   std::to_string(rememberedPaint().custom.Green()) + "," +
                                                   std::to_string(rememberedPaint().custom.Blue()) + ">";
            else p.text = m_asking + " <" + num(m_asking == "Size" ? radius() : m_asking == "Strength" ? brush().strength
                                                                            : m_asking == "Falloff"  ? brush().falloff
                                                                                                     : brush().level) + ">";
            return p;
        }
        if (!m_id) {
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            p.text = "Select the terrain to " + std::string(m_paint ? "paint" : "sculpt") + ". Press Enter when done";
            return p;
        }
        p.brushDrag = true;
        p.noSnap = true;
        if (m_paint) {
            p.text = "Drag on the terrain to paint (Shift wipes paint off; [ and ] change the size). Press Enter when done";
            p.options = {{"Color", colourName()}, {"Size", num(radius())}, {"Custom", ""}};
        } else {
            p.text = "Drag on the terrain to sculpt (Shift turns the brush round; [ and ] change the size). Press Enter when done";
            p.options = {{"Brush", terrainBrushName(brush().kind)}, {"Size", num(radius())}, {"Strength", num(brush().strength)},
                         {"Falloff", num(brush().falloff)}};
            if (brush().kind == TerrainBrush::Level) p.options.push_back({"Height", num(brush().level)});
        }
        return p;
    }

    bool option(const std::string& text)
    {
        const auto [name, value] = splitOption(text);
        if (isOption(name, "BrushSmaller") && name.size() > 5) return setRadius(radius() / 1.25), true;
        if (isOption(name, "BrushLarger") && name.size() > 5) return setRadius(radius() * 1.25), true;
        if (m_paint) {
            const auto& cs = terrainPaintColours();
            if (isOption(name, "Color") || isOption(name, "Colour")) {
                if (value.empty()) {
                    rememberedPaint().colour = (rememberedPaint().colour + 1) % int(cs.size() + 1);
                    return true;
                }
                return option(value);
            }
            for (size_t k = 0; k < cs.size(); ++k)
                if (isOption(name, cs[k].name) && name.size() >= 2) return rememberedPaint().colour = int(k), true;
            if (isOption(name, "Custom") && name.size() >= 2) {
                if (value.empty()) return m_asking = "Custom", true;
                return setNumber("Custom", value);
            }
        } else {
            if (isOption(name, "Brush")) {
                if (value.empty()) {
                    brush().kind = TerrainBrush((int(brush().kind) + 1) % 6);
                    return true;
                }
                const auto b = terrainBrushNamed(value);
                return b ? (brush().kind = *b, true) : false;
            }
            if (name.size() >= 2)
                if (const auto b = terrainBrushNamed(name); b && !isOption(name, "Strength") && !isOption(name, "Size"))
                    return brush().kind = *b, true;
            for (const char* o : {"Strength", "Falloff", "Height"})
                if (isOption(name, o) && name.size() >= 2) {
                    if (value.empty()) return m_asking = o, true;
                    return setNumber(o, value);
                }
        }
        if (isOption(name, "Size") && name.size() >= 2) {
            if (value.empty()) return m_asking = "Size", true;
            return setNumber("Size", value);
        }
        return false;
    }
    bool setNumber(const std::string& which, const std::string& text)
    {
        if (which == "Custom") {
            int r = 0, g = 0, b = 0;
            if (std::sscanf(text.c_str(), "%d,%d,%d", &r, &g, &b) != 3 || std::min({r, g, b}) < 0 || std::max({r, g, b}) > 255) return false;
            rememberedPaint().custom = ON_Color(r, g, b);
            rememberedPaint().colour = int(terrainPaintColours().size());
            return true;
        }
        const auto v = parseNumber(text);
        if (!v) return false;
        if (which == "Size") {
            if (*v <= 0) return false;
            setRadius(*v);
        } else if (which == "Strength" || which == "Falloff") {
            if (*v < 0 || *v > 1) return false;
            (which == "Strength" ? brush().strength : brush().falloff) = *v;
        } else {
            brush().level = *v;
        }
        return true;
    }
    Step answer(const Input& in)
    {
        const std::string which = m_asking;
        if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
        if (in.kind != Input::Kind::Text || !setNumber(which, in.text)) {
            const char* why = which == "Custom"    ? "Type three numbers from 0 to 255: red,green,blue."
                              : which == "Size"    ? "The size is a radius more than 0."
                              : which == "Height"  ? "The height is a number."
                                                   : "Type a number from 0 to 1.";
            return cont(prompt(), why);
        }
        m_asking.clear();
        return cont(prompt());
    }

    // Where the brush is: the mouse ray's hit on the ground, else (typed or tested) the point's place seen from above.
    std::optional<ON_3dPoint> place(const CommandContext& ctx, const ON_3dPoint& p) const
    {
        if (!m_terrain) return std::nullopt;
        if (ctx.cursorRay) return m_terrain->hit(*ctx.cursorRay);
        if (p.IsValid() && m_terrain->contains(p.x, p.y)) return ON_3dPoint(p.x, p.y, m_terrain->heightAt(p.x, p.y));
        return std::nullopt;
    }

    Step drag(CommandContext& ctx, const Input& in)
    {
        if (in.part == 2) {
            finishDrag(ctx);
            return cont(prompt());
        }
        if (!m_down) reloadIfChanged(ctx.doc);
        if (!m_terrain) return cancelled("The terrain is gone.");
        const auto at = place(ctx, in.point);
        if (!at) return cont(prompt(), in.part == 0 ? "Press on the terrain." : std::string());
        const bool reverse = (ctx.held() & CommandContext::HeldShift) != 0;
        const ON_2dPoint here(at->x, at->y);
        TerrainRange changed;
        if (!m_down) {  // the drag begins here (pressed, or come onto the terrain while held)
            const Object* o = ctx.doc.find(m_id);
            if (!o) return cancelled("The terrain is gone.");
            m_before = o->geometry;
            static_cast<ON_Mesh&>(m_mesh) = terrainMesh(*m_terrain);
            m_down = true;
            m_changed = false;
            m_target = at->z;
            changed = dab(here, here, reverse, true);
        } else {
            changed = dab(m_last, here, reverse, false);
        }
        m_last = here;
        if (!changed.empty()) {
            m_changed = true;
            updateTerrainMesh(m_mesh, *m_terrain, m_paint ? TerrainRange{} : changed);
            ctx.doc.replace(m_id, m_mesh);  // no undo step open: not recorded (see finishDrag)
            m_seen = ctx.doc.find(m_id) ? ctx.doc.find(m_id)->geometry.get() : nullptr;
        }
        return cont(prompt());
    }
    TerrainRange dab(const ON_2dPoint& from, const ON_2dPoint& to, bool reverse, bool first)
    {
        Terrain& t = *m_terrain;
        if (m_paint) {
            const std::uint8_t index = reverse ? 0 : t.colourIndex(colour());
            return first ? paintDab(t, to.x, to.y, radius(), index) : paintStroke(t, from, to, radius(), index);
        }
        return first ? sculptDab(t, brush(), to.x, to.y, m_target, reverse) : sculptStroke(t, brush(), from, to, m_target, reverse);
    }
    // The drag's result as one undo step: the object put back as it was (not recorded), then changed in a step.
    void finishDrag(CommandContext& ctx)
    {
        if (!m_down) return;
        m_down = false;
        Document& d = ctx.doc;
        if (!m_changed) return;
        if (m_before) d.replace(m_id, *m_before);
        d.beginUndo(name());
        d.replace(m_id, m_mesh);
        d.endUndo();
        m_before.reset();
        m_seen = d.find(m_id) ? d.find(m_id)->geometry.get() : nullptr;
        ++m_strokes;
    }
};

// ---------------------------------------------------------------- TerrainFlatten

FlattenSettings& rememberedFlatten()
{
    static FlattenSettings s;
    return s;
}

class TerrainFlattenCommand : public Command {
public:
    const char* name() const override { return "TerrainFlatten"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::istringstream words(args);
        for (std::string w; words >> w;) option(w);
        const auto ids = selectedTerrains(ctx.doc);
        if (ids.size() == 1) {
            m_id = ids[0];
            // A curve picked with it: flattened at once.
            const auto curves = selectedOfKind(ctx.doc, SelectCurves);
            if (curves.size() == 1) return apply(ctx, curves[0]);
            ctx.doc.clearSelection();
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (!m_asking.empty()) return m_asking.clear(), cont(prompt());
            return cancelled();
        }
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
            if (in.kind != Input::Kind::Text || !setNumber(m_asking, in.text))
                return cont(prompt(), m_asking == "Slope" ? "The slope is an angle between 0 and 90 degrees." : "Type a number 0 or more.");
            m_asking.clear();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            if (option(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        }
        if (!m_id) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            const auto ids = selectedTerrains(ctx.doc);
            if (ids.empty()) return cancelled("No terrain selected.");
            if (ids.size() > 1) return cont(prompt(), "Select one terrain.");
            m_id = ids[0];
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Curve) {
            if (!in.object) return cont(prompt(), "No curve there.");
            return apply(ctx, in.object);
        }
        if (in.kind == Input::Kind::Enter) return cancelled();
        return cont(prompt());
    }

private:
    ObjectId m_id = 0;
    std::string m_asking;

    Prompt prompt() const
    {
        Prompt p;
        const FlattenSettings& s = rememberedFlatten();
        if (!m_asking.empty()) {
            p.text = m_asking + " <" + num(m_asking == "Slope" ? s.slope : m_asking == "Blend" ? s.blend : s.width) + ">";
            return p;
        }
        if (!m_id) {
            p.selectObjects = true;
            p.selectKinds = SelectMeshes;
            p.text = "Select the terrain to flatten. Press Enter when done";
            return p;
        }
        p.pickCurve = true;
        p.text = s.width > 0 ? "Select the curve the road follows (it is Width wide, at the curve's height)"
                             : "Select a closed curve: the ground inside goes to the curve's height";
        p.options = {{"Transition", s.bySlope ? "Slope" : "Blend"},
                     {s.bySlope ? "Slope" : "Blend", num(s.bySlope ? s.slope : s.blend)},
                     {"Width", num(s.width)}};
        return p;
    }
    bool option(const std::string& text)
    {
        FlattenSettings& s = rememberedFlatten();
        const auto [name, value] = splitOption(text);
        if (isOption(name, "Transition")) {
            if (value.empty()) s.bySlope = !s.bySlope;
            else if (isOption(value, "Slope")) s.bySlope = true;
            else if (isOption(value, "Blend")) s.bySlope = false;
            else return false;
            return true;
        }
        for (const char* o : {"Slope", "Blend", "Width"})
            if (isOption(name, o)) {
                if (value.empty()) return m_asking = o, true;
                return setNumber(o, value);
            }
        return false;
    }
    bool setNumber(const std::string& which, const std::string& text)
    {
        FlattenSettings& s = rememberedFlatten();
        const auto v = parseNumber(text);
        if (!v) return false;
        if (which == "Slope") {
            if (*v <= 0 || *v >= 90) return false;
            s.slope = *v, s.bySlope = true;
        } else if (which == "Blend") {
            if (*v < 0) return false;
            s.blend = *v, s.bySlope = false;
        } else {
            if (*v < 0) return false;
            s.width = *v;
        }
        return true;
    }
    Step apply(CommandContext& ctx, ObjectId curveId)
    {
        const Object* t = ctx.doc.find(m_id);
        const Object* c = ctx.doc.find(curveId);
        const auto* curve = c ? ON_Curve::Cast(c->geometry.get()) : nullptr;
        if (!curve) return cont(prompt(), "That is not a curve.");
        auto terrain = t && t->geometry ? terrainOf(*t->geometry) : std::nullopt;
        if (!terrain) return cancelled("The terrain is gone.");
        std::string why;
        const auto changed = flattenToCurve(*terrain, *curve, rememberedFlatten(), &why);
        if (!changed) return cont(prompt(), why);
        ON_Mesh m = terrainMesh(*terrain);
        if (!ctx.doc.replace(m_id, m)) return cancelled("The terrain could not be changed.");
        ctx.doc.clearSelection();
        const FlattenSettings& s = rememberedFlatten();
        return done(std::string("Terrain flattened ") + (s.width > 0 ? "along the road" : "inside the curve") + ", " +
                    (s.bySlope ? "meeting the ground at " + num(s.slope) + " degrees." : "eased back over " + lengthText(ctx.doc, s.blend) + "."));
    }
};

// ---------------------------------------------------------------- TerrainToMesh

class TerrainToMeshCommand : public Command {
public:
    const char* name() const override { return "TerrainToMesh"; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!selectedTerrains(ctx.doc).empty()) return run(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) return run(ctx);
        return cont(prompt());
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.selectObjects = true;
        p.selectKinds = SelectMeshes;
        p.text = "Select terrains to make plain meshes. Press Enter when done";
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const auto ids = selectedTerrains(ctx.doc);
        if (ids.empty()) return cancelled("No terrain selected.");
        for (ObjectId id : ids) {
            const Object* o = ctx.doc.find(id);
            const auto* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
            if (m) ctx.doc.replace(id, plainTerrainMesh(*m));
        }
        return done(std::to_string(ids.size()) + (ids.size() == 1 ? " terrain is" : " terrains are") +
                    " now a plain mesh (its paint is display only and is left behind).");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Terrain", dn::TerrainCommand())
DN_COMMAND("TerrainFromHeightmap", dn::TerrainFromHeightmapCommand())
DN_COMMAND("TerrainFromContours", dn::TerrainFromSamplesCommand(true))
DN_COMMAND("TerrainFromPoints", dn::TerrainFromSamplesCommand(false))
DN_COMMAND("TerrainSculpt", dn::TerrainBrushCommand(false))
DN_COMMAND("TerrainPaint", dn::TerrainBrushCommand(true))
DN_COMMAND("TerrainFlatten", dn::TerrainFlattenCommand())
DN_COMMAND("TerrainToMesh", dn::TerrainToMeshCommand())
