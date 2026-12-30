// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, views_windows card (docs/commands/views_windows.md): see ViewImages.h.

#include "core/ViewImages.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <numeric>
#include <set>

#include "core/Document.h"

namespace dn {

namespace {
std::wstring wide(const std::string& s)
{
    return std::wstring(ON_wString(ON_String(s.c_str())).Array());
}
std::string narrow(const ON_wString& s)
{
    return std::string(ON_String(s).Array());
}
std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// Lower case without '_' (an id's last part against a command's name).
std::string squeezed(std::string s)
{
    s = lower(std::move(s));
    s.erase(std::remove(s.begin(), s.end(), '_'), s.end());
    return s;
}
ON_2dPoint inPlane(const ON_Plane& p, const ON_3dPoint& q)
{
    const ON_3dVector d = q - p.origin;
    return ON_2dPoint(d * p.xaxis, d * p.yaxis);
}
}  // namespace

// ---- BackgroundBitmap

void putViewBitmap(const ViewBitmap* b, ON_3dmView& view)
{
    view.m_trace_image.Default();
    view.m_wallpaper_image.Default();
    // Card 36B: its opacity, which Rhino's view settings have no place for, as a user string of the view's viewport (the
    // 3dm keeps it in the document's user strings by viewport id, File3dm.cpp).
    view.m_vp.SetUserString(kViewBitmapOpacityKey, nullptr);
    if (!b || b->path.empty()) return;
    if (b->opacity < 1) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.6g", std::clamp(b->opacity, 0.0, 1.0));
        view.m_vp.SetUserString(kViewBitmapOpacityKey, ON_wString(buf));
    }
    const ON_FileReference file = ON_FileReference::CreateFromFullPath(wide(b->path).c_str(), false, false);
    if (b->screen) {
        view.m_wallpaper_image.m_image_file_reference = file;
        view.m_wallpaper_image.m_bGrayScale = b->gray;
        view.m_wallpaper_image.m_bHidden = b->hidden;
        return;
    }
    view.m_trace_image.m_plane = b->plane;
    view.m_trace_image.m_width = b->width;
    view.m_trace_image.m_height = b->height;
    view.m_trace_image.m_image_file_reference = file;
    view.m_trace_image.m_bGrayScale = b->gray;
    view.m_trace_image.m_bHidden = b->hidden;
    view.m_trace_image.m_bFiltered = true;
}

namespace {
double viewBitmapOpacity(const ON_3dmView& view)
{
    ON_wString text;
    if (!view.m_vp.GetUserString(kViewBitmapOpacityKey, text) || text.IsEmpty()) return 1;
    const double v = std::atof(ON_String(text).Array());
    return std::isfinite(v) ? std::clamp(v, 0.0, 1.0) : 1.0;
}
}  // namespace

std::optional<ViewBitmap> viewBitmapOf(const ON_3dmView& view)
{
    const ON_3dmViewTraceImage& t = view.m_trace_image;
    if (!t.m_image_file_reference.FullPath().IsEmpty() && t.m_width > 0 && t.m_height > 0) {
        ViewBitmap b;
        b.path = narrow(t.m_image_file_reference.FullPath());
        b.plane = t.m_plane;
        b.width = t.m_width;
        b.height = t.m_height;
        b.gray = t.m_bGrayScale;
        b.hidden = t.m_bHidden;
        b.opacity = viewBitmapOpacity(view);
        return b;
    }
    const ON_3dmWallpaperImage& w = view.m_wallpaper_image;
    if (!w.m_image_file_reference.FullPath().IsEmpty()) {
        ViewBitmap b;
        b.path = narrow(w.m_image_file_reference.FullPath());
        b.screen = true;
        b.gray = w.m_bGrayScale;
        b.hidden = w.m_bHidden;
        b.opacity = viewBitmapOpacity(view);
        return b;
    }
    return std::nullopt;
}

std::array<ON_3dPoint, 4> rectangleCorners(const ON_Plane& plane, double width, double height)
{
    return {plane.origin, plane.PointAt(width, 0), plane.PointAt(width, height), plane.PointAt(0, height)};
}

