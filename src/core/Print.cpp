// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Print (docs/commands/files_print.md): sheets of lines, words and pictures, and the PDF they are written to.
#include "core/Print.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "core/Annotation.h"
#include "core/AnnotationStyles.h"
#include "core/Blocks.h"
#include "core/Dimension.h"
#include "core/DrawOrder.h"
#include "core/Layouts.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "zlib/zlib.h"

namespace dn {

namespace {

double mmPerUnit(ON::LengthUnitSystem u)
{
    const double s = ON::UnitScale(u, ON::LengthUnitSystem::Millimeters);
    return s > 0 ? s : 1.0;
}

// Restores the document's drawing space when it goes.
struct SpaceScope {
    const Document& doc;
    SpaceScope(const Document& d, std::optional<Document::Space> s) : doc(d) { doc.setDrawingSpace(s); }
    ~SpaceScope() { doc.setDrawingSpace(std::nullopt); }
};

// ---- clipping a polyline to a rectangle (Liang-Barsky on each segment); the runs that are inside.
std::vector<std::vector<ON_2dPoint>> clipRuns(const std::vector<ON_2dPoint>& pts, const ON_BoundingBox& r)
{
    std::vector<std::vector<ON_2dPoint>> out;
    std::vector<ON_2dPoint> run;
    auto flush = [&] {
        if (run.size() >= 2) out.push_back(run);
        run.clear();
    };
    auto near = [](const ON_2dPoint& a, const ON_2dPoint& b) { return std::abs(a.x - b.x) < 1e-9 && std::abs(a.y - b.y) < 1e-9; };
    for (size_t i = 1; i < pts.size(); ++i) {
        const ON_2dPoint a = pts[i - 1], b = pts[i];
        if (!a.IsValid() || !b.IsValid()) {
            flush();
            continue;
        }
        double t0 = 0, t1 = 1;
        const double dx = b.x - a.x, dy = b.y - a.y;
        const double p[4] = {-dx, dx, -dy, dy};
        const double q[4] = {a.x - r.m_min.x, r.m_max.x - a.x, a.y - r.m_min.y, r.m_max.y - a.y};
        bool inside = true;
        for (int k = 0; k < 4 && inside; ++k) {
            if (p[k] == 0) {
                if (q[k] < 0) inside = false;
            } else {
                const double t = q[k] / p[k];
                if (p[k] < 0) t0 = std::max(t0, t);
                else t1 = std::min(t1, t);
                if (t0 > t1) inside = false;
            }
        }
        if (!inside) {
            flush();
            continue;
        }
        const ON_2dPoint c(a.x + t0 * dx, a.y + t0 * dy), d(a.x + t1 * dx, a.y + t1 * dy);
        if (run.empty() || !near(run.back(), c)) {
            flush();
            run.push_back(c);
        }
        run.push_back(d);
        if (t1 < 1) flush();
    }
    flush();
    return out;
}

bool insideRect(const ON_2dPoint& p, const ON_BoundingBox& r)
{
    return p.IsValid() && p.x >= r.m_min.x - 1e-9 && p.x <= r.m_max.x + 1e-9 && p.y >= r.m_min.y - 1e-9 && p.y <= r.m_max.y + 1e-9;
}

// ---- what hides what in a shaded view: the faces of the shown objects, binned by where they land on the sheet.
class Occluders {
public:
    Occluders(const ON_Viewport& vp, const ON_BoundingBox& rect) : m_vp(vp), m_rect(rect)
    {
        m_perspective = vp.IsPerspectiveProjection();
        m_eye = vp.CameraLocation();
        m_toEye = vp.CameraZ();
        m_toEye.Unitize();
    }
    void add(const DisplayMesh& m, const ON_Xform* xf)
    {
        const size_t base = m_v.size();
        for (ON_3dPoint p : m.vertices) {
            if (xf) p.Transform(*xf);
            m_v.push_back(p);
            m_box.Set(p, true);
        }
        for (const auto& f : m.faces) {
            m_t.push_back({int(base) + f[0], int(base) + f[1], int(base) + f[2]});
            if (f[2] != f[3]) m_t.push_back({int(base) + f[0], int(base) + f[2], int(base) + f[3]});
        }
    }
    void build()
    {
        m_eps = std::max(2e-3 * (m_box.IsValid() ? m_box.Diagonal().Length() : 1.0), 1e-9);
        m_cells.assign(size_t(kGrid * kGrid), {});
        std::vector<ON_2dPoint> at(m_v.size());
        for (size_t i = 0; i < m_v.size(); ++i) at[i] = printProject(m_vp, m_rect, m_v[i]);
        for (int i = 0; i < int(m_t.size()); ++i) {
            const auto& t = m_t[size_t(i)];
            double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
            bool ok = true;
            for (int c : t) {
                const ON_2dPoint p = at[size_t(c)];
                if (!p.IsValid()) ok = false;
                x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
            }
            if (!ok) {  // partly behind the eye: in every cell
                for (auto& cell : m_cells) cell.push_back(i);
                continue;
            }
            const auto [c0, r0] = cell(x0, y0);
            const auto [c1, r1] = cell(x1, y1);
            for (int r = r0; r <= r1; ++r)
                for (int c = c0; c <= c1; ++c) m_cells[size_t(r * kGrid + c)].push_back(i);
        }
    }
    bool empty() const { return m_t.empty(); }
    // Whether a face lies between the point and the eye.
    bool hidden(const ON_3dPoint& p, const ON_2dPoint& onSheet) const
    {
        if (m_t.empty() || !onSheet.IsValid()) return false;
        ON_3dVector dir = m_perspective ? ON_3dVector(m_eye - p) : m_toEye;
        double tMax = 1e300;
        if (m_perspective) {
            tMax = dir.Length();
            if (!(tMax > 0)) return false;
            dir = dir / tMax;
        }
        const auto [c, r] = cell(onSheet.x, onSheet.y);
        for (int i : m_cells[size_t(r * kGrid + c)]) {
            const auto& t = m_t[size_t(i)];
            const double h = hit(p, dir, m_v[size_t(t[0])], m_v[size_t(t[1])], m_v[size_t(t[2])]);
            if (h > m_eps && h < tMax - m_eps) return true;
        }
        return false;
    }

private:
    static constexpr int kGrid = 64;
    std::pair<int, int> cell(double x, double y) const
    {
        const double w = std::max(m_rect.m_max.x - m_rect.m_min.x, 1e-9), h = std::max(m_rect.m_max.y - m_rect.m_min.y, 1e-9);
        const int c = std::clamp(int((x - m_rect.m_min.x) / w * kGrid), 0, kGrid - 1);
        const int r = std::clamp(int((y - m_rect.m_min.y) / h * kGrid), 0, kGrid - 1);
        return {c, r};
    }
    // Möller-Trumbore: the distance along the ray to the triangle, or -1.
    static double hit(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
    {
        const ON_3dVector e1 = b - a, e2 = c - a;
        const ON_3dVector pv = ON_CrossProduct(d, e2);
        const double det = e1 * pv;
        if (std::abs(det) < 1e-18) return -1;
        const double inv = 1.0 / det;
        const ON_3dVector tv = o - a;
        const double u = (tv * pv) * inv;
        if (u < -1e-9 || u > 1 + 1e-9) return -1;
        const ON_3dVector qv = ON_CrossProduct(tv, e1);
        const double v = (d * qv) * inv;
        if (v < -1e-9 || u + v > 1 + 1e-9) return -1;
        return (e2 * qv) * inv;
    }
    ON_Viewport m_vp;
    ON_BoundingBox m_rect;
    bool m_perspective = false;
    ON_3dPoint m_eye;
    ON_3dVector m_toEye;
    std::vector<ON_3dPoint> m_v;
    std::vector<std::array<int, 3>> m_t;
    ON_BoundingBox m_box;
    double m_eps = 1e-6;
    std::vector<std::vector<int>> m_cells;
};

// The model polylines an object prints as (its wireframe; in a shaded view its edges and outline, as the screen draws
// them), with the colour a block's piece brings.
struct Piece {
    std::vector<ON_3dPoint> pts;
};
std::vector<Piece> modelPieces(const Document& doc, const Object& o, bool shaded)
{
    std::vector<Piece> out;
    auto addWire = [&](const std::shared_ptr<const ON_Geometry>& g, const ON_Xform* xf) {
        if (const auto* pt = ON_Point::Cast(g.get())) {
            ON_3dPoint p = pt->point;
            if (xf) p.Transform(*xf);
            out.push_back({{p}});
            return;
        }
        const bool meshLike = ON_Mesh::Cast(g.get()) || ON_SubD::Cast(g.get());
        if (meshLike || xf) {
            const auto wire = shaded ? cachedOutline(g) : cachedWire(g);
            if (!wire) return;
            for (const auto& w : *wire) {
                Piece p{w.pts};
                if (!w.exact && !w.mids.empty()) {  // the halfway points too: curves print smoother
                    p.pts.clear();
                    for (size_t i = 0; i < w.pts.size(); ++i) {
                        p.pts.push_back(w.pts[i]);
                        if (i < w.mids.size() && i + 1 < w.pts.size()) p.pts.push_back(w.mids[i]);
                    }
                }
                if (xf)
                    for (ON_3dPoint& q : p.pts) q.Transform(*xf);
                out.push_back(std::move(p));
            }
            return;
        }
        if (shaded) {
            if (const auto wire = cachedOutline(g))
                for (const auto& w : *wire) out.push_back({w.pts});
            return;
        }
        for (auto& pts : wireframe(*g)) out.push_back({std::move(pts)});
    };
    if (ON_InstanceRef::Cast(o.geometry.get())) {
        for (const BlockPiece& bp : blockPieces(doc, o)) addWire(bp.geometry, &bp.xf);
        return out;
    }
    addWire(o.geometry, nullptr);
    return out;
}

// The words of a text, leader or dimension, and its lines and arrows, laid on the sheet through `project`.
void addAnnotation(PrintSheet& sheet, const Document& doc, const ON_Annotation& a, const PrintPen& pen,
                   const std::function<ON_2dPoint(const ON_3dPoint&)>& project, const ON_BoundingBox& rect)
{
    DimDrawing dr = anyDimensionDrawing(a, doc.effectiveDimStyle(a), doc.modelSpaceAnnotationScaling());
    dr.text = expandTextFields(doc, dr.text);
    for (const auto& line : dr.lines) {
        std::vector<ON_2dPoint> pts;
        for (const ON_3dPoint& p : line) pts.push_back(project(p));
        for (auto& run : clipRuns(pts, rect)) sheet.paths.push_back({std::move(run), pen.color, pen.width, false, false});
    }
    for (const auto& tri : dr.arrows) {
        std::vector<ON_2dPoint> pts;
        bool in = true;
        for (const ON_3dPoint& p : tri) {
            pts.push_back(project(p));
            in = in && insideRect(pts.back(), rect);
        }
        if (in) sheet.paths.push_back({std::move(pts), pen.color, pen.width, true, true});
    }
    if (dr.text.empty() || !(dr.textHeight > 0)) return;
    std::vector<std::string> lines;
    {
        std::stringstream ss(dr.text);
        std::string l;
        while (std::getline(ss, l)) lines.push_back(l);
    }
    ON_3dVector X = dr.textX, Y = dr.textY;
    if (!X.Unitize() || !Y.Unitize()) return;
    // A dimension's number reads from left to right on the paper.
    {
        const ON_2dPoint a0 = project(dr.textCenter), a1 = project(dr.textCenter + X);
        if (!dr.keepAsWritten && a0.IsValid() && a1.IsValid() && a1.x < a0.x - 1e-9) X = -X, Y = -Y;
    }
    const double h = dr.textHeight, step = 1.6 * h;
    const double block = dr.blockHeight > 0 ? dr.blockHeight : h + step * double(lines.size() - 1);
    const ON_3dPoint top = dr.textCenter + Y * (0.5 * block);
    for (size_t k = 0; k < lines.size(); ++k) {
        if (lines[k].empty()) continue;
        const double w = roughTextWidth(lines[k]) * h;
        const double dx = dr.textAlign < 0 ? 0 : dr.textAlign > 0 ? -w : -0.5 * w;
        const ON_3dPoint base = top - Y * (h + step * double(k)) + X * dx;
        const ON_2dPoint p0 = project(base), p1 = project(base + X);
        if (!insideRect(p0, rect) || !p1.IsValid()) continue;
        const double s = std::hypot(p1.x - p0.x, p1.y - p0.y);  // sheet mm per model unit along the line
        if (!(s > 0)) continue;
        sheet.texts.push_back({lines[k], p0, h * s, std::atan2(p1.y - p0.y, p1.x - p0.x), pen.color});
    }
}

void addPolylines(PrintSheet& sheet, const std::vector<std::vector<ON_2dPoint>>& runs, const PrintPen& pen, const ON_BoundingBox& rect)
{
    for (const auto& r : runs) {
        if (r.size() == 1) {  // a point: a small dot
            if (!insideRect(r[0], rect)) continue;
            const double d = std::max(0.35, pen.width);
            std::vector<ON_2dPoint> c;
            for (int k = 0; k < 12; ++k) c.emplace_back(r[0].x + d * std::cos(k * ON_PI / 6), r[0].y + d * std::sin(k * ON_PI / 6));
            sheet.paths.push_back({std::move(c), pen.color, pen.width, true, true});
            continue;
        }
        for (auto& run : clipRuns(r, rect)) sheet.paths.push_back({std::move(run), pen.color, pen.width, false, false});
    }
}

// The objects of the drawing space through `project` (a page's 1:1, a view's through its viewport), cut to `rect`;
// a shaded view's lines cut where `occ` hides them.
void addObjects(PrintSheet& sheet, const Document& doc, const std::function<ON_2dPoint(const ON_3dPoint&)>& project,
                const ON_BoundingBox& rect, const PrintOptions& o, bool shaded, const Occluders* occ, bool pageObjects)
{
    for (const Object& ob : inDrawOrder(doc)) {
        if (!ob.geometry || !doc.isVisible(ob)) continue;
        if (ON_UuidIsNil(ob.space) == pageObjects) continue;
        const ON_Geometry* g = ob.geometry.get();
        if (const ON_DetailView* d = asDetail(g)) {  // its border
            const PrintPen pen = printPen(doc, ob, o.colors);
            if (!pen.print) continue;
            const ON_BoundingBox r = detailRect(*d);
            std::vector<ON_2dPoint> pts{project(r.m_min), project(ON_3dPoint(r.m_max.x, r.m_min.y, 0)), project(r.m_max),
                                        project(ON_3dPoint(r.m_min.x, r.m_max.y, 0)), project(r.m_min)};
            addPolylines(sheet, {pts}, pen, rect);
            continue;
        }
        if (ON_PointCloud::Cast(g) || ON_ClippingPlaneSurface::Cast(g)) continue;
        const PrintPen pen = printPen(doc, ob, o.colors);
        if (!pen.print) continue;
        if (const auto* dot = ON_TextDot::Cast(g)) {
            const ON_2dPoint p = project(dot->CenterPoint());
            if (insideRect(p, rect)) sheet.texts.push_back({annotationText(*g), p, 2.0, 0, pen.color});
            continue;
        }
        if (const auto* a = ON_Annotation::Cast(g)) {
            addAnnotation(sheet, doc, *a, pen, project, rect);
            continue;
        }
        std::vector<std::vector<ON_2dPoint>> runs;
        for (const Piece& piece : modelPieces(doc, ob, shaded)) {
            std::vector<ON_2dPoint> run;
            auto flush = [&] {  // a line's visible bits: a lone point (where a hidden part starts) is no dot
                if (run.size() >= 2) runs.push_back(std::move(run));
                run.clear();
            };
            if (piece.pts.size() == 1) {
                const ON_2dPoint p = project(piece.pts[0]);
                if (p.IsValid() && !(occ && occ->hidden(piece.pts[0], p))) runs.push_back({p});
                continue;
            }
            for (size_t i = 0; i < piece.pts.size(); ++i) {
                const ON_3dPoint& a = piece.pts[i];
                if (i == 0) {
                    const ON_2dPoint s = project(a);
                    if (s.IsValid() && !(occ && occ->hidden(a, s))) run.push_back(s);
                    continue;
                }
                const ON_3dPoint& prev = piece.pts[i - 1];
                // Short steps where a surface may hide part of it (about half a millimetre on the sheet).
                int steps = 1;
                if (occ) {
                    const ON_2dPoint s0 = project(prev), s1 = project(a);
                    if (s0.IsValid() && s1.IsValid()) steps = std::clamp(int(std::hypot(s1.x - s0.x, s1.y - s0.y) / 0.5) + 1, 1, 200);
                }
                for (int k = 1; k <= steps; ++k) {
                    const ON_3dPoint q = prev + (double(k) / steps) * (a - prev);
                    const ON_2dPoint s = project(q);
                    if (s.IsValid() && !(occ && occ->hidden(q, s))) run.push_back(s);
                    else flush();
                }
            }
            flush();
        }
        addPolylines(sheet, runs, pen, rect);
    }
}

}  // namespace

// ---------------------------------------------------------------- pens

PrintPen printPen(const Document& doc, const Object& o, PrintColors colors)
{
    PrintPen pen;
    const Layer* layer = o.layer >= 0 && o.layer < int(doc.layers().size()) ? &doc.layers()[size_t(o.layer)] : nullptr;
    double w = o.printWidth != 0 ? o.printWidth : layer ? layer->printWidth : 0;
    if (w < 0) pen.print = false;
    pen.width = std::max(w > 0 ? w : kDefaultPrintWidth, kThinnestPrintWidth);
    switch (colors) {
    case PrintColors::Black: pen.color = ON_Color::Black; break;
    case PrintColors::Display: pen.color = doc.displayColor(o); break;
    case PrintColors::PrintColor:
        pen.color = o.printColor != ON_Color::UnsetColor                  ? o.printColor
                    : layer && layer->printColor != ON_Color::UnsetColor ? layer->printColor
                                                                          : doc.displayColor(o);
        break;
    }
    return pen;
}

double printDisplayPixels(double widthMm, double pixelsPerMm, double scale)
{
    if (!(pixelsPerMm > 0)) pixelsPerMm = 96 / 25.4;
    return std::max(1.0, std::max(widthMm, kThinnestPrintWidth) * pixelsPerMm * std::max(scale, 0.0));
}

PrintDisplayState& printDisplay()
{
    static PrintDisplayState s;
    return s;
}

bool shadedMode(const std::string& m)
{
    return m == "Shaded" || m == "Rendered" || m == "Ghosted" || m == "XRay" || m == "Technical" || m == "Artistic" ||
           m == "Arctic" || m == "Monochrome" || m == "Raytraced";
}

// ---------------------------------------------------------------- views

ON_Viewport fittedViewport(const PrintViewSpec& v, ON::LengthUnitSystem units)
{
    ON_Viewport vp = v.vp;
    double l = 0, r = 0, b = 0, t = 0, n = 0, f = 0;
    vp.GetFrustum(&l, &r, &b, &t, &n, &f);
    const double w = std::max(v.rect.m_max.x - v.rect.m_min.x, 1e-6), h = std::max(v.rect.m_max.y - v.rect.m_min.y, 1e-6);
    const double cx = 0.5 * (l + r), cy = 0.5 * (b + t);
    double hw = 0.5 * (r - l), hh = 0.5 * (t - b);
    if (vp.IsParallelProjection() && v.modelPerPaper > 0) {
        const double perMm = v.modelPerPaper / mmPerUnit(units);  // model units per sheet mm
        hw = 0.5 * w * perMm;
        hh = 0.5 * h * perMm;
    } else if (hw / std::max(hh, 1e-300) < w / h) {
        hw = hh * w / h;  // widened, never cropped
    } else {
        hh = hw * h / w;
    }
    vp.SetFrustumLeftRightSymmetry(false);
    vp.SetFrustumTopBottomSymmetry(false);
    vp.SetFrustum(cx - hw, cx + hw, cy - hh, cy + hh, n, f);
    vp.SetScreenPort(0, int(std::lround(w * 10)), int(std::lround(h * 10)), 0);
    return vp;
}

ON_2dPoint printProject(const ON_Viewport& vp, const ON_BoundingBox& rect, const ON_3dPoint& p)
{
    ON_Xform toCamera, toClip;
    if (!vp.GetXform(ON::coordinate_system::world_cs, ON::coordinate_system::camera_cs, toCamera) ||
        !vp.GetXform(ON::coordinate_system::world_cs, ON::coordinate_system::clip_cs, toClip))
        return ON_2dPoint::UnsetPoint;
    if (vp.IsPerspectiveProjection()) {
        const ON_3dPoint c = toCamera * p;
        if (!(c.z < -1e-12)) return ON_2dPoint::UnsetPoint;  // at or behind the eye
    }
    const ON_3dPoint q = toClip * p;
    if (!std::isfinite(q.x) || !std::isfinite(q.y)) return ON_2dPoint::UnsetPoint;
    return ON_2dPoint(rect.m_min.x + 0.5 * (q.x + 1) * (rect.m_max.x - rect.m_min.x), rect.m_min.y + 0.5 * (q.y + 1) * (rect.m_max.y - rect.m_min.y));
}

void addView(PrintSheet& sheet, const Document& doc, const PrintViewSpec& v, const PrintOptions& o, const ShadedPicture& picture)
{
    const ON_Viewport vp = fittedViewport(v, doc.units());
    // Transforms made once (printProject makes them each time).
    ON_Xform toCamera, toClip;
    vp.GetXform(ON::coordinate_system::world_cs, ON::coordinate_system::camera_cs, toCamera);
    vp.GetXform(ON::coordinate_system::world_cs, ON::coordinate_system::clip_cs, toClip);
    const bool persp = vp.IsPerspectiveProjection();
    const ON_BoundingBox rect = v.rect;
    auto project = [&](const ON_3dPoint& p) -> ON_2dPoint {
        if (persp && !((toCamera * p).z < -1e-12)) return ON_2dPoint::UnsetPoint;
        const ON_3dPoint q = toClip * p;
        if (!std::isfinite(q.x) || !std::isfinite(q.y)) return ON_2dPoint::UnsetPoint;
        return ON_2dPoint(rect.m_min.x + 0.5 * (q.x + 1) * (rect.m_max.x - rect.m_min.x), rect.m_min.y + 0.5 * (q.y + 1) * (rect.m_max.y - rect.m_min.y));
    };
    SpaceScope scope(doc, v.space ? *v.space : Document::Space{});
    const bool shaded = shadedMode(v.displayMode);
    std::optional<Occluders> occ;
    if (shaded) {
        // The picture: at the dots per inch asked, no more than 10000 pixels a side.
        const double w = rect.m_max.x - rect.m_min.x, h = rect.m_max.y - rect.m_min.y;
        double dpi = std::max(o.dpi, 30);
        dpi = std::min(dpi, 10000 * 25.4 / std::max(w, h));
        const int pw = std::max(1, int(std::lround(w / 25.4 * dpi))), ph = std::max(1, int(std::lround(h / 25.4 * dpi)));
        PrintImage img;
        if (picture && picture(vp, v.displayMode, pw, ph, img.rgb) && img.rgb.size() == size_t(pw) * size_t(ph) * 3) {
            img.rect = rect;
            img.width = pw;
            img.height = ph;
            sheet.images.push_back(std::move(img));
        }
        doc.setDrawingSpace(v.space ? *v.space : Document::Space{});  // drawing the picture may have changed it
        // Lines behind a face are hidden (not in X-ray or ghosted modes, which show them through).
        if (v.displayMode != "XRay" && v.displayMode != "Ghosted") {
            occ.emplace(vp, rect);
            for (const Object& ob : doc.objects()) {
                if (!ob.geometry || !ON_UuidIsNil(ob.space) || !doc.isVisible(ob)) continue;
                if (ON_InstanceRef::Cast(ob.geometry.get())) {
                    for (const BlockPiece& bp : blockPieces(doc, ob))
                        if (const auto m = cachedMesh(bp.geometry)) occ->add(*m, &bp.xf);
                } else if (const auto m = objectDisplayMesh(ob)) {
                    occ->add(*m, nullptr);
                }
            }
            occ->build();
        }
    }
    addObjects(sheet, doc, project, rect, o, shaded, occ && !occ->empty() ? &*occ : nullptr, false);
}

PrintSheet viewportSheet(const Document& doc, const ON_Viewport& vpIn, const std::string& displayMode, double paperWidth,
                         double paperHeight, const PrintOptions& o, const ShadedPicture& picture)
{
    PrintSheet sheet;
    sheet.width = paperWidth;
    sheet.height = paperHeight;
    const double m = std::clamp(o.margin, 0.0, 0.45 * std::min(paperWidth, paperHeight));
    PrintViewSpec v;
    v.vp = vpIn;
    v.rect = ON_BoundingBox(ON_3dPoint(m, m, 0), ON_3dPoint(paperWidth - m, paperHeight - m, 0));
    v.displayMode = displayMode;
    v.modelPerPaper = vpIn.IsParallelProjection() ? o.modelPerPaper : 0;
    if (o.area != PrintArea::Window) {
        ON_BoundingBox box = o.area == PrintArea::Box ? o.box : ON_BoundingBox();
        if (o.area == PrintArea::Extents) {
            SpaceScope scope(doc, Document::Space{});
            for (const Object& ob : doc.objects())
                if (ob.geometry && ON_UuidIsNil(ob.space) && doc.isVisible(ob)) ob.geometry->GetBoundingBox(box, true);
        }
        if (box.IsValid()) {
            if (v.vp.IsParallelProjection()) {
                // The box's corners as the camera sees them: the frustum round them (2 % more each way).
                ON_Xform toCamera;
                v.vp.GetXform(ON::coordinate_system::world_cs, ON::coordinate_system::camera_cs, toCamera);
                ON_3dPoint corners[8];
                box.GetCorners(corners);
                double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
                for (const ON_3dPoint& c : corners) {
                    const ON_3dPoint q = toCamera * c;
                    x0 = std::min(x0, q.x), x1 = std::max(x1, q.x), y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
                }
                const double pad = 0.02 * std::max(x1 - x0, y1 - y0) + 1e-9;
                double l = 0, r = 0, b = 0, t = 0, n = 0, f = 0;
                v.vp.GetFrustum(&l, &r, &b, &t, &n, &f);
                v.vp.SetFrustumLeftRightSymmetry(false);
                v.vp.SetFrustumTopBottomSymmetry(false);
                v.vp.SetFrustum(x0 - pad, x1 + pad, y0 - pad, y1 + pad, n, f);
            } else {
                double half = 0;
                v.vp.GetCameraAngle(&half, nullptr, nullptr);
                v.vp.Extents(half > 0 ? half : 0.4, box);
            }
        }
    }
    addView(sheet, doc, v, o, picture);
    return sheet;
}

PrintSheet pageSheet(const Document& doc, const Page& page, const PrintOptions& o, const ShadedPicture& picture)
{
    PrintSheet sheet;
    sheet.name = page.name;
    sheet.width = page.width;
    sheet.height = page.height;
    const ON_BoundingBox paper(ON_3dPoint(0, 0, 0), ON_3dPoint(page.width, page.height, 0));
    // The details: the model through each, at its scale and in its display mode, cut to its rectangle.
    for (ObjectId id : pageDetails(doc, page.id)) {
        const Object* ob = doc.find(id);
        const ON_DetailView* d = ob ? asDetail(ob->geometry.get()) : nullptr;
        if (!d) continue;
        {
            SpaceScope scope(doc, Document::Space{page.id, 0});
            if (!doc.isVisible(*ob)) continue;
        }
        PrintViewSpec v;
        v.vp = d->m_view.m_vp;
        v.rect = detailRect(*d);
        v.modelPerPaper = detailScale(*d);
        v.displayMode = detailDisplayMode(*d);
        v.space = Document::Space{page.id, id};
        addView(sheet, doc, v, o, picture);
    }
    // The page's own objects on top, 1:1 (the page is in millimetres).
    SpaceScope scope(doc, Document::Space{page.id, 0});
    auto flat = [](const ON_3dPoint& p) { return ON_2dPoint(p.x, p.y); };
    addObjects(sheet, doc, flat, paper, o, false, nullptr, true);
    return sheet;
}

std::vector<PrintSheet> allPageSheets(const Document& doc, const PrintOptions& o, const ShadedPicture& picture)
{
    std::vector<PrintSheet> out;
    for (const Page& p : doc.pages()) out.push_back(pageSheet(doc, p, o, picture));
    return out;
}

// ---------------------------------------------------------------- PDF

namespace {

std::string num(double v)
{
    if (!std::isfinite(v)) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    if (s == "-0" || s.empty()) s = "0";
    return s;
}

std::string rgb(const ON_Color& c)
{
    return num(c.Red() / 255.0) + " " + num(c.Green() / 255.0) + " " + num(c.Blue() / 255.0);
}

// UTF-8 to code points.
std::vector<char32_t> codePoints(const std::string& s)
{
    std::vector<char32_t> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        char32_t cp = c;
        int n = 0;
        if (c >= 0xF0) cp = c & 0x07, n = 3;
        else if (c >= 0xE0) cp = c & 0x0F, n = 2;
        else if (c >= 0xC0) cp = c & 0x1F, n = 1;
        ++i;
        for (int k = 0; k < n && i < s.size(); ++k, ++i) cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
        out.push_back(cp);
    }
    return out;
}

std::string latinString(const std::vector<char32_t>& cps)
{
    std::string out = "(";
    for (char32_t c : cps) {
        if (c == '(' || c == ')' || c == '\\') out += '\\';
        if (c < 32 || c > 255) out += '?';
        else out += char(c);
    }
    return out + ")";
}

std::string ucs2Hex(const std::vector<char32_t>& cps)
{
    std::string out = "<";
    char buf[8];
    for (char32_t c : cps) {
        if (c > 0xFFFF) c = '?';
        std::snprintf(buf, sizeof buf, "%04X", unsigned(c));
        out += buf;
    }
    return out + ">";
}

std::string deflate(const std::vector<std::uint8_t>& data)
{
    uLongf size = compressBound(uLong(data.size()));
    std::string out(size, '\0');
    if (compress2(reinterpret_cast<Bytef*>(out.data()), &size, data.data(), uLong(data.size()), 6) != Z_OK) return std::string();
    out.resize(size);
    return out;
}

}  // namespace

std::string pdfBytes(const std::vector<PrintSheet>& sheets)
{
    // Objects: 1 catalog, 2 page tree, 3 Helvetica, 4 the Chinese font (5 its CID font, 6 its descriptor); then for
    // each sheet its page, its content and its pictures.
    std::vector<std::string> objects(6);
    objects[0] = "<< /Type /Catalog /Pages 2 0 R >>";
    objects[2] = "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>";
    objects[3] = "<< /Type /Font /Subtype /Type0 /BaseFont /STSong-Light /Encoding /UniGB-UCS2-H /DescendantFonts [5 0 R] >>";
    objects[4] = "<< /Type /Font /Subtype /CIDFontType0 /BaseFont /STSong-Light /CIDSystemInfo << /Registry (Adobe) "
                 "/Ordering (GB1) /Supplement 2 >> /FontDescriptor 6 0 R /DW 1000 >>";
    objects[5] = "<< /Type /FontDescriptor /FontName /STSong-Light /Flags 6 /FontBBox [-25 -254 1000 880] /ItalicAngle 0 "
                 "/Ascent 880 /Descent -120 /CapHeight 880 /StemV 93 >>";
    std::vector<int> pageIds;
    const double pt = 72.0 / 25.4;  // points per millimetre
    bool anyBold = false;
    for (const PrintSheet& s : sheets) {
        bool boldUsed = false;
        const int pageId = int(objects.size()) + 1;
        const int contentId = pageId + 1;
        objects.emplace_back();
        objects.emplace_back();
        pageIds.push_back(pageId);
        std::ostringstream c;
        // Millimetres from here on: the sheet's own numbers.
        c << num(pt) << " 0 0 " << num(pt) << " 0 0 cm\n1 J 1 j\n";
        std::string xobjects;
        for (size_t i = 0; i < s.images.size(); ++i) {
            const PrintImage& im = s.images[i];
            const int imageId = int(objects.size()) + 1;
            const std::string z = deflate(im.rgb);
            objects.push_back("<< /Type /XObject /Subtype /Image /Width " + std::to_string(im.width) + " /Height " +
                              std::to_string(im.height) + " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /FlateDecode /Length " +
                              std::to_string(z.size()) + " >>\nstream\n" + z + "\nendstream");
            const std::string name = "/Im" + std::to_string(i + 1);
            xobjects += name + " " + std::to_string(imageId) + " 0 R ";
            c << "q " << num(im.rect.m_max.x - im.rect.m_min.x) << " 0 0 " << num(im.rect.m_max.y - im.rect.m_min.y) << " "
              << num(im.rect.m_min.x) << " " << num(im.rect.m_min.y) << " cm " << name << " Do Q\n";
        }
        for (const PrintPath& p : s.paths) {
            if (p.points.empty()) continue;
            if (p.filled) c << rgb(p.color) << " rg\n";
            else c << rgb(p.color) << " RG " << num(p.width) << " w\n";
            const bool dashed = !p.filled && !p.dash.empty();  // batch 57
            if (dashed) {
                c << "[";
                for (size_t i = 0; i < p.dash.size(); ++i) c << (i ? " " : "") << num(std::max(0.0, p.dash[i]));
                c << "] 0 d\n";
            }
            for (size_t i = 0; i < p.points.size(); ++i)
                c << num(p.points[i].x) << " " << num(p.points[i].y) << (i ? " l\n" : " m\n");
            if (p.points.size() == 1) c << num(p.points[0].x) << " " << num(p.points[0].y) << " l\n";
            if (p.filled && !p.holes.empty()) {
                // Batch 57: the other rings, filled even-odd.
                c << "h\n";
                for (const auto& ring : p.holes) {
                    if (ring.size() < 3) continue;
                    for (size_t i = 0; i < ring.size(); ++i) c << num(ring[i].x) << " " << num(ring[i].y) << (i ? " l\n" : " m\n");
                    c << "h\n";
                }
                c << "f*\n";
                continue;
            }
            c << (p.filled ? "h f\n" : p.closed ? "h S\n" : "S\n");
            if (dashed) c << "[] 0 d\n";
        }
        for (const PrintText& t : s.texts) {
            const auto cps = codePoints(t.text);
            const bool latin = std::all_of(cps.begin(), cps.end(), [](char32_t ch) { return ch < 256; });
            const double size = t.height / (latin ? 0.718 : 0.7);
            const double co = std::cos(t.angle), si = std::sin(t.angle);
            // Batch 57: bold Latin text in Helvetica-Bold (/F3, added when used); other scripts filled and outlined.
            const bool fakeBold = t.bold && !latin;
            if (t.bold && latin) boldUsed = true;
            c << rgb(t.color) << " rg " << (fakeBold ? rgb(t.color) + " RG " + num(size * 0.035) + " w 2 Tr " : std::string()) << "BT "
              << (latin ? (t.bold ? "/F3 " : "/F1 ") : "/F2 ") << num(size) << " Tf " << num(co) << " " << num(si) << " "
              << num(-si) << " " << num(co) << " " << num(t.at.x) << " " << num(t.at.y) << " Tm "
              << (latin ? latinString(cps) : ucs2Hex(cps)) << " Tj ET" << (fakeBold ? " 0 Tr" : "") << "\n";
        }
        const std::string content = c.str();
        objects[size_t(contentId - 1)] = "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream";
        objects[size_t(pageId - 1)] = "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + num(s.width * pt) + " " + num(s.height * pt) +
                                      "] /Resources << /Font << /F1 3 0 R /F2 4 0 R" + (boldUsed ? std::string(" /F3 @BOLD@ 0 R") : std::string()) + " >>" +
                                      (xobjects.empty() ? std::string() : " /XObject << " + xobjects + ">>") + " >> /Contents " +
                                      std::to_string(contentId) + " 0 R >>";
        anyBold = anyBold || boldUsed;
    }
    if (anyBold) {
        // Batch 57: the bold font, last, so pages without bold text come out as before.
        objects.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
        const std::string id = std::to_string(objects.size());
        for (int pid : pageIds) {
            std::string& o = objects[size_t(pid - 1)];
            if (const size_t at = o.find("@BOLD@"); at != std::string::npos) o.replace(at, 6, id);
        }
    }
    std::string kids;
    for (int id : pageIds) kids += std::to_string(id) + " 0 R ";
    objects[1] = "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pageIds.size()) + " >>";
    std::string out = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    std::vector<size_t> offsets;
    for (size_t i = 0; i < objects.size(); ++i) {
        offsets.push_back(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    char buf[32];
    for (size_t off : offsets) {
        std::snprintf(buf, sizeof buf, "%010zu 00000 n \n", off);
        out += buf;
    }
    out += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R /Producer (Sophicfire) >>\nstartxref\n" +
           std::to_string(xref) + "\n%%EOF\n";
    return out;
}

bool writePdf(const std::vector<PrintSheet>& sheets, const std::string& pathUtf8, std::string* error)
{
    if (sheets.empty()) {
        if (error) *error = "nothing to print";
        return false;
    }
    std::ofstream f(std::filesystem::u8path(pathUtf8), std::ios::binary);
    if (!f) {
        if (error) *error = "cannot write the file";
        return false;
    }
    const std::string bytes = pdfBytes(sheets);
    f.write(bytes.data(), std::streamsize(bytes.size()));
    if (!f) {
        if (error) *error = "cannot write the file";
        return false;
    }
    return true;
}

}  // namespace dn