bool pictureRectangle(const ON_Plane& cplane, const ON_3dPoint& a, const ON_3dPoint& b, double aspect, ON_Plane& plane, double& width,
                      double& height)
{
    const ON_2dPoint p = inPlane(cplane, a), q = inPlane(cplane, b);
    const double dx = q.x - p.x, dy = q.y - p.y;
    const double sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    double w = std::abs(dx), h = std::abs(dy);
    if (aspect > 0) {
        if (w > 1e-12) h = w * aspect;
        else w = h / aspect;
    }
    if (!(w > 1e-12) || !(h > 1e-12)) return false;
    const double left = sx > 0 ? p.x : p.x - w, low = sy > 0 ? p.y : p.y - h;
    plane = cplane;
    plane.origin = cplane.PointAt(left, low);
    plane.UpdateEquation();
    width = w;
    height = h;
    return true;
}

bool alignViewBitmap(ViewBitmap& b, const ON_3dPoint& a0, const ON_3dPoint& a1, const ON_3dPoint& b0, const ON_3dPoint& b1)
{
    // A similarity in the bitmap's plane, worked as complex numbers: z -> t0 + s (z - f0).
    const ON_2dPoint f0 = inPlane(b.plane, a0), f1 = inPlane(b.plane, a1), t0 = inPlane(b.plane, b0), t1 = inPlane(b.plane, b1);
    const double ux = f1.x - f0.x, uy = f1.y - f0.y, vx = t1.x - t0.x, vy = t1.y - t0.y;
    const double n = ux * ux + uy * uy;
    if (!(n > 1e-24)) return false;
    const double sr = (vx * ux + vy * uy) / n, si = (vy * ux - vx * uy) / n;  // s = v / u
    const double scale = std::hypot(sr, si);
    if (!(scale > 1e-12)) return false;
    // The old origin (0, 0) goes to t0 - s f0.
    const ON_2dPoint o(t0.x - (sr * f0.x - si * f0.y), t0.y - (sr * f0.y + si * f0.x));
    const double c = sr / scale, s = si / scale;
    const ON_3dVector x = c * b.plane.xaxis + s * b.plane.yaxis, y = -s * b.plane.xaxis + c * b.plane.yaxis;
    b.plane = ON_Plane(b.plane.PointAt(o.x, o.y), x, y);
    b.width *= scale;
    b.height *= scale;
    return true;
}

std::array<double, 4> fittedRect(double w, double h, double vw, double vh)
{
    if (!(w > 0) || !(h > 0) || !(vw > 0) || !(vh > 0)) return {0, 0, 0, 0};
    const double s = std::min(vw / w, vh / h);
    return {(vw - w * s) / 2, (vh - h * s) / 2, w * s, h * s};
}

// ---- Picture

ON_Brep* newPictureSurface(const ON_Plane& plane, double width, double height, const std::string& path)
{
    if (!(width > 0) || !(height > 0)) return nullptr;
    ON_PlaneSurface ps(plane);
    ps.SetExtents(0, ON_Interval(0, width), true);
    ps.SetExtents(1, ON_Interval(0, height), true);
    ON_Surface* ns = ps.NurbsSurface();
    if (!ns) return nullptr;
    ON_Brep* b = ON_Brep::New();
    if (!b->Create(ns)) {
        delete ns;
        delete b;
        return nullptr;
    }
    b->SetUserString(kPictureKey, wide(path).c_str());
    return b;
}

std::string picturePath(const ON_Geometry& g)
{
    ON_wString s;
    if (!g.GetUserString(kPictureKey, s) || s.IsEmpty()) return {};
    return narrow(s);
}

bool pictureCorners(const ON_Geometry& g, std::array<ON_3dPoint, 4>& corners)
{
    if (picturePath(g).empty()) return false;
    const ON_Surface* srf = ON_Surface::Cast(&g);
    if (const ON_Brep* b = ON_Brep::Cast(&g); b && b->m_F.Count() == 1) srf = b->m_F[0].SurfaceOf();
    if (!srf) return false;
    const ON_Interval u = srf->Domain(0), v = srf->Domain(1);
    corners = {srf->PointAt(u[0], v[0]), srf->PointAt(u[1], v[0]), srf->PointAt(u[1], v[1]), srf->PointAt(u[0], v[1])};
    return corners[0].IsValid();
}

// ---- ExportBitmaps

std::vector<std::string> documentBitmaps(const Document& doc, const std::vector<ViewBitmap>& views)
{
    std::vector<std::string> out;
    auto take = [&out](const std::string& p) {
        if (!p.empty() && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    };
    for (const Object& o : doc.objects())
        if (o.geometry) take(picturePath(*o.geometry));
    for (const ViewBitmap& b : views) take(b.path);
    for (const ON_3dmView& v : doc.viewportViews())
        if (const auto b = viewBitmapOf(v)) take(b->path);
    return out;
}

int exportBitmaps(const std::vector<std::string>& files, const std::string& folder, std::string* why)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::path(folder);
    fs::create_directories(dir, ec);
    int copied = 0;
    std::string missing;
    for (const std::string& f : files) {
        const fs::path from = fs::path(f);
        if (!fs::is_regular_file(from, ec)) {
            missing += (missing.empty() ? "" : ", ") + f;
            continue;
        }
        fs::path to = dir / from.filename();
        for (int n = 2; fs::exists(to, ec); ++n)
            to = dir / fs::path(from.stem().string() + " (" + std::to_string(n) + ")" + from.extension().string());
        if (fs::copy_file(from, to, ec)) ++copied;
        else missing += (missing.empty() ? "" : ", ") + f;
    }
    if (why) *why = missing;
    return copied;
}

// ---- PerspectiveMatch

namespace {
struct Frame {
    ON_3dVector forward, right, up;
};
Frame frameOf(const MatchCamera& c)
{
    // As ViewportWidget::camera(): the turn sets right, up follows; the roll turns right and up anticlockwise.
    const double yaw = c.yaw * ON_PI / 180.0, pitch = c.pitch * ON_PI / 180.0;
    const ON_3dVector toEye(std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch));
    Frame f;
    f.forward = -toEye;
    f.right = ON_3dVector(-std::sin(yaw), std::cos(yaw), 0);
    f.up = ON_CrossProduct(f.right, f.forward);
    if (c.roll != 0) {
        const double r = c.roll * ON_PI / 180.0;
        const ON_3dVector right = f.right, up = f.up;
        f.right = std::cos(r) * right + std::sin(r) * up;
        f.up = -std::sin(r) * right + std::cos(r) * up;
    }
    return f;
}

// Solves the n x n system a x = b (Gaussian elimination with pivoting); false when singular.
bool solve(std::vector<double> a, std::vector<double> b, int n, std::vector<double>& x)
{
    for (int k = 0; k < n; ++k) {
        int p = k;
        for (int i = k + 1; i < n; ++i)
            if (std::abs(a[size_t(i * n + k)]) > std::abs(a[size_t(p * n + k)])) p = i;
        if (!(std::abs(a[size_t(p * n + k)]) > 1e-300)) return false;
        if (p != k) {
            for (int j = 0; j < n; ++j) std::swap(a[size_t(k * n + j)], a[size_t(p * n + j)]);
            std::swap(b[size_t(k)], b[size_t(p)]);
        }
        for (int i = k + 1; i < n; ++i) {
            const double f = a[size_t(i * n + k)] / a[size_t(k * n + k)];
            for (int j = k; j < n; ++j) a[size_t(i * n + j)] -= f * a[size_t(k * n + j)];
            b[size_t(i)] -= f * b[size_t(k)];
        }
    }
    x.assign(size_t(n), 0);
    for (int i = n - 1; i >= 0; --i) {
        double s = b[size_t(i)];
        for (int j = i + 1; j < n; ++j) s -= a[size_t(i * n + j)] * x[size_t(j)];
        x[size_t(i)] = s / a[size_t(i * n + i)];
    }
    return true;
}

MatchCamera fromParams(const double* p)
{
    MatchCamera c;
    c.eye = ON_3dPoint(p[0], p[1], p[2]);
    c.yaw = p[3];
    c.pitch = p[4];
    c.roll = p[5];
    c.lens = p[6];
    return c;
}

// The residuals (screen differences, pixels); false when a point falls behind the camera.
bool residuals(const double* p, const std::vector<MatchPair>& pairs, double w, double h, std::vector<double>& r)
{
    const MatchCamera c = fromParams(p);
    if (!(c.lens > 1) || !(c.lens < 10000)) return false;
    r.resize(pairs.size() * 2);
    for (size_t i = 0; i < pairs.size(); ++i) {
        bool front = false;
        const ON_2dPoint s = projectMatch(c, pairs[i].world, w, h, &front);
        if (!front) return false;
        r[2 * i] = s.x - pairs[i].screen.x;
        r[2 * i + 1] = s.y - pairs[i].screen.y;
    }
    return true;
}

double sumSquares(const std::vector<double>& r)
{
    return std::inner_product(r.begin(), r.end(), r.begin(), 0.0);
}

// Levenberg-Marquardt from `start`; the cost (sum of squares) reached, or infinity.
double fit(const std::vector<MatchPair>& pairs, double w, double h, const MatchCamera& start, double size, MatchCamera& out)
{
    constexpr int n = 7;
    double p[n] = {start.eye.x, start.eye.y, start.eye.z, start.yaw, start.pitch, start.roll, start.lens};
    std::vector<double> r;
    if (!residuals(p, pairs, w, h, r)) return INFINITY;
    double cost = sumSquares(r);
    double lambda = 1e-3;
    const double steps[n] = {1e-6 * size, 1e-6 * size, 1e-6 * size, 1e-6, 1e-6, 1e-6, 1e-6};
    const size_t m = r.size();
    for (int iter = 0; iter < 300 && cost > 1e-20; ++iter) {
        // The Jacobian by central differences.
        std::vector<double> J(m * n);
        bool ok = true;
        for (int j = 0; j < n && ok; ++j) {
            const double hj = steps[j] * std::max(1.0, j < 3 ? 1.0 : std::abs(p[j]));
            double q[n];
            std::copy(p, p + n, q);
            std::vector<double> rp, rm;
            q[j] = p[j] + hj;
            ok = residuals(q, pairs, w, h, rp);
            q[j] = p[j] - hj;
            ok = ok && residuals(q, pairs, w, h, rm);
            for (size_t i = 0; ok && i < m; ++i) J[i * n + size_t(j)] = (rp[i] - rm[i]) / (2 * hj);
        }
        if (!ok) break;
        std::vector<double> A(n * n, 0), g(n, 0);
        for (size_t i = 0; i < m; ++i)
            for (int a = 0; a < n; ++a) {
                g[size_t(a)] -= J[i * n + size_t(a)] * r[i];
                for (int b = 0; b < n; ++b) A[size_t(a * n + b)] += J[i * n + size_t(a)] * J[i * n + size_t(b)];
            }
        bool better = false;
        for (int tries = 0; tries < 12 && !better; ++tries) {
            std::vector<double> D = A, dx;
            for (int a = 0; a < n; ++a) D[size_t(a * n + a)] += lambda * std::max(A[size_t(a * n + a)], 1e-12);
            if (!solve(D, g, n, dx)) {
                lambda *= 10;
                continue;
            }
            double q[n];
            for (int a = 0; a < n; ++a) q[a] = p[a] + dx[size_t(a)];
            std::vector<double> rq;
            if (residuals(q, pairs, w, h, rq) && sumSquares(rq) < cost) {
                const double before = cost;
                std::copy(q, q + n, p);
                r = std::move(rq);
                cost = sumSquares(r);
                lambda = std::max(lambda / 3, 1e-12);
                better = true;
                if (before - cost < 1e-15 * (1 + before)) iter = 1 << 20;  // no longer moving
            } else {
                lambda *= 4;
            }
        }
        if (!better) break;
    }
    out = fromParams(p);
    out.yaw = std::remainder(out.yaw, 360.0);
    out.roll = std::remainder(out.roll, 360.0);
    return cost;
}
}  // namespace

MatchCamera matchCameraLooking(const ON_3dPoint& eye, const ON_3dPoint& target, double lens, double roll)
{
    MatchCamera c;
    c.eye = eye;
    c.lens = lens;
    c.roll = roll;
    ON_3dVector look = target - eye;
    if (!look.Unitize()) return c;
    c.pitch = std::asin(std::clamp(-look.z, -1.0, 1.0)) * 180.0 / ON_PI;
    if (std::abs(look.z) < 1 - 1e-9) c.yaw = std::atan2(-look.y, -look.x) * 180.0 / ON_PI;
    return c;
}

ON_3dVector matchForward(const MatchCamera& c)
{
    return frameOf(c).forward;
}

ON_2dPoint projectMatch(const MatchCamera& c, const ON_3dPoint& p, double w, double h, bool* inFront)
{
    const Frame f = frameOf(c);
    const ON_3dVector d = p - c.eye;
    const double z = d * f.forward;
    if (inFront) *inFront = z > 1e-9;
    if (!(std::abs(z) > 1e-12)) return ON_2dPoint::UnsetPoint;
    const double focal = std::clamp(c.lens, 1.0, 10000.0) / 12.0 * 0.5 * std::max(1.0, std::min(w, h));
    return ON_2dPoint(0.5 * w + focal * (d * f.right) / z, 0.5 * h - focal * (d * f.up) / z);
}

std::optional<MatchCamera> matchPerspective(const std::vector<MatchPair>& pairs, double w, double h, const MatchCamera& start, double* rms)
{
    if (pairs.size() < 4 || !(w > 0) || !(h > 0)) return std::nullopt;
    ON_BoundingBox box;
    for (const MatchPair& m : pairs) box.Set(m.world, box.IsValid());
    const double size = std::max(box.Diagonal().Length(), 1e-6);
    const ON_3dPoint centre = box.Center();
    // From the camera as it is; and from it turned to look at the points (a start far off often lands better from there).
    std::vector<MatchCamera> starts{start, matchCameraLooking(start.eye, centre, start.lens, 0)};
    // And from the same direction at a few distances, for a camera that starts inside the points or far away.
    ON_3dVector away = start.eye - centre;
    if (!away.Unitize()) away = ON_3dVector(1, -1, 0.6), away.Unitize();
    for (double k : {1.0, 2.0, 4.0}) starts.push_back(matchCameraLooking(centre + k * size * away, centre, start.lens, 0));
    double best = INFINITY;
    MatchCamera found;
    for (const MatchCamera& s : starts) {
        MatchCamera c;
        const double cost = fit(pairs, w, h, s, size, c);
        if (cost < best) best = cost, found = c;
    }
    if (!std::isfinite(best)) return std::nullopt;
    if (rms) *rms = std::sqrt(best / double(pairs.size()));
    return found;
}

// ---- Zoom1To1Calibrate

double calibratedPixelsPerMm(double systemPerMm, double drawnMm, double measuredMm)
{
    if (!(systemPerMm > 0) || !(drawnMm > 0) || !(measuredMm > 0)) return 0;
    return systemPerMm * drawnMm / measuredMm;
}

// ---- BoxEdit

ON_BoundingBox selectionBox(const Document& doc, const std::vector<ObjectId>& ids)
{
    ON_BoundingBox box;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id); o && o->geometry) {
            ON_BoundingBox b;
            if (o->geometry->GetTightBoundingBox(b, false) && b.IsValid()) box.Union(b);
        }
    return box;
}

ON_Xform boxEditTransform(const ON_BoundingBox& box, const ON_3dPoint& centre, const ON_3dVector& size)
{
    if (!box.IsValid()) return ON_Xform::IdentityTransformation;
    const ON_3dVector old = box.Diagonal();
    double s[3];
    for (int i = 0; i < 3; ++i) s[i] = old[i] > 1e-12 && size[i] > 1e-12 ? size[i] / old[i] : 1.0;
    const ON_3dPoint c = box.Center();
    ON_Xform scale(ON_Xform::DiagonalTransformation(s[0], s[1], s[2]));
    return ON_Xform::TranslationTransformation(centre - ON_3dPoint::Origin) * scale * ON_Xform::TranslationTransformation(ON_3dPoint::Origin - c);
}

int applyBoxEdit(Document& doc, const std::vector<ObjectId>& ids, const ON_Xform& xf)
{
    if (xf.IsIdentity()) return 0;
    doc.beginUndo("BoxEdit");
    int changed = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry || o->locked) continue;
        std::unique_ptr<ON_Geometry> g(o->geometry->Duplicate());
        // Arcs and circles do not stretch unevenly (an ON_ArcCurve stays a circle): as NURBS they do.
        if (xf.IsSimilarity() == 0)
            if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get()); c && !ON_NurbsCurve::Cast(c) && !ON_PolylineCurve::Cast(c) && !ON_LineCurve::Cast(c))
                g.reset(c->NurbsCurve());
        bool ok = g && g->Transform(xf);
        if (!ok) {
            // Arcs and circles do not stretch unevenly: as NURBS they do.
            if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) {
                g.reset(c->NurbsCurve());
                ok = g && g->Transform(xf);
            }
        }
        if (ok && doc.replace(id, *g, &xf)) ++changed;
    }
    doc.endUndo();
    return changed;
}

// ---- MeshRepair

MeshRepairReport meshRepairReport(const ON_Mesh& mesh)
{
    MeshRepairReport r;
    r.valid = mesh.IsValid();
    r.vertices = mesh.VertexCount();
    r.faces = mesh.FaceCount();
    if (!r.faces) return r;
    const ON_MeshTopology& top = mesh.Topology();
    if (!top.IsValid()) {
        r.valid = false;
        return r;
    }
    for (int i = 0; i < top.m_tope.Count(); ++i) {
        const int n = top.m_tope[i].m_topf_count;
        if (n == 1) ++r.nakedEdges;
        else if (n > 2) ++r.nonManifoldEdges;
        else if (n == 2) {
            // Turned the same way: the two faces run along their shared edge in opposite directions.
            const int f0 = top.m_tope[i].m_topfi[0], f1 = top.m_tope[i].m_topfi[1];
            int rev[2] = {-1, -1};
            for (int s = 0; s < 2; ++s) {
                const ON_MeshTopologyFace& tf = top.m_topf[s ? f1 : f0];
                // Batch 29B: a triangle's fourth slot repeats its third edge with an m_reve that need not match, so
                // only its three sides are read (every triangle mesh was reported with normals pointing different ways).
                for (int k = 0; k < (tf.IsQuad() ? 4 : 3); ++k)
                    if (tf.m_topei[k] == i) rev[s] = tf.m_reve[k] ? 1 : 0;
            }
            if (f0 != f1 && rev[0] >= 0 && rev[0] == rev[1]) r.normalsAgree = false;
        }
    }
    // Faces: degenerate ones, and the same vertices as an earlier face (in any order).
    std::set<std::vector<int>> seen;
    std::vector<int> parent(size_t(top.m_topv.Count()));
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&parent](int a) {
        while (parent[size_t(a)] != a) a = parent[size_t(a)] = parent[size_t(parent[size_t(a)])];
        return a;
    };
    const ON_BoundingBox box = mesh.BoundingBox();
    // 2026-12-30 (a user's report): a length against a length. It was the square of an area against the square of a length,
    // so small sound faces were said to have no area in centimetres and not in millimetres.
    r.degenerateHeight = 1e-7 * box.Diagonal().Length();
    for (int f = 0; f < r.faces; ++f) {
        const ON_MeshFace& face = mesh.m_F[f];
        const int count = face.IsTriangle() ? 3 : 4;
        std::vector<int> tv;
        for (int k = 0; k < count; ++k) tv.push_back(top.m_topv_map[face.vi[k]]);
        std::vector<int> sorted = tv;
        std::sort(sorted.begin(), sorted.end());
        const bool repeats = std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end();
        const ON_3dPoint a = mesh.Vertex(face.vi[0]), b = mesh.Vertex(face.vi[1]), c = mesh.Vertex(face.vi[2]), d = mesh.Vertex(face.vi[count - 1]);
        const double area2 = ON_CrossProduct(c - a, count == 4 ? d - b : b - a).Length();
        const double longest = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(d), d.DistanceTo(a)});
        if (repeats || !(area2 > r.degenerateHeight * longest)) {
            if (!r.degenerateFaces++) r.firstDegenerate = a;
            if (r.degenerateList.size() < 100) r.degenerateList.push_back(f);
        }
        else if (!seen.insert(sorted).second) ++r.duplicateFaces;
        for (size_t k = 1; k < tv.size(); ++k) parent[size_t(root(tv[k]))] = root(tv[0]);
    }
    std::set<int> roots;
    for (int f = 0; f < r.faces; ++f) roots.insert(root(top.m_topv_map[mesh.m_F[f].vi[0]]));
    r.pieces = int(roots.size());
    r.closed = r.nakedEdges == 0;  // batch 33C: as check reads it (a non-manifold edge is said apart)
    return r;
}

std::vector<RepairStep> repairSteps(const MeshRepairReport& r)
{
    std::vector<RepairStep> out;
    auto n = [](int k, const char* one, const char* many) { return std::to_string(k) + " " + (k == 1 ? one : many); };
    if (!r.valid) out.push_back({"not a valid mesh", "RebuildMesh", ""});
    if (r.degenerateFaces) out.push_back({n(r.degenerateFaces, "degenerate face", "degenerate faces"), "CullDegenerateMeshFaces", ""});
    if (r.duplicateFaces) out.push_back({n(r.duplicateFaces, "duplicate face", "duplicate faces"), "ExtractDuplicateMeshFaces", ""});
    if (r.nonManifoldEdges)
        // Batch 33C: ExtractMeshEdges only shows where they are (it extracts them as curves); ShrinkWrap makes a new
        // closed, manifold mesh round the old one.
        out.push_back({n(r.nonManifoldEdges, "non-manifold edge (more than two faces on it)", "non-manifold edges (more than two faces on them)") +
                           "; ExtractMeshEdges Type=NonManifold shows where",
                       "ShrinkWrap", ""});
    if (!r.normalsAgree) out.push_back({"normals point different ways", "UnifyMeshNormals", ""});
    if (r.nakedEdges) out.push_back({n(r.nakedEdges, "naked edge (holes)", "naked edges (holes)"), "FillMeshHoles", ""});
    if (r.pieces > 1) out.push_back({n(r.pieces, "separate piece", "separate pieces"), "SplitDisjointMesh", ""});
    return out;
}

// ---- Help

HelpCard helpCardOf(const std::string& file, const std::string& text)
{
    HelpCard c;
    c.file = file;
    auto ticked = [](const std::string& line) {
        std::vector<std::string> out;
        size_t at = 0;
        while ((at = line.find('`', at)) != std::string::npos) {
            const size_t end = line.find('`', at + 1);
            if (end == std::string::npos) break;
            std::string t = line.substr(at + 1, end - at - 1);
            const size_t cut = t.find_first_of(", ");  // "Convert, Curve to polyline": the command
            if (cut != std::string::npos) t = t.substr(0, cut);
            if (!t.empty()) out.push_back(t);
            at = end + 1;
        }
        return out;
    };
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (c.title.empty() && line.rfind("# ", 0) == 0) {
            c.title = line.substr(2);
            for (const char* prefix : {"功能卡：", "功能卡:"})  // i18n: not shown
                if (c.title.rfind(prefix, 0) == 0) c.title = c.title.substr(std::string(prefix).size());
            continue;
        }
        if (line.rfind(">", 0) != 0) continue;
        if (line.find("命令：") != std::string::npos || line.find("命令:") != std::string::npos)  // i18n: not shown
            for (auto& t : ticked(line)) c.commands.push_back(t);
        else if (line.find("内部 ID") != std::string::npos || line.find("内部ID") != std::string::npos)  // i18n: not shown
            for (auto& t : ticked(line)) c.ids.push_back(t);
    }
    if (c.title.empty()) c.title = file;
    return c;
}

const HelpCard* cardForCommand(const std::vector<HelpCard>& cards, const std::string& nameOrId)
{
    const std::string key = lower(nameOrId);
    if (key.empty()) return nullptr;
    const HelpCard* best = nullptr;
    size_t bestSize = 0;
    for (const HelpCard& c : cards) {
        bool hit = false;
        for (const std::string& n : c.commands) hit = hit || lower(n) == key;
        // By id ("drafting.edit_annotation_styles"), or by a name its id was made from (EditAnnotationStyles): most cards
        // list only the ids.
        for (const std::string& n : c.ids) hit = hit || lower(n) == key || squeezed(n.substr(n.rfind('.') + 1)) == squeezed(key);
        // The card most about it: the one naming the fewest commands.
        if (hit && (!best || c.commands.size() + c.ids.size() < bestSize)) best = &c, bestSize = c.commands.size() + c.ids.size();
    }
    return best;
}

std::vector<const HelpCard*> searchCards(const std::vector<HelpCard>& cards, const std::string& text)
{
    const std::string key = lower(text);
    std::vector<const HelpCard*> out;
    for (const HelpCard& c : cards) {
        bool hit = key.empty() || lower(c.title).find(key) != std::string::npos || lower(c.file).find(key) != std::string::npos;
        for (const std::string& n : c.commands) hit = hit || lower(n).find(key) != std::string::npos;
        for (const std::string& n : c.ids) hit = hit || lower(n).find(key) != std::string::npos;
        if (hit) out.push_back(&c);
    }
    return out;
}

}  // namespace dn
