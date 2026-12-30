// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ViewportWidget.h"
#include "StartupTrace.h"  // card 56D
#include "core/GenRecord.h"
#include "core/Pattern.h"  // card 63A

#include <unordered_set>
#include <QImageReader>
#include "Language.h"

#include "core/ObjectDisplayMode.h"  // card CMDFIX2 (12): renderedFaceColor
#include "core/CurveGuidesUV.h"
#include "core/Fields.h"  // card 62D: a field keeps its gradient when selected
#include "core/GridSnap.h"
#include "core/FilletDrag.h"  // batch 16: edges picked on their own (docs/commands/fillet_drag.md)
#include "core/MeshSubDParts.h"  // batch 30C: a mesh's faces picked on their own
#include "core/DirectEdit.h"  // batch 25: faces picked on their own (docs/commands/direct_pick_drag.md)
#include "core/Polygroups.h"  // batch 18, remesh_retopo card: polygroups shown in colours
#include "core/ScatterBrush.h"  // card 45F: vertexColourPieces
#include "core/Terrain.h"  // batch 15, terrain card: painted terrains (docs/commands/terrain.md)
#include "core/Sculpt.h"  // batch 18, sculpt card: the mask drawn dark
#include "core/Sdf.h"
#include "core/SdfGlsl.h"
#include "core/Voxel.h"  // batch 18, voxel card: voxel objects drawn from their cells (docs/commands/voxel.md)
#include "core/DrawPartials.h"
#include "core/ViewOptions.h"  // card document_settings: Settings > View
#include "core/commands/DrawPartialsCommands.h"
#include "core/UndoEditMore.h"
#include "core/commands/ShowEdgesCommand.h"
#include "core/ClippingDrawing.h"
#include "core/ClippingPlane.h"
#include "core/CameraMath.h"
#include "core/Blocks.h"
#include "core/Cloner.h"  // card 77K: clones shaded in their effector colours
#include "GlPoints.h"

#include <QElapsedTimer>
#include <functional>
#include <map>

#include "core/Annotation.h"
#include "core/DrawOrder.h"
#include "core/Diagram.h"           // card 65D: materials' patterns
#include "core/DiagramMaterials.h"
#include <unordered_map>
#include "core/Dimension.h"
#include "core/Hatch.h"
#include "core/AnnotationStyles.h"
#include "core/Linetypes.h"
#include "core/CurvatureAnalysis.h"
#include "core/CurvatureGraph.h"
#include "core/DraftAngle.h"
#include "core/Thickness.h"
#include "core/Direction.h"

#include "core/Framing.h"

#include "core/ControlPoints.h"
#include "core/Meshing.h"
#include "core/Clash.h"

#include <QActionGroup>
#include <QApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QBuffer>
#include <QMimeData>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QScreen>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include "core/Picking.h"
#include "core/Print.h"
#include "core/Shadows.h"
#include "core/SketchPicking.h"
#include "core/SubDPicking.h"
#include "core/SubD.h"
#include "core/SubDView.h"
#include "core/SketchInfer.h"
#include <algorithm>
#include <cstring>
#include <deque>
#include <chrono>
#include <cmath>

namespace {

// 修正 2026-11-19 (user: Top, Front and Right would not zoom out further on a house modelled in millimetres): how far a
// view may zoom. A parallel view's scale (screen pixels per model unit) was kept at 0.01 or more, so a view 500 pixels
// wide showed at most 50,000 units (50 m in millimetres); now a model kilometres across in millimetres fits, and the
// other way a tenth of a micrometre fills the view. The Perspective camera's distance alike.
constexpr double kMinScale = 1e-6, kMaxScale = 1e8;
constexpr double kMinDistance = 1e-4, kMaxDistance = 1e10;
const QColor kBackground(158, 163, 170);
const QColor kMinor(150, 155, 162);
const QColor kMajor(138, 143, 150);
// DNURBS's own axis colours (x vermilion, y teal green, z indigo): the usual red / green / blue order,
// in tones of its own. Used by the grid axes, the gumball and the axis icon alike.
const QColor kAxis[3] = {QColor(229, 83, 46), QColor(18, 163, 131), QColor(91, 84, 217)};
const QColor kAxisX(229, 83, 46, 215);  // grid axes: the same, a little lighter
const QColor kAxisY(18, 163, 131, 215);
const QColor kPreview(40, 40, 40);
const QColor kSelected(255, 214, 0);
std::array<float, 3> rgbOf(const QColor& c) { return {float(c.redF()), float(c.greenF()), float(c.blueF())}; }
const QColor kHighlight(31, 111, 235);  // the curve icons' blue
constexpr float kPointSize = 5.f;  // point objects: round dots this many pixels across, with a thin rim

ON_Plane planeFor(ViewportWidget::View v)
{
    switch (v) {
    case ViewportWidget::View::Front: return ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis);
    case ViewportWidget::View::Right: return ON_Plane(ON_3dPoint::Origin, ON_3dVector::YAxis, ON_3dVector::ZAxis);
    default: return ON_xy_plane;  // Top and Perspective draw on the world XY plane
    }
}
}  // namespace

ViewportWidget::ViewportWidget(View view, const QString& title, QWidget* parent)
    : QOpenGLWidget(parent), m_view(view), m_title(title), m_viewPlane(planeFor(view)), m_cplane(planeFor(view))
{
    setMouseTracking(true);
    setMinimumSize(160, 120);
    if (view == View::Perspective) m_mode = DisplayMode::Shaded;  // the usual habit: shaded in perspective
    m_homeView = view;
    m_homeTitle = title;
    m_settleTimer.setSingleShot(true);
    m_settleTimer.setInterval(500);
    connect(&m_settleTimer, &QTimer::timeout, this, [this] { commitView(); });
    m_titleMenuTimer.setSingleShot(true);
    connect(&m_titleMenuTimer, &QTimer::timeout, this, &ViewportWidget::showTitleMenu);
    // Universal construction planes (card B-A): a new viewport takes the one they all share.
    if (s_universalCPlanes && !peers().empty()) m_cplane = peers().front()->m_cplane;
    peers().push_back(this);
}

std::vector<ViewportWidget*>& ViewportWidget::peers()
{
    static std::vector<ViewportWidget*> all;
    return all;
}

bool ViewportWidget::s_universalCPlanes = false;

void ViewportWidget::setUniversalCPlanes(bool on, const ViewportWidget* from)
{
    s_universalCPlanes = on;
    if (!on || !from) return;
    for (ViewportWidget* v : peers())
        if (v != from) v->setCPlaneHere(from->m_cplane, true);
}

void ViewportWidget::setCPlane(const ON_Plane& plane, bool remember)
{
    if (!plane.IsValid()) return;
    setCPlaneHere(plane, remember);
    // Universal construction planes: every viewport has the same one.
    if (s_universalCPlanes)
        for (ViewportWidget* v : peers())
            if (v != this) v->setCPlaneHere(plane, remember);
}

void ViewportWidget::setCPlaneHere(const ON_Plane& plane, bool remember)
{
    if (remember) {
        m_cplaneBack.push_back(m_cplane);
        if (m_cplaneBack.size() > 50) m_cplaneBack.erase(m_cplaneBack.begin());  // the last 50 (docs/commands/cplane.md)
        m_cplaneForward.clear();
    }
    m_cplane = plane;
    update();
}

bool ViewportWidget::stepCPlane(int step)
{
    auto& from = step < 0 ? m_cplaneBack : m_cplaneForward;
    auto& to = step < 0 ? m_cplaneForward : m_cplaneBack;
    if (from.empty()) return false;
    to.push_back(m_cplane);
    m_cplane = from.back();
    from.pop_back();
    update();
    if (s_universalCPlanes)
        for (ViewportWidget* v : peers())
            if (v != this) v->setCPlaneHere(m_cplane, false);
    return true;
}

void ViewportWidget::setDisplayMode(DisplayMode m)
{
    m_mode = m;
    m_shadeRestore.reset();  // Shade's temporary mode ends with any other choice (toggleShade sets it again)
    update();
}

const std::vector<ViewportWidget::DisplayMode>& ViewportWidget::displayModes()
{
    static const std::vector<DisplayMode> all{DisplayMode::Wireframe, DisplayMode::Shaded,     DisplayMode::Ghosted, DisplayMode::XRay,
                                              DisplayMode::Arctic,    DisplayMode::Monochrome, DisplayMode::Pen,
                                              DisplayMode::Sketch,    DisplayMode::Technical,  DisplayMode::Artistic,
                                              DisplayMode::Rendered,  DisplayMode::Balloon};
    return all;
}

QString ViewportWidget::displayModeName(DisplayMode m)
{
    switch (m) {
    case DisplayMode::Wireframe: return QStringLiteral("Wireframe");
    case DisplayMode::Shaded: return QStringLiteral("Shaded");
    case DisplayMode::Ghosted: return QStringLiteral("Ghosted");
    case DisplayMode::XRay: return QStringLiteral("X-Ray");
    case DisplayMode::Arctic: return QStringLiteral("Arctic");
    case DisplayMode::Monochrome: return QStringLiteral("Monochrome");
    case DisplayMode::Pen: return QStringLiteral("Pen");
    case DisplayMode::Sketch: return QStringLiteral("Sketch");
    case DisplayMode::Technical: return QStringLiteral("Technical");
    case DisplayMode::Artistic: return QStringLiteral("Artistic");
    case DisplayMode::Rendered: return QStringLiteral("Rendered");
    case DisplayMode::Balloon: return QStringLiteral("Balloon");
    }
    return {};
}

std::optional<ViewportWidget::DisplayMode> ViewportWidget::displayModeNamed(const QString& name)
{
    const QString n = QString(name).remove(u'-').remove(u'_').remove(u' ').toLower();
    for (DisplayMode m : displayModes())
        if (displayModeName(m).remove(u'-').toLower() == n) return m;
    return std::nullopt;
}

QColor ViewportWidget::backgroundColour() const
{
    if (m_layoutRole == 1) return QColor(146, 148, 152);  // round the paper (docs/commands/layouts_details.md)
    if (m_layoutRole == 2) return QColor(255, 255, 255);  // a detail: the paper
    if (m_mode == DisplayMode::Sketch) return QColor(238, 242, 245);  // a light, cool white (the flat views)
    if (m_mode == DisplayMode::Artistic) return QColor(251, 248, 241);   // paper (its grain laid over in paintScene)
    if (m_mode == DisplayMode::Rendered) return QColor(222, 232, 242);   // the sky's middle (a gradient in paintScene)
    if (m_mode == DisplayMode::Balloon) return QColor(231, 231, 231);    // a light studio grey (docs/commands/balloon.md)
    return m_mode == DisplayMode::Arctic || m_mode == DisplayMode::Pen || m_mode == DisplayMode::Technical ? QColor(255, 255, 255)
                                                                                                          : kBackground;
}

// ---------------------------------------------------------------- docs/commands/display_modes_more.md

namespace {
bool g_flatShade = false;
// The modes drawn with black (or pencil) lines on light faces: an object's edges alone, its outline from the faces.
bool drawnInInk(ViewportWidget::DisplayMode m)
{
    using M = ViewportWidget::DisplayMode;
    return m == M::Arctic || m == M::Pen || m == M::Sketch || m == M::Technical || m == M::Artistic;
}
// Card 59D2: an object made by one of 59B's flowing-form generators (their results carry flow.made): drawn as its
// smooth form, not its patch seams.
bool flowForm(const dn::Object& o)
{
    return std::any_of(o.userStrings.begin(), o.userStrings.end(), [](const auto& kv) { return kv.first == "flow.made"; });
}
// Technical and Artistic: the intersections of the objects drawn so, worked out on their display meshes (Clash) and
// kept while those meshes are the same.
struct IntersectionCache {
    std::vector<std::weak_ptr<const dn::DisplayMesh>> meshes;
    std::shared_ptr<const std::vector<dn::WireSamples>> lines;
};
IntersectionCache& intersectionCache()
{
    static IntersectionCache c;
    return c;
}
std::shared_ptr<const std::vector<dn::WireSamples>> intersectionLines(const std::vector<std::shared_ptr<const dn::DisplayMesh>>& meshes,
                                                                       const std::vector<bool>& closed)
{
    IntersectionCache& c = intersectionCache();
    bool same = c.lines && c.meshes.size() == meshes.size();
    for (size_t i = 0; same && i < meshes.size(); ++i) same = c.meshes[i].lock() == meshes[i];
    if (same) return c.lines;
    std::vector<dn::ClashObject> objects;
    std::vector<size_t> all;
    for (size_t i = 0; i < meshes.size(); ++i) {
        objects.push_back({meshes[i], closed[i]});
        all.push_back(i);
    }
    auto out = std::make_shared<std::vector<dn::WireSamples>>();
    // Many objects: left out (pairs grow as the square; Technical's outlines and edges still show).
    if (objects.size() >= 2 && objects.size() <= 3000) {
        ON_BoundingBox box;
        for (const auto& m : meshes)
            for (const ON_3dPoint& p : m->vertices) box.Set(p, box.IsValid());
        const double tol = box.IsValid() ? std::max(1e-9, 1e-6 * box.Diagonal().Length()) : 1e-6;
        for (const dn::ClashResult& r : dn::findClashes(objects, all, {}, 0, tol)) {
            if (r.kind != dn::ClashResult::Kind::Intersect) continue;
            for (const ON_Line& l : r.lines) {
                dn::WireSamples w;
                w.exact = true;
                w.pts = {l.from, l.to};
                out->push_back(std::move(w));
            }
        }
    }
    c.meshes.clear();
    for (const auto& m : meshes) c.meshes.push_back(m);
    c.lines = out;
    return out;
}
}  // namespace

ViewportWidget::DisplayMode ViewportWidget::modeOf(const dn::Object& o) const
{
    if (m_whiteModel) return m_mode;
    if (!o.displayMode.empty())
        if (const auto m = displayModeNamed(QString::fromStdString(o.displayMode))) return *m;
    if (m_mode == DisplayMode::Wireframe && m_shadeIds.count(o.id)) return DisplayMode::Shaded;
    return m_mode;
}

bool ViewportWidget::flatShade() { return g_flatShade; }
void ViewportWidget::setFlatShade(bool on) { g_flatShade = on; }

bool ViewportWidget::toggleShade()
{
    if (m_shadeRestore) {
        const DisplayMode back = *m_shadeRestore;
        m_shadeRestore.reset();
        setDisplayMode(back);
        return false;
    }
    const DisplayMode was = m_mode;
    setDisplayMode(DisplayMode::Shaded);
    m_shadeRestore = was;
    return true;
}

void ViewportWidget::setShadeSelected(std::set<dn::ObjectId> ids)
{
    m_shadeIds = std::move(ids);
    update();
}

bool ViewportWidget::objectFacesShown() const
{
    if (facesShown() || !m_doc) return facesShown();
    if (!m_shadeIds.empty()) return true;
    if (!m_doc->anyObjectDisplayMode()) return false;
    for (const dn::Object& o : m_doc->objects())
        if (m_doc->isVisible(o) && modeOf(o) != DisplayMode::Wireframe) return true;
    return false;
}

size_t ViewportWidget::intersectionLineCount() const
{
    const auto& c = intersectionCache();
    return c.lines ? c.lines->size() : 0;
}

void ViewportWidget::clearSketchBackground()
{
    // The model sits on a ground under a sky (the user, 2026-11-15: a display like the quick-sketch modelers'): in
    // Perspective the horizon is where a level line far ahead lands on the screen; the sky light blue at the top fading
    // to almost white at the horizon, the ground a soft grey, in bands of a few pixels. The flat views: a plain light colour.
    if (!perspective()) return;  // the flat views keep the plain light background
    GLint vp[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_VIEWPORT, vp);
    const int H = std::max(vp[3], 1);
    const double r = double(H) / std::max(height(), 1);
    int horizon = -1;  // device pixels from the bottom
    if (perspective()) {
        const Camera cam = camera();
        ON_3dVector level(cam.forward.x, cam.forward.y, 0);
        if (level.Unitize()) {
            const ON_3dPoint far = cam.eye + 1e6 * level;
            const ON_2dPoint at = projector()(far);
            if (std::isfinite(at.y)) horizon = std::clamp(int(std::lround(H - at.y * r)), 0, H);
        } else {
            horizon = cam.forward.z < 0 ? H : 0;  // looking straight down: all ground; up: all sky
        }
    }
    const QColor skyTop(168, 204, 230), skyLow(232, 240, 246), groundTop(214, 214, 208), groundLow(196, 196, 190);
    auto mix = [](const QColor& a, const QColor& b, double f) {
        f = std::clamp(f, 0.0, 1.0);
        return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * f), float(a.greenF() + (b.greenF() - a.greenF()) * f),
                                float(a.blueF() + (b.blueF() - a.blueF()) * f));
    };
    glEnable(GL_SCISSOR_TEST);
    const int step = std::max(2, H / 96);
    for (int y = 0; y < H; y += step) {
        QColor c;
        if (horizon < 0) c = mix(skyLow, skyTop, double(y) / H * 0.6);
        else if (y >= horizon) c = mix(skyLow, skyTop, double(y - horizon) / std::max(1, H - horizon));
        else c = mix(groundTop, groundLow, double(horizon - y) / std::max(1, horizon));
        glScissor(vp[0], vp[1] + y, vp[2], std::min(step, H - y));
        glClearColor(float(c.redF()), float(c.greenF()), float(c.blueF()), 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glDisable(GL_SCISSOR_TEST);
}

// Distance along the view direction: from the eye (Perspective) or along the construction plane's
// normal towards the back (orthographic views look along it).
static double viewDistance(bool perspective, const ON_3dPoint& eye, const ON_3dVector& forward, const ON_3dPoint& p)
{
    return perspective ? (p - eye) * forward : ON_3dVector(p) * forward;
}

void ViewportWidget::updateDepthRange()
{
    // Only the objects need depth (the grid is drawn behind everything without it); a tight range keeps
    // depth precise enough that lines lying on a surface do not fight with it.
    ON_BoundingBox box;
    if (m_doc)
        for (const dn::Object& o : m_doc->objects()) box.Union(o.geometry->BoundingBox());
    // BalloonLab's balloons are not objects: their meshes count too, or they are cut by the near and far planes
    // (docs/commands/balloon.md, 修正 2026-11-17: tubes sliced in Perspective).
    for (const dn::Preview::Mesh& pm : m_preview.meshes)
        if (pm.mesh)
            for (const ON_3dPoint& v : pm.mesh->vertices) box.Set(v, box.IsValid());
    // The node graph's results (batch 21, docs/commands/nodes.md) are not objects either.
    for (const dn::Preview::Mesh& pm : m_nodePreview.meshes)
        if (pm.mesh)
            for (const ON_3dPoint& v : pm.mesh->vertices) box.Set(v, box.IsValid());
    for (const dn::PreviewMarks& m : m_nodePreview.marks) {
        for (const auto& c : m.curves)
            if (c) box.Union(c->BoundingBox());
        for (const ON_3dPoint& d : m.dots) box.Set(d, box.IsValid());
    }
    if (!box.IsValid()) box.Set(m_target, false);
    // 2026-12-15 (the user: the shadows on the ground cut off by a straight line): with shadows on the ground, where they
    // fall too (as the ground's shadow is laid, drawGroundShadow): a low sun throws them well beyond the objects, past
    // the far plane.
    if (const dn::ShadowSettings& sun = dn::shadowSettings(); sun.on && sun.ground && m_depth && m_mode != DisplayMode::Ghosted &&
                                                              m_mode != DisplayMode::XRay && box.IsValid())
        if (const std::optional<ON_3dVector> toSun = dn::sunDirection(sun); toSun && toSun->z > 1e-3) {
            ON_3dPoint corner[8];
            box.GetCorners(corner);
            for (const ON_3dPoint& q : corner) {
                box.Set(ON_3dPoint(q.x, q.y, 0), true);
                if (q.z > 0) box.Set(q - (q.z / toSun->z) * *toSun, true);
            }
        }
    const Camera c = camera();
    const ON_3dVector fwd = perspective() ? c.forward : -m_viewPlane.zaxis;
    double lo = ON_DBL_MAX, hi = -ON_DBL_MAX;
    for (int k = 0; k < 8; ++k) {
        const double d = viewDistance(perspective(), c.eye, fwd, box.Corner(k & 1, (k >> 1) & 1, (k >> 2) & 1));
        lo = std::min(lo, d);
        hi = std::max(hi, d);
    }
    // Room either side, so lines nudged towards the viewer (selected, on surfaces) stay inside.
    const double pad = 0.02 * std::max(1.0, hi - lo);
    if (perspective()) {
        m_near = std::max(lo - pad, m_distance * 1e-2);
        m_far = std::max(hi + pad, m_near * 2);
    } else {
        m_near = lo - pad;
        m_far = hi + pad;
    }
}

ON_Line ViewportWidget::viewRay(const QPointF& s) const
{
    if (perspective()) {
        const Camera c = camera();
        const ON_3dVector dir = c.forward + c.right * ((s.x() - width() * 0.5) / c.focal) +
                                c.up * ((height() * 0.5 + c.shiftY - s.y()) / c.focal);
        return ON_Line(c.eye, c.eye + dir);
    }
    // Orthographic views look along their view plane's normal (whatever the construction plane is).
    const ON_3dPoint p = screenToViewPlane(s);
    return ON_Line(p + m_viewPlane.zaxis, p);
}

void ViewportWidget::setGumball(const ON_3dPoint& center, bool extrudable, const ON_Plane& axes)
{
    const bool sameAxes = axes.IsValid() == m_gumballAxes.IsValid() &&
                          (!axes.IsValid() || (axes.xaxis == m_gumballAxes.xaxis && axes.yaxis == m_gumballAxes.yaxis));
    if ((center == m_gumballCenter || (!center.IsValid() && !m_gumballCenter.IsValid())) &&
        extrudable == m_gumballExtrudable && sameAxes)
        return;
    m_gumballCenter = center;
    m_gumballExtrudable = extrudable;
    m_gumballAxes = axes;
    if (!center.IsValid()) m_gumballHover = dn::GumballPart::None;
    update();
}

void ViewportWidget::setGumballHandles(unsigned handles)
{
    if (handles == m_gumballHandles) return;
    m_gumballHandles = handles;
    m_gumballHover = dn::GumballPart::None;
    update();
}

void ViewportWidget::setSubDVertexMarks(bool on)
{
    if (on == m_subdVertexMarks) return;
    m_subdVertexMarks = on;
    update();
}

dn::GumballShape ViewportWidget::gumballShape() const
{
    return gumballShapeAt(m_gumballCenter, m_gumballAxes.IsValid() ? m_gumballAxes : m_cplane);
}

dn::GumballShape ViewportWidget::gumballShapeAt(const ON_3dPoint& center, const ON_Plane& axes) const
{
    constexpr double kPixels = 80;  // the arrows' length on screen
    double perUnit = m_scale;
    if (perspective()) {
        const Camera c = camera();
        perUnit = c.focal / std::max((center - c.eye) * c.forward, 1e-6);
    }
    dn::GumballShape g = dn::gumballShape(ON_Plane(center, axes.xaxis, axes.yaxis), kPixels / perUnit, kPixels, projector());
    g.extrudable = m_gumballExtrudable;
    g.handles = m_gumballHandles;
    return g;
}

void ViewportWidget::setLiveDrag(LiveDrag drag)
{
    m_live = std::move(drag);
    m_liveIds = std::set<dn::ObjectId>(m_live.ids.begin(), m_live.ids.end());
    update();
}

void ViewportWidget::cancelGumballDrag()
{
    if (m_gumballPart == dn::GumballPart::None) return;
    const dn::GumballPart part = m_gumballPart;
    const bool moved = m_gumballMoved;
    m_gumballPart = dn::GumballPart::None;
    m_gumballMoved = false;
    m_leftDown = false;
    if (moved) emit gumballDragged(this, part, m_gumballPress, m_gumballPress, 2);
    update();
}

void ViewportWidget::drawGumball(QPainter& p) const
{
    if (!gumballShown()) return;
    dn::GumballShape g = gumballShape();
    if (m_live.active && m_live.moveGumball) {
        // During a drag the gumball goes with the objects: moved, and turned by a rotation.
        ON_3dPoint c = m_gumballCenter;
        c.Transform(m_live.xf);
        ON_3dVector x = g.frame.xaxis, y = g.frame.yaxis;
        x.Transform(m_live.xf);
        y.Transform(m_live.xf);
        if (x.Unitize() && y.Unitize()) g = gumballShapeAt(c, ON_Plane(c, x, y));
    }
    if (m_live.active && m_live.wedgeFrom.IsValid() && std::abs(m_live.wedgeAngle) > 1e-9) {
        // The angle swept so far: a light wedge from where the drag began to where it is now.
        const ON_3dVector f = m_live.wedgeFrom, side = ON_CrossProduct(m_live.wedgeAxis, f);
        const double r = 0.8 * g.size;
        const int n = std::max(2, int(std::ceil(std::abs(m_live.wedgeAngle) / (ON_PI / 90))));
        QPolygonF wedge;
        auto add = [&](const ON_3dPoint& w) {
            const QPointF s = worldToScreen(w);
            if (std::isfinite(s.x())) wedge << s;
        };
        add(m_gumballCenter);
        for (int i = 0; i <= n; ++i) {
            const double t = m_live.wedgeAngle * i / n;
            add(m_gumballCenter + r * (std::cos(t) * f + std::sin(t) * side));
        }
        p.save();
        p.setPen(QPen(QColor(242, 194, 0), 1.2));
        p.setBrush(QColor(242, 194, 0, 70));
        p.drawPolygon(wedge);
        p.restore();
    }
    const auto project = projector();
    auto at = [&](const ON_3dPoint& w) {
        const ON_2dPoint s = project(w);
        return QPointF(s.x, s.y);
    };
    const QColor* colors = kAxis;
    const QColor lit(242, 194, 0);
    const dn::GumballPart active = m_gumballPart != dn::GumballPart::None ? m_gumballPart : m_gumballHover;
    auto colorOf = [&](dn::GumballPart part, int a) { return part == active ? lit : colors[a]; };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPointF o = at(g.frame.origin);
    static const dn::GumballPart rot[3] = {dn::GumballPart::RotateX, dn::GumballPart::RotateY, dn::GumballPart::RotateZ};
    static const dn::GumballPart pln[3] = {dn::GumballPart::PlaneYZ, dn::GumballPart::PlaneZX, dn::GumballPart::PlaneXY};
    static const dn::GumballPart mov[3] = {dn::GumballPart::MoveX, dn::GumballPart::MoveY, dn::GumballPart::MoveZ};
    static const dn::GumballPart scl[3] = {dn::GumballPart::ScaleX, dn::GumballPart::ScaleY, dn::GumballPart::ScaleZ};
    const bool showMove = g.handles & dn::GumballMoveHandles, showRotate = g.handles & dn::GumballRotateHandles,
               showScale = g.handles & dn::GumballScaleHandles;
    for (int a = 0; a < 3; ++a) {
        if (!g.planeShown[size_t(a)]) continue;
        // Arc round the axis.
        QPolygonF arc;
        for (const ON_3dPoint& w : g.arc(a)) arc << at(w);
        // Thinner than the arrows, so turning and moving handles read apart at a glance.
        p.setPen(QPen(colorOf(rot[a], a), rot[a] == active ? 2.6 : 1.5, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        if (showRotate) p.drawPolyline(arc);
        if (!showMove) continue;
        // Patch between the other two axes.
        const auto q = g.patch(a);
        QColor fill = colorOf(pln[a], a);
        fill.setAlpha(pln[a] == active ? 200 : 130);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawPolygon(QPolygonF({at(q[0]), at(q[1]), at(q[2]), at(q[3])}));
    }
    for (int a = 0; a < 3; ++a) {
        if (!g.axisShown[size_t(a)]) continue;
        const QPointF tip = at(g.tip(a));
        QPointF d = tip - o;
        const double len = std::hypot(d.x(), d.y());
        d /= len;
        const QPointF n(-d.y(), d.x());
        const QColor c = colorOf(mov[a], a);
        if (showMove) {
            p.setPen(QPen(c, mov[a] == active ? 3.2 : 2.2, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(o, tip - d * 10);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawPolygon(QPolygonF({tip, tip - d * 13 + n * 5, tip - d * 13 - n * 5}));
            // Extrude dot on the shaft.
            static const dn::GumballPart ext[3] = {dn::GumballPart::ExtrudeX, dn::GumballPart::ExtrudeY,
                                                   dn::GumballPart::ExtrudeZ};
            if (g.extrudable) {
                const QPointF e = at(g.extrudeDot(a));
                p.setPen(Qt::NoPen);
                p.setBrush(colorOf(ext[a], a));
                const double r = ext[a] == active ? 5.5 : 4.2;
                p.drawEllipse(e, r, r);
            }
        }
        if (!showScale) continue;
        // Scale handle: a dotted line to the far side, ending in a round dot with a white rim (like a point).
        const QPointF b = at(g.scaleBox(a));
        const QColor sc = colorOf(scl[a], a);
        const QPointF toB = b - o;
        const double lb = std::hypot(toB.x(), toB.y());
        const double h = scl[a] == active ? 6.0 : 5.0;
        QPen dash(sc, scl[a] == active ? 2.0 : 1.5, Qt::CustomDashLine, Qt::RoundCap);
        dash.setDashPattern({0.01, 2.6});
        p.setPen(dash);
        p.setBrush(Qt::NoBrush);
        if (lb > h + 6) p.drawLine(o + toB / lb * 6, b - toB / lb * h);
        p.setPen(QPen(QColor(255, 255, 255), 1.5));
        p.setBrush(sc);
        p.drawEllipse(b, h, h);
    }
    // Centre ball: ink with a white rim.
    p.setPen(QPen(QColor(255, 255, 255), 2.0));
    p.setBrush(active == dn::GumballPart::Center ? lit : QColor(43, 47, 54));
    if (showMove) p.drawEllipse(o, 5.5, 5.5);
    else p.drawEllipse(o, 3.5, 3.5);  // where it turns or scales round
    p.restore();
}

double ViewportWidget::distanceFromViewer(const ON_3dPoint& p) const
{
    if (perspective()) {
        const Camera c = camera();
        return (p - c.eye) * c.forward;
    }
    return ON_3dVector(p) * (-m_viewPlane.zaxis);
}

// Depth must stay inside -1 .. 1 or the GPU cuts the line off (a nudge towards the viewer at the
// nearest point of the scene would otherwise go past the near end).
static float keepInRange(float z) { return std::clamp(z, -0.99999f, 0.99999f); }

float ViewportWidget::depthOf(const ON_3dPoint& p) const
{
    const Camera c = camera();
    if (perspective()) {
        // 1/d is linear across the screen, so depth interpolates correctly in triangles and lines.
        // Lines on objects come a hair (0.1 % of the distance) towards the viewer, so the faceted
        // surface under them never hides them.
        const double d = std::max((p - c.eye) * c.forward * (m_lineLift ? 0.999 : 1.0), m_near);
        return keepInRange(float(2.0 * (1.0 / m_near - 1.0 / d) / (1.0 / m_near - 1.0 / m_far) - 1.0) - m_depthBias);
    }
    const double d = ON_3dVector(p) * (-m_viewPlane.zaxis) - (m_lineLift ? 1e-3 * (m_far - m_near) : 0.0);
    return keepInRange(float(2.0 * (d - m_near) / (m_far - m_near) - 1.0) - m_depthBias);
}

double ViewportWidget::focalFor(double w, double h) const
{
    // A 35 mm frame is 36 x 24 mm: the lens over half the shorter side (12 mm) is the focal length over half the view's
    // shorter side in pixels; in two-point perspective always across (its height changes with the shift).
    const double half = 0.5 * std::max(1.0, m_twoPoint ? w : std::min(w, h));
    return std::clamp(m_lens, 1.0, 10000.0) / 12.0 * half;
}

ViewportWidget::Camera ViewportWidget::camera() const
{
    // Worked out again only when the view changes: drawing asks for it for every point.
    // While capturing, the lens is worked out for the screen view's size enlarged (see capture()).
    const double lensHeight = m_capture ? m_capture->focalHeight : double(std::max(height(), 1));
    const double lensWidth = m_capture ? m_capture->focalWidth : double(std::max(width(), 1));
    const std::array<double, 12> key{m_yaw, m_pitch, m_distance, m_target.x, m_target.y, m_target.z, lensHeight, lensWidth,
                                     m_lens, m_roll, m_twoPoint ? 1.0 : 0.0, 0.0};
    if (m_cameraKey && *m_cameraKey == key) return m_cameraCache;
    const double yaw = m_yaw * ON_PI / 180.0, pitch = m_pitch * ON_PI / 180.0;
    const ON_3dVector toEye(std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch));
    Camera c;
    c.eye = m_target + m_distance * toEye;
    c.forward = -toEye;
    // Sideways from the turn alone, so orbiting carries on smoothly over the top and underneath.
    c.right = ON_3dVector(-std::sin(yaw), std::cos(yaw), 0);
    c.up = ON_CrossProduct(c.right, c.forward);
    c.focal = focalFor(lensWidth, lensHeight);
    if (m_twoPoint && std::abs(std::cos(pitch)) > 1e-6) {
        // Looking level: the picture plane stands upright, and is moved down (or up) so the target stays in the middle.
        const double flip = std::cos(pitch) < 0 ? -1.0 : 1.0;
        const ON_3dVector level = flip * ON_3dVector(-std::cos(yaw), -std::sin(yaw), 0);
        c.forward = level;
        c.up = ON_3dVector::ZAxis;
        c.right = ON_CrossProduct(c.forward, c.up);
        const ON_3dVector toTarget = m_target - c.eye;
        const double ahead = toTarget * c.forward;
        if (ahead > 1e-12) c.shiftY = c.focal * (toTarget * c.up) / ahead;
    }
    if (m_roll != 0 && !m_twoPoint) {
        // Tilted about the line of sight: right and up turned anticlockwise as seen by the viewer.
        const double r = m_roll * ON_PI / 180.0;
        const ON_3dVector right = c.right, up = c.up;
        c.right = std::cos(r) * right + std::sin(r) * up;
        c.up = -std::sin(r) * right + std::cos(r) * up;
    }
    m_cameraKey = key;
    m_cameraCache = c;
    return c;
}

void ViewportWidget::pan(const QPointF& d)
{
    if (!perspective()) {
        m_pan += d;
        return;
    }
    // Move the target so the model follows the cursor at the target's depth.
    const Camera c = camera();
    const double unitsPerPixel = m_distance / c.focal;
    m_target = m_target + (-c.right * d.x() + c.up * d.y()) * unitsPerPixel;
}

void ViewportWidget::orbit(double dx, double dy)
{
    // Dragging right turns the model to the right; dragging up looks at it from lower down.
    const double k = 0.4 * dn::viewOptions().rotateSpeed;  // Settings > View (card document_settings)
    m_yaw -= dx * k;
    m_pitch += dy * k;  // no stop at the top or bottom: over the top the view turns upside down
    if (m_pitch > 180) m_pitch -= 360;
    if (m_pitch <= -180) m_pitch += 360;
    update();
}

void ViewportWidget::setViewState(const ViewState& s)
{
    m_scale = s.scale;
    m_pan = s.pan;
    m_target = s.target;
    m_distance = s.distance;
    m_yaw = s.yaw;
    m_pitch = s.pitch;
    m_lens = std::clamp(s.lens, 1.0, 10000.0);
    m_roll = s.roll;
    m_twoPoint = s.twoPoint;
    m_cameraKey.reset();
    if (s.mode != m_mode) setDisplayMode(s.mode);
    update();
}

// ---------------------------------------------------------------- view commands (docs/commands/view_navigation.md)

namespace {
bool samePlane(const ON_Plane& a, const ON_Plane& b)
{
    return a.origin.DistanceTo(b.origin) < 1e-9 && (a.xaxis - b.xaxis).Length() < 1e-9 && (a.yaxis - b.yaxis).Length() < 1e-9;
}

// The world views by name: the plane a parallel view looks at (its normal towards the viewer).
std::optional<ON_Plane> worldViewPlane(const QString& name)
{
    const QString n = name.toLower();
    const ON_3dVector X = ON_3dVector::XAxis, Y = ON_3dVector::YAxis, Z = ON_3dVector::ZAxis;
    if (n == u"top") return ON_Plane(ON_3dPoint::Origin, X, Y);
    if (n == u"bottom") return ON_Plane(ON_3dPoint::Origin, X, -Y);
    if (n == u"front") return ON_Plane(ON_3dPoint::Origin, X, Z);
    if (n == u"back") return ON_Plane(ON_3dPoint::Origin, -X, Z);
    if (n == u"right") return ON_Plane(ON_3dPoint::Origin, Y, Z);
    if (n == u"left") return ON_Plane(ON_3dPoint::Origin, -Y, Z);
    // The isometric corners (docs/commands/iso_views_capture.md): looking down from (sx, sy, 1), x across the screen
    // level, so the three world axes are equally foreshortened.
    const int sx = n == u"northeast" || n == u"southeast" ? 1 : n == u"northwest" || n == u"southwest" ? -1 : 0;
    const int sy = n == u"northeast" || n == u"northwest" ? 1 : n == u"southeast" || n == u"southwest" ? -1 : 0;
    if (sx && sy) {
        ON_3dVector toViewer(sx, sy, 1), across(-sy, sx, 0);
        toViewer.Unitize();
        across.Unitize();
        return ON_Plane(ON_3dPoint::Origin, across, ON_CrossProduct(toViewer, across));
    }
    return std::nullopt;
}

bool isIsometric(const QString& name)
{
    const QString n = name.toLower();
    return n == u"northeast" || n == u"northwest" || n == u"southeast" || n == u"southwest";
}

QString capitalised(const QString& s) { return s.left(1).toUpper() + s.mid(1).toLower(); }
}  // namespace

bool ViewportWidget::ViewSnapshot::operator==(const ViewSnapshot& o) const
{
    const ViewState &a = state, &b = o.state;
    return view == o.view && title == o.title && samePlane(viewPlane, o.viewPlane) && a.scale == b.scale && a.pan == b.pan &&
           a.target.DistanceTo(b.target) < 1e-12 && a.distance == b.distance && a.yaw == b.yaw && a.pitch == b.pitch &&
           a.lens == b.lens && a.roll == b.roll && a.twoPoint == b.twoPoint;
}

ViewportWidget::ViewSnapshot ViewportWidget::snapshot() const { return {viewState(), m_view, m_title, m_viewPlane}; }

void ViewportWidget::restore(const ViewSnapshot& s)
{
    m_view = s.view;
    m_title = s.title;
    m_viewPlane = s.viewPlane;
    ViewState v = s.state;
    v.mode = m_mode;  // the display mode is not part of the view's history
    setViewState(v);
}

void ViewportWidget::commitView()
{
    m_settleTimer.stop();
    const ViewSnapshot now = snapshot();
    if (!m_settled) {
        m_settled = now;
        return;
    }
    if (*m_settled == now) return;
    m_viewBack.push_back(*m_settled);
    if (m_viewBack.size() > 50) m_viewBack.erase(m_viewBack.begin());  // the last 50 (docs/commands/view_navigation.md)
    m_viewForward.clear();
    m_settled = now;
}

bool ViewportWidget::stepView(int step)
{
    commitView();  // a wheel turn still settling counts first
    auto& from = step < 0 ? m_viewBack : m_viewForward;
    auto& to = step < 0 ? m_viewForward : m_viewBack;
    if (from.empty()) return false;
    to.push_back(snapshot());
    restore(from.back());
    from.pop_back();
    m_settled = snapshot();
    return true;
}

bool ViewportWidget::setNamedView(const QString& name, bool cplaneSide)
{
    if (refuseLocked()) return false;  // LockViewport (docs/commands/camera_views.md)
    commitView();
    const QString n = name.toLower();
    if (n == u"perspective") {
        m_view = View::Perspective;
        m_title = QStringLiteral("Perspective");
        const ViewState home;
        m_yaw = home.yaw;
        m_pitch = home.pitch;
        m_cameraKey.reset();
        if (!cplaneSide && !s_universalCPlanes) setCPlane(planeFor(View::Perspective));
        commitView();
        update();
        return true;
    }
    const auto world = worldViewPlane(n);
    if (!world) return false;
    ON_Plane look = *world;
    if (cplaneSide) {
        // The same side of the construction plane as the world view is of the world: its axes in place of the world's.
        ON_Xform toCPlane;
        toCPlane.Rotation(ON_xy_plane, m_cplane);
        look.Transform(toCPlane);
    }
    // A parallel view: Top, Front and Right are the kinds this viewport draws; Bottom, Back and Left look from the
    // other side with a view plane of their own.
    m_view = n == u"front" || n == u"back" ? View::Front : n == u"right" || n == u"left" ? View::Right : View::Top;
    m_title = cplaneSide ? QStringLiteral("CPlane %1").arg(capitalised(n)) : capitalised(n);
    m_viewPlane = ON_Plane(ON_3dPoint::Origin, look.xaxis, look.yaxis);
    if (!cplaneSide && !s_universalCPlanes) setCPlane(*world);
    m_cameraKey.reset();
    commitView();
    update();
    return true;
}

ON_Plane ViewportWidget::standardCPlane() const
{
    const QString base = QString(m_title).remove(u'*');
    if (isIsometric(base)) return ON_xy_plane;  // an isometric view draws on the world's Top
    if (const auto world = worldViewPlane(base)) return *world;
    return planeFor(m_view);
}

void ViewportWidget::plan()
{
    if (refuseLocked()) return;  // LockViewport (docs/commands/camera_views.md)
    commitView();
    if (perspective()) {
        // From straight above the construction plane: the camera turned so it looks down its normal at its origin.
        const ON_3dVector z = m_cplane.zaxis;
        m_pitch = std::asin(std::clamp(z.z, -1.0, 1.0)) * 180.0 / ON_PI;
        if (std::abs(z.z) < 1 - 1e-9) m_yaw = std::atan2(z.y, z.x) * 180.0 / ON_PI;
        m_target = m_cplane.origin;
        m_cameraKey.reset();
    } else {
        // Square on to it; the title keeps its name, marked when that is no longer the named view.
        const QPointF before = worldToScreen(m_cplane.origin);
        m_viewPlane = ON_Plane(ON_3dPoint::Origin, m_cplane.xaxis, m_cplane.yaxis);
        const QPointF after = worldToScreen(m_cplane.origin);
        m_pan += before - after;
        const auto world = worldViewPlane(QString(m_title).remove(u'*'));
        const QString base = QString(m_title).remove(u'*');
        m_title = world && samePlane(*world, ON_Plane(ON_3dPoint::Origin, m_viewPlane.xaxis, m_viewPlane.yaxis)) ? base : base + u'*';
    }
    commitView();
    update();
}

void ViewportWidget::resetView()
{
    commitView();
    m_view = m_homeView;
    m_title = m_homeTitle;
    m_viewPlane = planeFor(m_homeView);
    if (!s_universalCPlanes && !samePlane(m_cplane, planeFor(m_homeView))) setCPlane(planeFor(m_homeView));
    ViewState home;
    home.mode = m_mode;
    setViewState(home);
    commitView();
}

// ---------------------------------------------------------------- named views (docs/commands/named_views.md)

namespace {
qint64 nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

ON_3dmView ViewportWidget::namedView(const QString& name) const
{
    ON_3dmView v;
    ON_Viewport& vp = v.m_vp;
    const double w = std::max(width(), 1), h = std::max(height(), 1);
    vp.SetScreenPort(0, int(w), int(h), 0);
    if (perspective()) {
        const Camera c = camera();
        vp.SetProjection(ON::perspective_view);
        vp.SetCameraLocation(c.eye);
        vp.SetCameraDirection(c.forward);
        vp.SetCameraUp(c.up);
        // The lens as a frustum: at the near distance, half the view across over the focal length in pixels.
        const double n = std::max(1e-3 * m_distance, 1e-6), f = 1e4 * m_distance;
        // Two-point perspective: the picture's middle off the line of sight (the frustum taller on one side), the camera's
        // up kept upright (docs/commands/camera_views.md).
        const double top = n * (0.5 * h + c.shiftY) / c.focal, bottom = -n * (0.5 * h - c.shiftY) / c.focal;
        vp.SetFrustum(-n * 0.5 * w / c.focal, n * 0.5 * w / c.focal, bottom, top, n, f);
        if (m_twoPoint) {
            // How openNURBS (and Rhino) know a two-point view: the up locked, the frustum symmetric across only.
            vp.SetCameraUpLock(true);
            vp.SetFrustumLeftRightSymmetry(true);
            vp.SetFrustumTopBottomSymmetry(false);
        }
        vp.SetTargetPoint(m_target);
    } else {
        // Looking along the view plane's normal at the point in the middle of the view, from far enough back.
        const ON_3dPoint centre = screenToViewPlane(QPointF(w * 0.5, h * 0.5));
        ON_BoundingBox box;
        if (m_doc)
            for (const dn::Object& o : m_doc->objects()) box.Union(o.geometry->BoundingBox());
        const double back = std::max(1000.0, box.IsValid() ? 2 * box.Diagonal().Length() + centre.DistanceTo(box.Center()) : 0.0);
        vp.SetProjection(ON::parallel_view);
        vp.SetCameraLocation(centre + back * m_viewPlane.zaxis);
        vp.SetCameraDirection(-m_viewPlane.zaxis);
        vp.SetCameraUp(m_viewPlane.yaxis);
        const double hw = 0.5 * w / m_scale, hh = 0.5 * h / m_scale;
        vp.SetFrustum(-hw, hw, -hh, hh, 1e-3 * back, 3 * back);
        vp.SetTargetPoint(centre);
    }
    v.m_name = ON_wString(qUtf8Printable(name.isEmpty() ? m_title : name));
    v.m_view_type = ON::model_view_type;
    v.m_cplane = ON_3dmConstructionPlane(m_cplane);
    dn::gridToView(m_grid, v);  // its grid with it (docs/commands/grid_snap.md)
    v.m_bLockedProjection = m_locked;
    dn::putViewBitmap(m_viewBitmap ? &*m_viewBitmap : nullptr, v);  // batch 19: its background bitmap (views_windows.md)
    return v;
}

void ViewportWidget::applyNamedView(const ON_3dmView& v, bool animate)
{
    if (refuseLocked()) return;  // LockViewport (docs/commands/camera_views.md)
    const ON_Viewport& vp = v.m_vp;
    if (!vp.IsValidCameraFrame()) return;
    double l = 0, r = 0, b = 0, t = 0, n = 0, f = 0;
    if (!vp.GetFrustum(&l, &r, &b, &t, &n, &f) || !(r > l) || !(t > b)) return;
    m_animTimer.stop();
    commitView();
    const ViewSnapshot from = snapshot();
    const ON_3dPoint eye = vp.CameraLocation();
    ON_3dVector dir = vp.CameraDirection(), up = vp.CameraUp();
    dir.Unitize();
    ON_3dPoint target = vp.TargetPoint();
    if (!target.IsValid()) target = vp.FrustumCenterPoint(ON_UNSET_VALUE);
    const double w = std::max(width(), 1), h = std::max(height(), 1);
    const QString name = QString::fromUtf8(static_cast<const char*>(ON_String(v.m_name)));
    if (vp.IsPerspectiveProjection() && n > 0) {
        // The saved lens (docs/commands/camera_views.md) and two-point perspective are taken over; the camera keeps its
        // place on the line of sight and its distance to the target is chosen so what the saved frustum showed at the
        // target all shows (the same distance for a view saved here).
        const bool twoPoint = vp.IsTwoPointPerspectiveProjection();
        double lens = 0;
        if (vp.GetCamera35mmLensLength(&lens) && lens > 0 && std::isfinite(lens)) m_lens = std::clamp(lens, 1.0, 10000.0);
        m_twoPoint = twoPoint;
        m_roll = 0;
        double dist = (target - eye) * dir;
        if (!(dist > 0)) dist = std::max(eye.DistanceTo(target), 1e-3);
        const double focal = focalFor(w, h);
        const double halfW = dist * 0.5 * (r - l) / n, halfH = dist * 0.5 * (t - b) / n;
        const double fit = std::max(halfW / (0.5 * w / focal), halfH / (0.5 * h / focal));
        m_view = View::Perspective;
        m_title = QStringLiteral("Perspective");
        m_viewPlane = planeFor(View::Perspective);
        // The point the camera turns round: on the line of sight, as far as the saved target (its middle moved there too
        // when the saved frustum was off centre).
        const ON_3dVector right = ON_CrossProduct(dir, up).UnitVector(), upright = ON_CrossProduct(right, dir).UnitVector();
        m_target = eye + dist * dir + right * (0.5 * (l + r) * dist / n) + upright * (0.5 * (b + t) * dist / n);
        m_distance = std::clamp(fit, kMinDistance, kMaxDistance);
        if (twoPoint) {
            // The camera looks level at a target above or below: the line of sight is from the camera to it.
            ON_3dVector look = m_target - eye;
            m_distance = std::clamp(look.Length(), kMinDistance, kMaxDistance);
            if (look.Unitize()) dir = look;
        }
        m_yaw = std::atan2(-dir.y, -dir.x) * 180.0 / ON_PI;
        m_pitch = std::asin(std::clamp(-dir.z, -1.0, 1.0)) * 180.0 / ON_PI;
        if (std::abs(dir.z) > 1 - 1e-9) m_yaw = std::atan2(-up.y, -up.x) * 180.0 / ON_PI;  // straight down or up: up decides
        else if (!twoPoint) {
            // Tilted (TiltView): how far the saved up is turned from the level one about the line of sight.
            const double yr = m_yaw * ON_PI / 180.0;
            const ON_3dVector right0(-std::sin(yr), std::cos(yr), 0), up0 = ON_CrossProduct(right0, dir);
            const double roll = std::atan2(-(up * right0), up * up0) * 180.0 / ON_PI;
            m_roll = std::abs(roll) < 1e-7 ? 0.0 : roll;
        }
    } else {
        const ON_3dVector z = -dir;
        ON_3dVector x = ON_CrossProduct(up, z);
        if (!x.Unitize()) return;
        const ON_3dVector y = ON_CrossProduct(z, x).UnitVector();
        const ON_Plane look(ON_3dPoint::Origin, x, y);
        // Top, Front, Right ... by name when it is one of them; otherwise the saved view's own name.
        QString title = name;
        for (const char* world : {"Top", "Bottom", "Front", "Back", "Right", "Left"})
            if (samePlane(*worldViewPlane(QString::fromLatin1(world)), look)) title = QString::fromLatin1(world);
        m_view = title == u"Front" || title == u"Back" ? View::Front : title == u"Right" || title == u"Left" ? View::Right : View::Top;
        m_title = title.isEmpty() ? QStringLiteral("Top*") : title;
        m_viewPlane = look;
        m_scale = std::clamp(std::min(w / (r - l), h / (t - b)), kMinScale, kMaxScale);
        const ON_3dPoint centre = eye + x * (0.5 * (l + r)) + y * (0.5 * (b + t));
        m_pan = QPointF(0, 0);
        m_cameraKey.reset();
        m_pan = QPointF(w * 0.5, h * 0.5) - worldToScreen(centre);
    }
    m_cameraKey.reset();
    const ViewSnapshot to = snapshot();
    const bool along = from.view == View::Perspective ? to.view == View::Perspective
                                                      : to.view != View::Perspective && samePlane(from.viewPlane, to.viewPlane);
    if (animate && along && !(from == to)) {
        // From where it was to there over 0.3 s; the history gets the end only.
        m_animFrom = from;
        m_animTo = to;
        m_animStart = nowMs();
        restore(from);
        if (!m_animTimer.interval()) {
            m_animTimer.setInterval(15);
            connect(&m_animTimer, &QTimer::timeout, this, &ViewportWidget::animateStep);
        }
        m_animTimer.start();
        return;
    }
    commitView();
    update();
}

void ViewportWidget::animateStep()
{
    const double t = std::clamp((nowMs() - m_animStart) / 300.0, 0.0, 1.0);
    if (t >= 1) {
        m_animTimer.stop();
        restore(m_animTo);
        commitView();
        return;
    }
    const double k = t * t * (3 - 2 * t);  // eased in and out
    const ViewState &a = m_animFrom.state, &b = m_animTo.state;
    ViewState s = b;
    auto mix = [k](double p, double q) { return p + (q - p) * k; };
    auto mixAngle = [&](double p, double q) {
        double d = std::fmod(q - p, 360.0);
        if (d > 180) d -= 360;
        if (d < -180) d += 360;
        return p + d * k;
    };
    s.target = ON_3dPoint(mix(a.target.x, b.target.x), mix(a.target.y, b.target.y), mix(a.target.z, b.target.z));
    s.distance = a.distance > 0 && b.distance > 0 ? std::exp(mix(std::log(a.distance), std::log(b.distance))) : b.distance;
    s.yaw = mixAngle(a.yaw, b.yaw);
    s.pitch = mixAngle(a.pitch, b.pitch);
    s.scale = a.scale > 0 && b.scale > 0 ? std::exp(mix(std::log(a.scale), std::log(b.scale))) : b.scale;
    s.lens = a.lens > 0 && b.lens > 0 ? std::exp(mix(std::log(a.lens), std::log(b.lens))) : b.lens;
    s.roll = mixAngle(a.roll, b.roll);
    s.pan = QPointF(mix(a.pan.x(), b.pan.x()), mix(a.pan.y(), b.pan.y()));
    ViewSnapshot step = m_animTo;
    step.state = s;
    restore(step);
}

// ---------------------------------------------------------------- cameras (docs/commands/camera_views.md)

double ViewportWidget::viewAngleForLens(double mm) { return dn::viewAngleForLens(mm); }

double ViewportWidget::lensForViewAngle(double degrees) { return dn::lensForViewAngle(degrees); }

void ViewportWidget::setLensLength(double mm, bool dolly)
{
    if (!(mm > 0) || !std::isfinite(mm)) return;
    mm = std::clamp(mm, 1.0, 10000.0);
    commitView();
    if (dolly && perspective()) {
        // What is at the target keeps its size: the distance grows with the lens.
        m_distance = std::clamp(m_distance * mm / m_lens, kMinDistance, kMaxDistance);
    }
    m_lens = mm;
    m_cameraKey.reset();
    commitView();
    update();
}

void ViewportWidget::setRoll(double degrees)
{
    if (!std::isfinite(degrees)) return;
    commitView();
    double r = std::fmod(degrees, 360.0);
    if (r > 180) r -= 360;
    if (r <= -180) r += 360;
    m_roll = std::abs(r) < 1e-9 ? 0.0 : r;
    m_cameraKey.reset();
    commitView();
    update();
}

void ViewportWidget::setTwoPointPerspective(bool on)
{
    if (on == m_twoPoint) return;
    commitView();
    m_twoPoint = on;
    if (on) m_roll = 0;  // a level camera has no tilt
    m_cameraKey.reset();
    commitView();
    update();
}

void ViewportWidget::setLocked(bool on)
{
    if (on == m_locked) return;
    m_locked = on;
    update();
}

bool ViewportWidget::refuseLocked()
{
    if (!m_locked) return false;
    emit lockRefused(this);
    return true;
}

ON_3dPoint ViewportWidget::cameraLocation() const
{
    if (perspective()) return camera().eye;
    return viewCentre() + m_viewPlane.zaxis * 1000.0;
}

bool ViewportWidget::placeCamera(const ON_3dPoint& eye, const ON_3dPoint& target, bool commit)
{
    ON_3dVector look = target - eye;
    if (!eye.IsValid() || !target.IsValid() || !(look.Length() > 1e-9)) return false;
    if (commit) commitView();
    if (!perspective()) {
        m_view = View::Perspective;
        m_title = QStringLiteral("Perspective");
        m_viewPlane = planeFor(View::Perspective);
    }
    const double dist = look.Length();
    look.Unitize();
    m_target = target;
    m_distance = std::clamp(dist, kMinDistance, kMaxDistance);
    m_pitch = std::asin(std::clamp(-look.z, -1.0, 1.0)) * 180.0 / ON_PI;
    if (std::abs(look.z) < 1 - 1e-9) m_yaw = std::atan2(-look.y, -look.x) * 180.0 / ON_PI;
    m_cameraKey.reset();
    if (commit) commitView();
    update();
    return true;
}

bool ViewportWidget::placeTarget(const ON_3dPoint& target)
{
    if (!perspective()) {
        // A parallel view: the point moves to the middle of the view.
        if (!target.IsValid()) return false;
        commitView();
        setParallelFrame(m_scale, target);
        commitView();
        return true;
    }
    return placeCamera(camera().eye, target);
}

void ViewportWidget::walk(double ahead, double aside, double up)
{
    if (!perspective()) return;
    const double yaw = m_yaw * ON_PI / 180.0;
    // Level: walking does not climb when looking up or down (Up and Down do that).
    const ON_3dVector forward(-std::cos(yaw), -std::sin(yaw), 0), right(-std::sin(yaw), std::cos(yaw), 0);
    m_target = m_target + forward * ahead + right * aside + ON_3dVector::ZAxis * up;
    m_cameraKey.reset();
    update();
}

void ViewportWidget::lookAround(double yawDegrees, double pitchDegrees)
{
    if (!perspective()) return;
    // The camera stays; the target turns round it.
    const ON_3dPoint eye = camera().eye;
    m_yaw += yawDegrees;
    m_pitch = std::clamp(m_pitch + pitchDegrees, -89.0, 89.0);
    const double yaw = m_yaw * ON_PI / 180.0, pitch = m_pitch * ON_PI / 180.0;
    const ON_3dVector toEye(std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch));
    m_target = eye - m_distance * toEye;
    m_cameraKey.reset();
    update();
}

void ViewportWidget::turnAboutTarget(double degrees)
{
    if (perspective()) {
        m_yaw += degrees;
        if (m_yaw > 180) m_yaw -= 360;
        if (m_yaw <= -180) m_yaw += 360;
        m_cameraKey.reset();
        update();
        return;
    }
    rotateCamera(degrees, 0);
}

ON_3dPoint ViewportWidget::viewCentre() const
{
    if (perspective()) return m_target;
    return screenToViewPlane(QPointF(width() * 0.5, height() * 0.5));
}

void ViewportWidget::setParallelFrame(double scale, const ON_3dPoint& centre)
{
    if (perspective() || !(scale > 0) || !centre.IsValid()) return;
    m_scale = std::clamp(scale, kMinScale, kMaxScale);
    m_pan = QPointF(0, 0);
    m_pan = QPointF(width() * 0.5, height() * 0.5) - worldToScreen(centre);
    m_cameraKey.reset();
    update();
}

void ViewportWidget::setCameraGlyph(const CameraGlyph& g)
{
    m_glyph = g;
    if (!g.shown) m_glyphDrag = -1;
    update();
}

void ViewportWidget::drawCameraGlyph(QPainter& p) const
{
    if (!m_glyph.shown || perspective()) return;
    const QPointF e = worldToScreen(m_glyph.eye), t = worldToScreen(m_glyph.target);
    if (!std::isfinite(e.x()) || !std::isfinite(t.x())) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor blue(31, 111, 235);
    // The frustum: from the camera to the view's corners at the target's distance, and the frame there.
    p.setPen(QPen(QColor(31, 111, 235, 150), 1.0, Qt::DashLine));
    QPolygonF frame;
    for (const ON_3dPoint& c : m_glyph.corners) {
        const QPointF s = worldToScreen(c);
        if (!std::isfinite(s.x())) continue;
        p.drawLine(e, s);
        frame << s;
    }
    if (frame.size() == 4) {
        frame << frame.front();
        p.drawPolyline(frame);
    }
    // The line of sight, the target (a ring) and the camera (a small body with a lens towards the target).
    p.setPen(QPen(blue, 1.4));
    p.drawLine(e, t);
    p.setBrush(Qt::white);
    p.drawEllipse(t, 5, 5);
    p.drawLine(t + QPointF(-8, 0), t + QPointF(8, 0));
    p.drawLine(t + QPointF(0, -8), t + QPointF(0, 8));
    QPointF d = t - e;
    const double len = std::hypot(d.x(), d.y());
    d = len > 1e-9 ? d / len : QPointF(1, 0);
    const QPointF n(-d.y(), d.x());
    QPolygonF body;
    body << e - d * 9 - n * 6 << e + d * 3 - n * 6 << e + d * 3 + n * 6 << e - d * 9 + n * 6;
    p.setBrush(blue);
    p.drawPolygon(body);
    QPolygonF lens;
    lens << e + d * 3 - n * 3 << e + d * 9 - n * 6 << e + d * 9 + n * 6 << e + d * 3 + n * 3;
    p.drawPolygon(lens);
    p.restore();
}

bool ViewportWidget::setIsometric(const QString& corner)
{
    if (refuseLocked()) return false;  // LockViewport (docs/commands/camera_views.md)
    if (!isIsometric(corner)) return false;
    const auto look = worldViewPlane(corner);
    commitView();
    // Keep what is in the middle of the view there, the same size.
    const QPointF middle(width() * 0.5, height() * 0.5);
    ON_3dPoint centre;
    double scale = m_scale;
    if (perspective()) {
        centre = m_target;
        scale = camera().focal / m_distance;
    } else {
        centre = screenToViewPlane(middle);
    }
    m_view = View::Top;
    m_title = capitalised(corner);
    m_viewPlane = *look;
    m_scale = std::clamp(scale, kMinScale, kMaxScale);
    m_pan = QPointF(0, 0);
    m_pan = middle - worldToScreen(centre);
    m_cameraKey.reset();
    if (!s_universalCPlanes && !samePlane(m_cplane, ON_xy_plane)) setCPlane(ON_xy_plane);
    commitView();
    update();
    return true;
}

double ViewportWidget::pixelsPerUnit() const { return perspective() ? camera().focal / m_distance : m_scale; }

void ViewportWidget::zoomToScale(double pixelsPerUnit)
{
    if (refuseLocked()) return;  // LockViewport (docs/commands/camera_views.md)
    if (!(pixelsPerUnit > 0)) return;
    commitView();
    if (perspective()) {
        m_distance = std::clamp(camera().focal / pixelsPerUnit, kMinDistance, kMaxDistance);
    } else {
        const QPointF middle(width() * 0.5, height() * 0.5);
        const ON_3dPoint centre = screenToViewPlane(middle);
        m_scale = std::clamp(pixelsPerUnit, kMinScale, kMaxScale);
        m_pan = QPointF(0, 0);
        m_pan = middle - worldToScreen(centre);
    }
    m_cameraKey.reset();
    commitView();
    update();
}

namespace {
std::map<QString, double>& calibrations()  // batch 19, views_windows card (Zoom1To1Calibrate)
{
    static std::map<QString, double> m;
    return m;
}
}  // namespace

void ViewportWidget::setCalibratedPixelsPerMm(const QString& screen, double perMm)
{
    if (perMm > 0) calibrations()[screen] = perMm;
    else calibrations().erase(screen);
}

double ViewportWidget::calibratedPixelsPerMm(const QString& screen)
{
    const auto it = calibrations().find(screen);
    return it == calibrations().end() ? 0.0 : it->second;
}

double ViewportWidget::screenPixelsPerMm() const
{
    const QScreen* sc = screen();
    if (!sc) sc = QGuiApplication::primaryScreen();
    if (sc)
        if (const double c = calibratedPixelsPerMm(sc->name()); c > 0) return c;  // Zoom1To1Calibrate
    if (!sc || !(sc->physicalSize().width() > 0)) return 0;
    return sc->geometry().width() / sc->physicalSize().width();
}

QMimeData* ViewportWidget::clipboardData(const QImage& image)
{
    auto* data = new QMimeData;
    data->setImageData(image);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    data->setData(QStringLiteral("image/png"), png);
    return data;
}

double ViewportWidget::captureZoom(QSize view, QSize out)
{
    if (view.width() < 1 || view.height() < 1) return 1;
    return std::min(double(out.width()) / view.width(), double(out.height()) / view.height());
}

std::vector<double> ViewportWidget::pictureKey() const
{
    return {double(int(m_view)), double(int(m_mode)), m_scale,   m_pan.x(), m_pan.y(), m_target.x, m_target.y,
            m_target.z,          m_distance,          m_yaw,     m_pitch,   m_lens,    roll(),     double(QOpenGLWidget::width()),
            double(QOpenGLWidget::height())};
}

QImage ViewportWidget::capture(const CaptureOptions& o, QString* why)
{
    auto fail = [&](const QString& text) {
        if (why) *why = text;
        return QImage();
    };
    const int scale = std::clamp(o.scale, 1, 4);
    if (o.width < 1 || o.height < 1 || o.width > 10000 || o.height > 10000) return fail(qtr("The size must be 1 to 10000 pixels each way."));
    const QSize out(o.width, o.height), px(o.width * scale, o.height * scale);
    // A context of its own on an invisible surface, so a capture works whatever the widget's state (shown or not).
    QSurfaceFormat fmt = context() ? context()->format() : QSurfaceFormat::defaultFormat();
    QOffscreenSurface surface;
    surface.setFormat(fmt);
    surface.create();
    QOpenGLContext gl;
    gl.setFormat(fmt);
    if (!gl.create() || !gl.makeCurrent(&surface)) return fail(qtr("OpenGL is not available to draw the picture."));
    initializeOpenGLFunctions();
    QImage result;
    {
        QOpenGLFramebufferObjectFormat ff;
        ff.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        ff.setSamples(std::max(fmt.samples(), 0));
        QOpenGLFramebufferObject fbo(px, ff);
        if (!fbo.isValid() || !fbo.bind()) {
            gl.doneCurrent();
            return fail(qtr("The picture is too large to draw."));
        }
        // This context's own renderers in place of the widget's while drawing.
        auto lines = std::make_unique<GlLineRenderer>();
        auto overlay = std::make_unique<GlImageOverlay>();
        auto meshes = std::make_unique<GlMeshRenderer>();
        auto clouds = std::make_unique<GlPointCloudRenderer>();
        auto zebra = std::make_unique<GlZebraRenderer>();
        auto shaded = std::make_unique<GlShadedRenderer>();
        shaded->initialize();
        auto wires = std::make_unique<GlWireRenderer>();
        wires->initialize();
        auto effects = std::make_unique<GlScreenEffects>();
        effects->initialize();
        auto pictures = std::make_unique<GlPictureRenderer>();  // batch 19, views_windows card
        pictures->initialize();
        lines->initialize();
        overlay->initialize();
        meshes->initialize();
        clouds->initialize();
        zebra->initialize();
        std::swap(lines, m_lines);
        std::swap(overlay, m_overlay);
        std::swap(meshes, m_meshes);
        std::swap(clouds, m_clouds);
        std::swap(zebra, m_zebra);
        std::swap(shaded, m_shaded);
        std::swap(wires, m_wires);
        std::swap(effects, m_effects);
        std::swap(pictures, m_pictures);
        // The view enlarged about its middle to fill the picture's shape (more shows on the longer side).
        const QSize screen(QOpenGLWidget::width(), QOpenGLWidget::height());
        // With the safe frame shown (docs/commands/render_leftovers.md) the picture is what is inside the frame (all of
        // it, with more round it on the longer side when the shapes differ).
        const QRectF frame = safeFrameShown() ? safeFrameRect() : QRectF();
        const double k = frame.width() >= 1 && frame.height() >= 1
                             ? std::min(double(out.width()) / frame.width(), double(out.height()) / frame.height())
                             : captureZoom(screen, out);
        const double keepScale = m_scale;
        const QPointF keepPan = m_pan;
        dn::Preview keepPreview = std::move(m_preview);  // a capture shows the model, not the running command
        m_preview = dn::Preview();
        m_scale *= k;
        m_pan *= k;
        CaptureState st;
        st.size = out;
        st.scale = scale;
        st.focalHeight = std::max(screen.height(), 1) * k;
        st.focalWidth = std::max(screen.width(), 1) * k;
        st.grid = o.grid;
        st.axes = o.axes;
        // AI render (docs/commands/ai_render.md): drawn in another mode, without the selection's highlight.
        const DisplayMode keepMode = m_mode;
        if (o.mode) m_mode = *o.mode;
        m_hideSelection = o.hideSelection;
        m_whiteModel = o.whiteModel;
        m_smoothJoins = o.smoothJoins;  // card 39G2
        auto draw = [&](const QColor& background) {
            st.background = background;
            m_capture = st;
            m_cameraKey.reset();
            fbo.bind();  // again: reading a multisampled picture back leaves another framebuffer bound
            glViewport(0, 0, px.width(), px.height());
            paintScene();
            glFinish();
            return fbo.toImage(true).convertToFormat(QImage::Format_ARGB32);
        };
        if (o.depth) {
            // A depth picture: drawn shaded into a plain framebuffer whose depth can be read back; the nearest object
            // white, the farthest dark grey, nothing black (as depth-guided picture tools expect).
            QOpenGLFramebufferObjectFormat df;
            df.setAttachment(QOpenGLFramebufferObject::Depth);
            df.setSamples(0);
            QOpenGLFramebufferObject dfbo(px, df);
            if (dfbo.isValid() && dfbo.bind()) {
                m_mode = DisplayMode::Shaded;
                st.background = Qt::black;
                m_capture = st;
                m_cameraKey.reset();
                glViewport(0, 0, px.width(), px.height());
                paintScene();
                glFinish();
                std::vector<float> z(size_t(px.width()) * size_t(px.height()));
                glReadPixels(0, 0, px.width(), px.height(), GL_DEPTH_COMPONENT, GL_FLOAT, z.data());
                const double n = m_near, f = m_far;
                const bool persp = perspective();
                auto linear = [&](float d) { return persp ? 2.0 * n * f / (f + n - (2.0 * d - 1.0) * (f - n)) : n + d * (f - n); };
                double lo = 1e300, hi = -1e300;
                for (float d : z)
                    if (d < 0.99999f) lo = std::min(lo, linear(d)), hi = std::max(hi, linear(d));
                result = QImage(px, QImage::Format_ARGB32);
                for (int y = 0; y < px.height(); ++y) {
                    QRgb* row = reinterpret_cast<QRgb*>(result.scanLine(y));
                    for (int x = 0; x < px.width(); ++x) {
                        const float d = z[size_t(px.height() - 1 - y) * size_t(px.width()) + size_t(x)];  // GL rows go up
                        int g = 0;
                        if (d < 0.99999f) g = int(std::lround(255 - 205 * (linear(d) - lo) / std::max(hi - lo, 1e-12)));
                        row[x] = qRgb(g, g, g);
                    }
                }
                dfbo.release();
            } else if (why) {
                *why = qtr("The depth picture could not be drawn.");
            }
        } else if (!o.transparent) {
            result = draw(o.background ? *o.background : backgroundColour());
        } else {
            // Drawn on black and on white: how much the two differ tells how see-through each pixel is.
            const QImage black = draw(Qt::black), white = draw(Qt::white);
            result = QImage(px, QImage::Format_ARGB32);
            for (int y = 0; y < px.height(); ++y) {
                const QRgb* b = reinterpret_cast<const QRgb*>(black.constScanLine(y));
                const QRgb* w = reinterpret_cast<const QRgb*>(white.constScanLine(y));
                QRgb* r = reinterpret_cast<QRgb*>(result.scanLine(y));
                for (int x = 0; x < px.width(); ++x) {
                    const int diff = (qRed(w[x]) - qRed(b[x]) + qGreen(w[x]) - qGreen(b[x]) + qBlue(w[x]) - qBlue(b[x])) / 3;
                    const int a = std::clamp(255 - diff, 0, 255);
                    auto un = [a](int c) { return a ? std::clamp(c * 255 / a, 0, 255) : 0; };
                    r[x] = qRgba(un(qRed(b[x])), un(qGreen(b[x])), un(qBlue(b[x])), a);
                }
            }
        }
        m_capture.reset();
        m_mode = keepMode;
        m_hideSelection = false;
        m_whiteModel = false;
        m_smoothJoins.reset();
        m_preview = std::move(keepPreview);
        m_scale = keepScale;
        m_pan = keepPan;
        m_cameraKey.reset();
        std::swap(lines, m_lines);
        std::swap(overlay, m_overlay);
        std::swap(meshes, m_meshes);
        std::swap(clouds, m_clouds);
        std::swap(zebra, m_zebra);
        std::swap(shaded, m_shaded);
        std::swap(wires, m_wires);
        std::swap(effects, m_effects);
        std::swap(pictures, m_pictures);
        fbo.release();
        // The capture's renderers go with its context (destroyed here while it is current).
    }
    gl.doneCurrent();
    // Back to the widget's own context's functions.
    if (context()) {
        makeCurrent();
        initializeOpenGLFunctions();
        doneCurrent();
    }
    result.setDevicePixelRatio(1);
    return result;
}

void ViewportWidget::zoomBy(double factor)
{
    if (refuseLocked()) return;  // LockViewport (docs/commands/camera_views.md)
    if (!(factor > 0)) return;
    commitView();
    if (perspective()) {
        m_distance = std::clamp(m_distance / factor, kMinDistance, kMaxDistance);
    } else {
        m_scale = std::clamp(m_scale * factor, kMinScale, kMaxScale);
        m_pan = m_pan * factor;  // about the middle of the view
    }
    commitView();
    update();
}

void ViewportWidget::zoomToRect(const QRectF& rIn, bool target)
{
    if (refuseLocked()) return;  // LockViewport (docs/commands/camera_views.md)
    const QRectF r = rIn.normalized();
    if (r.width() < 2 || r.height() < 2) return;
    commitView();
    const double k = std::min(width() / r.width(), height() / r.height());
    const QPointF c(width() * 0.5, height() * 0.5);
    if (perspective()) {
        // The point under the rectangle's middle, at the target's depth, becomes the target; closer by k.
        const Camera cam = camera();
        const QPointF q = r.center();
        const ON_3dVector dir = cam.forward + cam.right * ((q.x() - c.x()) / cam.focal) + cam.up * ((c.y() + cam.shiftY - q.y()) / cam.focal);
        // 2026-11-22, the user: after a zoom window the view still turned about the old centre. The target goes onto
        // the geometry inside the window (its nearest surfaces), not to the old target's depth in the air in front of
        // or behind it, so turning afterwards turns about what was zoomed to.
        const double depth = depthInRect(r).value_or(m_distance);
        m_target = cam.eye + dir * depth;
        m_distance = std::clamp(dir.Length() * depth / k, kMinDistance, kMaxDistance);
        (void)target;  // in Perspective the middle becomes the target either way
        m_cameraKey.reset();
    } else {
        // The point under the rectangle's middle moves to the middle of the view; closer by k.
        const QPointF q = r.center();
        m_pan = -(q - c - m_pan) * k;
        m_scale = std::clamp(m_scale * k, kMinScale, kMaxScale);
    }
    commitView();
    update();
}

std::optional<double> ViewportWidget::depthInRect(const QRectF& rIn) const
{
    if (!m_doc || !perspective()) return std::nullopt;
    const QRectF r = rIn.normalized();
    const Camera cam = camera();
    std::vector<double> depths;
    auto take = [&](const ON_3dPoint& p) {
        const double d = (p - cam.eye) * cam.forward;
        if (d <= m_distance * 1e-4) return;
        if (r.contains(worldToScreen(p))) depths.push_back(d);
    };
    // The 27 points of a box: corners, the middles of its sides and faces, its centre.
    auto lattice = [&](const ON_BoundingBox& b) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                for (int k = 0; k < 3; ++k)
                    take(ON_3dPoint(b.m_min.x + (b.m_max.x - b.m_min.x) * i / 2, b.m_min.y + (b.m_max.y - b.m_min.y) * j / 2,
                                    b.m_min.z + (b.m_max.z - b.m_min.z) * k / 2));
    };
    // A box on the screen: whether it can have anything inside the rectangle (corners behind the eye: maybe).
    auto overlaps = [&](const ON_BoundingBox& b) {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;  // (QRectF::united skips empty rectangles)
        for (int i = 0; i < 8; ++i) {
            const QPointF p = worldToScreen(b.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
            if (std::isnan(p.x())) return true;
            x0 = std::min(x0, p.x()), y0 = std::min(y0, p.y()), x1 = std::max(x1, p.x()), y1 = std::max(y1, p.y());
        }
        return QRectF(QPointF(x0 - 1, y0 - 1), QPointF(x1 + 1, y1 + 1)).intersects(r);
    };
    size_t budget = 400000;  // surface points evaluated at most: a zoom stays quick in a big model
    for (const dn::Object& o : m_doc->objects()) {
        if (!o.geometry || !m_doc->isVisible(o)) continue;
        ON_BoundingBox box;
        if (!o.geometry->GetTightBoundingBox(box) || !box.IsValid() || !overlaps(box)) continue;
        if (const auto* crv = ON_Curve::Cast(o.geometry.get())) {
            const ON_Interval d = crv->Domain();
            for (int i = 0; i <= 32; ++i) take(crv->PointAt(d.ParameterAt(i / 32.0)));
        } else if (const auto* mesh = ON_Mesh::Cast(o.geometry.get())) {
            const int n = mesh->VertexCount(), step = std::max(1, n / 4000);
            for (int i = 0; i < n; i += step) take(ON_3dPoint(mesh->m_V[i]));
        } else if (const auto* brep = ON_Brep::Cast(o.geometry.get()); brep && budget > 0) {
            for (int f = 0; f < brep->m_F.Count() && budget > 0; ++f) {
                const ON_Surface* srf = brep->m_F[f].SurfaceOf();
                if (!srf) continue;
                const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
                for (int i = 0; i <= 6; ++i)
                    for (int j = 0; j <= 6; ++j) take(srf->PointAt(du.ParameterAt(i / 6.0), dv.ParameterAt(j / 6.0)));
                budget = budget > 49 ? budget - 49 : 0;
            }
        } else if (const auto* srf = ON_Surface::Cast(o.geometry.get()); srf && budget > 0) {
            const ON_Interval du = srf->Domain(0), dv = srf->Domain(1);
            for (int i = 0; i <= 8; ++i)
                for (int j = 0; j <= 8; ++j) take(srf->PointAt(du.ParameterAt(i / 8.0), dv.ParameterAt(j / 8.0)));
            budget = budget > 81 ? budget - 81 : 0;
        } else {
            lattice(box);
        }
    }
    if (depths.empty()) return std::nullopt;
    // The nearer surfaces seen through the window: a low share of the depths (the backs of closed things are further).
    const size_t at = depths.size() / 5;
    std::nth_element(depths.begin(), depths.begin() + long(at), depths.end());
    return depths[at];
}

void ViewportWidget::rotateView(double dx, double dy)
{
    if (perspective()) {
        orbit(dx, dy);
        return;
    }
    const double k = 0.4 * dn::viewOptions().rotateSpeed;  // Settings > View (card document_settings)
    rotateCamera(-dx * k, dy * k);
}

void ViewportWidget::rotateCamera(double yawDegrees, double pitchDegrees)
{
    if (m_layoutRole == 1) return;  // a page stays flat (docs/commands/layouts_details.md)
    if (refuseLocked()) return;  // LockViewport (docs/commands/camera_views.md)
    if (perspective()) {
        m_yaw += yawDegrees;
        m_pitch = std::clamp(m_pitch + pitchDegrees, -179.0, 179.0);
        m_cameraKey.reset();
        update();
        return;
    }
    // A parallel view turns about the point in the middle of the view: about its up direction for left and right,
    // about its across direction for up and down. That point stays where it is on the screen.
    const ON_3dPoint pivot = screenToViewPlane(QPointF(width() * 0.5, height() * 0.5));
    const QPointF before = worldToScreen(pivot);
    ON_Plane p = m_viewPlane;
    p.Rotate(yawDegrees * ON_PI / 180, p.yaxis, ON_3dPoint::Origin);
    p.Rotate(pitchDegrees * ON_PI / 180, p.xaxis, ON_3dPoint::Origin);
    m_viewPlane = ON_Plane(ON_3dPoint::Origin, p.xaxis, p.yaxis);
    m_pan += before - worldToScreen(pivot);
    const QString base = QString(m_title).remove(u'*');
    const auto world = worldViewPlane(base.startsWith(u"CPlane ") ? QString() : base);
    m_title = world && samePlane(*world, m_viewPlane) ? base : base + u'*';
    update();
}

void ViewportWidget::setDragTool(DragTool t)
{
    m_tool = t;
    m_toolDown = false;
    setCursor(t == DragTool::None ? Qt::ArrowCursor : t == DragTool::Pan ? Qt::OpenHandCursor : Qt::CrossCursor);
}

void ViewportWidget::setActive(bool active)
{
    if (m_active == active) return;
    m_active = active;
    update();
}

// ShowObjectSnapsUnderCursor (docs/commands/panels_named.md): the snap's name beside the cursor; on by default.
namespace {
bool g_snapNamesShown = true;
}
void ViewportWidget::setSnapNamesShown(bool on) { g_snapNamesShown = on; }
bool ViewportWidget::snapNamesShown() { return g_snapNamesShown; }
bool ViewportWidget::snapLabelShown() const { return g_snapNamesShown && !m_snapName.isEmpty() && m_snapPoint.IsValid(); }

void ViewportWidget::setSnapMarker(const ON_3dPoint& point, const QString& name)
{
    if (name == m_snapName && (name.isEmpty() || point == m_snapPoint)) return;
    m_snapPoint = point;
    m_snapName = name;
    update();
}

ViewportWidget::NodeWires ViewportWidget::nodePreviewWires(const dn::Preview& preview)
{
    // Card N-A (docs/commands/node_editor_gh.md): each colour's curves as one wire (one buffer on the graphics card), each
    // curve a few starting samples a span (lines and polylines exact) that the card's line drawing refines. Sampled finely
    // for every curve, kept in each view and given a buffer each, 19,000 previewed circles took DNURBS to 1.8 GB.
    NodeWires out;
    for (const dn::PreviewMarks& m : preview.marks) {
        auto all = std::make_shared<std::vector<dn::WireSamples>>();
        all->reserve(m.curves.size());
        for (const auto& c : m.curves) {
            if (!c) continue;
            dn::WireSamples w;
            w.curve = c;
            if (ON_LineCurve::Cast(c.get()) || ON_PolylineCurve::Cast(c.get())) {
                w.pts = dn::displayPoints(*c);
                w.exact = true;
            } else {
                const ON_Interval dom = c->Domain();
                const int n = std::clamp(2 * std::max(c->SpanCount(), 1), 8, 256);
                for (int i = 0; i <= n; ++i) {
                    w.ts.push_back(dom.ParameterAt(double(i) / n));
                    w.pts.push_back(c->PointAt(w.ts.back()));
                }
                for (int i = 0; i < n; ++i) w.mids.push_back(c->PointAt(0.5 * (w.ts[size_t(i)] + w.ts[size_t(i) + 1])));
            }
            if (!w.pts.empty()) all->push_back(std::move(w));
        }
        out.push_back(std::move(all));
    }
    return out;
}

ON_BoundingBox ViewportWidget::nodePreviewBox() const
{
    ON_BoundingBox box;
    for (const dn::Preview::Mesh& pm : m_nodePreview.meshes)
        if (pm.mesh)
            for (const ON_3dPoint& p : pm.mesh->vertices) box.Set(p, box.IsValid());
    for (const dn::PreviewMarks& m : m_nodePreview.marks) {
        for (const auto& c : m.curves)
            if (c) {
                ON_BoundingBox b = c->BoundingBox();  // a NURBS curve's is its control points': near enough to frame
                if (b.IsValid()) box.Union(b);
            }
        for (const ON_3dPoint& p : m.dots) box.Set(p, box.IsValid());
    }
    for (const auto& l : m_nodePreview.labels) box.Set(l.first, box.IsValid());
    return box;
}

void ViewportWidget::setNodePreview(dn::Preview preview, NodeWires wires)
{
    m_nodePreview = std::move(preview);
    m_nodeWires = wires.size() == m_nodePreview.marks.size() ? std::move(wires) : nodePreviewWires(m_nodePreview);
    update();
}

namespace {
std::function<void(const ViewportWidget*, QPainter&)>& handlePainter()  // card 44D
{
    static std::function<void(const ViewportWidget*, QPainter&)> f;
    return f;
}
}  // namespace

void ViewportWidget::setHandlePainter(std::function<void(const ViewportWidget*, QPainter&)> paint) { handlePainter() = std::move(paint); }

namespace {
std::function<void(const ViewportWidget*, QPainter&)>& pointPickPainter()  // card NPICK
{
    static std::function<void(const ViewportWidget*, QPainter&)> f;
    return f;
}
}  // namespace

void ViewportWidget::setPointPickPainter(std::function<void(const ViewportWidget*, QPainter&)> paint) { pointPickPainter() = std::move(paint); }

namespace {
std::function<void(const ViewportWidget*, QPainter&)>& traceryPainter()  // card 47B
{
    static std::function<void(const ViewportWidget*, QPainter&)> f;
    return f;
}
}  // namespace

void ViewportWidget::setTraceryPainter(std::function<void(const ViewportWidget*, QPainter&)> paint) { traceryPainter() = std::move(paint); }

namespace {
std::function<void(const ViewportWidget*, QPainter&)>& fieldPainter()  // card 62D
{
    static std::function<void(const ViewportWidget*, QPainter&)> f;
    return f;
}
}  // namespace

void ViewportWidget::setFieldPainter(std::function<void(const ViewportWidget*, QPainter&)> paint) { fieldPainter() = std::move(paint); }

namespace {
std::function<void(const ViewportWidget*, QPainter&)>& patternPainter()  // card 63A
{
    static std::function<void(const ViewportWidget*, QPainter&)> f;
    return f;
}
}  // namespace

void ViewportWidget::setPatternPainter(std::function<void(const ViewportWidget*, QPainter&)> paint) { patternPainter() = std::move(paint); }

void ViewportWidget::setNodeOverlay(dn::nodes::display::DisplayOverlay overlay)
{
    m_nodeOverlay = std::move(overlay);
    update();
}

void ViewportWidget::setPreview(dn::Preview preview)
{
    if (m_layoutRole && !layoutWorkedIn()) preview = {};  // docs/commands/layouts_details.md: only where worked in
    // Nothing drawn before and nothing now (the cursor moving with no command): no paint. Every mouse move sets every
    // view's preview, and a paint each made a four-view layout of a big model crawl (the hummingbirds, 950,000 faces:
    // 158 ms a move turning the Perspective view, all four views painted each time).
    auto drawsNothing = [](const dn::Preview& p) { return p.empty() && p.labels.empty() && p.quiet.empty() && p.frame.empty() && !p.highlight; };
    const bool same = drawsNothing(m_preview) && drawsNothing(preview);
    m_preview = std::move(preview);
    if (!same) update();
}

QPointF ViewportWidget::axisVector(int axis) const
{
    const ON_3dVector w = axis == 0 ? ON_3dVector::XAxis : axis == 1 ? ON_3dVector::YAxis : ON_3dVector::ZAxis;
    if (perspective()) {
        const Camera c = camera();
        return QPointF(w * c.right, -(w * c.up));  // direction only: used for the axis icon
    }
    // Orthographic: project the world axis onto the view plane's screen axes.
    return QPointF(w * m_viewPlane.xaxis, -(w * m_viewPlane.yaxis)) * m_scale;
}

QPointF ViewportWidget::worldToScreen(const ON_3dPoint& p) const
{
    if (perspective()) {
        const Camera c = camera();
        const ON_3dVector v = p - c.eye;
        const double depth = v * c.forward;
        if (depth <= m_distance * 1e-4) return QPointF(std::nan(""), std::nan(""));
        return QPointF(width() * 0.5 + c.focal * (v * c.right) / depth, height() * 0.5 + c.shiftY - c.focal * (v * c.up) / depth);
    }
    const QPointF c = QPointF(width() * 0.5, height() * 0.5) + m_pan;
    return c + axisVector(0) * p.x + axisVector(1) * p.y + axisVector(2) * p.z;
}

bool ViewportWidget::projectSegment(const ON_3dPoint& a, const ON_3dPoint& b, QPointF& sa, QPointF& sb) const
{
    ON_3dPoint ca, cb;
    return projectSegment(a, b, sa, sb, ca, cb);
}

bool ViewportWidget::projectSegment(const ON_3dPoint& a, const ON_3dPoint& b, QPointF& sa, QPointF& sb, ON_3dPoint& ca,
                                    ON_3dPoint& cb) const
{
    ca = a;
    cb = b;
    if (!perspective()) {
        sa = worldToScreen(a);
        sb = worldToScreen(b);
        return true;
    }
    // Clip against the near plane in camera space before dividing by depth.
    const Camera c = camera();
    const double nearDepth = m_distance * 1e-3;
    const double da = (a - c.eye) * c.forward, db = (b - c.eye) * c.forward;
    if (da < nearDepth && db < nearDepth) return false;
    ON_3dPoint pa = a, pb = b;
    if (da < nearDepth) pa = a + (b - a) * ((nearDepth - da) / (db - da));
    if (db < nearDepth) pb = b + (a - b) * ((nearDepth - db) / (da - db));
    ca = pa;
    cb = pb;
    sa = worldToScreen(pa);
    sb = worldToScreen(pb);
    return std::isfinite(sa.x()) && std::isfinite(sb.x());
}

bool ViewportWidget::clipLine(ON_3dPoint& a, ON_3dPoint& b) const
{
    return !m_clipOn || m_clipPlanes.empty() || dn::clipSegment(m_clipPlanes, a, b);
}

ON_UUID ViewportWidget::viewportId() const
{
    if (!m_doc || m_viewportIndex < 0 || m_viewportIndex >= int(m_doc->viewportIds().size())) return ON_nil_uuid;
    return m_doc->viewportIds()[size_t(m_viewportIndex)];
}

bool ViewportWidget::clippedAway(const ON_3dPoint& p) const { return dn::clippedAway(m_clipPlanes, p); }

bool ViewportWidget::clipObject(const dn::Object& o) const
{
    if (m_clipPlanes.empty() || !o.geometry || dn::isClippingPlane(*o.geometry) || dn::isClippingDrawingMember(o)) return false;
    return dn::clippedAway(m_clipPlanes, o.geometry->BoundingBox().Center());
}

void ViewportWidget::drawSegment(LineBatch& lines, const ON_3dPoint& a0, const ON_3dPoint& b0) const
{
    QPointF sa, sb;
    ON_3dPoint ca, cb;  // the ends after clipping at the near plane: their depth is what is drawn
    ON_3dPoint a = a0, b = b0;
    if (!clipLine(a, b)) return;
    if (!projectSegment(a, b, sa, sb, ca, cb)) return;
    if (m_depth) lines.polyline({sa, sb}, {depthOf(ca), depthOf(cb)});
    else lines.segment(sa, sb);
}

bool ViewportWidget::endOn(const ON_Line& line, const QPointF& s) const
{
    ON_3dVector vd = viewRay(s).Direction(), ld = line.Direction();
    return vd.Unitize() && ld.Unitize() && std::abs(vd * ld) > std::cos(8.0 * ON_PI / 180);
}

ON_3dPoint ViewportWidget::screenToLine(const ON_Line& line, const QPointF& s) const
{
    // A line pointing (nearly) at the viewer, e.g. a height asked for in the view the base was drawn
    // in: its point under the cursor is undefined, so the cursor's distance from the line's start
    // (across the line) is the distance along it instead. The result keeps following the cursor.
    if (endOn(line, s)) {
        const ON_Line ray = viewRay(s);
        ON_3dVector ld = line.Direction();
        if (ld.Unitize()) {
            double t = 0;
            if (!ON_Intersect(ray, ON_Plane(line.from, ld), &t)) return ON_3dPoint::UnsetPoint;
            return line.from + ray.PointAt(t).DistanceTo(line.from) * ld;
        }
    }
    if (perspective()) {
        const Camera c = camera();
        const ON_3dVector dir = c.forward + c.right * ((s.x() - width() * 0.5) / c.focal) +
                                c.up * ((height() * 0.5 + c.shiftY - s.y()) / c.focal);
        double a = 0, b = 0;
        if (!ON_Intersect(ON_Line(c.eye, c.eye + dir), line, &a, &b)) return ON_3dPoint::UnsetPoint;
        return line.PointAt(b);
    }
    // Orthographic: the line's projection is straight and evenly scaled, so solve on screen.
    const QPointF p0 = worldToScreen(line.from), p1 = worldToScreen(line.to);
    const QPointF d = p1 - p0;
    const double len2 = d.x() * d.x() + d.y() * d.y();
    if (len2 < 1e-12) return ON_3dPoint::UnsetPoint;  // the line points straight at the viewer
    const double t = ((s.x() - p0.x()) * d.x() + (s.y() - p0.y()) * d.y()) / len2;
    return line.PointAt(t);
}

void ViewportWidget::zoomTo(const ON_BoundingBox& box)
{
    if (refuseLocked()) return;  // LockViewport (docs/commands/camera_views.md)
    commitView();
    struct After {
        ViewportWidget* v;
        ~After() { v->commitView(); }
    } after{this};
    if (!box.IsValid()) {  // nothing to show: back to the default framing round the origin
        m_scale = 6.0;
        m_pan = QPointF(0, 0);
        m_target = ON_3dPoint::Origin;
        m_distance = 180.0;
    } else if (perspective()) {
        const Camera c = camera();
        const dn::PerspectiveFit f = dn::fitPerspective(box, c.forward, c.right, c.up, c.focal, width(), height());
        m_target = f.target;
        m_distance = f.distance;
    } else {
        const dn::OrthoFit f = dn::fitOrtho(box, m_viewPlane, width(), height());
        m_scale = f.scale;
        m_pan = QPointF(f.panX, f.panY);
    }
    update();
}

ON_3dPoint ViewportWidget::screenToCPlane(const QPointF& s) const
{
    if (perspective()) {
        // Intersect the ray through the pixel with the construction plane, in front of the camera.
        const Camera c = camera();
        const ON_3dVector dir = c.forward + c.right * ((s.x() - width() * 0.5) / c.focal) +
                                c.up * ((height() * 0.5 + c.shiftY - s.y()) / c.focal);
        const double denom = dir * m_cplane.zaxis;
        if (std::abs(denom) < 1e-12) return ON_3dPoint::UnsetPoint;
        const double t = ((m_cplane.origin - c.eye) * m_cplane.zaxis) / denom;
        if (t <= 0) return ON_3dPoint::UnsetPoint;  // the plane is behind the camera along this ray
        return c.eye + t * dir;
    }
    // Parallel views: the point on the view plane under the pixel, then along the view direction onto the
    // construction plane (which need not face the view: docs/commands/cplane.md). Seen edge-on, the nearest point of
    // it.
    const ON_3dPoint onView = screenToViewPlane(s);
    if (!onView.IsValid()) return onView;
    const double denom = m_viewPlane.zaxis * m_cplane.zaxis;
    if (std::abs(denom) < 1e-9) return m_cplane.ClosestPointTo(onView);
    const double t = ((m_cplane.origin - onView) * m_cplane.zaxis) / denom;
    return onView + t * m_viewPlane.zaxis;
}

ON_3dPoint ViewportWidget::screenToViewPlane(const QPointF& s) const
{
    // Solve s = c + u*U + v*V for the view plane's coordinates (u, v).
    const QPointF c = QPointF(width() * 0.5, height() * 0.5) + m_pan;
    const QPointF d = s - c;
    auto planeAxisOnScreen = [this](const ON_3dVector& a) {
        return axisVector(0) * a.x + axisVector(1) * a.y + axisVector(2) * a.z;
    };
    const QPointF U = planeAxisOnScreen(m_viewPlane.xaxis), V = planeAxisOnScreen(m_viewPlane.yaxis);
    const double det = U.x() * V.y() - U.y() * V.x();
    if (std::abs(det) < 1e-12) return ON_3dPoint::UnsetPoint;
    const double u = (d.x() * V.y() - d.y() * V.x()) / det;
    const double v = (U.x() * d.y() - U.y() * d.x()) / det;
    return m_viewPlane.PointAt(u, v);
}

QRect ViewportWidget::titleRect() const
{
    if (m_layoutRole != 0) return {};  // pages and details have no title (docs/commands/layouts_details.md)
    QFont f = font();
    f.setBold(true);
    const int w = QFontMetrics(f).horizontalAdvance(m_title) + 34 + (m_locked ? 16 : 0);
    return QRect(2, 2, w, 22);
}

void ViewportWidget::drawGrid(LineBatch& lines, LineBatch& axes) const
{
    auto at = [this](double u, double v) { return m_cplane.PointAt(u, v); };
    // On the white of Arctic and Pen the grid is fainter.
    const bool white = m_mode == DisplayMode::Arctic || m_mode == DisplayMode::Pen || m_mode == DisplayMode::Technical ||
                       m_mode == DisplayMode::Artistic;
    const QColor minor = white ? QColor(232, 234, 237) : kMinor, major = white ? QColor(214, 217, 221) : kMajor;
    // This viewport's grid (docs/commands/grid_snap.md): its spacing, thick lines and extents.
    const dn::GridSettings g = dn::saneGrid(m_grid);
    const auto offsets = dn::gridLineOffsets(g);
    const double half = offsets.empty() ? g.spacing : offsets.back().first;
    // Sketch and Artistic (a drawing on paper): no grid, the axes alone.
    if (g.showGrid && m_mode != DisplayMode::Sketch && m_mode != DisplayMode::Artistic)
        for (const auto& [d, thick] : offsets) {
            lines.pen(thick ? major : minor, 1);
            drawSegment(lines, at(d, -half), at(d, half));
            drawSegment(lines, at(-half, d), at(half, d));
        }
    if (!g.showAxes) return;
    // Construction-plane axes: positive halves, red for its x axis and green for its y axis.
    QColor ax = kAxisX, ay = kAxisY;
    if (white) ax.setAlpha(110), ay.setAlpha(110);
    axes.pen(ax, 1.2f);
    drawSegment(axes, at(0, 0), at(half, 0));
    axes.pen(ay, 1.2f);
    drawSegment(axes, at(0, 0), at(0, half));
}

void ViewportWidget::setGrid(const dn::GridSettings& g)
{
    const dn::GridSettings sane = dn::saneGrid(g);
    if (sane == m_grid) return;
    m_grid = sane;
    update();
}

dn::Projector ViewportWidget::projector() const
{
    return [this](const ON_3dPoint& w) {
        const QPointF s = worldToScreen(w);
        return ON_2dPoint(s.x(), s.y());
    };
}

void ViewportWidget::drawPoint(LineBatch& lines, const ON_3dPoint& p, const QColor& rim) const
{
    ++m_screenDraws;  // card PERF-DWG
    QPointF s, unused;
    ON_3dPoint c, unusedC;
    if (m_clipOn && dn::clippedAway(m_clipPlanes, p)) return;
    if (projectSegment(p, p, s, unused, c, unusedC)) lines.dot(s, kPointSize, rim, 1.f, m_depth ? depthOf(c) : 0.f);
}

void ViewportWidget::drawPolyline(LineBatch& lines, const std::vector<ON_3dPoint>& pts) const
{
    ++m_screenDraws;  // card PERF-DWG: drawn on the screen's terms (not kept from frame to frame)
    // A single point (a point object, or a point in a preview): a round dot with a white rim.
    if (pts.size() == 1) {
        drawPoint(lines, pts[0], QColor(255, 255, 255));
        return;
    }
    // Connected runs on screen (so dashes run on); a segment cut by the near plane starts a new run.
    std::vector<QPointF> run;
    std::vector<float> depth;
    for (size_t i = 1; i < pts.size(); ++i) {
        QPointF sa, sb;
        ON_3dPoint ca, cb;
        ON_3dPoint a = pts[i - 1], b = pts[i];
        if (!clipLine(a, b)) continue;  // cut away by a clipping plane: the run breaks there
        if (!projectSegment(a, b, sa, sb, ca, cb)) continue;
        if (run.empty() || std::hypot(run.back().x() - sa.x(), run.back().y() - sa.y()) > 1e-6) {
            if (run.size() >= 2) lines.polyline(run, depth);
            run = {sa};
            depth = {m_depth ? depthOf(ca) : 0.f};
        }
        run.push_back(sb);
        depth.push_back(m_depth ? depthOf(cb) : 0.f);
    }
    if (run.size() >= 2) lines.polyline(run, depth);
}

// A mesh with more faces than this shows only its outline in Shaded, and the view says so (drawOverlayRest).
using dn::kMeshWiresUpTo;
// Card 39S: a mesh's face edges shorter on screen than this (pixels) are drawn fainter, down to kMeshWireFadeFloor.
constexpr float kMeshWireFadeBelow = 8.0f;
constexpr float kMeshWireFadeFloor = 0.15f;
// Pen's lines (edges, curves and the outlines of faces), pixels.
constexpr float kPenWidth = 2.0f;

const std::vector<dn::BlockPiece>& ViewportWidget::instancePieces(const dn::Object& o) const
{
    auto mix = [](std::uint64_t h, std::uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h * 0xff51afd7ed558ccdULL;
    };
    if (!m_piecesStamp) {
        std::uint64_t h = mix(0x1234567, m_doc->blocksVersion());
        h = mix(h, std::uint64_t(reinterpret_cast<std::uintptr_t>(m_doc)));
        for (int i = 0; i < int(m_doc->layers().size()); ++i) {
            const dn::Layer& l = m_doc->layers()[size_t(i)];
            h = mix(h, (m_doc->layerShown(i) ? 1u : 0u) | (std::uint64_t(static_cast<unsigned int>(l.color)) << 1));
            h = mix(h, std::uint64_t(std::int64_t(l.linetype)));
        }
        m_piecesStamp = h;
        // Instances gone: let go of their pieces now and then.
        if (m_instancePieces.size() > 2 * m_doc->objects().size() + 64)
            for (auto it = m_instancePieces.begin(); it != m_instancePieces.end();)
                it = it->second.geometry.expired() ? m_instancePieces.erase(it) : std::next(it);
    }
    std::uint64_t stamp = mix(*m_piecesStamp, std::uint64_t(static_cast<unsigned int>(m_doc->displayColor(o))));
    stamp = mix(stamp, std::uint64_t(std::int64_t(o.linetype)));
    stamp = mix(stamp, std::uint64_t(std::int64_t(o.layer)));
    InstancePieces& e = m_instancePieces[o.geometry.get()];
    if (e.stamp != stamp || e.geometry.lock() != o.geometry) {
        e.geometry = o.geometry;
        e.stamp = stamp;
        e.pieces = dn::blockPieces(*m_doc, o);
        e.annotations.reset();
    }
    return e.pieces;
}

const std::vector<std::pair<std::shared_ptr<const ON_Geometry>, ON_Color>>& ViewportWidget::instanceAnnotations(const dn::Object& o) const
{
    const std::vector<dn::BlockPiece>& pieces = instancePieces(o);
    InstancePieces& e = m_instancePieces[o.geometry.get()];
    if (!e.annotations) {
        e.annotations.emplace();
        for (const dn::BlockPiece& piece : pieces) {
            if (!ON_Annotation::Cast(piece.geometry.get())) continue;
            std::shared_ptr<ON_Geometry> moved(piece.geometry->Duplicate());
            if (!moved || !moved->Transform(piece.xf)) continue;
            e.annotations->emplace_back(std::move(moved), piece.color);
        }
    }
    return *e.annotations;
}

void ViewportWidget::drawObject(LineBatch& lines, const dn::Object& o, bool sel, const ON_Xform* xf) const
{
    // A clipping plane's own lines are never cut (docs/commands/clipping_planes.md).
    struct Unclipped {
        bool& flag;
        bool was;
        ~Unclipped() { flag = was; }
    } unclipped{m_clipOn, m_clipOn};
    const bool clipPlane = o.geometry && dn::isClippingPlane(*o.geometry);
    // Nor are a clipping drawing's (docs/commands/clipping_drawings.md): it often lies on the side its plane cuts away.
    const bool unclippedObject = clipPlane || dn::isClippingDrawingMember(o);
    if (unclippedObject) m_clipOn = false;
    // A block instance (docs/commands/blocks.md): each piece of its block drawn as an object of its own, in its colour,
    // moved where the instance puts it (the pieces' drawing worked out once per block, shared by every instance).
    if (ON_InstanceRef::Cast(o.geometry.get())) {
        dn::Object part = o;  // card PERF-DWG: one copy for all its pieces
        for (const dn::BlockPiece& piece : instancePieces(o)) {
            part.geometry = piece.geometry;
            part.color = piece.color;
            part.layer = piece.layer;
            part.linetype = piece.linetype;
            const ON_Xform at = xf ? *xf * piece.xf : piece.xf;
            drawObject(lines, part, sel, &at);
        }
        return;
    }
    // Selected lines a little nearer (about 0.2 mm at usual distances), so they win over unselected ones lying exactly on them.
    m_depthBias = sel ? 1e-3f : 0.f;
    // Locked objects greyed (they can be seen and snapped to, not picked).
    ON_Color c = o.locked ? ON_Color(150, 152, 156) : m_doc->displayColor(o);
    // The mode it is drawn in: its own (SetObjectDisplayMode, docs/commands/display_modes_more.md) or the view's.
    const DisplayMode mode = modeOf(o);
    const bool faces = mode != DisplayMode::Wireframe;  // facesShown() for this object
    // The display modes' own line colours (docs/commands/display_modes.md): black in Monochrome and Pen, light grey in
    // Arctic. Arctic and Pen draw a surface's or mesh's edges alone (no structure lines; a mesh's open and sharp edges),
    // its outline coming from the faces (GlShadedRenderer::drawContours); selected, its whole wire.
    if (mode == DisplayMode::Monochrome || mode == DisplayMode::Pen || mode == DisplayMode::Sketch || mode == DisplayMode::Technical)
        c = o.locked ? ON_Color(120, 120, 120) : ON_Color(20, 20, 20);
    else if (mode == DisplayMode::Artistic) c = o.locked ? ON_Color(140, 138, 134) : ON_Color(58, 56, 54);  // graphite
    else if (mode == DisplayMode::Arctic) c = ON_Color(150, 153, 158);
    if (m_whiteModel) c = ON_Color(70, 73, 78);
    // BlockEdit (docs/commands/blocks.md): everything outside the block being edited faded towards white.
    if (m_doc->fadedForBlockEdit(o)) c = ON_Color((c.Red() + 5 * 225) / 6, (c.Green() + 5 * 225) / 6, (c.Blue() + 5 * 225) / 6);
    const ON_Geometry* g = o.geometry.get();
    const bool faced = ON_Brep::Cast(g) || ON_Surface::Cast(g) || ON_Mesh::Cast(g) || ON_Extrusion::Cast(g) || ON_SubD::Cast(g);
    // Rendered: the faces alone, no edges or structure lines (selected, its wire shows it picked).
    if ((mode == DisplayMode::Rendered || mode == DisplayMode::Balloon) && faced && !sel) return;  // Balloon: the same
    const bool edgesOnly = (drawnInInk(mode) || m_whiteModel) && faced && !sel;
    // With faces shown, surface edges are a little thinner than curves (the faces carry the shape).
    const bool edges = faces && !ON_Curve::Cast(o.geometry.get());
    // Its linetype's dashes (docs/commands/linetypes.md), unless linetypes are turned off or it is a mesh (its many
    // little edges would only flicker).
    dn::ScreenPattern pattern{};
    if (m_doc->linetypeDisplayIn(viewportId()) && !ON_Mesh::Cast(o.geometry.get()))
        if (const ON_Linetype* lt = m_doc->effectiveLinetype(o)) {
            pattern = dn::screenPattern(*lt);
            // The Linetypes panel's scale (docs/commands/panels_named.md).
            // On a page layout (role 1) the page's own scale (card document_settings, DocumentPropertiesPageLinetypes).
            const double ltScale = m_layoutRole == 1 ? m_doc->docExtras().pageLinetypeScale : m_doc->named().linetypeScale;
            for (float& v : pattern) v *= float(ltScale);
        }
    if (ON_SubD::Cast(g)) {
        // The lines on a SubD's smooth surface (docs/commands/subd_panel_display.md): white, its colour, or hidden where
        // the faces show (selected ones still show their lines); none while the smooth surface is turned off.
        const dn::SubDView& sv = dn::subdView();
        if (!sv.showSmooth && dn::subdDrawnSmooth(*ON_SubD::Cast(g))) return;
        if (sv.gridLines == 2 && faces && !sel && dn::subdDrawnSmooth(*ON_SubD::Cast(g))) return;
        // Card 59D2 (the user: a blob mass looked broken under its cage lines): a flowing form's SubD (FlowBlob's, a
        // style's blob) with its faces shown is its smooth surface alone, its outline from the shading; picked, its lines.
        if (faces && !sel && flowForm(o) && dn::subdDrawnSmooth(*ON_SubD::Cast(g))) return;
        if (sv.gridLines == 0 && !sel && !drawnInInk(mode) && !m_whiteModel)
            c = ON_Color(250, 250, 250);
    }
    // FlatPanels' panels (docs/commands/flat_panels.md): dark edges whatever their type's colour, so the joints read.
    if (faces && !sel && !o.locked && ON_Brep::Cast(g) && dn::hasGenRecord(*g)) c = ON_Color(38, 42, 48);
    // PrintDisplay (docs/commands/files_print.md): lines in their print colour, as wide as they print (times Thickness).
    float printWidth = 0;
    if (dn::printDisplay().on && !sel && !o.locked) {
        const dn::PrintPen pp = dn::printPen(*m_doc, o);
        c = pp.color;
        printWidth = float(dn::printDisplayPixels(pp.print ? pp.width : dn::kThinnestPrintWidth, screenPixelsPerMm(),
                                                  dn::printDisplay().thickness));
    }
    if (sel) lines.pen(kSelected, edges ? 2.0f : 2.6f, pattern);
    else lines.pen(QColor(c.Red(), c.Green(), c.Blue()), printWidth > 0 ? printWidth : edges ? 1.0f : 1.5f, pattern);
    // Moved by `xf`: the drawing is worked out where the object will be, then its points moved there.
    const dn::Projector base = projector();
    const dn::Projector project = xf ? dn::Projector([&](const ON_3dPoint& p) { ON_3dPoint q = p; q.Transform(*xf); return base(q); })
                                     : base;
    auto moved = [&](std::vector<ON_3dPoint> pts) {
        if (xf)
            for (ON_3dPoint& p : pts) p.Transform(*xf);
        return pts;
    };
    if (const auto* h = ON_Hatch::Cast(o.geometry.get())) {
        // Hatches (docs/commands/hatch.md): the pattern's lines (a solid fill is drawn with the faces); selected, the
        // outline too, so a solid one shows it is picked.
        ++m_screenDraws;  // card PERF-DWG: its pattern follows the view's scale
        if (!sel) lines.pen(QColor(c.Red(), c.Green(), c.Blue()), 1.0f, pattern);
        auto hatchLines = dn::cachedHatchLines(o.geometry, m_doc->hatchPattern(h->PatternIndex()));
        if (m_doc->hatchScaledByView() && !fillsSolidPattern(m_doc->hatchPattern(h->PatternIndex()))) {
            // Togglehatchscaling (docs/commands/annotation_styles.md): the pattern keeps about the size it has on the
            // screen at the standard zoom, in steps of two so it is not worked out again at every wheel turn.
            const double k = std::exp2(std::round(std::log2(6.0 / std::max(pixelsPerUnitAt(*h), 1e-9))));
            if (std::abs(k - 1) > 1e-9) {
                ON_Hatch scaled(*h);
                scaled.SetPatternScale((h->PatternScale() > 0 ? h->PatternScale() : 1) * k);
                hatchLines = std::make_shared<const std::vector<std::vector<ON_3dPoint>>>(dn::hatchLines(scaled, m_doc->hatchPattern(h->PatternIndex())));
            }
        }
        if (hatchLines)
            for (const auto& l : *hatchLines) drawPolyline(lines, moved(l));
        if (sel)
            for (const auto& loop : dn::hatchLoops(*h)) drawPolyline(lines, moved(loop));
    } else if (const auto* pt = ON_Point::Cast(o.geometry.get())) {
        // Layer colour inside a thin white rim; selected: yellow inside a dark rim.
        if (sel) lines.pen(kSelected, 1.f);
        drawPoint(lines, moved({pt->point})[0], sel ? QColor(40, 40, 40) : QColor(255, 255, 255));
    } else {
        // Curves, and surfaces' edges and structure lines: sampled once per object (cachedWire).
        // A mesh shows every edge of its faces in Shaded too, thin, so a mesh is told from a NURBS object at a glance
        // (marked by the user 2026-11-13); a very dense one (a scan) only its outline, or it would be black and slow.
        const auto* mesh = ON_Mesh::Cast(o.geometry.get());
        // A terrain (batch 15, docs/commands/terrain.md) shows only its border: ground, not a wire mesh.
        // Batch 18, sculpt card (修正 2026-11-17): a mesh with Sculpt's polygon frame on has its edges drawn with its faces,
        // live while it is sculpted (GlShadedRenderer::Item::frame): its lines here only the outline.
        const bool framed = faces && mesh && std::find(m_preview.frame.begin(), m_preview.frame.end(), o.id) != m_preview.frame.end();
        // What a Generative command made (EqualDistance's strips and reliefs; GenRecord): its shape reads, not its triangles.
        const bool generated = faces && mesh && dn::hasGenRecord(*mesh);
        const bool tooDense = faces && !edgesOnly && !framed && !generated && mesh && mesh->FaceCount() > kMeshWiresUpTo && !dn::isTerrain(*mesh) &&
                              !dn::isVoxel(*mesh) && !dn::isSdf(*mesh);
        if (tooDense) ++m_outlineOnlyMeshes;
        // Roadmap 15, item 4: in a view of lines a mesh of over a million faces has its edges kept to a budget
        // (core/Picking.h: thinDenseRuns): counted in the same number's upper half, so the kept drawings carry it too.
        if (!faces && !edgesOnly && mesh && mesh->FaceCount() > dn::kDenseMeshFaces && !dn::isTerrain(*mesh) && !dn::isVoxel(*mesh) &&
            !dn::isSdf(*mesh))
            m_outlineOnlyMeshes += kThinnedMesh;
        const bool outlineOnly = edgesOnly || framed || generated || (faces && (!mesh || mesh->FaceCount() > kMeshWiresUpTo || dn::isTerrain(*mesh)));
        // Batch 18, voxel card (docs/commands/voxel.md): a voxel object with its faces shown draws no lines (its blocks, in
        // their colours and with their gaps, show its shape; its merged faces' edges would only clutter them).
        if (faces && !edgesOnly && mesh && dn::isVoxel(*mesh)) return;
        // Batch 23, sdf card (docs/commands/sdf.md): an SDF object's mesh is a dense, even surface: no lines with its faces
        // shown; in wireframe a few sections and its sharp edges (cachedSdfWire).
        const bool sdf = mesh && !edgesOnly && dn::isSdf(*mesh);
        if (sdf && faces) return;
        // Card 52A (docs/commands/structure.md): StructureSuggest's coloured curvature regions are an analysis overlay:
        // their colour reads, not their triangles (no face edges with faces shown).
        if (faces && mesh && !edgesOnly &&
            std::any_of(o.userStrings.begin(), o.userStrings.end(), [](const auto& kv) { return kv.first == "struct.region"; }))
            return;
        if (mesh && !outlineOnly && !sel) lines.pen(QColor(c.Red(), c.Green(), c.Blue()), 0.8f, pattern);
        // Card 59D2: a flowing form's polysurface (FlowLoft, ShellRoof ... and a SubD made NURBS) with its faces shown
        // draws its boundaries and real creases, not the seams where its faces join smoothly.
        const bool creasesOnly = (edgesOnly && (mode == DisplayMode::Technical || mode == DisplayMode::Artistic)) ||
                                 (faces && !sel && !mesh && ON_Brep::Cast(g) && flowForm(o));
        const auto wire = sdf ? dn::cachedSdfWire(o.geometry)  // 修正 2026-11-19: sections, so a sphere shows too
                          : creasesOnly ? dn::cachedCreaseEdges(o.geometry)
                          : edgesOnly ? dn::cachedEdges(o.geometry)
                          : faces && (ON_SubD::Cast(g) || generated) && dn::hasGenRecord(*g) ? dn::cachedSubDRim(o.geometry)  // a membrane: its rim and coarse lines
                          : outlineOnly ? dn::cachedOutline(o.geometry)
                                        : dn::cachedWire(o.geometry);
        if (m_wireOut && dn::isSolid(pattern)) {
            // Solid: drawn from the card through one matrix (GlWireRenderer), nothing projected here.
            GlWireRenderer::Item item;
            item.wire = wire;
            if (xf) item.move = *xf;
            const QColor pen = sel ? kSelected : QColor(c.Red(), c.Green(), c.Blue());
            item.colour[0] = float(pen.redF()), item.colour[1] = float(pen.greenF()), item.colour[2] = float(pen.blueF());
            item.colour[3] = float(pen.alphaF());
            item.width = sel ? (edges ? 2.0f : 2.6f) : mesh && !outlineOnly ? 0.8f : edges ? 1.0f : 1.5f;
            if (mode == DisplayMode::Pen && !sel) item.width = kPenWidth;  // a pen line on paper
            if (mode == DisplayMode::Technical && !sel) item.width = 1.6f;
            if (printWidth > 0) item.width = printWidth;  // PrintDisplay (docs/commands/files_print.md)
            if (mesh && !outlineOnly && !sel && !edgesOnly) {
                // Card 39S: a mesh's face edges grey where they crowd (short on screen) and end at their points.
                item.fadeBelow = kMeshWireFadeBelow;
                item.fadeFloor = kMeshWireFadeFloor;
                item.caps = false;
            }
            item.bias = m_depthBias;
            item.clipped = !unclippedObject;
            // Card 77M: its lines belong to its faces (LineHide), where those hide anything: a wireframe or see-through
            // object's are as a curve's.
            const bool clearSubD = ON_SubD::Cast(g) && (dn::subdView().opacity < 0.999 || !dn::subdView().showSmooth);
            if (faced && faces && mode != DisplayMode::Ghosted && mode != DisplayMode::XRay && !o.reference && !clearSubD) {
                item.owner = ownerNumber(o.id);
                // A single open face (a floor in a mass, its border on the mass's sides): below 0, seen where it lies on
                // another's face, as a curve is.
                if (const auto* sheet = ON_Brep::Cast(g); sheet && sheet->m_F.Count() == 1 && !sheet->IsSolid()) item.owner = -item.owner;
            }
            if (mode == DisplayMode::Artistic && !sel) {
                // Pencil: a wobbling, grainy stroke, and a lighter second one beside it, as a hand goes over a line twice.
                item.width = 1.5f;
                item.pencil = 1.2f;
                item.seed = 0.f;
                GlWireRenderer::Item again = item;
                again.seed = 3.1f;
                again.width = 1.0f;
                again.colour[3] *= 0.5f;
                m_wireOut->push_back(std::move(item));
                m_wireOut->push_back(std::move(again));
                return;
            }
            // Card 39G2: a capture for reference_image's overlay with seams: the smooth joins too, in their colour.
            if (creasesOnly && m_smoothJoins && mode == DisplayMode::Technical && !sel) {
                GlWireRenderer::Item joins = item;
                joins.wire = dn::cachedSmoothJoinEdges(o.geometry);
                joins.colour[0] = float(m_smoothJoins->redF()), joins.colour[1] = float(m_smoothJoins->greenF());
                joins.colour[2] = float(m_smoothJoins->blueF()), joins.colour[3] = 1.f;
                joins.width = 1.2f;
                if (!joins.wire->empty()) m_wireOut->push_back(std::move(joins));
            }
            // A dense mesh being sculpted: its edges in pieces, only those under the brush new (2026-12-22).
            if (mesh && !outlineOnly && !sdf)
                if (const auto pieces = dn::seededMeshWirePieces(o.geometry); !pieces.empty()) {
                    for (const auto& piece : pieces)
                        if (piece && !piece->empty()) {
                            GlWireRenderer::Item part = item;
                            part.wire = piece;
                            m_wireOut->push_back(std::move(part));
                        }
                    return;
                }
            m_wireOut->push_back(std::move(item));
            return;
        }
        for (const auto& w : *wire) drawPolyline(lines, moved(dn::screenPoints(w, project)));
    }
}

ON_Xform ViewportWidget::viewMatrix() const
{
    ON_Xform m = ON_Xform::IdentityTransformation;
    const Camera c = camera();
    const ON_3dVector x = perspective() ? c.right : m_viewPlane.xaxis, y = perspective() ? c.up : m_viewPlane.yaxis,
                      z = perspective() ? c.forward : -m_viewPlane.zaxis;
    const ON_3dVector e = perspective() ? ON_3dVector(c.eye) : ON_3dVector::ZeroVector;
    const ON_3dVector rows[3] = {x, y, z};
    for (int r = 0; r < 3; ++r) {
        m.m_xform[r][0] = rows[r].x, m.m_xform[r][1] = rows[r].y, m.m_xform[r][2] = rows[r].z;
        m.m_xform[r][3] = -(rows[r] * e);
    }
    return m;
}

ON_Xform ViewportWidget::clipMatrix(bool depth) const
{
    ON_Xform m = ON_Xform::ZeroTransformation;
    const double w = std::max(width(), 1), h = std::max(height(), 1);
    auto row = [&](int r, const ON_3dVector& v, double t) {
        m.m_xform[r][0] = v.x, m.m_xform[r][1] = v.y, m.m_xform[r][2] = v.z, m.m_xform[r][3] = t;
    };
    if (perspective()) {
        // x and y over the depth along the view (w), as worldToScreen; z as depthOf: linear in 1/d.
        const Camera c = camera();
        const ON_3dVector e(c.eye);
        row(0, (2 * c.focal / w) * c.right, -(2 * c.focal / w) * (c.right * e));
        // The picture's middle moved down by shiftY pixels: y over depth less 2 shiftY / h.
        const ON_3dVector ry = (2 * c.focal / h) * c.up - (2 * c.shiftY / h) * c.forward;
        row(1, ry, -(ry * e));
        row(3, c.forward, -(c.forward * e));
        if (depth) {
            const double k = 2.0 / (1.0 / m_near - 1.0 / m_far), a = k / m_near - 1;
            row(2, a * c.forward, -a * (c.forward * e) - k);
        }
        return m;
    }
    const QPointF ax = axisVector(0), ay = axisVector(1), az = axisVector(2);
    row(0, ON_3dVector(2 * ax.x() / w, 2 * ay.x() / w, 2 * az.x() / w), 2 * m_pan.x() / w);
    row(1, ON_3dVector(-2 * ax.y() / h, -2 * ay.y() / h, -2 * az.y() / h), -2 * m_pan.y() / h);
    if (depth) row(2, (2.0 / (m_far - m_near)) * -m_viewPlane.zaxis, -2.0 * m_near / (m_far - m_near) - 1);
    m.m_xform[3][3] = 1;
    return m;
}

void ViewportWidget::drawPointClouds()
{
    if (!m_doc || !m_clouds) return;
    std::vector<GlPointCloudRenderer::Item> items;
    auto add = [&](const dn::Object& o, bool sel, const ON_Xform* xf) {
        GlPointCloudRenderer::Item it;
        it.cloud = o.geometry;
        if (xf) it.move = *xf;
        const ON_Color c = o.locked ? ON_Color(150, 152, 156) : m_doc->displayColor(o);
        const QColor q = sel ? kSelected : QColor(c.Red(), c.Green(), c.Blue());
        it.colour[0] = float(q.redF()), it.colour[1] = float(q.greenF()), it.colour[2] = float(q.blueF());
        // A cloud's own colours, when it has them; a field object (card 62D) keeps its gradient when selected too (its
        // handles show that it is).
        it.ownColours = (!sel || dn::isField(*o.geometry)) && !o.locked;
        items.push_back(it);
    };
    for (const dn::Object& o : m_doc->objects()) {
        if (!ON_PointCloud::Cast(o.geometry.get()) || !m_doc->isVisible(o)) continue;
        const bool sel = shownSelected(o.id) &&
                         std::find(m_preview.quiet.begin(), m_preview.quiet.end(), o.id) == m_preview.quiet.end();
        if (m_live.active && m_liveIds.count(o.id)) {
            if (m_live.copy) add(o, false, nullptr);
            add(o, true, &m_live.xf);
            continue;
        }
        add(o, sel, nullptr);
    }
    // SubD vertex mode (docs/commands/subd_select.md, 修正): a small dark mark on each vertex where a click picks it,
    // hidden behind faces in a shaded view.
    std::vector<GlPointCloudRenderer::Item> marks;
    if (m_subdVertexMarks && !m_capture)
        for (const dn::Object& o : m_doc->objects()) {
            if (!ON_SubD::Cast(o.geometry.get()) || !m_doc->isVisible(o) || !m_doc->isSelectable(o)) continue;
            GlPointCloudRenderer::Item it;
            it.cloud = dn::cachedSubDVertexCloud(*m_doc, o);
            if (m_live.active && !m_live.copy && m_liveIds.count(o.id)) it.move = m_live.xf;
            it.colour[0] = it.colour[1] = 0.12f, it.colour[2] = 0.15f;
            marks.push_back(it);
        }
    if (items.empty() && marks.empty()) {
        m_clouds->draw(items, ON_Xform::IdentityTransformation, 1);  // lets go of clouds gone
        return;
    }
    if (m_depth) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
    }
    // One call for both (the renderer lets go of what it is not given); in vertex mode the squares are the marks' size.
    const float size = float((marks.empty() ? 2.0 : 5.0) * devicePixelRatioF());
    items.insert(items.end(), marks.begin(), marks.end());
    m_clouds->draw(items, clipMatrix(m_depth), size);
}

namespace {
std::uint64_t mixKey(std::uint64_t h, std::uint64_t v)
{
    h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    return h * 0xff51afd7ed558ccdULL;
}
std::uint64_t bitsKey(double d)
{
    std::uint64_t u;
    std::memcpy(&u, &d, sizeof u);
    return u;
}
std::uint64_t textKey(const std::string& t) { return std::hash<std::string>{}(t); }
}  // namespace

std::uint64_t ViewportWidget::objectsFrameKey() const
{
    // What every object's drawing here depends on besides the object itself: the view's settings, the layers as this
    // view shows them, the blocks, the linetypes.
    auto mix = mixKey;
    std::uint64_t h = mix(0x7f4a7c15, std::uint64_t(reinterpret_cast<std::uintptr_t>(m_doc)));
    h = mix(h, m_doc->blocksVersion());
    h = mix(h, std::uint64_t(int(m_mode)));
    h = mix(h, (m_hideSelection ? 1 : 0) | (m_whiteModel ? 2 : 0));
    h = mix(h, std::uint64_t(m_layoutRole) * 7 + std::uint64_t(m_patternRole));
    h = mix(h, std::uint64_t(m_layoutDetail));
    h = mix(h, ON_CRC32(0, sizeof(ON_UUID), &m_layoutPage));
    {
        const ON_UUID vid = viewportId();
        h = mix(h, ON_CRC32(0, sizeof(ON_UUID), &vid));
    }
    h = mix(h, m_doc->linetypeDisplayIn(viewportId()) ? 1 : 0);
    h = mix(h, bitsKey(m_doc->named().linetypeScale));
    h = mix(h, bitsKey(m_doc->docExtras().pageLinetypeScale));
    h = mix(h, m_doc->hatchScaledByView() ? 1 : 0);
    for (const ON_Linetype& lt : m_doc->linetypes()) h = mix(h, std::uint64_t(lt.SegmentCount()) ^ bitsKey(lt.PatternLength()));
    for (int i = 0; i < int(m_doc->layers().size()); ++i) {
        const dn::Layer& l = m_doc->layers()[size_t(i)];
        h = mix(h, (m_doc->layerShown(i) ? 1u : 0u) | (m_doc->layerLocked(i) ? 2u : 0u) |
                       (std::uint64_t(static_cast<unsigned int>(l.color)) << 2));
        h = mix(h, std::uint64_t(std::int64_t(l.linetype)) ^ bitsKey(l.printWidth) ^ static_cast<unsigned int>(l.printColor));
    }
    if (const auto& edit = m_doc->blockEdit()) h = mix(h, 0xb10c + edit->instance);
    const dn::SubDView& sv = dn::subdView();
    h = mix(h, std::uint64_t(sv.level + 8) | (std::uint64_t(sv.showNet) << 8) | (std::uint64_t(sv.showSmooth) << 9) |
                   (std::uint64_t(sv.gridLines) << 10) | (std::uint64_t(dn::subdViewGeneration()) << 16));
    h = mix(h, dn::printDisplay().on ? 1 : 0);
    h = mix(h, bitsKey(dn::printDisplay().thickness));
    h = mix(h, bitsKey(screenPixelsPerMm()));
    for (dn::ObjectId id : m_preview.quiet) h = mix(h, id);
    h = mix(h, 0xabc);
    for (dn::ObjectId id : m_preview.frame) h = mix(h, id);
    h = mix(h, 0xdef);
    for (dn::ObjectId id : m_shadeIds) h = mix(h, id);
    return h;
}

std::uint64_t ViewportWidget::objectKey(const dn::Object& o, bool sel) const
{
    // What an object's own drawing depends on (its geometry is never changed in place: a change is a new one).
    auto mix = mixKey;
    std::uint64_t h = mix(std::uint64_t(reinterpret_cast<std::uintptr_t>(o.geometry.get())), o.id);
    h = mix(h, (sel ? 1u : 0u) | (o.locked ? 2u : 0u) | (m_doc->fadedForBlockEdit(o) ? 4u : 0u));
    h = mix(h, static_cast<unsigned int>(m_doc->displayColor(o)));
    h = mix(h, std::uint64_t(std::int64_t(o.layer)) * 1000003u + std::uint64_t(std::int64_t(o.linetype)));
    h = mix(h, bitsKey(o.printWidth) ^ static_cast<unsigned int>(o.printColor));
    h = mix(h, textKey(o.displayMode));
    h = mix(h, o.drawOrder < 0 ? 1 : o.drawOrder > 0 ? 2 : 3);  // Item::order
    for (const auto& [k, v] : o.userStrings) h = mix(h, textKey(k) ^ (textKey(v) << 1));
    return h;
}

void ViewportWidget::drawObjects(LineBatch& lines) const
{
    if (!m_doc) return;
    // 2026-12-23: all the SubDs shown held to one total (core/SubDView.h) before any of them is made for drawing: a
    // document of hundreds of SubDs, shown at once, each at its own 400,000 quads, took 22 GB and froze the window.
    dn::updateSubDBudget(*m_doc);
    m_piecesStamp.reset();  // card PERF-DWG: the layers and blocks looked at again this frame
    // Card PERF-DWG: what each object gave the card is kept with what it depends on. Nothing changed since the last
    // frame (only the camera moved): the kept lines are given again as they were; something changed: only the objects
    // that changed are drawn again (a move, a delete, a selection redraws those objects, not a drawing's thousands).
    // What is drawn on the screen's terms (dashed linetypes, hatch patterns, points) is drawn again every frame.
    const bool keepable = m_wireOut && !m_capture && !m_live.active;
    const std::uint64_t viewKey = keepable ? objectsFrameKey() : 0;
    if (keepable && m_objectsFrame.key == viewKey && m_objectsFrame.changes == m_doc->changeCount()) {
        for (const ObjectsFrameEntry& e : m_objectsFrame.entries) {
            if (e.again) {
                const size_t from = m_wireOut->size();
                drawObject(lines, *e.object, e.sel, nullptr);
                if (const int at = e.sel ? 2 : e.object->drawOrder < 0 ? -1 : e.object->drawOrder > 0 ? 1 : 0)
                    for (size_t i = from; i < m_wireOut->size(); ++i) (*m_wireOut)[i].order = at;
                continue;
            }
            m_wireOut->insert(m_wireOut->end(), e.kept->items.begin(), e.kept->items.end());
            m_outlineOnlyMeshes += e.kept->outlineOnly;
        }
        m_depthBias = 0.f;
        drawObjectsRest(lines);
        return;
    }
    if (!keepable || m_objectsFrame.key != viewKey) m_keptObjects.clear();
    m_objectsFrame.entries.clear();
    const std::uint64_t rebuild = ++m_keptPass;
    // Only curves, block instances and annotations are kept (a mesh's lines can change while it is sculpted, without
    // the document being told).
    auto keptKind = [](const dn::Object& o) {
        const ON_Geometry* g = o.geometry.get();
        return ON_Curve::Cast(g) || ON_InstanceRef::Cast(g) || ON_Annotation::Cast(g) || ON_Hatch::Cast(g) || ON_Point::Cast(g) ||
               ON_TextDot::Cast(g);
    };
    // 2026-12-30: where a wireframe view's lines go that do not go by depth (GlWireRenderer::Item::order).
    auto order = [&](const dn::Object& o, bool sel, size_t from) {
        const int at = sel ? 2 : o.drawOrder < 0 ? -1 : o.drawOrder > 0 ? 1 : 0;
        if (m_wireOut && at)
            for (size_t i = from; i < m_wireOut->size(); ++i) (*m_wireOut)[i].order = at;
    };
    auto draw = [&](const dn::Object& o, bool sel) {
        if (!keepable) {
            const size_t from = m_wireOut ? m_wireOut->size() : 0;
            drawObject(lines, o, sel, nullptr);
            order(o, sel, from);
            return;
        }
        ObjectsFrameEntry e;
        e.object = &o;
        e.sel = sel;
        const std::uint64_t key = objectKey(o, sel);
        KeptObject& kept = m_keptObjects[o.id];
        kept.pass = rebuild;
        e.kept = &kept;
        if (kept.made && kept.key == key && !kept.again) {
            m_wireOut->insert(m_wireOut->end(), kept.items.begin(), kept.items.end());
            m_outlineOnlyMeshes += kept.outlineOnly;
            m_objectsFrame.entries.push_back(e);
            return;
        }
        if (kept.made && !kept.again) {
            // Changed: what it was is kept aside; what it is now may be what it was before (undo, redo).
            std::swap(kept.previousKey, kept.key);
            std::swap(kept.previousItems, kept.items);
            std::swap(kept.previousOutlineOnly, kept.outlineOnly);
            if (kept.key == key && !kept.items.empty()) {
                m_wireOut->insert(m_wireOut->end(), kept.items.begin(), kept.items.end());
                m_outlineOnlyMeshes += kept.outlineOnly;
                m_objectsFrame.entries.push_back(e);
                return;
            }
        }
        const size_t from = m_wireOut->size();
        const unsigned screen = m_screenDraws;
        const int outline = m_outlineOnlyMeshes;
        drawObject(lines, o, sel, nullptr);
        order(o, sel, from);
        kept.made = true;
        kept.key = key;
        kept.again = m_screenDraws != screen || !keptKind(o);
        kept.items.clear();
        kept.outlineOnly = 0;
        if (!kept.again) {
            kept.items.assign(m_wireOut->begin() + std::ptrdiff_t(from), m_wireOut->end());
            kept.outlineOnly = m_outlineOnlyMeshes - outline;
        }
        e.again = kept.again;
        m_objectsFrame.entries.push_back(e);
    };
    // Unselected objects first, so selected ones are drawn on top; each pass in draw order (docs/commands/draw_order.md),
    // which decides what is on top wherever depth does not (a wireframe view, things lying in one plane).
    for (int pass = 0; pass < 2; ++pass) {
        for (const dn::Object& o : dn::inDrawOrder(*m_doc)) {
            if (!m_doc->isVisible(o)) continue;
            const bool sel = shownSelected(o.id) &&
                             std::find(m_preview.quiet.begin(), m_preview.quiet.end(), o.id) == m_preview.quiet.end();
            if (m_live.active && m_liveIds.count(o.id)) {
                // Dragged by the gumball: drawn where it is going (selected); a copy leaves the original, unselected.
                if (pass == 0 && m_live.copy) drawObject(lines, o, false, nullptr);
                if (pass == 1) {
                    const size_t from = m_wireOut ? m_wireOut->size() : 0;
                    drawObject(lines, o, true, &m_live.xf);
                    order(o, true, from);
                }
                continue;
            }
            if (sel != (pass == 1)) continue;
            draw(o, sel);
        }
    }
    if (keepable) {
        // Objects gone or hidden: what was kept for them let go.
        for (auto it = m_keptObjects.begin(); it != m_keptObjects.end();)
            it = it->second.pass != rebuild ? m_keptObjects.erase(it) : std::next(it);
        m_objectsFrame.key = viewKey;
        m_objectsFrame.changes = m_doc->changeCount();
    } else {
        m_objectsFrame = {};
    }
    m_depthBias = 0.f;
    drawObjectsRest(lines);
}

void ViewportWidget::drawObjectsRest(LineBatch& lines) const
{
    // Control points (PointsOn): the control polygon thin and dashed (the points themselves are drawn
    // as squares in the overlay).
    for (dn::ObjectId id : m_doc->objectsWithPointsOn()) {
        if (m_doc->editPointsOn(id)) continue;  // edit points (EditPtOn, card undo_edit_more): on the curve, no polygon
        lines.pen(QColor(55, 58, 64), 0.8f, true);
        // ---- card draw_partials_finish (docs/commands/draw_partials_finish.md): CullControlPolygon leaves out the
        // parts of a surface's net facing away.
        const ON_3dPoint eye = cameraLocation();
        ON_3dVector look = targetPoint() - eye;
        look.Unitize();
        for (auto& polygon : dn::cullControlPolygon() ? dn::frontControlPolygons(*m_doc->find(id)->geometry, eye, !perspective(), look)
                                                      : dn::controlPolygons(*m_doc->find(id)->geometry)) {
            if (m_live.active && !m_live.copy && m_liveIds.count(id))
                for (ON_3dPoint& p : polygon) p.Transform(m_live.xf);
            drawPolyline(lines, polygon);
        }
    }
    // SubD (docs/commands/subd_panel_display.md): the control net over the smooth surface when the SubD panel shows it
    // (or the smooth surface is off). Vertex mode's marks are drawn with the point clouds (drawPointClouds).
    const dn::SubDView& sv = dn::subdView();
    for (const dn::Object& o : m_doc->objects()) {
        const auto* sd = ON_SubD::Cast(o.geometry.get());
        if (!sd || !m_doc->isVisible(o)) continue;
        const bool live = m_live.active && !m_live.copy && m_liveIds.count(o.id);
        if ((sv.showNet || !sv.showSmooth) && dn::subdDrawnSmooth(*sd) && !m_doc->pointsOn(o.id)) {
            if (m_wireOut) {  // from the card, as the objects' own lines
                GlWireRenderer::Item item;
                item.wire = dn::cachedSubDNetWire(o.geometry);
                if (live) item.move = m_live.xf;
                item.colour[0] = 70 / 255.f, item.colour[1] = 74 / 255.f, item.colour[2] = 82 / 255.f, item.colour[3] = 1.f;
                item.width = 1.0f;
                item.clipped = true;
                m_wireOut->push_back(std::move(item));
            } else {
                lines.pen(QColor(70, 74, 82), 1.0f);
                const auto pts = dn::subdControlPoints(*sd);
                for (const auto& [a, b] : dn::subdNetEdges(*sd)) {
                    std::vector<ON_3dPoint> seg{pts[size_t(a)], pts[size_t(b)]};
                    if (live)
                        for (ON_3dPoint& q : seg) q.Transform(m_live.xf);
                    drawPolyline(lines, seg);
                }
            }
        }
    }
}

void ViewportWidget::drawHatchFills(MeshBatch& fills) const
{
    // Solid hatches (docs/commands/hatch.md): their region in the layer's colour, flat (selected: the selection colour);
    // in draw order, so of overlapping ones in one plane the later covers the earlier (docs/commands/draw_order.md).
    if (!m_doc) return;
    for (const dn::Object& o : dn::inDrawOrder(*m_doc)) {
        const auto* h = ON_Hatch::Cast(o.geometry.get());
        if (!h || !m_doc->isVisible(o) || !dn::fillsSolid(m_doc->hatchPattern(h->PatternIndex()))) continue;
        const auto mesh = dn::cachedHatchMesh(o.geometry);
        if (!mesh) continue;
        const bool sel = shownSelected(o.id) &&
                         std::find(m_preview.quiet.begin(), m_preview.quiet.end(), o.id) == m_preview.quiet.end();
        const ON_Color lc = o.locked ? ON_Color(150, 152, 156) : m_doc->displayColor(o);
        const QColor colour = sel ? kSelected : QColor(lc.Red(), lc.Green(), lc.Blue());
        std::vector<QPointF> at(mesh->vertices.size());
        std::vector<float> depth(mesh->vertices.size());
        const bool unclipped = dn::isClippingDrawingMember(o);  // docs/commands/clipping_drawings.md
        for (size_t i = 0; i < at.size(); ++i) {
            at[i] = worldToScreen(mesh->vertices[i]);
            depth[i] = depthOf(mesh->vertices[i]);
            if (!unclipped && dn::clippedAway(m_clipPlanes, mesh->vertices[i])) at[i] = QPointF(NAN, NAN);  // a clipping plane cuts it away
        }
        auto tri = [&](int a, int b, int c) {
            for (int k : {a, b, c})
                if (!std::isfinite(at[size_t(k)].x())) return;
            for (int k : {a, b, c}) fills.vertex(at[size_t(k)], depth[size_t(k)], colour);
        };
        for (const auto& f : mesh->faces) {
            tri(f[0], f[1], f[2]);
            if (f[2] != f[3]) tri(f[0], f[2], f[3]);
        }
    }
}

namespace {

// A section's cap with the pattern scaled (kept, so its lines are worked out once, as the cap's own are).
std::shared_ptr<const ON_Geometry> scaledCap(const std::shared_ptr<const ON_Geometry>& cap, const ON_Hatch& h, double scale)
{
    if (std::abs(scale - 1) <= 1e-9) return cap;
    static std::map<std::pair<const ON_Geometry*, double>, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const ON_Geometry>>> kept;
    auto& e = kept[{cap.get(), scale}];
    if (e.first.lock() != cap || !e.second) {
        auto* copy = new ON_Hatch(h);
        copy->SetPatternScale(scale);
        e = {cap, std::shared_ptr<const ON_Geometry>(copy)};
    }
    if (kept.size() > 4000)
        for (auto it = kept.begin(); it != kept.end();) it = it->second.first.expired() ? kept.erase(it) : std::next(it);
    return e.second;
}

// A section's objects: those drawn plainly (not hatches, curves, clipping planes ...), where the gumball is taking them.
template <class F>
void forSectioned(const dn::Document& doc, const std::set<dn::ObjectId>& liveIds, bool liveActive, bool liveCopy, F&& f)
{
    for (const dn::Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o) || dn::isClippingPlane(*o.geometry)) continue;
        const ON_Geometry* g = o.geometry.get();
        if (!ON_Brep::Cast(g) && !ON_Mesh::Cast(g) && !ON_Extrusion::Cast(g) && !ON_SubD::Cast(g)) continue;
        if (liveActive && !liveCopy && liveIds.count(o.id)) continue;  // being dragged: no section until it lands
        f(o);
    }
}

}  // namespace

void ViewportWidget::drawSectionFills(MeshBatch& fills) const
{
    if (!m_doc || m_sections.empty()) return;
    const QColor back = m_capture ? m_capture->background : backgroundColour();
    for (const dn::ActiveSection& sec : m_sections) {
        if (sec.style.fill == dn::SectionFill::None) continue;
        // The cap a hair on the kept side of its plane, so its own plane does not cut it away.
        ON_3dVector n = sec.where.zaxis;
        n.Unitize();
        forSectioned(*m_doc, m_liveIds, m_live.active, m_live.copy, [&](const dn::Object& o) {
            const auto cut = dn::cachedSection(o.geometry, sec.where);
            if (!cut || cut->caps.empty()) return;
            const ON_BoundingBox box = o.geometry->BoundingBox();
            const double eps = 1e-6 * std::max(1.0, box.Diagonal().Length());
            QColor colour = back;
            if (sec.style.fill == dn::SectionFill::Solid) {
                const ON_Color c = sec.style.color != ON_Color::UnsetColor ? sec.style.color : m_doc->displayColor(o);
                colour = QColor(c.Red(), c.Green(), c.Blue());
            }
            for (const auto& cap : cut->caps) {
                const auto mesh = dn::cachedHatchMesh(cap);
                if (!mesh) continue;
                std::vector<QPointF> at(mesh->vertices.size());
                std::vector<float> depth(mesh->vertices.size());
                for (size_t i = 0; i < at.size(); ++i) {
                    const ON_3dPoint p = mesh->vertices[i] - eps * n;
                    at[i] = worldToScreen(p);
                    depth[i] = depthOf(p);
                    if (dn::clippedAway(m_clipPlanes, p)) at[i] = QPointF(NAN, NAN);  // another plane cuts it away
                }
                auto tri = [&](int a, int b, int c) {
                    for (int k : {a, b, c})
                        if (!std::isfinite(at[size_t(k)].x())) return;
                    for (int k : {a, b, c}) fills.vertex(at[size_t(k)], depth[size_t(k)], colour);
                };
                for (const auto& f : mesh->faces) {
                    tri(f[0], f[1], f[2]);
                    if (f[2] != f[3]) tri(f[0], f[2], f[3]);
                }
            }
        });
    }
}

void ViewportWidget::drawSectionLines(LineBatch& lines) const
{
    if (!m_doc || m_sections.empty()) return;
    for (const dn::ActiveSection& sec : m_sections) {
        ON_3dVector n = sec.where.zaxis;
        n.Unitize();
        const ON_HatchPattern* pattern =
            sec.style.fill == dn::SectionFill::Hatch && sec.style.pattern >= 0 && sec.style.pattern < int(m_doc->hatchPatterns().size())
                ? &m_doc->hatchPattern(sec.style.pattern)
                : nullptr;
        forSectioned(*m_doc, m_liveIds, m_live.active, m_live.copy, [&](const dn::Object& o) {
            const auto cut = dn::cachedSection(o.geometry, sec.where);
            if (!cut) return;
            const ON_BoundingBox box = o.geometry->BoundingBox();
            const double eps = 1e-6 * std::max(1.0, box.Diagonal().Length());
            const ON_Color oc = m_doc->displayColor(o);
            const ON_Color fc = sec.style.color != ON_Color::UnsetColor ? sec.style.color : oc;
            auto nudged = [&](std::vector<ON_3dPoint> pts) {
                for (ON_3dPoint& p : pts) p = p - eps * n;
                return pts;
            };
            // Hatch lines over the cap (a scaled pattern: its lines spaced by the style's scale).
            if (pattern && !dn::fillsSolid(*pattern)) {
                lines.pen(QColor(fc.Red(), fc.Green(), fc.Blue()), 1.0f);
                for (const auto& cap : cut->caps) {
                    const auto* h = ON_Hatch::Cast(cap.get());
                    if (!h) continue;
                    const auto hl = dn::cachedHatchLines(scaledCap(cap, *h, sec.style.patternScale), *pattern);
                    if (hl)
                        for (const auto& l : *hl) drawPolyline(lines, nudged(l));
                }
            }
            // The outline, thick, in the object's colour.
            lines.pen(QColor(oc.Red(), oc.Green(), oc.Blue()), float(1.0 * sec.style.lineWidth));
            for (const auto& l : cut->loops) drawPolyline(lines, nudged(l));
        });
    }
}

// Card 65D: a piece's "Material.Pattern" ("brick/flemish") as the shader's pattern and variant, remembered by its text.
static int materialPatternCode(const std::string& text, int* variant)
{
    static std::unordered_map<std::string, std::pair<int, int>> known;
    auto it = known.find(text);
    if (it == known.end()) {
        int v = 0;
        const int code = dn::diagram_detail::patternCode(dn::diagramMaterialOf(dn::diagramStyle(), "pattern:" + text), &v);
        it = known.emplace(text, std::make_pair(code, v)).first;
    }
    *variant = it->second.second;
    return it->second.first;
}

void ViewportWidget::drawMeshes(MeshBatch& meshes, bool analysedOnly, std::vector<GlShadedRenderer::Item>* shaded) const
{
    if (!m_doc) return;
    const Camera cam = camera();
    // Faces: a light grey (Shaded and the like), one neutral grey (Monochrome), white (Arctic, Pen, Technical, Artistic),
    // the object's colour (Rendered).
    auto faceColour = [this](DisplayMode mode, const dn::Object& o) {
        if (m_whiteModel) return QColor(252, 252, 252);  // AI render's white model
        if (mode == DisplayMode::Rendered || mode == DisplayMode::Balloon) {
            // The object's colour; a black by-layer one (the default layer's) as a plain light material instead, or the
            // model would be a black shape. Card CMDFIX2 (12): a dark colour given on purpose stays dark.
            const ON_Color layer = o.layer >= 0 && o.layer < int(m_doc->layers().size()) ? m_doc->layers()[size_t(o.layer)].color : ON_Color::Black;
            const ON_Color c = dn::renderedFaceColor(o.color, layer);
            return QColor(c.Red(), c.Green(), c.Blue());
        }
        return mode == DisplayMode::Arctic || mode == DisplayMode::Pen || mode == DisplayMode::Technical || mode == DisplayMode::Artistic
                   ? QColor(255, 255, 255)
               : mode == DisplayMode::Sketch     ? QColor(250, 248, 242)  // a warm white
               : mode == DisplayMode::Monochrome ? QColor(206, 206, 206)
                                                 : QColor(208, 210, 214);
    };
    const QColor viewBase =
        faceColour(m_mode == DisplayMode::Rendered || m_mode == DisplayMode::Balloon ? DisplayMode::Shaded : m_mode, dn::Object());
    const QColor tint(255, 214, 0);
    // One light from above and to the left, behind the viewer: faces turned up and towards you are
    // bright, so surfaces lying flat stand out from the background.
    const ON_3dVector fwd = perspective() ? cam.forward : -m_viewPlane.zaxis;
    const ON_3dVector up = perspective() ? cam.up : m_viewPlane.yaxis;
    const ON_3dVector right = perspective() ? cam.right : m_viewPlane.xaxis;
    ON_3dVector light = -fwd + 0.7 * up - 0.35 * right;
    light.Unitize();
    meshes.light[0] = float(light.x), meshes.light[1] = float(light.y), meshes.light[2] = float(light.z);
    // Block instances (docs/commands/blocks.md) shaded piece by piece: each part carries the instance's id (so it is
    // selected and faded with it) and the transform that puts it in place.
    // Card PERF-DWG: the model's objects by reference (no copy each frame); an instance whose block has no faces (a 2D
    // drawing's) is not taken apart.
    std::deque<dn::Object> pieces;
    struct Part {
        const dn::Object* object;
        ON_Xform placed;
        const dn::BlockPiece* piece = nullptr;  // card 77K: inside an instance: its colour's origin
        bool cloner = false;
    };
    std::vector<Part> parts;
    parts.reserve(m_doc->objects().size());
    for (const dn::Object& o : m_doc->objects()) {
        const auto* ref = ON_InstanceRef::Cast(o.geometry.get());
        if (!ref) {
            parts.push_back({&o, ON_Xform::IdentityTransformation});
            continue;
        }
        if (!m_doc->isVisible(o) || !dn::blockHoldsFaces(*m_doc, ref->m_instance_definition_uuid)) continue;
        const bool cloner = dn::isCloner(o);
        for (const dn::BlockPiece& piece : instancePieces(o)) {
            dn::Object& part = pieces.emplace_back(o);
            part.geometry = piece.geometry;
            parts.push_back({&part, piece.xf, &piece, cloner});
        }
    }
    for (const Part& entry : parts) {
        const dn::Object& o = *entry.object;
        const ON_Xform& placed = entry.placed;
        const bool piece = !placed.IsIdentity() || entry.piece;
        if (!m_doc->isVisible(o) || m_doc->zebra(o.id)) continue;  // zebra objects have their own pass
        // Its own display mode (docs/commands/display_modes_more.md): a wireframe one has no faces; the others their
        // mode's face colour (Rendered: the object's own colour).
        const DisplayMode mode = modeOf(o);
        const bool ownMode = mode != m_mode;
        if (mode == DisplayMode::Wireframe && !analysedOnly && !m_doc->curvatureAnalysis(o.id) && !m_doc->draftAngleAnalysis(o.id) &&
            !m_doc->thicknessAnalysis(o.id))
            continue;
        // Card 52A: StructureSuggest's curvature regions keep their colour in Shaded too (an analysis overlay).
        const bool structRegion = mode == DisplayMode::Shaded &&
                                  std::any_of(o.userStrings.begin(), o.userStrings.end(), [](const auto& kv) { return kv.first == "struct.region"; });
        // EqualDistance's strips (GenRecord) keep the colours they take in turn in Shaded too.
        const bool generatedColour = !m_whiteModel && mode == DisplayMode::Shaded && o.color != ON_Color::UnsetColor && o.geometry && dn::hasGenRecord(*o.geometry);
        QColor base = structRegion || generatedColour ? faceColour(DisplayMode::Rendered, o)
                      : !ownMode && mode != DisplayMode::Rendered && mode != DisplayMode::Balloon ? viewBase : faceColour(mode, o);
        if (const dn::BlockPiece* bp = entry.piece; bp && bp->colorDepth >= 0) {
            // Card 77K: a block instance in its members' own colours (Rendered: a placed tree green, not grey), and a
            // cloner's clones in the colours its effectors gave them (Shaded too; the rest of the model stays grey there).
            if (mode == DisplayMode::Rendered || mode == DisplayMode::Balloon) {
                const ON_Color c = bp->colorFromLayer ? dn::renderedFaceColor(ON_Color::UnsetColor, bp->color) : bp->color;
                base = QColor(c.Red(), c.Green(), c.Blue());
            } else if (!m_whiteModel && entry.cloner && bp->colorDepth == 0 && !bp->colorFromLayer &&
                       (mode == DisplayMode::Shaded || mode == DisplayMode::Ghosted || mode == DisplayMode::XRay)) {
                base = QColor(bp->color.Red(), bp->color.Green(), bp->color.Blue());
            }
        }
        // Curvature colours: the finer mesh with the curvature at each vertex.
        const auto analysed = m_doc->curvatureAnalysis(o.id) ? dn::cachedCurvatureMesh(o.geometry) : nullptr;
        // Draft angle colours: the same finer mesh (a mesh object's own), coloured by each vertex's normal.
        const auto drafted = !analysed && m_doc->draftAngleAnalysis(o.id) ? dn::draftMesh(o.geometry) : nullptr;
        // Thickness colours: the same finer mesh, a thickness at each vertex.
        const auto thick = !analysed && !drafted && m_doc->thicknessAnalysis(o.id) ? dn::cachedThicknessMesh(o.geometry) : nullptr;
        if (analysedOnly && !analysed && !drafted && !thick) continue;
        const auto mesh = analysed ? analysed->mesh : drafted ? drafted : thick ? thick->mesh : dn::objectDisplayMesh(o);
        if (!mesh) continue;
        const auto style = dn::CurvatureStyle(m_doc->curvatureAnalysisStyle());
        const double lo = m_doc->curvatureRangeMin(), hi = m_doc->curvatureRangeMax();
        const bool selected = shownSelected(o.id) &&
                              std::find(m_preview.quiet.begin(), m_preview.quiet.end(), o.id) == m_preview.quiet.end();
        // Dragged by the gumball: shaded where it is going (a copy leaves the original, unselected).
        const bool live = m_live.active && m_liveIds.count(o.id);
        std::vector<std::pair<bool, std::optional<ON_Xform>>> draws;
        if (!live) draws.push_back({selected, piece ? std::optional<ON_Xform>(placed) : std::nullopt});
        else {
            if (m_live.copy) draws.push_back({false, piece ? std::optional<ON_Xform>(placed) : std::nullopt});
            draws.push_back({true, m_live.xf * placed});
        }
        const bool faded = m_doc->fadedForBlockEdit(o);
        // Batch 18, sculpt card (修正 2026-11-17): Sculpt's polygon frame, a mesh's face edges over the faces it is drawn
        // with (the plain ones or its mask's pieces), from the same display mesh (GlShadedRenderer::Item::frame).
        const bool framed = shaded && ON_Mesh::Cast(o.geometry.get()) &&
                            std::find(m_preview.frame.begin(), m_preview.frame.end(), o.id) != m_preview.frame.end();
        for (const auto& [sel, moveBy] : draws) {
        struct FrameMark {
            std::vector<GlShadedRenderer::Item>* list;
            size_t from;
            bool frame, sel;
            float owner;
            ~FrameMark()
            {
                if (list)
                    for (size_t k = from; k < list->size(); ++k) (*list)[k].frame = frame, (*list)[k].owner = owner, (*list)[k].outline = sel ? rgbOf(kSelected) : std::array<float, 3>{-1, -1, -1};
            }
        } frameMark{shaded, shaded ? shaded->size() : 0, framed, sel, ownerNumber(o.id)};  // card 77M: whose faces
        const ON_Xform* xf = moveBy ? &*moveBy : nullptr;
        const auto* subd = ON_SubD::Cast(o.geometry.get());
        // The SubD panel (docs/commands/subd_panel_display.md): the smooth surface off, or see-through.
        if (subd && dn::subdDrawnSmooth(*subd) && !dn::subdView().showSmooth) continue;
        if (shaded && !analysed && !drafted && !thick && (mode == DisplayMode::Sketch || (mode == DisplayMode::Rendered && !m_whiteModel))) {
            // Sketch objects' painted faces in their own colours (docs/commands/sketch_groups_paint.md): one item a colour.
            // Rendered too (docs/commands/skp.md: a SketchUp model's painted faces).
            const auto pieces = dn::sketchColourPieces(o.geometry);
            for (const auto& [colour, geometry] : pieces) {
                GlShadedRenderer::Item item;
                item.mesh = dn::cachedMesh(geometry);
                if (!item.mesh) continue;
                if (xf) item.move = *xf;
                const QColor c = colour == ON_Color::UnsetColor ? base : QColor(colour.Red(), colour.Green(), colour.Blue());
                item.colour[0] = float(sel ? c.redF() * 0.7 + tint.redF() * 0.3 : c.redF());
                item.colour[1] = float(sel ? c.greenF() * 0.7 + tint.greenF() * 0.3 : c.greenF());
                item.colour[2] = float(sel ? c.blueF() * 0.7 + tint.blueF() * 0.3 : c.blueF());
                if (faded)
                    for (float& ch : item.colour) ch = 0.2f * ch + 0.8f * 0.95f;
                if (ownMode) item.mode = int(mode);
                shaded->push_back(std::move(item));
            }
            if (!pieces.empty()) continue;
        }
        // ---- batch 15, terrain card (docs/commands/terrain.md): a terrain's painted cells in their colours (TerrainPaint;
        // display only), one item a colour, in the modes that show colour (not the ink and grey ones).
        if (shaded && !analysed && !drafted && !thick && !m_whiteModel && mode != DisplayMode::Monochrome && (mode == DisplayMode::Sketch || !drawnInInk(mode))) {
            const auto pieces = dn::terrainColourPieces(o.geometry);
            for (const auto& [colour, geometry] : pieces) {
                GlShadedRenderer::Item item;
                item.mesh = dn::cachedMesh(geometry);
                if (!item.mesh) continue;
                if (xf) item.move = *xf;
                const QColor c = colour == ON_Color::UnsetColor ? base : QColor(colour.Red(), colour.Green(), colour.Blue());
                item.colour[0] = float(sel ? c.redF() * 0.7 + tint.redF() * 0.3 : c.redF());
                item.colour[1] = float(sel ? c.greenF() * 0.7 + tint.greenF() * 0.3 : c.greenF());
                item.colour[2] = float(sel ? c.blueF() * 0.7 + tint.blueF() * 0.3 : c.blueF());
                if (faded)
                    for (float& ch : item.colour) ch = 0.2f * ch + 0.8f * 0.95f;
                if (ownMode) item.mode = int(mode);
                shaded->push_back(std::move(item));
            }
            if (!pieces.empty()) continue;
        }
        // ---- batch 18, sculpt card (docs/commands/sculpt.md): a sculpt mask drawn dark (its masked faces one item, the rest
        // another in the object's colour).
        if (shaded && !analysed && !drafted && !thick && !(subd && !dn::subdDrawnSmooth(*subd))) {
            const auto pieces = dn::sculptMaskPieces(o.geometry);
            for (const auto& [colour, geometry] : pieces) {
                GlShadedRenderer::Item item;
                item.mesh = dn::cachedMesh(geometry);
                if (!item.mesh) continue;
                if (xf) item.move = *xf;
                const QColor c = colour == ON_Color::UnsetColor ? base : QColor(colour.Red(), colour.Green(), colour.Blue());
                item.colour[0] = float(sel ? c.redF() * 0.7 + tint.redF() * 0.3 : c.redF());
                item.colour[1] = float(sel ? c.greenF() * 0.7 + tint.greenF() * 0.3 : c.greenF());
                item.colour[2] = float(sel ? c.blueF() * 0.7 + tint.blueF() * 0.3 : c.blueF());
                if (subd && dn::subdDrawnSmooth(*subd)) item.alpha = float(dn::subdView().opacity);
                if (faded)
                    for (float& ch : item.colour) ch = 0.2f * ch + 0.8f * 0.95f;
                if (ownMode) item.mode = int(mode);
                shaded->push_back(std::move(item));
            }
            if (!pieces.empty()) continue;
        }
        // ---- batch 18, remesh_retopo card (docs/commands/remesh_retopo.md): a mesh's or SubD's polygroups in their colours
        // (Polygroups), one item a group, in the modes that show colour.
        if (shaded && !analysed && !drafted && !thick && !m_whiteModel && mode != DisplayMode::Monochrome && (mode == DisplayMode::Sketch || !drawnInInk(mode))) {
            auto pieces = dn::polygroupColourPieces(o.geometry);
            if (pieces.empty()) pieces = dn::vertexColourPieces(o.geometry);  // card 45F: ScatterBrush's painted site, trees, people
            for (const auto& [colour, geometry] : pieces) {
                GlShadedRenderer::Item item;
                item.mesh = dn::cachedMesh(geometry);
                if (!item.mesh) continue;
                if (subd && dn::subdDrawnSmooth(*subd)) item.alpha = float(dn::subdView().opacity);
                if (xf) item.move = *xf;
                const QColor c = colour == ON_Color::UnsetColor ? base : QColor(colour.Red(), colour.Green(), colour.Blue());
                item.colour[0] = float(sel ? c.redF() * 0.7 + tint.redF() * 0.3 : c.redF());
                item.colour[1] = float(sel ? c.greenF() * 0.7 + tint.greenF() * 0.3 : c.greenF());
                item.colour[2] = float(sel ? c.blueF() * 0.7 + tint.blueF() * 0.3 : c.blueF());
                if (faded)
                    for (float& ch : item.colour) ch = 0.2f * ch + 0.8f * 0.95f;
                if (ownMode) item.mode = int(mode);
                shaded->push_back(std::move(item));
            }
            if (!pieces.empty()) continue;
        }
        // ---- batch 18, voxel card (docs/commands/voxel.md): a voxel object's blocks in their colours, one item a colour
        // (made once per change), with the display gap; ink and grey modes draw its Blocky mesh plainly.
        if (shaded && !analysed && !drafted && !thick && !m_whiteModel && mode != DisplayMode::Monochrome && (mode == DisplayMode::Sketch || !drawnInInk(mode))) {
            const auto pieces = dn::voxelDisplayPieces(o.geometry);
            for (const auto& [colour, dm] : pieces) {
                GlShadedRenderer::Item item;
                item.mesh = dm;
                if (xf) item.move = *xf;
                const QColor c(colour.Red(), colour.Green(), colour.Blue());
                item.colour[0] = float(sel ? c.redF() * 0.7 + tint.redF() * 0.3 : c.redF());
                item.colour[1] = float(sel ? c.greenF() * 0.7 + tint.greenF() * 0.3 : c.greenF());
                item.colour[2] = float(sel ? c.blueF() * 0.7 + tint.blueF() * 0.3 : c.blueF());
                if (faded)
                    for (float& ch : item.colour) ch = 0.2f * ch + 0.8f * 0.95f;
                if (ownMode) item.mode = int(mode);
                shaded->push_back(std::move(item));
            }
            if (!pieces.empty()) continue;
        }
        if (shaded && !analysed && !drafted && !thick) {
            // Plainly shaded: drawn from the card through one matrix (GlShadedRenderer), nothing done here per vertex.
            GlShadedRenderer::Item item;
            item.mesh = mesh;
            if (!subd) item.sdf = dn::cachedSdfGpu(o.geometry);  // card 37C: an SDF object ray-marched (null otherwise)
            if (subd && dn::subdDrawnSmooth(*subd)) item.alpha = float(dn::subdView().opacity);
            if (o.reference) item.alpha = 0.35f;  // card 39N: a reference is drawn see-through
            if (xf) item.move = *xf;
            // (DNURBS_NO_MATERIAL_TEXTURES=1: plain colours, to measure what the textures cost.)
            static const bool texturesOff = qEnvironmentVariableIsSet("DNURBS_NO_MATERIAL_TEXTURES");
            if (mode == DisplayMode::Rendered && !texturesOff) {
                // Card 65D: a material's texture (Building Rules writes "Material.Pattern" on its pieces).
                for (const auto& [k, v] : o.userStrings)
                    if (k == "Material.Pattern") {
                        item.pattern = materialPatternCode(v, &item.variant);
                        item.metre = float(ON::UnitScale(ON::LengthUnitSystem::Meters, m_doc->units()));
                        break;
                    }
            }
            // 2026-12-24 (docs/commands/feedback_0_4_0.md): Rendered shows a material's see-through: glass and water given
            // by the Materials panel or render_window op=material (user text material.Opacity, core/MaterialLibrary.h)
            // were drawn as solid colour, so a facade's glazing could only be judged in the render window. Drawn in the
            // see-through pass (after the solid faces, farthest first), never clearer than 0.2 so the pane still shows.
            if (mode == DisplayMode::Rendered && item.alpha > 0.999f)
                for (const auto& [k, v] : o.userStrings)
                    if (k == "material.Opacity") {
                        bool ok = false;
                        const float a = QString::fromStdString(v).toFloat(&ok);
                        if (ok && a < 0.999f) item.alpha = std::clamp(a, 0.2f, 1.0f);
                        break;
                    }
            item.colour[0] = float(sel ? base.redF() * 0.7 + tint.redF() * 0.3 : base.redF());
            item.colour[1] = float(sel ? base.greenF() * 0.7 + tint.greenF() * 0.3 : base.greenF());
            item.colour[2] = float(sel ? base.blueF() * 0.7 + tint.blueF() * 0.3 : base.blueF());
            if (faded)  // BlockEdit: the rest of the model pale
                for (float& ch : item.colour) ch = 0.2f * ch + 0.8f * 0.95f;
            if (ownMode) item.mode = int(mode);
            shaded->push_back(std::move(item));
            continue;
        }
        // Per vertex: where it lands on screen, its depth and its shade (plain floats: a big mesh has
        // hundreds of thousands of vertices, done again every frame).
        const size_t nv = mesh->vertices.size();
        std::vector<float> sx(nv), sy(nv), z(nv), rgb(3 * nv), nrm(3 * nv, 0.f), fac(nv, 1.f);
        const float br = float(sel ? base.redF() * 0.7 + tint.redF() * 0.3 : base.redF());
        const float bg = float(sel ? base.greenF() * 0.7 + tint.greenF() * 0.3 : base.greenF());
        const float bb = float(sel ? base.blueF() * 0.7 + tint.blueF() * 0.3 : base.blueF());
        for (size_t i = 0; i < nv; ++i) {
            ON_3dPoint p = mesh->vertices[i];
            ON_3dVector n = mesh->normals[i];
            if (xf) {
                p.Transform(*xf);
                n.Transform(*xf);
                n.Unitize();
            }
            const QPointF q = worldToScreen(p);
            sx[i] = float(q.x()), sy[i] = float(q.y());
            if (dn::clippedAway(m_clipPlanes, p)) sx[i] = NAN;  // cut away by a clipping plane: its triangles go
            z[i] = depthOf(p);
            ON_3dVector toEye = perspective() ? cam.eye - p : m_viewPlane.zaxis;
            toEye.Unitize();
            float draftRgb[3] = {0, 0, 0};
            if (drafted) dn::draftColour(dn::draftAngle(n, m_doc->draftDirection()), m_doc->draftMin(), m_doc->draftMax(), draftRgb);
            if (thick) {
                const double t = thick->thickness[i];
                if (std::isfinite(t)) dn::thicknessColour(t, m_doc->thicknessMin(), m_doc->thicknessMax(), draftRgb);
                else draftRgb[0] = draftRgb[1] = draftRgb[2] = 0.55f;
            }
            // Both sides are lit; the back a little darker. (Plain shading decides the side for each pixel, from
            // the triangle's facing, in the shader: the normal as it is.)
            const ON_3dVector own = n;
            const bool backSide = n * toEye < 0;
            if (backSide) n = -n;
            const double d = std::max(0.0, n * light);
            if (analysed || drafted || thick) {
                // The colour carries the information: lit only a little, so the shape still reads.
                float c[3] = {0.55f, 0.55f, 0.55f};
                if (drafted || thick) {
                    std::copy(draftRgb, draftRgb + 3, c);
                } else {
                    const double k1 = analysed->k1[i], k2 = analysed->k2[i];
                    if (std::isfinite(k1) && std::isfinite(k2)) dn::curvatureColour(dn::curvatureShade(style, dn::curvatureValue(style, k1, k2), lo, hi), c);
                }
                const float k = float((backSide ? 0.85 : 1.0) * std::min(1.0, 0.75 + 0.3 * d));
                const float mix = sel ? 0.25f : 0.f;
                for (int j = 0; j < 3; ++j) {
                    const float tintj = float(j == 0 ? tint.redF() : j == 1 ? tint.greenF() : tint.blueF());
                    rgb[3 * i + size_t(j)] = std::min(1.f, ((1 - mix) * c[j] + mix * tintj) * k);
                }
                continue;
            }
            // Plain shading: the base colour and the normal turned towards the viewer; the light is worked out for
            // each pixel (MeshBatch::lit).
            rgb[3 * i] = br, rgb[3 * i + 1] = bg, rgb[3 * i + 2] = bb;
            nrm[3 * i] = float(own.x), nrm[3 * i + 1] = float(own.y), nrm[3 * i + 2] = float(own.z);
        }
        auto ok = [&](int i) { return std::isfinite(sx[size_t(i)]) && std::isfinite(sy[size_t(i)]); };
        auto put = [&](int i) {
            const size_t k = size_t(i);
            meshes.lit(sx[k], sy[k], z[k], rgb[3 * k], rgb[3 * k + 1], rgb[3 * k + 2], nrm[3 * k], nrm[3 * k + 1], nrm[3 * k + 2], fac[k]);
        };
        auto tri = [&](int a, int b, int c) {
            if (!ok(a) || !ok(b) || !ok(c)) return;  // behind the camera
            put(a);
            put(b);
            put(c);
        };
        meshes.data.reserve(meshes.data.size() + 2 * 3 * MeshBatch::kFloats * mesh->faces.size());
        for (const auto& f : mesh->faces) {
            tri(f[0], f[1], f[2]);
            if (f[2] != f[3]) tri(f[0], f[2], f[3]);  // a quad is drawn as two triangles
        }
        }
    }
}

void ViewportWidget::drawZebra(ZebraBatch& batch, bool emap) const
{
    if (!m_doc) return;
    for (dn::ObjectId id : m_doc->objectsWithZebra()) {
        if (m_doc->emap(id) != emap) continue;  // batch 19: EMap objects in their own batch
        const dn::Object* o = m_doc->find(id);
        if (!o || !m_doc->isVisible(*o)) continue;
        const auto mesh = dn::cachedZebraMesh(o->geometry);
        if (!mesh) continue;
        const bool live = m_live.active && !m_live.copy && m_liveIds.count(id);
        const size_t nv = mesh->vertices.size();
        std::vector<ON_3dPoint> at(nv);
        std::vector<ON_3dVector> nrm(nv);
        std::vector<QPointF> screen(nv);
        std::vector<float> z(nv);
        std::vector<char> ok(nv);
        for (size_t i = 0; i < nv; ++i) {
            at[i] = mesh->vertices[i];
            nrm[i] = mesh->normals[i];
            if (live) {
                at[i].Transform(m_live.xf);
                nrm[i].Transform(m_live.xf);
                nrm[i].Unitize();
            }
            screen[i] = worldToScreen(at[i]);
            z[i] = depthOf(at[i]);
            ok[i] = std::isfinite(screen[i].x()) && std::isfinite(screen[i].y()) && !dn::clippedAway(m_clipPlanes, at[i]);
        }
        auto put = [&](int i) {
            const size_t k = size_t(i);
            batch.vertex(float(screen[k].x()), float(screen[k].y()), z[k], float(at[k].x), float(at[k].y), float(at[k].z), float(nrm[k].x), float(nrm[k].y), float(nrm[k].z));
        };
        auto tri = [&](int a, int b, int c) {
            if (!ok[size_t(a)] || !ok[size_t(b)] || !ok[size_t(c)]) return;
            put(a);
            put(b);
            put(c);
        };
        batch.data.reserve(batch.data.size() + 2 * 27 * mesh->faces.size());
        for (const auto& f : mesh->faces) {
            tri(f[0], f[1], f[2]);
            if (f[2] != f[3]) tri(f[0], f[2], f[3]);
        }
    }
}

void ViewportWidget::drawCurvatureGraphs(LineBatch& lines) const
{
    if (!m_doc || m_doc->curvatureGraphFactor() <= 0) return;
    const auto& style = m_doc->curvatureGraphStyle();
    const double scale = m_doc->curvatureGraphFactor() * style.scale / 100.0;
    dn::CombOptions options;
    options.density = style.density;
    options.surface = style.surface;
    const QColor hair(226, 130, 200), tips(170, 30, 130);
    for (dn::ObjectId id : m_doc->objectsWithCurvatureGraph()) {
        const dn::Object* o = m_doc->find(id);
        if (!o || !m_doc->isVisible(*o)) continue;
        const auto combs = dn::cachedCombs(o->geometry, options);
        if (!combs) continue;
        const bool live = m_live.active && !m_live.copy && m_liveIds.count(id);
        for (const dn::CombRun& run : combs->runs) {
            auto tipOf = [&](ON_3dPoint a, ON_3dVector t, ON_3dPoint* base) {
                if (live) {
                    a.Transform(m_live.xf);
                    t.Transform(m_live.xf);
                }
                if (base) *base = a;
                return ON_3dPoint(a + scale * t);
            };
            if (style.hair) {
                lines.pen(hair, 1.0f);
                for (size_t i = 0; i < run.at.size(); ++i) {
                    ON_3dPoint a;
                    const ON_3dPoint b = tipOf(run.at[i], run.tooth[i], &a);
                    drawSegment(lines, a, b);
                }
            }
            std::vector<ON_3dPoint> tip(run.lineAt.size());
            for (size_t i = 0; i < run.lineAt.size(); ++i) tip[i] = tipOf(run.lineAt[i], run.lineTooth[i], nullptr);
            lines.pen(tips, 1.6f);
            drawPolyline(lines, tip);
        }
    }
}

void ViewportWidget::paintZebra()
{
    if (!m_zebra || !m_doc || !m_doc->anyZebra()) return;
    const Camera cam = camera();
    const ON_3dVector look = perspective() ? cam.forward : -m_viewPlane.zaxis;
    static const float kStripes[3] = {32.f, 16.f, 8.f};
    // Stripes, then (batch 19, docs/commands/analysis_annotation.md) the EMap objects with the environment.
    for (const bool emap : {false, true}) {
        ZebraBatch batch;
        drawZebra(batch, emap);
        m_zebra->draw(batch, width(), height(), QVector3D(float(cam.eye.x), float(cam.eye.y), float(cam.eye.z)),
                      QVector3D(float(look.x), float(look.y), float(look.z)), perspective(), m_doc->zebraHorizontal(),
                      kStripes[std::clamp(m_doc->zebraWidth(), 0, 2)], emap ? 1 + std::clamp(m_doc->emapStyle(), 0, 1) : 0);
    }
}

void ViewportWidget::drawOverlay(QPainter& p) const
{
    p.setRenderHint(QPainter::Antialiasing, true);
    // Control points as small squares, selected ones filled yellow.
    for (dn::ObjectId id : m_doc ? m_doc->objectsWithPointsOn() : std::vector<dn::ObjectId>{}) {
        auto pts = dn::shownPoints(*m_doc, id);  // edit points under EditPtOn (card undo_edit_more)
        if (m_live.active && !m_live.copy && m_liveIds.count(id))
            for (ON_3dPoint& q : pts) q.Transform(m_live.xf);
        p.setPen(QPen(QColor(20, 20, 20), 1.2));
        for (size_t i = 0; i < pts.size(); ++i) {
            if (m_doc->isPointHidden(id, int(i))) continue;  // HidePt
            const QPointF s = worldToScreen(pts[i]);
            if (!std::isfinite(s.x())) continue;
            p.setBrush(m_doc->isPointSelected(id, int(i)) ? kSelected : QColor(255, 255, 255));
            p.drawRect(QRectF(s.x() - 3.5, s.y() - 3.5, 7, 7));
        }
        p.setBrush(Qt::NoBrush);
    }
}

ViewportWidget::~ViewportWidget()
{
    auto& all = peers();
    all.erase(std::remove(all.begin(), all.end(), this), all.end());
    // The base class destroys the context after this; don't let its signal call back into us.
    if (context()) disconnect(context(), nullptr, this, nullptr);
    releaseGl();
}

void ViewportWidget::releaseGl()
{
    // GL objects must be destroyed with their context current, before the context goes away.
    if (!context()) return;
    makeCurrent();
    m_lines.reset();
    m_meshes.reset();
    m_clouds.reset();
    m_shaded.reset();
    m_wires.reset();
    m_effects.reset();
    m_zebra.reset();
    m_overlay.reset();
    m_pictures.reset();  // batch 19, views_windows card
    doneCurrent();
}

// ---- card MEM1 (docs/commands/batch59_curved_architecture.md, MEM1 内存不释放)
std::pair<size_t, size_t> ViewportWidget::cardUse() const
{
    size_t n = 0, b = 0;
    if (m_shaded) n += m_shaded->cachedEntries(), b += m_shaded->cachedBytes();
    if (m_wires) n += m_wires->cachedEntries(), b += m_wires->cachedBytes();
    return {n, b};
}

size_t ViewportWidget::releaseGone()
{
    if (!context() || (!m_shaded && !m_wires)) return 0;
    makeCurrent();
    size_t b = 0;
    if (m_shaded) b += m_shaded->dropGone();
    if (m_wires) b += m_wires->dropGone();
    doneCurrent();
    return b;
}

std::pair<size_t, size_t> ViewportWidget::cardUseAll()
{
    // Roadmap 15, item 3: the views of one window share what is on the card: each buffer counted once.
    std::pair<size_t, size_t> t{0, 0};
    std::unordered_set<const void*> seen;
    for (const ViewportWidget* v : peers()) {
        if (v->m_shaded) v->m_shaded->cardUse(seen, t.first, t.second);
        if (v->m_wires) v->m_wires->cardUse(seen, t.first, t.second);
    }
    return t;
}

std::array<size_t, 3> ViewportWidget::cardSplitAll()
{
    std::array<size_t, 3> t{0, 0, 0};
    std::unordered_set<const void*> seen;
    size_t entries = 0;
    for (const ViewportWidget* v : peers()) {
        if (v->m_shaded) v->m_shaded->cardUse(seen, entries, t[0]);
        if (v->m_wires) v->m_wires->cardUse(seen, entries, t[1]);
        const size_t f = v->m_shaded ? v->m_shaded->cachedBytes() : 0, w = v->m_wires ? v->m_wires->cachedBytes() : 0;
        t[2] += f + w > 0 ? 1 : 0;  // views that draw from the card
    }
    return t;
}

size_t ViewportWidget::releaseGoneAll()
{
    size_t b = 0;
    for (ViewportWidget* v : peers()) b += v->releaseGone();
    return b;
}

void ViewportWidget::initializeGL()
{
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &ViewportWidget::releaseGl, Qt::UniqueConnection);
    initializeOpenGLFunctions();
    m_lines = std::make_unique<GlLineRenderer>();
    m_lines->initialize();
    m_overlay = std::make_unique<GlImageOverlay>();
    m_overlay->initialize();
    m_meshes = std::make_unique<GlMeshRenderer>();
    m_meshes->initialize();
    m_clouds = std::make_unique<GlPointCloudRenderer>();
    m_clouds->initialize();
    m_shaded = std::make_unique<GlShadedRenderer>();
    m_shaded->initialize();
    m_wires = std::make_unique<GlWireRenderer>();
    m_wires->initialize();
    m_effects = std::make_unique<GlScreenEffects>();
    m_effects->initialize();
    m_zebra = std::make_unique<GlZebraRenderer>();
    m_zebra->initialize();
    m_pictures = std::make_unique<GlPictureRenderer>();  // batch 19, views_windows card
    m_pictures->initialize();
}

void ViewportWidget::paintGL()
{
    paintScene();
    static bool first = true;  // card 56D: the first frame any viewport drew (DNURBS_STARTUP_TRACE=1)
    if (first) dn::startupMark("first viewport frame drawn");
    first = false;
}

namespace {
// How a display mode lights its faces (docs/commands/display_modes.md, display_modes_more.md).
void modeLight(ViewportWidget::DisplayMode m, float& ambient, float& diffuse, GlShadedRenderer::Style& style)
{
    using M = ViewportWidget::DisplayMode;
    if (m == M::Arctic || m == M::Pen || m == M::Technical || m == M::Artistic) {
        // No light from one side: Arctic's shape comes from its hollows, Pen's, Technical's and Artistic's from lines.
        ambient = 1.f, diffuse = 0.f;
        style.backShade = 1.f;
    }
    if (m == M::Sketch) {
        // Sketch: soft light (each side of a box its own tone, none dark), backs blue-grey.
        ambient = 0.52f, diffuse = 0.52f;
        style.backShade = 1.f;
        style.backTint = true;
    }
    if (m == M::Balloon) {
        // Balloon (docs/commands/balloon.md): the gloss is the shader's (Style::glossy, its camera set by the caller).
        ambient = 0.38f, diffuse = 0.7f;
        style.backShade = 0.9f;
        style.glossy = true;
    }
    if (m == M::Rendered) {
        // Rendered: the objects' colours under a stronger light, the back faces as the front.
        ambient = 0.38f, diffuse = 0.7f;
        style.backShade = 0.9f;
    }
    style.flat = ViewportWidget::flatShade();
}
}  // namespace

void ViewportWidget::drawOwnModeFaces(std::vector<GlShadedRenderer::Item>& own, const ON_Xform& clip, const ON_3dVector& light)
{
    if (!m_shaded || own.empty()) return;
    std::map<int, std::vector<GlShadedRenderer::Item>> byMode;
    for (auto& i : own) byMode[i.mode].push_back(i);
    const Camera cam = camera();
    for (auto& [m, items] : byMode) {
        GlShadedRenderer::Style style;
        float ambient = 0.45f, diffuse = 0.6f;  // MeshBatch's (Shaded)
        modeLight(DisplayMode(m), ambient, diffuse, style);
        if (style.glossy) {  // Balloon (docs/commands/balloon.md): the camera for the reflections
            style.perspective = perspective();
            style.eye = cam.eye;
            style.forward = perspective() ? cam.forward : -m_viewPlane.zaxis;
            style.up = perspective() ? cam.up : m_viewPlane.yaxis;
        }
        if (DisplayMode(m) == DisplayMode::Ghosted) {
            // Half see-through, the farthest first, leaving the depth alone.
            style.alpha = 0.5f;
            style.backToFront = true;
            style.forward = perspective() ? cam.forward : -m_viewPlane.zaxis;
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
            glDepthMask(GL_FALSE);
            m_shaded->draw(items, clip, light, ambient, diffuse, style);
            glDepthMask(GL_TRUE);
            continue;
        }
        m_shaded->draw(items, clip, light, ambient, diffuse, style);
    }
}

void ViewportWidget::drawModeContours(const std::vector<GlShadedRenderer::Item>& items, DisplayMode mode, const ON_Xform& clip)
{
    if (!m_shaded || items.empty() || !drawnInInk(mode)) return;
    GlShadedRenderer::Contour con;
    con.perspective = perspective();
    const Camera cam = camera();
    con.eye = cam.eye;
    con.forward = perspective() ? cam.forward : -m_viewPlane.zaxis;
    if (con.perspective) {
        const double k = 2.0 / (1.0 / m_near - 1.0 / m_far);
        con.a = float(k / m_near - 1);
        con.lift = 0.999f;
        con.minW = float(std::max(m_near, m_distance * 1e-4));
    } else {
        con.orthoShift = 2e-3f;
    }
    if (mode == DisplayMode::Arctic) {
        const float grey[4] = {150 / 255.f, 153 / 255.f, 158 / 255.f, 1.f};
        std::copy(grey, grey + 4, con.colour);
        con.width = 1.0f;
    } else if (mode == DisplayMode::Artistic) {
        const float graphite[4] = {58 / 255.f, 56 / 255.f, 54 / 255.f, 1.f};
        std::copy(graphite, graphite + 4, con.colour);
        con.width = 2.0f;
        con.pencil = 1.4f;
    } else {
        // Sketch's and Technical's outline thicker than their edges, so a shape's outline stands out.
        const float ink[4] = {20 / 255.f, 20 / 255.f, 20 / 255.f, 1.f};
        std::copy(ink, ink + 4, con.colour);
        con.width = mode == DisplayMode::Sketch ? 2.6f : mode == DisplayMode::Technical ? 2.4f : kPenWidth;
    }
    // The faces just inside an outline rise steeply towards the viewer and would hide the line's inner half,
    // leaving it thin: the line laid just outside the faces instead (Technical's outline is its boldest line). Card 77M:
    // Pen and the rest only where the depth buffer hides lines (LineHide reads the faces round the line's middle).
    if (mode == DisplayMode::Technical || mode == DisplayMode::Artistic || !m_lineHide.places) con.outward = 0.85f;
    con.hide = m_lineHide;
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    if (m_lineHide.places) glDisable(GL_DEPTH_TEST);
    struct DepthBack {
        QOpenGLFunctions* gl;
        ~DepthBack() { gl->glEnable(GL_DEPTH_TEST); }
    } depthBack{this};
    // Card 77M: a selected object's outline in the selection's colour, as its other lines: in ink it was cut into arcs
    // where those lie along it.
    if (std::any_of(items.begin(), items.end(), [](const auto& i) { return i.outline[0] >= 0; })) {
        std::map<std::array<float, 3>, std::vector<GlShadedRenderer::Item>> byColour;  // ink first
        for (const auto& i : items) byColour[i.outline].push_back(i);
        for (const auto& [colour, some] : byColour) {
            GlShadedRenderer::Contour c = con;
            if (colour[0] >= 0) std::copy(colour.begin(), colour.end(), c.colour);
            if (colour == rgbOf(kSelected)) c.width = std::max(c.width, 2.0f);
            else if (colour[0] >= 0) c.width = std::min(c.width, 1.2f);  // a node result's: no heavier than its edges
            m_shaded->drawContours(some, clip, width(), height(), c);
        }
    } else m_shaded->drawContours(items, clip, width(), height(), con);
    if (mode == DisplayMode::Artistic) {  // a second, lighter stroke along the outline
        con.seed = 3.1f;
        con.width = 1.3f;
        con.colour[3] = 0.5f;
        m_shaded->drawContours(items, clip, width(), height(), con);
    }
}

void ViewportWidget::paintScene()
{
    // docs/commands/layouts_details.md: the document drawn in this viewport's space (the model, a page, a detail).
    struct SpaceGuard {
        const dn::Document* doc;
        ~SpaceGuard()
        {
            if (doc) doc->setDrawingSpace(std::nullopt);
        }
    } spaceGuard{m_doc};
    if (m_doc) m_doc->setDrawingSpace(dn::Document::Space{m_layoutRole ? m_layoutPage : ON_nil_uuid, m_layoutRole == 2 ? m_layoutDetail : 0});
    m_piecesStamp.reset();  // card PERF-DWG: instances' pieces checked against this frame's layers and blocks
    // Card 63A: the pattern view shows only the 版片 layer, the 3D view beside it all but it.
    std::optional<dn::PatternDrawScope> patternScope;
    if (m_doc && m_patternRole) patternScope.emplace(*m_doc, m_patternRole);
    QElapsedTimer clock;
    clock.start();
    auto lap = [&](int stage) {
        m_stageTimes[size_t(stage)] += clock.nsecsElapsed() * 1e-6;
        clock.restart();
    };
    // One painter for the whole frame: the GL drawing goes between begin/endNativePainting, so the
    // painter's own state (used for the overlay) is kept apart from ours.
    const QColor background = m_capture ? m_capture->background : backgroundColour();
    glClearColor(float(background.redF()), float(background.greenF()), float(background.blueF()), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (m_mode == DisplayMode::Sketch && !m_capture) clearSketchBackground();
    if (m_mode == DisplayMode::Rendered && (!m_capture || m_capture->background == backgroundColour())) {
        // Rendered (docs/commands/display_modes_more.md): a sky, deeper blue at the top to almost white at the bottom, in
        // bands of a few pixels (a capture on the mode's own background too, so it matches the screen).
        GLint vp[4] = {0, 0, 0, 0};
        glGetIntegerv(GL_VIEWPORT, vp);
        const int H = std::max(vp[3], 1);
        const QColor top(150, 186, 222), low(240, 243, 246);
        glEnable(GL_SCISSOR_TEST);
        const int step = std::max(2, H / 96);
        for (int y = 0; y < H; y += step) {
            const double f = double(y) / H;  // 0 at the bottom
            glScissor(vp[0], vp[1] + y, vp[2], std::min(step, H - y));
            glClearColor(float(low.redF() + (top.redF() - low.redF()) * f), float(low.greenF() + (top.greenF() - low.greenF()) * f),
                         float(low.blueF() + (top.blueF() - low.blueF()) * f), 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
        glDisable(GL_SCISSOR_TEST);
    }
    if (m_layoutRole == 1) drawPaper();  // docs/commands/layouts_details.md
    if (m_layoutRole == 0 && !m_capture) drawViewBitmap();  // batch 19, views_windows card: behind everything
    // Shaded: surfaces first (pushed back a little so edges on them show), then the grid, edges and
    // curves, all depth-tested so what is behind a surface is hidden. Objects with display modes of their own
    // (docs/commands/display_modes_more.md) may have faces in a wireframe view.
    m_depth = facesShown() || objectFacesShown() || !m_preview.meshes.empty() ||  // BalloonLab's tubes (balloon.md)
              !m_nodePreview.meshes.empty();                                        // node results (nodes.md)
    // The grid and axes first, behind everything: objects on or below the grid plane cover them.
    {
        LineBatch grid, axes;
        const bool depth = m_depth;
        m_depth = false;
        if (m_layoutRole == 0) drawGrid(grid, axes);  // pages and details have none (docs/commands/layouts_details.md)
        m_depth = depth;
        if (m_lines) {
            // A capture draws the grid and its axes only when asked (pictures usually go without).
            if (!m_capture || m_capture->grid) m_lines->draw(grid, width(), height());
            if (!m_capture || m_capture->axes) m_lines->draw(axes, width(), height());
        }
    }
    lap(0);
    if (!m_depth) {
        // Batch 19, views_windows card: Picture objects in a wireframe view, hiding each other; the lines go over them.
        GlClip::set(m_doc ? dn::activeClippingPlanes(*m_doc, viewportId(), {}, ON_Xform::IdentityTransformation) : std::vector<ON_PlaneEquation>{});
        updateDepthRange();  // the near and far planes round the objects (only the shaded path sets them otherwise)
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        drawPictures(clipMatrix(true));
        glDisable(GL_DEPTH_TEST);
        GlClip::set({});
    }
    // Clipping planes (docs/commands/clipping_planes.md): those on in this viewport, where the gumball is taking them.
    m_clipPlanes = m_doc ? dn::activeClippingPlanes(*m_doc, viewportId(), m_live.active && !m_live.copy ? m_live.ids : std::vector<dn::ObjectId>{},
                                                    m_live.xf)
                         : std::vector<ON_PlaneEquation>{};
    GlClip::set(m_clipPlanes);
    // Clipping sections (docs/commands/clipping_sections.md): of those planes, the ones showing sections.
    m_sections = m_doc ? dn::activeSections(*m_doc, viewportId(), m_live.active && !m_live.copy ? m_live.ids : std::vector<dn::ObjectId>{},
                                            m_live.xf)
                       : std::vector<dn::ActiveSection>{};
    // Shaded: surfaces next (pushed back a little so edges on them show), then edges and curves,
    // depth-tested so what is behind a surface is hidden.
    if (m_depth) {
        updateDepthRange();
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        MeshBatch meshes;
        std::vector<GlShadedRenderer::Item> shaded;
        drawMeshes(meshes, false, m_shaded ? &shaded : nullptr);
        drawHatchFills(meshes);
        drawSectionFills(meshes);
        // Objects drawn in display modes of their own (SetObjectDisplayMode, ShadeSelected): apart, each mode with its
        // own light, after the view's (docs/commands/display_modes_more.md).
        std::vector<GlShadedRenderer::Item> own;
        {
            const auto split = std::stable_partition(shaded.begin(), shaded.end(), [](const GlShadedRenderer::Item& i) { return i.mode < 0; });
            own.assign(std::make_move_iterator(split), std::make_move_iterator(shaded.end()));
            shaded.erase(split, shaded.end());
        }
        lap(1);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(1.0f, 1.0f);
        ON_3dVector light(meshes.light[0], meshes.light[1], meshes.light[2]);
        const ON_Xform clip = clipMatrix(true);
        // Shadows (docs/commands/shadows.md): the faces' depth as the sun sees them first, then the faces lit by the sun
        // and darkened where it does not reach; the ground's shadows after the faces.
        const dn::ShadowSettings& sun = dn::shadowSettings();
        std::optional<ON_3dVector> toSun;
        ON_BoundingBox casters;
        if (sun.on && m_shaded && !shaded.empty() && m_mode != DisplayMode::Ghosted && m_mode != DisplayMode::XRay) {
            toSun = dn::sunDirection(sun);
            casters = m_shaded->itemsBox(shaded);
            if (toSun && casters.IsValid()) {
                const ON_Xform sunClip = dn::sunClip(*toSun, casters, sun.ground);
                if (m_shaded->renderShadowMap(shaded, sunClip)) {
                    m_shaded->setShadows(true, sunClip, float(sun.strength));
                    light = *toSun;
                } else {
                    toSun.reset();
                }
            }
        }
        if (!toSun && m_shaded) m_shaded->setShadows(false);
        GlShadedRenderer::Style style;
        float ambient = meshes.ambient, diffuse = meshes.diffuse;
        modeLight(m_mode, ambient, diffuse, style);
        if (style.glossy) {  // Balloon (docs/commands/balloon.md): the camera for the reflections
            const Camera cam = camera();
            style.perspective = perspective();
            style.eye = cam.eye;
            style.forward = perspective() ? cam.forward : -m_viewPlane.zaxis;
            style.up = perspective() ? cam.up : m_viewPlane.yaxis;
        }
        if (m_mode == DisplayMode::Ghosted) {
            // The other faces (analysis colours, hatches) solid first; then the shaded ones half see-through, the farthest
            // first and leaving the depth alone, so all of them show; then their depth alone, so lines behind them can be
            // told from lines in front (drawn fainter).
            if (m_meshes) m_meshes->draw(meshes, width(), height());
            paintZebra();
            style.alpha = 0.5f;
            style.backToFront = true;
            const Camera cam = camera();
            style.forward = perspective() ? cam.forward : -m_viewPlane.zaxis;
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);  // the picture stays opaque
            glDepthMask(GL_FALSE);
            if (m_shaded) m_shaded->draw(shaded, clip, light, ambient, diffuse, style);
            glDepthMask(GL_TRUE);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            if (m_shaded) m_shaded->draw(shaded, clip, light, ambient, diffuse);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        } else {
            // See-through SubD surfaces (the SubD panel's opacity) after the solid faces: farthest first, blended, leaving
            // the depth alone so what lies behind them shows.
            std::vector<GlShadedRenderer::Item> clear;
            for (auto it = shaded.begin(); it != shaded.end();)
                if (it->alpha < 0.999f) clear.push_back(std::move(*it)), it = shaded.erase(it);
                else ++it;
            if (m_shaded) m_shaded->draw(shaded, clip, light, ambient, diffuse, style);
            if (m_shaded) m_shadedStats = m_shaded->lastStats();  // card 77K: --bench-orbit says it
            if (m_meshes) m_meshes->draw(meshes, width(), height());
            paintZebra();
            if (m_shaded && !clear.empty()) {
                GlShadedRenderer::Style see = style;
                see.backToFront = true;
                const Camera cam = camera();
                see.forward = perspective() ? cam.forward : -m_viewPlane.zaxis;
                const GLboolean blendWas = glIsEnabled(GL_BLEND);
                glEnable(GL_BLEND);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
                glDepthMask(GL_FALSE);
                m_shaded->draw(clear, clip, light, ambient, diffuse, see);
                glDepthMask(GL_TRUE);
                if (!blendWas) glDisable(GL_BLEND);
                for (auto& c : clear) shaded.push_back(std::move(c));  // for the passes after (Arctic, Pen)
            }
        }
        // BalloonLab's balloons (docs/commands/balloon.md, 修正 2026-11-17): the command's round meshes, glossy as the
        // Balloon display mode draws, in any view.
        if (!m_capture)
            for (const dn::Preview::Mesh& pm : m_preview.meshes) {
                if (!pm.mesh) continue;
                GlShadedRenderer::Item it;
                it.mesh = pm.mesh;
                it.colour[0] = pm.color.FractionRed(), it.colour[1] = pm.color.FractionGreen(), it.colour[2] = pm.color.FractionBlue();
                it.mode = int(DisplayMode::Balloon);
                own.push_back(std::move(it));
            }
        // The node graph's results (batch 21, docs/commands/nodes.md): shaded in their preview colour.
        for (const dn::Preview::Mesh& pm : m_nodePreview.meshes) {
            if (!pm.mesh) continue;
            GlShadedRenderer::Item it;
            it.mesh = pm.mesh;
            it.colour[0] = pm.color.FractionRed(), it.colour[1] = pm.color.FractionGreen(), it.colour[2] = pm.color.FractionBlue();
            // Card 44F: a colour with transparency (a node's template display) drawn see-through, as Ghosted draws.
            it.alpha = float(1 - pm.color.FractionAlpha());
            it.mode = int(pm.color.Alpha() ? DisplayMode::Ghosted : DisplayMode::Shaded);
            if (!pm.color.Alpha() && drawnInInk(m_mode)) {
                // Card 77I (batch58_plan 58K/58L): in Pen and the other ink modes the results drawn with lines, as the
                // model is: the outline here, their edges with the node wires. Card 77M (the tutorials' pictures): the
                // faces shaded, in the preview's colour a little lightened, so a form with few lines (a net, a tube's inside) and
                // colours that say something (sun hours) can be read; nearly white faces hid both.
                const std::array<float, 3> full = {it.colour[0], it.colour[1], it.colour[2]};
                if (pm.line != ON_Color::UnsetColor) {
                    for (float& ch : it.colour) ch = 0.85f * ch + 0.15f;
                    it.outline = {float(pm.line.FractionRed()), float(pm.line.FractionGreen()), float(pm.line.FractionBlue())};
                } else it.outline = {0.7f * full[0], 0.7f * full[1], 0.7f * full[2]};
            }
            own.push_back(std::move(it));
        }
        drawOwnModeFaces(own, clip, light);
        glDisable(GL_POLYGON_OFFSET_FILL);
        drawPictures(clip);  // batch 19, views_windows card: over their own surfaces (pushed back above)
        if (toSun && sun.ground && m_shaded) {
            // The ground under the objects and where their shadows fall (z = 0), shadows only.
            ON_BoundingBox area;
            ON_3dPoint c[8];
            casters.GetCorners(c);
            for (const ON_3dPoint& q : c) {
                area.Set(ON_3dPoint(q.x, q.y, 0), area.IsValid());
                if (toSun->z > 1e-3 && q.z > 0) {
                    const ON_3dPoint g = q - (q.z / toSun->z) * *toSun;
                    area.Set(ON_3dPoint(g.x, g.y, 0), true);
                }
            }
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
            m_shaded->drawGroundShadow(clip, area);
        }
        // Card 77M: the ink modes: the faces once more as normals and places, whose each is with them, to hide the lines by
        // (LineHide) and, in Arctic, to darken the hollows from. Hatches and analysis colours are not among them: with
        // any of those the depth buffer hides the lines, as before. DNURBS_DEPTH_LINES=1: always so, to compare.
        static const bool depthLines = qEnvironmentVariableIsSet("DNURBS_DEPTH_LINES");
        m_lineHide = {};
        const bool arctic = m_mode == DisplayMode::Arctic && !shaded.empty();
        bool places = false;
        if (drawnInInk(m_mode) && m_shaded && m_effects && (!shaded.empty() || !own.empty())) {
            std::vector<GlShadedRenderer::Item> opaque;
            for (const auto* list : {&shaded, &own})
                for (const GlShadedRenderer::Item& i : *list)
                    if (i.alpha >= 0.999f && i.mode != int(DisplayMode::Ghosted) && i.mode != int(DisplayMode::XRay)) opaque.push_back(i);
            if (m_effects->begin()) {
                glEnable(GL_DEPTH_TEST);
                glDisable(GL_BLEND);
                m_shaded->drawGeometry(opaque, clip, viewMatrix());
                m_effects->end();
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LEQUAL);
                places = true;
            }
        }
        if (places && !depthLines && meshes.vertexCount() == 0 && !(m_doc && (m_doc->anyZebra() || m_doc->anyCurvatureAnalysis() ||
                                                                               m_doc->anyDraftAngleAnalysis() || m_doc->anyThicknessAnalysis()))) {
            GLint vp[4] = {0, 0, 0, 0};
            glGetIntegerv(GL_VIEWPORT, vp);
            m_lineHide.places = m_effects->places();
            m_lineHide.normals = m_effects->flats();
            const ON_Xform project = clip * viewMatrix().Inverse();  // the camera's frame to the screen
            for (int k = 0; k < 2; ++k) {
                const double scale = std::abs(project.m_xform[k][k]);
                m_lineHide.step[k] = float(2.0 / (std::max(vp[2 + k], 1) * std::max(scale, 1e-12)));
            }
            m_lineHide.view = viewMatrix();
            m_lineHide.tolerance = perspective() ? 1e-3f : float(1e-3 * std::max(m_far - m_near, 1e-9));
            m_lineHide.ratio = float(double(std::max(vp[2], 1)) / std::max(width(), 1));
        }
        if (arctic && places) {
            GLint vp[4] = {0, 0, 0, 0};
            glGetIntegerv(GL_VIEWPORT, vp);
            const double r = double(std::max(vp[2], 1)) / std::max(width(), 1);  // device pixels per widget pixel
            GlScreenEffects::Params fx;
            fx.perspective = perspective();
            fx.worldPerPixel = float(perspective() ? 1.0 / (camera().focal * r) : 1.0 / (m_scale * r));
            fx.depthRange = float(std::max(m_far - m_near, 1e-9));
            fx.occlusion = true;
            fx.radius = float(22 * r);
            // The lines are drawn as lines (edges and outlines below), smooth; found from the picture they were jagged
            // (the user, 2026-11-14).
            fx.edges = false;
            m_effects->compose(fx);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
        }
        if (m_mode == DisplayMode::Artistic && m_effects) {
            // Artistic (docs/commands/display_modes_more.md): the faces and background as paper, its grain multiplied in
            // before the pencil lines go over it.
            const float tint[3] = {0.995f, 0.985f, 0.96f};
            m_effects->paper(tint, 0.16f);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LEQUAL);
        }
        // Arctic, Pen, Sketch, Technical and Artistic: the faces' outlines as the camera sees them (their edges come with
        // the wires); the objects with modes of their own each in theirs.
        drawModeContours(shaded, m_mode, clip);
        if (!own.empty()) {
            std::map<int, std::vector<GlShadedRenderer::Item>> byMode;
            // A shaded face with an outline's colour: a node result in an ink mode (above).
            for (const auto& i : own) byMode[i.mode == int(DisplayMode::Shaded) && i.outline[0] >= 0 ? int(m_mode) : i.mode].push_back(i);
            for (const auto& [m, items] : byMode) drawModeContours(items, DisplayMode(m), clip);
        }
        lap(2);
    } else if (m_doc && (m_doc->anyZebra() || m_doc->anyCurvatureAnalysis() || m_doc->anyDraftAngleAnalysis() || m_doc->anyThicknessAnalysis())) {
        // A wireframe view: zebra and curvature objects still show, hiding each other; the lines go over them.
        m_depth = true;
        updateDepthRange();
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        if (m_doc->anyCurvatureAnalysis() || m_doc->anyDraftAngleAnalysis() || m_doc->anyThicknessAnalysis()) {
            MeshBatch analysed;
            drawMeshes(analysed, true);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(1.0f, 1.0f);
            if (m_meshes) m_meshes->draw(analysed, width(), height());
            glDisable(GL_POLYGON_OFFSET_FILL);
        }
        paintZebra();
        glDisable(GL_DEPTH_TEST);
        m_depth = false;
    }
    if (!m_depth) {
        // Wireframe: solid hatches under the lines, not hiding anything.
        MeshBatch fills;
        drawHatchFills(fills);
        drawSectionFills(fills);
        if (m_meshes && fills.vertexCount()) m_meshes->draw(fills, width(), height());
    }
    drawPointClouds();
    LineBatch lines;
    std::vector<GlWireRenderer::Item> wires;
    if (!m_depth) m_lineHide = {};
    m_lineLift = m_depth;
    m_wireOut = m_wires ? &wires : nullptr;
    m_clipOn = true;
    m_outlineOnlyMeshes = 0;
    drawObjects(lines);
    drawSectionLines(lines);
    if (m_wires && m_doc && m_depth) {
        // Technical and Artistic (docs/commands/display_modes_more.md): where the objects drawn so pass through each other,
        // found on their display meshes (Clash) and kept until those change.
        std::vector<std::shared_ptr<const dn::DisplayMesh>> meshes;
        std::vector<bool> closed;
        bool pencil = false;
        for (const dn::Object& o : m_doc->objects()) {
            const DisplayMode mode = modeOf(o);
            if ((mode != DisplayMode::Technical && mode != DisplayMode::Artistic) || !m_doc->isVisible(o)) continue;
            if (m_live.active && m_liveIds.count(o.id)) continue;  // being dragged: its old place would show
            auto mesh = dn::objectDisplayMesh(o);
            if (!mesh || mesh->faces.empty()) continue;
            const auto* b = ON_Brep::Cast(o.geometry.get());
            const auto* me = ON_Mesh::Cast(o.geometry.get());
            closed.push_back((b && b->IsSolid()) || (me && me->IsClosed()));
            meshes.push_back(std::move(mesh));
            pencil = pencil || mode == DisplayMode::Artistic;
        }
        if (meshes.size() >= 2) {
            GlWireRenderer::Item item;
            item.wire = intersectionLines(meshes, closed);
            const float ink = pencil ? 58 / 255.f : 20 / 255.f;
            item.colour[0] = item.colour[1] = item.colour[2] = ink;
            item.width = 1.4f;
            if (pencil) item.pencil = 1.2f;
            if (!item.wire->empty()) wires.push_back(std::move(item));
        }
    }
    // Card N-A (docs/commands/node_editor_gh.md): the node graph's curves and edges drawn as the model's lines are (one
    // wire for each colour, setNodePreview), not cut into screen polylines in every view at every frame.
    if (m_wires)
        for (size_t i = 0; i < m_nodePreview.marks.size() && i < m_nodeWires.size(); ++i) {
            const dn::PreviewMarks& m = m_nodePreview.marks[i];
            if (m.seams && drawnInInk(m_mode)) continue;  // card 77M
            GlWireRenderer::Item item;
            item.wire = m_nodeWires[i];
            item.colour[0] = float(m.color.FractionRed()), item.colour[1] = float(m.color.FractionGreen());
            item.colour[2] = float(m.color.FractionBlue()), item.colour[3] = float(1 - m.color.FractionAlpha());  // card 44F: a template's lines see-through
            item.width = m.width;
            item.clipped = false;
            if (item.wire && !item.wire->empty()) wires.push_back(std::move(item));
        }
    m_clipOn = false;
    m_wireOut = nullptr;
    m_lineLift = false;
    lap(3);
    if (m_wires && !wires.empty()) {
        GlWireRenderer::Depth d;
        d.on = m_depth;
        d.perspective = perspective();
        if (d.perspective) {
            const double k = 2.0 / (1.0 / m_near - 1.0 / m_far);
            d.a = float(k / m_near - 1);
            d.lift = m_depth ? 0.999f : 1.f;  // as depthOf with m_lineLift: lines on faces a hair nearer
            d.minW = float(std::max(m_near, m_distance * 1e-4));
        } else {
            d.orthoShift = m_depth ? 2e-3f : 0.f;
        }
        if (m_depth) d.hide = m_lineHide;  // card 77M
        if (!m_depth) {
            // 2026-12-30 (a user's report: an arch's ribs gone in the Top view's Wireframe, there in Shaded): a wireframe view's
            // lines hide each other by depth too, so dense lines further away, drawn later, no longer cover those in front.
            // Lines in one plane stay in draw order; what was sent back or brought to the front, and what is selected,
            // stays under or over the rest (docs/commands/draw_order.md).
            const auto mid = std::stable_partition(wires.begin(), wires.end(), [](const GlWireRenderer::Item& i) { return i.order < 0; });
            const auto top = std::stable_partition(mid, wires.end(), [](const GlWireRenderer::Item& i) { return i.order == 0; });
            std::vector<GlWireRenderer::Item> over(std::make_move_iterator(top), std::make_move_iterator(wires.end()));
            std::vector<GlWireRenderer::Item> between(std::make_move_iterator(mid), std::make_move_iterator(top));
            wires.erase(mid, wires.end());
            if (!wires.empty()) m_wires->draw(wires, clipMatrix(true), width(), height(), d);
            if (!between.empty()) {
                GlWireRenderer::Depth by = d;
                by.on = true;
                glClear(GL_DEPTH_BUFFER_BIT);  // pictures are under the lines, not among them
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_LEQUAL);
                m_wires->draw(between, clipMatrix(true), width(), height(), by);
                glDisable(GL_DEPTH_TEST);
            }
            if (!over.empty()) m_wires->draw(over, clipMatrix(true), width(), height(), d);
        } else {
            if (d.hide.places) glDisable(GL_DEPTH_TEST);
            m_wires->draw(wires, clipMatrix(true), width(), height(), d);
            if (d.hide.places) glEnable(GL_DEPTH_TEST);
        }
        if (m_depth && facesShown() && !facesHide()) {
            // X-Ray and Ghosted: the lines behind faces too, fainter.
            glDepthFunc(GL_GREATER);
            d.fade = m_mode == DisplayMode::XRay ? 0.4f : 0.55f;
            m_wires->draw(wires, clipMatrix(true), width(), height(), d);
            glDepthFunc(GL_LEQUAL);
        }
    }
    // Batch 18, voxel card (docs/commands/voxel.md, fix 2026-11-17): a command's ground guides (VoxelEdit's base plate) with
    // the model's lines, so faces in front hide them.
    if (!m_preview.groundGuides.empty()) {
        lines.pen(QColor(55, 58, 64), 1, true);
        for (const auto& pl : m_preview.groundGuides) drawPolyline(lines, pl);
    }
    if (m_lines) {
        // X-Ray and Ghosted: dashed lines and the like over the faces, untested.
        if (m_depth && facesShown() && !facesHide()) glDisable(GL_DEPTH_TEST);
        m_lines->draw(lines, width(), height());
        if (m_depth) glEnable(GL_DEPTH_TEST);
    }
    lap(4);
    glDisable(GL_DEPTH_TEST);
    m_depth = false;
    {
        LineBatch combs;
        m_clipOn = true;
        drawCurvatureGraphs(combs);
        m_clipOn = false;
        if (m_lines) m_lines->draw(combs, width(), height());
    }
    GlClip::set({});  // the command's preview is never cut
    // Command feedback on top of everything: construction guides (thin, dashed) and the would-be
    // result (solid).
    LineBatch feedback;
    // Guides (batch 19, docs/commands/curve_guides_uv.md): infinite construction lines, dashed teal, in every viewport.
    if (m_doc && !m_capture && !m_doc->guides().empty()) {
        feedback.pen(QColor(14, 154, 167), 1, true);
        const double reach = std::max(1e4, 1e3 * m_distance);
        for (const ON_Line& g : m_doc->guides())
            for (const auto& pl : dn::guidePolylines(g, reach)) drawPolyline(feedback, pl);
    }
    feedback.pen(QColor(55, 58, 64), 1, true);
    for (const auto& pl : m_preview.guides) drawPolyline(feedback, pl);
    if (m_preview.highlight) feedback.pen(kHighlight, 2.2f);
    else feedback.pen(kPreview, 1.4f);
    for (const auto& pl : m_preview.shapes) drawPolyline(feedback, pl);
    for (const auto& c : m_preview.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
    // The node graph's results (batch 21, docs/commands/nodes.md): curves and edges in their preview colour (card N-A: with
    // the model's lines when the view draws them on the graphics card, above).
    if (!m_wires)
        for (const dn::PreviewMarks& m : m_nodePreview.marks) {
            feedback.pen(QColor(m.color.Red(), m.color.Green(), m.color.Blue(), 255 - m.color.Alpha()), m.width);  // card 44F: alpha
            for (const auto& c : m.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
        }
    for (const dn::PreviewMarks& m : m_preview.marks) {  // called out (ShowEdges): thick, in their own colour
        feedback.pen(QColor(m.color.Red(), m.color.Green(), m.color.Blue()), m.width, m.dashed);  // card SDF-CUE: dashed
        for (const auto& c : m.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
    }
    // Sketch edges picked on their own, blue (docs/commands/sketch_groups_paint.md).
    for (const dn::PreviewMarks& m : m_doc && !m_capture ? dn::sketchPartMarks(*m_doc) : std::vector<dn::PreviewMarks>{}) {
        feedback.pen(QColor(m.color.Red(), m.color.Green(), m.color.Blue()), m.width);
        for (const auto& c : m.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
    }
    // Edges kept shown after ShowEdges (Keep=Yes) until ShowEdgesOff (docs/commands/edge_trim_repair.md).
    for (const dn::PreviewMarks& m : m_doc && !m_capture ? dn::keptEdgeMarks(*m_doc) : std::vector<dn::PreviewMarks>{}) {
        feedback.pen(QColor(m.color.Red(), m.color.Green(), m.color.Blue()), m.width);
        for (const auto& c : m.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
    }
    // Polysurface edges picked on their own, blue (batch 16, docs/commands/fillet_drag.md).
    for (const dn::PreviewMarks& m : m_doc && !m_capture ? dn::edgePartMarks(*m_doc) : std::vector<dn::PreviewMarks>{}) {
        feedback.pen(QColor(m.color.Red(), m.color.Green(), m.color.Blue()), m.width);
        for (const auto& c : m.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
    }
    // Polysurface faces picked on their own, blue outlines (batch 25, docs/commands/direct_pick_drag.md).
    for (const dn::PreviewMarks& m : m_doc && !m_capture ? dn::facePartMarks(*m_doc) : std::vector<dn::PreviewMarks>{}) {
        feedback.pen(QColor(m.color.Red(), m.color.Green(), m.color.Blue()), m.width);
        for (const auto& c : m.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
    }
    // A mesh's faces picked on their own, blue outlines (batch 30C, docs/commands/ai_native_schema.md).
    for (const dn::PreviewMarks& m : m_doc && !m_capture ? dn::meshFacePartMarks(*m_doc) : std::vector<dn::PreviewMarks>{}) {
        feedback.pen(QColor(m.color.Red(), m.color.Green(), m.color.Blue()), m.width);
        for (const auto& c : m.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
    }
    // SubD parts picked on their own, yellow (docs/commands/subd_select.md).
    for (const dn::PreviewMarks& m : m_doc && !m_capture ? dn::subdPartMarks(*m_doc) : std::vector<dn::PreviewMarks>{}) {
        feedback.pen(QColor(m.color.Red(), m.color.Green(), m.color.Blue()), m.width);
        for (const auto& c : m.curves) drawPolyline(feedback, dn::screenPoints(*c, projector()));
    }
    if (m_lines && !m_capture) m_lines->draw(feedback, width(), height());  // a capture shows the model only
    glDisable(GL_BLEND);

    // The overlay is painted with QPainter into an image and laid on top as a texture, so the window
    // on screen and grabbed screenshots show exactly the same.
    const qreal dpr = devicePixelRatioF();
    QImage overlay(QSize(int(width() * dpr), int(height() * dpr)), QImage::Format_ARGB32_Premultiplied);
    overlay.setDevicePixelRatio(dpr);
    overlay.fill(Qt::transparent);
    {
        QPainter p(&overlay);
        p.setFont(font());
        drawOverlay(p);
        drawOverlayRest(p);
    }
    if (m_overlay) m_overlay->draw(overlay);
    lap(5);
    ++m_frames;
    if (!m_capture) {
        // Linked viewports (docs/commands/camera_views.md): the others follow a view that moved.
        const std::array<double, 10> now{m_scale, m_pan.x(), m_pan.y(), m_target.x, m_target.y, m_target.z, m_distance, m_yaw, m_pitch, m_lens};
        if (now != m_lastDrawn) {
            const bool first = m_lastDrawn == std::array<double, 10>{};
            m_lastDrawn = now;
            if (!first) emit viewMoved(this);
        }
    }
}

void ViewportWidget::drawArrows(QPainter& p) const
{
    {
        // The ends of called-out curves (ShowEdges): filled discs in their colour, so a tiny gap shows too.
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        std::vector<dn::PreviewMarks> all = m_preview.marks;
        all.insert(all.end(), m_nodePreview.marks.begin(), m_nodePreview.marks.end());  // node results' points (nodes.md)
        if (m_doc && !m_capture)  // SubD vertices picked on their own (docs/commands/subd_select.md)
            for (auto& m : dn::subdPartMarks(*m_doc)) all.push_back(std::move(m));
        if (m_doc && !m_capture)  // the ends of edges kept shown (ShowEdges, Keep=Yes)
            for (auto& m : dn::keptEdgeMarks(*m_doc)) all.push_back(std::move(m));
        if (m_doc && !m_capture)  // card draw_partials_finish: curve ends kept shown after ShowEnds, until ShowEndsOff
            for (auto& m : dn::keptEndMarks(*m_doc)) all.push_back(std::move(m));
        for (const dn::PreviewMarks& m : all) {
            p.setPen(QPen(Qt::white, 1.2));
            p.setBrush(QColor(m.color.Red(), m.color.Green(), m.color.Blue(), 255 - m.color.Alpha()));  // card 44F: a template's see-through
            for (const ON_3dPoint& d : m.dots) {
                const QPointF s = worldToScreen(d);
                if (std::isfinite(s.x()) && std::isfinite(s.y())) p.drawEllipse(s, 4.5, 4.5);
            }
        }
        p.restore();
    }
    if (!m_preview.labels.empty()) {
        // Labels (VariableFilletSrf's handle values): a small white box beside the point.
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        const QFontMetricsF fm(p.font());
        for (const auto& [at, text] : m_preview.labels) {
            const QPointF s = worldToScreen(at);
            if (!std::isfinite(s.x()) || !std::isfinite(s.y())) continue;
            const QString t = QString::fromStdString(text);
            const QRectF box(s + QPointF(8, -fm.height() - 6), QSizeF(fm.horizontalAdvance(t) + 8, fm.height() + 4));
            p.setPen(QPen(QColor(31, 111, 235), 1));
            p.setBrush(QColor(255, 255, 255, 235));
            p.drawRoundedRect(box, 3, 3);
            p.setPen(QColor(20, 20, 20));
            p.drawText(box, Qt::AlignCenter, t);
        }
        p.restore();
    }
    // A handle to drag (FilletEdge's arrow, batch 16, docs/commands/fillet_drag.md): a line from the edge to the tip, an
    // arrowhead there pointing away from the edge and the size boxed beside it; red when it cannot be made. Batch 25D
    // (docs/commands/fillet_variable.md): several (Preview::moreHandles), the current one with a ring at its tip.
    // MTOOLS follow-up: a gizmo's handles drawn as the gumball's are (arcs, a square, solid arrows in its axis colours),
    // and see-through areas; the one held lit yellow, its value boxed beside it.
    const auto handleColor = [&](const dn::Preview::Handle& h) {
        if (h.active) return QColor(242, 194, 0);
        if (h.color >= 0 && h.color < 3) return kAxis[h.color];
        if (h.color == 3) return QColor(43, 47, 54);
        if (h.color == 4) return QColor(232, 71, 43);
        return QColor(31, 111, 235);
    };
    const auto drawGizmoHandle = [&](const dn::Preview::Handle& h) {
        QPolygonF poly;
        for (const ON_3dPoint& w : h.path) {
            if (!inFrontOfCamera(w)) return;
            const QPointF s = worldToScreen(w);
            if (!std::isfinite(s.x()) || !std::isfinite(s.y())) return;
            poly << s;
        }
        const QColor c = handleColor(h);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        QPointF label = poly.isEmpty() ? QPointF() : poly.back();
        if (h.style == 1) {  // an arc: thinner than the arrows, as the gumball's
            p.setPen(QPen(c, h.active ? 3.0 : 2.0, Qt::SolidLine, Qt::RoundCap));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(poly);
            if (!poly.isEmpty()) label = poly[poly.size() / 2];
        } else if (h.style == 2) {  // a small square, filled
            QColor fill = c;
            fill.setAlpha(h.active ? 220 : 170);
            p.setPen(QPen(QColor(255, 255, 255), 1.2));
            p.setBrush(fill);
            p.drawPolygon(poly);
        } else if (h.style == 4) {  // a see-through area
            QColor fill = c;
            fill.setAlpha(h.active ? 70 : 38);
            p.setPen(Qt::NoPen);
            p.setBrush(fill);
            p.drawPolygon(poly);
            label = QPointF();
        } else if (h.style == 5) {  // a round grip
            const QPointF t = worldToScreen(h.tip);
            if (inFrontOfCamera(h.tip) && std::isfinite(t.x()) && std::isfinite(t.y())) {
                p.setPen(QPen(QColor(255, 255, 255), 1.5));
                p.setBrush(c);
                p.drawEllipse(t, h.active ? 6.5 : 5.0, h.active ? 6.5 : 5.0);
            }
        } else if (h.style == 3) {  // a gumball arrow: a solid shaft through the base, an arrowhead at the tip
            const QPointF b = worldToScreen(h.base), t = worldToScreen(h.tip);
            if (inFrontOfCamera(h.base) && inFrontOfCamera(h.tip) && std::isfinite(b.x()) && std::isfinite(t.x())) {
                QPointF d = t - b;
                const double len = std::hypot(d.x(), d.y());
                if (len > 1e-6) {
                    d /= len;
                    const QPointF n(-d.y(), d.x());
                    p.setPen(QPen(c, h.active ? 3.2 : 2.2, Qt::SolidLine, Qt::FlatCap));
                    p.drawLine(b, t - d * 10);
                    p.setPen(Qt::NoPen);
                    p.setBrush(c);
                    p.drawPolygon(QPolygonF({t, t - d * 13 + n * 5, t - d * 13 - n * 5}));
                }
                label = t;
            }
        }
        const QString text = QString::fromStdString(h.text);
        if (!text.isEmpty() && !label.isNull()) {
            const QFontMetricsF fm(p.font());
            const QRectF box(label + QPointF(12, 8), QSizeF(fm.horizontalAdvance(text) + 10, fm.height() + 4));
            p.setPen(QPen(c, 1));
            p.setBrush(QColor(255, 255, 255, 235));
            p.drawRoundedRect(box, 3, 3);
            p.setPen(QColor(20, 20, 20));
            p.drawText(box, Qt::AlignCenter, text);
        }
        p.restore();
    };
    const auto drawHandle = [&](const dn::Preview::Handle& h) {
        if (h.style != 0) return drawGizmoHandle(h);
        const QPointF b = worldToScreen(h.base), t = worldToScreen(h.tip);
        if (std::isfinite(b.x()) && std::isfinite(b.y()) && std::isfinite(t.x()) && std::isfinite(t.y())) {
            p.save();
            p.setRenderHint(QPainter::Antialiasing, true);
            const QColor c = h.bad ? QColor(220, 30, 30) : QColor(31, 111, 235);
            // The arrow's direction on screen, from the edge to the tip (or, when they fall together, along the 3D one).
            ON_3dVector d = h.tip - h.base;
            QPointF e = t - b;
            double len = std::hypot(e.x(), e.y());
            if (len < 2 && d.Unitize()) {
                const double eps = 1e-3 * std::max(1.0, ON_3dVector(h.tip).Length());
                e = worldToScreen(h.tip + eps * d) - t;
                len = std::hypot(e.x(), e.y());
            }
            p.setPen(QPen(c, 1.6, Qt::DashLine, Qt::RoundCap));
            p.drawLine(b, t);
            if (len > 1e-9) {
                e /= len;
                const QPointF n(-e.y(), e.x()), head = t + e * 16;
                p.setPen(QPen(c, 2.2, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(t - e * 4, head - e * 6);
                p.setPen(Qt::NoPen);
                p.setBrush(c);
                p.drawPolygon(QPolygonF({head, head - e * 9 + n * 5, head - e * 9 - n * 5}));
                p.drawEllipse(t, 3.5, 3.5);
            }
            const QFontMetricsF fm(p.font());
            const QString text = QString::fromStdString(h.text);
            if (!text.isEmpty()) {  // a handle with no words gets no box (MoveEdge's arrows at rest)
                const QRectF box(t + QPointF(12, 8), QSizeF(fm.horizontalAdvance(text) + 10, fm.height() + 4));
                p.setPen(QPen(c, 1));
                p.setBrush(QColor(255, 255, 255, 235));
                p.drawRoundedRect(box, 3, 3);
                p.setPen(h.bad ? c : QColor(20, 20, 20));
                p.drawText(box, Qt::AlignCenter, text);
            }
            p.restore();
        }
        if (h.active) {
            const QPointF at = worldToScreen(h.tip);
            if (std::isfinite(at.x()) && std::isfinite(at.y())) {
                p.save();
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setPen(QPen(h.bad ? QColor(220, 30, 30) : QColor(31, 111, 235), 2.0));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(at, 8.0, 8.0);
                p.restore();
            }
        }
    };
    if (m_preview.handle) drawHandle(*m_preview.handle);
    for (const auto& h : m_preview.moreHandles)  // areas under the rest
        if (h.style == 4) drawHandle(h);
    for (const auto& h : m_preview.moreHandles)
        if (h.style != 4) drawHandle(h);
    std::vector<dn::PreviewArrow> arrows = m_preview.arrows;
    std::vector<ON_3dPoint> dots = m_preview.dots;
    if (m_doc)
        for (dn::ObjectId id : m_doc->objectsWithShowDir()) {
            const dn::Object* o = m_doc->find(id);
            if (!o || !m_doc->isVisible(*o)) continue;
            for (const dn::DirMark& m : dn::directionMarks(*o->geometry)) {
                if (m.start) dots.push_back(m.at);
                else arrows.push_back({m.at, m.dir, m.size});
            }
        }
    drawNodeOverlay(p);  // batch 24 card M: display nodes' symbols, tags and legend
    if (handlePainter() && !m_capture) handlePainter()(this, p);  // card 44D: node handles
    if (pointPickPainter() && !m_capture) pointPickPainter()(this, p);  // card NPICK: a Pick Points node's candidates and picks
    if (traceryPainter() && !m_capture) traceryPainter()(this, p);  // card 47B: tracery grips
    if (fieldPainter()) fieldPainter()(this, p);  // card 62D: field handles (in pictures too: an AI sees them)
    if (patternPainter()) patternPainter()(this, p);  // card 63A: segments, seams and their marks (in pictures too)
    if (arrows.empty() && dots.empty()) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor blue(31, 111, 235), ink(43, 47, 54);
    const ON_3dVector toViewer = perspective() ? -camera().forward : m_viewPlane.zaxis;
    for (const dn::PreviewArrow& a : arrows) {
        ON_3dVector d = a.dir;
        if (!d.Unitize()) continue;
        const QPointF s = worldToScreen(a.at);
        if (!std::isfinite(s.x())) continue;
        // The arrow's direction on screen: from the point to a point a little along it.
        const double eps = 1e-3 * std::max(1.0, ON_3dVector(a.at).Length());
        QPointF e = worldToScreen(a.at + eps * d) - s;
        const double len = std::hypot(e.x(), e.y());
        const double size = 22.0 * a.size;
        p.setPen(QPen(blue, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        ON_3dVector view = perspective() ? camera().eye - a.at : toViewer;
        view.Unitize();
        if (!std::isfinite(len) || len < 1e-12 || std::abs(d * view) > 0.97) {
            // Pointing straight at the viewer (a dot in a ring) or away (a cross in a ring).
            const double r = 4.5 * a.size;
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(s, r, r);
            if (d * view > 0) {
                p.setBrush(blue);
                p.drawEllipse(s, 1.5, 1.5);
            } else {
                p.drawLine(s + QPointF(-r * 0.6, -r * 0.6), s + QPointF(r * 0.6, r * 0.6));
                p.drawLine(s + QPointF(-r * 0.6, r * 0.6), s + QPointF(r * 0.6, -r * 0.6));
            }
            continue;
        }
        e /= len;
        const QPointF tip = s + e * size, n(-e.y(), e.x());
        p.setBrush(Qt::NoBrush);
        p.drawLine(s, tip - e * 4);
        p.setPen(Qt::NoPen);
        p.setBrush(blue);
        p.drawPolygon(QPolygonF({tip, tip - e * 7 + n * 3.5, tip - e * 7 - n * 3.5}));
    }
    p.setPen(QPen(QColor(255, 255, 255), 1.2));
    p.setBrush(ink);
    for (const ON_3dPoint& d : dots) {
        const QPointF s = worldToScreen(d);
        if (std::isfinite(s.x())) p.drawEllipse(s, 3.5, 3.5);
    }
    p.restore();
}

dn::Make2DView ViewportWidget::make2DView() const
{
    dn::Make2DView v;
    v.name = m_title.toStdString();
    if (perspective()) {
        const Camera c = camera();
        v.perspective = true;
        v.eye = c.eye;
        v.right = c.right;
        v.up = c.up;
        v.forward = c.forward;
        // What it shows at the target's distance.
        v.center = m_target;
        const double depth = (m_target - c.eye) * c.forward;
        if (c.focal > 0 && depth > 0) {
            v.halfWidth = width() * 0.5 * depth / c.focal;
            v.halfHeight = height() * 0.5 * depth / c.focal;
        }
    } else {
        // A parallel view looks straight along its view plane's normal.
        v.eye = m_viewPlane.origin;
        v.right = m_viewPlane.xaxis;
        v.up = m_viewPlane.yaxis;
        v.forward = -m_viewPlane.zaxis;
        v.center = screenToViewPlane(QPointF(width() * 0.5, height() * 0.5));
        if (m_scale > 0) {
            v.halfWidth = width() * 0.5 / m_scale;
            v.halfHeight = height() * 0.5 / m_scale;
        }
    }
    return v;
}

QFont ViewportWidget::annotationFont(const QFont& base)
{
    QFont f = base;
    f.setPixelSize(139);  // large, so the letters keep their shapes when mapped onto the plane
    return f;
}

void ViewportWidget::installTextMetrics(const QFont& base)
{
    // Text's, leaders' and dimensions' boxes (for picking) measured with the font they are drawn in.
    const QFont f = annotationFont(base);
    const QFontMetricsF fm(f);
    const double cap = fm.capHeight();
    dn::TextMetrics m;
    m.width = [f, cap](const std::string& line) { return QFontMetricsF(f).horizontalAdvance(QString::fromStdString(line)) / cap; };
    m.lineStep = fm.lineSpacing() / cap;
    dn::setTextMetrics(std::move(m));
}

void ViewportWidget::drawDimensions(QPainter& p) const
{
    // Linear dimensions (docs/commands/dim_linear.md): their lines are drawn with the other lines; here their filled
    // arrows and their numbers, in the layer's colour (selected: the selection colour), the number turned to read from
    // left to right.
    if (!m_doc) return;
    // In Shaded, a point behind a surface (seen from here) is hidden: the number and arrows are painted over the
    // picture, so they are tested one by one (the number by its middle).
    const dn::Projector project = projector();
    auto distance = [this](const ON_3dPoint& q) { return distanceFromViewer(q); };
    // Card PERF-DWG: nothing with faces (a 2D drawing): nothing to be hidden behind, no face test per dimension; else
    // the faces found and projected once for the frame (not for every point tested).
    const bool facesMayHide = facesHide() && dn::anyPickableFaces(*m_doc);
    std::optional<dn::FaceHits> faceHits;
    auto hidden = [&](const ON_3dPoint& q) {
        if (dn::clippedAway(m_clipPlanes, q)) return true;  // cut away by a clipping plane
        if (!facesMayHide) return false;
        const ON_2dPoint at = project(q);
        if (!std::isfinite(at.x)) return false;
        double faceDistance = 0;
        if (!faceHits) faceHits.emplace(*m_doc, project, distance);
        if (!faceHits->at(at, &faceDistance)) return false;
        const double d = distance(q);
        return faceDistance < d - std::max(1e-6, 1e-4 * std::abs(d));
    };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    dn::setDimensionModelUnits(m_doc->units());  // a style showing another unit converts from the model's
    // DNURBS's own style's font is drawn in the drawing font (as before); another family in that family.
    static const std::string defaultFamily = [] {
        const ON_String f(dn::defaultDimStyle().Font().FamilyName());
        return std::string(static_cast<const char*>(f));
    }();
    // The annotations drawn: the model's, and (batch 20, docs/commands/blocks_layers_more.md) those inside block instances,
    // moved where the instance puts them, their block attribute fields showing the instance's values.
    struct Shown {
        const dn::Object* o = nullptr;
        const ON_Annotation* d = nullptr;
        std::shared_ptr<const ON_Geometry> own;  // a moved copy (inside an instance)
        ON_Color colour = ON_Color::UnsetColor;  // the piece's colour (inside an instance)
    };
    std::vector<Shown> shownAnnotations;
    std::map<std::string, bool> blockHasText;  // by block id, worked out once a frame
    std::function<bool(const ON_UUID&, int)> hasText = [&](const ON_UUID& id, int depth) {
        char buf[64];
        const std::string k = ON_UuidToString(id, buf);
        if (auto it = blockHasText.find(k); it != blockHasText.end()) return it->second;
        bool any = false;
        if (const dn::BlockDefinition* b = m_doc->block(id); b && depth < 16)
            for (const dn::BlockMember& m : b->members) {
                const ON_Geometry* g = m.object.geometry.get();
                if (const auto* r = ON_InstanceRef::Cast(g)) any = any || hasText(r->m_instance_definition_uuid, depth + 1);
                else any = any || ON_Annotation::Cast(g) != nullptr;
            }
        return blockHasText[k] = any;
    };
    for (const dn::Object& o : dn::inDrawOrder(*m_doc)) {
        if (const auto* d = ON_Annotation::Cast(o.geometry.get())) {
            shownAnnotations.push_back({&o, d, nullptr, ON_Color::UnsetColor});
            continue;
        }
        const auto* r = ON_InstanceRef::Cast(o.geometry.get());
        if (!r || !m_doc->isVisible(o) || !hasText(r->m_instance_definition_uuid, 0)) continue;
        // Card PERF-DWG: moved once (kept with the instance's pieces), not copied every frame.
        for (const auto& [moved, colour] : instanceAnnotations(o))
            shownAnnotations.push_back({&o, ON_Annotation::Cast(moved.get()), moved, colour});
    }
    for (const Shown& shown : shownAnnotations) {
        const dn::Object& o = *shown.o;
        const auto* d = shown.d;
        if (!d || !dn::isShownDimension(*d) || !m_doc->isVisible(o)) continue;
        const ON_Color lc = o.locked                                   ? ON_Color(150, 152, 156)
                            : shown.colour != ON_Color::UnsetColor ? shown.colour
                                                                   : m_doc->displayColor(o);
        const QColor colour = shownSelected(o.id) ? kSelected : QColor(lc.Red(), lc.Green(), lc.Blue());
        dn::DimDrawing dr = dn::anyDimensionDrawing(*d, m_doc->effectiveDimStyle(*d), m_doc->modelSpaceAnnotationScaling());
        // DimVolume's live number (docs/commands/annotation_styles.md); block attributes (the instance's own user text).
        dr.text = dn::expandTextFields(*m_doc, dr.text, shown.own ? &o.userStrings : nullptr);
        p.setPen(Qt::NoPen);
        p.setBrush(colour);
        for (size_t ai = 0; ai < dr.arrows.size(); ++ai) {
            const auto& a = dr.arrows[ai];
            if (hidden(a[0])) continue;
            // The style's arrowhead (docs/commands/annotation_styles.md), laid out on the triangle's tip, length and width.
            using AT = ON_Arrowhead::arrow_type;
            const AT kind = ai < dr.arrowKinds.size() ? AT(dr.arrowKinds[ai]) : AT::SolidTriangle;
            if (kind == AT::None) continue;
            const ON_3dPoint tip = a[0], back = (a[1] + a[2]) * 0.5;
            ON_3dVector u = tip - back, w = a[1] - a[2];
            const double len = u.Length();
            if (!u.Unitize() || !w.Unitize()) continue;
            auto project = [&](const std::vector<ON_3dPoint>& pts, QPolygonF& out) {
                for (const ON_3dPoint& q : pts) {
                    const QPointF sp = worldToScreen(q);
                    if (!std::isfinite(sp.x())) return false;
                    out << sp;
                }
                return true;
            };
            QPolygonF poly;
            std::vector<ON_3dPoint> pts;
            bool filled = true;
            switch (kind) {
            case AT::Dot:
                for (int k = 0; k < 20; ++k) {
                    const double t = 2 * ON_PI * k / 20;
                    pts.push_back(tip + (u * std::cos(t) + w * std::sin(t)) * (len * 0.25));
                }
                break;
            case AT::Tick:
                pts = {tip - (u + w) * (len * 0.35), tip + (u + w) * (len * 0.35)};
                filled = false;
                break;
            case AT::OpenArrow: pts = {a[1], tip, a[2]}; filled = false; break;
            case AT::ShortTriangle: pts = {tip, tip - u * (len * 0.5) + w * (len / 6), tip - u * (len * 0.5) - w * (len / 6)}; break;
            case AT::Rectangle:
                pts = {tip + w * (len / 6), tip - u * (len * 0.5) + w * (len / 6), tip - u * (len * 0.5) - w * (len / 6), tip - w * (len / 6)};
                break;
            default: pts = {a[0], a[1], a[2]}; break;
            }
            if (!project(pts, poly)) continue;
            if (filled) p.drawPolygon(poly);
            else {
                p.save();
                p.setPen(QPen(colour, 1.4));
                p.drawPolyline(poly);
                p.restore();
            }
        }
        // The number lies in the dimension's plane, like the lines (seen at a slant it is foreshortened with them, not
        // drawn upright at a size that changes as the view turns). Laid out in font pixels, then mapped onto the plane:
        // the screen step for one font pixel along the reading direction (ex) and downward (ey).
        // The font is sized so its capitals are `fontPx` pixels high (measured, not assumed): those are the text height.
        QFont f = annotationFont(font());
        if (!dr.fontFamily.empty() && dr.fontFamily != defaultFamily) f.setFamily(QString::fromStdString(dr.fontFamily));  // the style's font
        const double fontPx = QFontMetricsF(f).capHeight();
        const double unit = dr.textHeight / fontPx;  // model length of one font pixel
        if (hidden(dr.textCenter)) continue;
        ON_3dPoint centre = dr.textCenter;
        ON_3dVector along = dr.textX, upward = dr.textY;
        QPointF c = worldToScreen(centre);
        QPointF ex = (worldToScreen(centre + along * (unit * fontPx)) - c) / fontPx;
        QPointF ey = (c - worldToScreen(centre + upward * (unit * fontPx))) / fontPx;
        if (!std::isfinite(c.x()) || !std::isfinite(ex.x()) || !std::isfinite(ey.x())) continue;
        // Readable: reading from left to right (or upward when standing); turned round, it moves to the other side of
        // the line so it stays above it as read.
        // By the reading direction's angle on screen (y down, -90 is straight up): kept from -110 to 70, a half turn, so
        // standing text pointing up reads upward even leaning up to 20 degrees to the left (as a slanted view leans it);
        // anything else is turned round, which brings it into that range.
        const double readAngle = std::atan2(ex.y(), ex.x()) * 180 / M_PI;
        const bool backwards = !dr.keepAsWritten && (readAngle > 70 || readAngle < -110);
        if (backwards) {
            centre = dr.lineMiddle + (dr.lineMiddle - dr.textCenter);
            c = worldToScreen(centre);
            ex = -ex;
            ey = -ey;
            if (!std::isfinite(c.x())) continue;
        }
        // Seen from behind the plane the letters would come out mirrored: flip them upright.
        if (ex.x() * ey.y() - ex.y() * ey.x() < 0) ey = -ey;
        if (std::hypot(ey.x(), ey.y()) * fontPx < 3) continue;  // too small to read
        p.setFont(f);
        p.setPen(colour);
        p.setTransform(QTransform(ex.x(), ex.y(), ey.x(), ey.y(), c.x(), c.y()));
        const QString t = QString::fromStdString(dr.text);
        // Text and leaders: several lines, the block's left edge, middle or right edge on the point.
        const double big = 4000 * fontPx;
        const QRectF box = dr.textAlign < 0 ? QRectF(0, -big, big, 2 * big)
                           : dr.textAlign > 0 ? QRectF(-big, -big, big, 2 * big)
                                              : QRectF(-big / 2, -big, big, 2 * big);
        const Qt::Alignment across = dr.textAlign < 0 ? Qt::AlignLeft : dr.textAlign > 0 ? Qt::AlignRight : Qt::AlignHCenter;
        p.drawText(box, int(across | Qt::AlignVCenter), t);
        p.resetTransform();
    }
    p.restore();
}

void ViewportWidget::drawDots(QPainter& p) const
{
    // Dots (docs/commands/text_leader_dot.md): a rounded box of fixed size on the screen round each dot's point, in the
    // layer's colour (selected: the selection colour), the words in white (dark on a light box). Always shown, in front
    // of everything: a numbered dot is there to be seen.
    if (!m_doc) return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    for (const dn::Object& o : dn::inDrawOrder(*m_doc)) {
        const auto* d = ON_TextDot::Cast(o.geometry.get());
        if (!d || !m_doc->isVisible(o) || clipObject(o)) continue;
        const QPointF c = worldToScreen(d->CenterPoint());
        if (!std::isfinite(c.x())) continue;
        const ON_Color lc = o.locked ? ON_Color(150, 152, 156) : m_doc->displayColor(o);
        const QColor fill = shownSelected(o.id) ? kSelected : QColor(lc.Red(), lc.Green(), lc.Blue());
        const QColor ink = fill.lightness() > 170 ? QColor(30, 32, 36) : QColor(Qt::white);
        QFont f = font();
        f.setPixelSize(std::max(ON_TextDot::MinimumHeightInPoints, d->HeightInPoints()));
        const QString t = QString::fromStdString(dn::annotationText(*d));
        const QFontMetricsF fm(f);
        const QRectF words = fm.boundingRect(QRectF(0, 0, 4000, 4000), Qt::AlignLeft | Qt::AlignTop, t);
        const ON_2dVector half = dn::dotHalfSize(*d);
        const double pad = 0.35 * f.pixelSize();
        const double hx = std::max(half.x, words.width() / 2 + pad), hy = std::max(half.y, words.height() / 2 + pad / 2);
        const QRectF box(c.x() - hx, c.y() - hy, 2 * hx, 2 * hy);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(box, std::min(hy, 5.0), std::min(hy, 5.0));
        p.setFont(f);
        p.setPen(ink);
        p.drawText(box, Qt::AlignCenter, t);
    }
    p.restore();
}

// ---- batch 20, render_leftovers card (docs/commands/render_leftovers.md, ShowSafeFrame)
bool ViewportWidget::safeFrameShown() const
{
    if (!m_doc || m_layoutRole != 0) return false;
    const dn::SafeFrame& f = m_doc->docExtras().safeFrame;
    return f.on && (!f.perspectiveOnly || m_view == View::Perspective);
}

QRectF ViewportWidget::safeFrameRect() const
{
    if (!m_doc) return {};
    const dn::SafeFrame& f = m_doc->docExtras().safeFrame;
    const dn::FrameRect r = dn::safeFrameRect(QOpenGLWidget::width(), QOpenGLWidget::height(), f.width, f.height);
    return QRectF(r.x, r.y, r.width, r.height);
}

void ViewportWidget::drawSafeFrame(QPainter& p) const
{
    if (!safeFrameShown()) return;
    const QRectF r = safeFrameRect();
    if (r.isEmpty()) return;
    p.save();
    // Outside the frame greyed, the frame itself a thin dark line, its size written inside its top left corner.
    QPainterPath outside;
    outside.addRect(QRectF(0, 0, QOpenGLWidget::width(), QOpenGLWidget::height()));
    outside.addRect(r);
    outside.setFillRule(Qt::OddEvenFill);
    p.fillPath(outside, QColor(90, 90, 90, 90));
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(QColor(40, 40, 40), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(r.adjusted(0, 0, -1, -1));
    const dn::SafeFrame& f = m_doc->docExtras().safeFrame;
    QFont font = this->font();
    font.setPointSizeF(font.pointSizeF() * 0.9);
    p.setFont(font);
    const QString text = QStringLiteral("%1 × %2").arg(f.width).arg(f.height);
    const QRectF label(r.left() + 6, r.top() + 4, QFontMetricsF(font).horizontalAdvance(text) + 8, QFontMetricsF(font).height() + 2);
    p.fillRect(label, QColor(255, 255, 255, 190));
    p.setPen(QColor(40, 40, 40));
    p.drawText(label, Qt::AlignCenter, text);
    p.restore();
}

void ViewportWidget::drawOverlayRest(QPainter& p) const
{
    // Direction arrows (Dir's preview and objects with ShowDir), the gumball, then the points already
    // given (small open circles), the snap marker, the selection box, the axis icon and the title.
    drawDimensions(p);
    drawDots(p);
    if (m_capture) {
        drawArrows(p);  // objects' direction arrows (ShowDir); the rest is the screen's
        drawCallouts(p);  // card 39I: in captured pictures too
        return;
    }
    drawSafeFrame(p);
    // See-through tinted areas (CurveBoolean's picked regions), holes left clear.
    for (const auto& region : m_preview.fills) {
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        bool ok = true;
        for (const auto& loop : region) {
            for (size_t i = 0; i < loop.size(); ++i) {
                const QPointF s = worldToScreen(loop[i]);
                if (!std::isfinite(s.x())) ok = false;
                if (i == 0) path.moveTo(s);
                else path.lineTo(s);
            }
            path.closeSubpath();
        }
        if (ok) p.fillPath(path, QColor(31, 111, 235, 60));
    }
    drawSketchCue(p);
    // Sketch faces picked on their own (docs/commands/sketch_groups_paint.md): tinted blue.
    for (const auto& region : m_doc ? dn::sketchPartFills(*m_doc) : std::vector<std::vector<dn::PreviewPolyline>>{}) {
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        bool ok = true;
        for (const auto& loop : region) {
            for (size_t i = 0; i < loop.size(); ++i) {
                const QPointF s = worldToScreen(loop[i]);
                if (!std::isfinite(s.x())) ok = false;
                if (i == 0) path.moveTo(s);
                else path.lineTo(s);
            }
            path.closeSubpath();
        }
        if (ok) p.fillPath(path, QColor(31, 111, 235, 45));
    }
    drawArrows(p);
    drawCameraGlyph(p);
    drawGumball(p);
    p.setPen(QPen(QColor(20, 20, 20), 1.2));
    p.setBrush(QColor(255, 255, 255));
    for (const ON_3dPoint& m : m_preview.markers) {
        const QPointF s = worldToScreen(m);
        if (std::isfinite(s.x())) p.drawEllipse(s, 3.5, 3.5);
    }
    p.setBrush(Qt::NoBrush);
    if (!m_snapName.isEmpty() && m_snapPoint.IsValid()) {
        // Snap marker: a small open square on the exact point and the snap's name beside it.
        const QPointF s = worldToScreen(m_snapPoint);
        if (std::isfinite(s.x())) {
            p.setPen(QPen(QColor(20, 20, 20), 1.5));
            p.setBrush(QColor(255, 255, 255));
            p.drawRect(QRectF(s.x() - 4.5, s.y() - 4.5, 9, 9));
            p.setBrush(Qt::NoBrush);
            if (snapLabelShown()) {  // ShowObjectSnapsUnderCursor (docs/commands/panels_named.md)
                QFont f = font();
                f.setPointSizeF(f.pointSizeF() * 0.95);
                f.setBold(true);
                p.setFont(f);
                const QRectF label(s.x() + 9, s.y() + 6, QFontMetricsF(f).horizontalAdvance(m_snapName) + 8, 18);
                p.fillRect(label, QColor(255, 255, 255, 220));
                p.setPen(QColor(20, 20, 20));
                p.drawText(label, Qt::AlignCenter, m_snapName);
            }
        }
    }
    drawSketchGroupBoxes(p);
    drawStrokeAndSoft(p);
    if (m_boxing && !m_stroking) {
        // Window (left to right): solid; crossing (right to left): dashed.
        const bool crossing = m_boxEnd.x() < m_boxStart.x();
        p.setPen(QPen(QColor(30, 30, 30), 1, crossing ? Qt::DashLine : Qt::SolidLine));
        p.setBrush(QColor(255, 255, 255, 40));
        p.drawRect(QRectF(m_boxStart, m_boxEnd).normalized());
        p.setBrush(Qt::NoBrush);
    }

    drawCallouts(p);  // card 39I (docs/commands/callout.md): over everything but the axis icon and the title

    if (m_layoutRole != 0) {
        // A page or a detail (docs/commands/layouts_details.md): no axis icon or title; a detail worked in is framed.
        if (m_layoutRole == 2) {  // its edge (the page's rectangle lies under it); thick and blue while worked in
            const bool working = m_active && layoutWorkedIn();
            p.setRenderHint(QPainter::Antialiasing, false);
            p.setPen(QPen(working ? QColor(30, 80, 160) : QColor(40, 40, 40), working ? 3 : 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(working ? QRectF(1.5, 1.5, width() - 3, height() - 3) : QRectF(0.5, 0.5, width() - 1, height() - 1));
        }
        return;
    }
    // Axis icon, lower left: world axes as this view shows them.
    const char* names[3] = {"x", "y", "z"};
    const QPointF o(36, height() - 28);
    p.setFont(QFont(font().family(), 11));
    for (int a = 0; a < 3 && m_grid.showWorldAxes; ++a) {  // card 58F: Grid ShowWorldAxes=No hides it
        QPointF d = axisVector(a);
        const double len = std::hypot(d.x(), d.y());
        if (len < 1e-9) continue;  // the axis points at the viewer
        d *= 26.0 / len;
        p.setPen(QPen(kAxis[a], 1.6, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(o, o + d);
        p.drawText(o + d * 1.18 + QPointF(-3, 4), QString::fromLatin1(names[a]));
    }

    // Title with drop-down marker; blue when this viewport is active.
    const QRect tr = titleRect();
    p.setRenderHint(QPainter::Antialiasing, false);
    p.fillRect(tr, m_active ? QColor(30, 80, 160) : QColor(120, 124, 130, 170));
    QFont f = font();
    f.setBold(true);
    p.setFont(f);
    p.setPen(Qt::white);
    p.drawText(tr.adjusted(6, 0, -20, 0), Qt::AlignVCenter | Qt::AlignLeft, m_title);
    p.drawText(QRect(tr.right() - 18, tr.top(), 16, tr.height()), Qt::AlignCenter, QStringLiteral("▾"));
    if (m_outlineOnlyMeshes > 0 && !m_capture) {
        // Card 39S: a mesh too dense for its face edges shows only its outline; said under the title.
        // Roadmap 15, item 4: in a view of lines, one of over a million faces shows a part of its edges; said the same way.
        QFont small = font();
        small.setPointSizeF(std::max(8.0, small.pointSizeF() - 1));
        p.setFont(small);
        p.setPen(QColor(90, 94, 100));
        p.drawText(QRect(tr.left() + 6, tr.bottom() + 4, 520, 18), Qt::AlignVCenter | Qt::AlignLeft,
                   m_outlineOnlyMeshes >= kThinnedMesh
                       ? qtr("Mesh too dense (over %1 faces): only a part of its edges drawn").arg(QLocale().toString(dn::kDenseMeshFaces))
                       : qtr("Mesh too dense (over %1 faces): only its outline drawn").arg(QLocale().toString(kMeshWiresUpTo)));
    }
    if (m_locked) {
        // A padlock before the drop-down marker (LockViewport).
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        const QPointF o(tr.right() - 30, tr.top() + 12);
        p.setPen(QPen(Qt::white, 1.4));
        p.setBrush(Qt::NoBrush);
        p.drawArc(QRectF(o.x() - 3.5, o.y() - 8, 7, 8), 0, 180 * 16);
        p.drawLine(QPointF(o.x() - 3.5, o.y() - 4), QPointF(o.x() - 3.5, o.y() - 2));
        p.drawLine(QPointF(o.x() + 3.5, o.y() - 4), QPointF(o.x() + 3.5, o.y() - 2));
        p.setBrush(Qt::white);
        p.drawRect(QRectF(o.x() - 5, o.y() - 2, 10, 7));
        p.restore();
    }
}

void ViewportWidget::mousePressEvent(QMouseEvent* e)
{
    m_doubleClick = false;  // set again by mouseDoubleClickEvent after this, for a double click's second press
    // macOS turns Control-click into a right click; here it is a left click with Control held (to take
    // objects out of the selection), not Enter or "repeat the last command".
    if (e->button() == Qt::RightButton && (e->modifiers() & Qt::MetaModifier)) {
        m_controlClick = true;
        QMouseEvent left(e->type(), e->position(), e->globalPosition(), Qt::LeftButton, Qt::LeftButton, e->modifiers());
        mousePressEvent(&left);
        return;
    }
    emit activated(this);
    m_lastMouse = e->position();
    if (m_calloutMouse && m_calloutMouse(this, e, 0)) return;  // card 39I: a callout's badge, bubble or region handle
    if (e->button() == Qt::LeftButton && m_glyph.shown && !perspective()) {
        // The Perspective camera's grips (Camera, docs/commands/camera_views.md): its place or its target, dragged.
        const QPointF at = e->position();
        const QPointF pe = worldToScreen(m_glyph.eye), pt = worldToScreen(m_glyph.target);
        const double de = std::hypot(at.x() - pe.x(), at.y() - pe.y()), dt = std::hypot(at.x() - pt.x(), at.y() - pt.y());
        if (std::min(de, dt) <= 9) {
            m_glyphDrag = de <= dt ? 0 : 1;
            return;
        }
    }
    if (e->button() == Qt::LeftButton && m_tool != DragTool::None && !titleRect().contains(e->position().toPoint())) {
        if (refuseLocked()) return;
        // A view command waiting for a drag (Zoom Window, Pan ...).
        m_toolDown = true;
        m_toolStart = e->position();
        m_boxStart = m_boxEnd = e->position();
        if (m_tool == DragTool::Pan) setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (e->button() == Qt::RightButton) {
        m_rightDown = true;
        m_rightDragged = false;
        m_rightShift = e->modifiers() & Qt::ShiftModifier;
    } else if (e->button() == Qt::MiddleButton) {
        m_middleDown = true;
    } else if (e->button() == Qt::LeftButton && titleRect().contains(e->position().toPoint())) {
        // The drop-down marker opens the menu at once; the rest of the title waits a moment, so a
        // double-click can still maximise the viewport instead.
        const QRect tr = titleRect();
        if (e->position().x() >= tr.right() - 20) showTitleMenu();
        else m_titleMenuTimer.start(QApplication::doubleClickInterval());
    } else if (e->button() == Qt::LeftButton && gumballShown() && e->type() != QEvent::MouseButtonDblClick &&
               dn::gumballPick(gumballShape(), projector(), ON_2dPoint(e->position().x(), e->position().y())) !=
                   dn::GumballPart::None) {
        // On a gumball handle: drag it (or click it to type a value).
        m_gumballPart = dn::gumballPick(gumballShape(), projector(), ON_2dPoint(e->position().x(), e->position().y()));
        m_gumballPress = e->position();
        m_gumballMoved = false;
        m_leftDown = true;
        update();
    } else if (e->button() == Qt::LeftButton) {
        m_leftDown = true;
        m_boxing = false;
        m_boxStart = m_boxEnd = e->position();
        m_pointPress = m_pointDragTest && m_pointDragTest(this, e->position());
        m_pointDragging = false;
        // A lasso or brush stroke (docs/commands/select_lasso_brush.md): the tool a command asked for, or an Option drag
        // off a control point. It becomes a stroke once it moves; a click stays a click.
        m_stroking = 0;
        m_strokePath.clear();
        if (m_strokeTool) m_stroking = m_strokeTool;
        else if ((e->modifiers() & Qt::AltModifier) && !m_pointPress) m_stroking = 1;
        if (m_stroking) {
            m_pointPress = false;
            m_strokePath << e->position();
        }
    }
}

void ViewportWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_calloutMouse && m_calloutMouse(this, e, 2)) return;  // card 39I
    if (e->button() == Qt::LeftButton && m_glyphDrag >= 0) {
        const int which = m_glyphDrag;
        m_glyphDrag = -1;
        const ON_3dPoint from = which == 0 ? m_glyph.eye : m_glyph.target;
        const ON_3dPoint to = screenToViewPlane(e->position()) + m_viewPlane.zaxis * (ON_3dVector(from) * m_viewPlane.zaxis);
        emit cameraGripDragged(this, which, to, true);
        return;
    }
    if (e->button() == Qt::LeftButton && m_toolDown) {
        m_toolDown = false;
        const DragTool tool = m_tool;
        if (tool == DragTool::ZoomWindow || tool == DragTool::ZoomTarget) {
            m_boxing = false;
            zoomToRect(QRectF(m_toolStart, e->position()), tool == DragTool::ZoomTarget);
        }
        commitView();
        update();
        emit dragToolDone(this);
        return;
    }
    if (e->button() == Qt::RightButton && m_controlClick) {
        m_controlClick = false;
        QMouseEvent left(e->type(), e->position(), e->globalPosition(), Qt::LeftButton, Qt::NoButton, e->modifiers());
        mouseReleaseEvent(&left);
        return;
    }
    if (e->button() == Qt::MiddleButton) {
        m_middleDown = false;
    } else if (e->button() == Qt::RightButton && m_rightDown) {
        m_rightDown = false;
        if (!m_rightDragged && (m_rightShift || (e->modifiers() & Qt::ShiftModifier))) emit objectMenuRequested(this, e->position());  // card 77K
        else if (!m_rightDragged) emit enterPressed();
    } else if (e->button() == Qt::LeftButton && m_leftDown && m_gumballPart != dn::GumballPart::None) {
        m_leftDown = false;
        const dn::GumballPart part = m_gumballPart;
        const bool moved = m_gumballMoved;
        m_gumballPart = dn::GumballPart::None;
        m_gumballMoved = false;
        if (moved) emit gumballDragged(this, part, m_gumballPress, e->position(), 1);
        else emit gumballClicked(this, part);
        update();
    } else if (e->button() == Qt::LeftButton && m_leftDown) {
        m_leftDown = false;
        if (m_stroking && m_boxing) {
            const int tool = m_stroking;
            m_stroking = 0;
            m_boxing = false;
            m_strokePath << e->position();
            const QPolygonF path = m_strokePath;
            m_strokePath.clear();
            update();
            emit strokeDragged(this, path, tool, e->modifiers());
        } else if (m_pointDragging) {
            m_pointDragging = false;
            m_pointPress = false;
            emit pointDragged(this, m_boxStart, e->position(), true);
        } else if (m_boxing) {
            m_boxing = false;
            update();
            emit boxDragged(this, QRectF(m_boxStart, m_boxEnd).normalized(), m_boxEnd.x() < m_boxStart.x(),
                            e->modifiers());
        } else {
            m_stroking = 0;
            m_strokePath.clear();
            emit clicked(this, e->position(), screenToCPlane(e->position()), e->modifiers());
            // The second click of a double click: after it has done what a click does, the double click itself.
            if (m_doubleClick) {
                m_doubleClick = false;
                emit doubleClicked(this, e->position());
            }
        }
    }
    m_doubleClick = false;
}

void ViewportWidget::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (m_calloutMouse && m_calloutMouse(this, e, 3)) return;  // card 39I: a bubble's text, a point put on a region's edge
    if (titleRect().contains(e->position().toPoint())) {
        m_titleMenuTimer.stop();
        emit maximizeToggled(this);
        return;
    }
    // Elsewhere a quick second click is a click first (points or regions picked fast are not lost), then, when it is
    // released without dragging, a double click (EditText on a text, leader or dot). The gumball the first click showed
    // does not take it (a double click on a SubD edge picks its loop, with the gumball now sitting on that edge).
    mousePressEvent(e);
    m_doubleClick = e->button() == Qt::LeftButton;
}

void ViewportWidget::showTitleMenu()
{
    QMenu menu(this);
    auto* modes = new QActionGroup(&menu);
    auto add = [&](const QString& name, DisplayMode mode) {
        QAction* a = menu.addAction(qtr(name), this, [this, mode] { setDisplayMode(mode); });
        a->setCheckable(true);
        a->setChecked(m_mode == mode);
        modes->addAction(a);
    };
    for (DisplayMode m : displayModes()) add(displayModeName(m), m);
    // Raytraced is not made (no ray-traced display mode, docs/commands/display_modes_more.md): shown, grey.
    menu.addSeparator();
    QAction* ray = menu.addAction(qtr("Raytraced"));
    ray->setEnabled(false);
    ray->setToolTip(qtr("Sophicfire has no ray-traced display mode: use the Rendered display mode, the Render Window, or set up a view and make the picture with AI"));
    // LockViewport (docs/commands/camera_views.md): locked or not, from here too.
    menu.addSeparator();
    QAction* lock = menu.addAction(m_locked ? qtr("Unlock Viewport") : qtr("Lock Viewport"), this, [this] {
        setLocked(!m_locked);
        emit lockToggled(this, m_locked);
    });
    lock->setObjectName(QStringLiteral("lockViewport"));
    // Viewport Properties (docs/commands/grid_snap.md, decision 6): the small window for this viewport.
    QAction* props = menu.addAction(qtr("Viewport Properties..."), this, [this] { emit propertiesAsked(this); });
    props->setObjectName(QStringLiteral("viewportProperties"));
    const QRect tr = titleRect();
    menu.exec(mapToGlobal(tr.bottomLeft() + QPoint(0, 2)));
}

void ViewportWidget::mouseMoveEvent(QMouseEvent* e)
{
    // The button came up where this view did not hear it (a menu took the release): its drag is over. Otherwise the view
    // went on turning with the mouse, and the middle button's pan came to nothing (the user, 2026-12-30).
    if (!(e->buttons() & Qt::RightButton)) m_rightDown = false;
    if (!(e->buttons() & Qt::MiddleButton)) m_middleDown = false;
    // The same for a Control-click handled as a left one (macOS): its selection box or gumball drag is given up.
    if (m_controlClick && e->buttons() == Qt::NoButton) {
        m_controlClick = false;
        cancelGumballDrag();
        m_leftDown = m_boxing = m_toolDown = m_pointDragging = m_pointPress = false;
        m_glyphDrag = -1;
        m_stroking = 0;
        m_strokePath.clear();
        update();
    }
    if (m_calloutMouse && m_calloutMouse(this, e, 1)) return;  // card 39I
    if (m_glyphDrag >= 0) {
        // On the plane through the grip facing this view: it keeps its depth here.
        const ON_3dPoint from = m_glyphDrag == 0 ? m_glyph.eye : m_glyph.target;
        const ON_3dPoint to = screenToViewPlane(e->position()) + m_viewPlane.zaxis * (ON_3dVector(from) * m_viewPlane.zaxis);
        emit cameraGripDragged(this, m_glyphDrag, to, false);
        return;
    }
    if (m_toolDown) {
        const QPointF d = e->position() - m_lastMouse;
        switch (m_tool) {
        case DragTool::ZoomWindow:
        case DragTool::ZoomTarget:
            m_boxEnd = e->position();
            m_boxing = true;
            break;
        case DragTool::ZoomDynamic: {
            // Up: closer; down: further.
            const double f = std::pow(1.01, -d.y());
            if (perspective()) m_distance = std::clamp(m_distance / f, kMinDistance, kMaxDistance);
            else {
                m_scale = std::clamp(m_scale * f, kMinScale, kMaxScale);
                m_pan = m_pan * f;
            }
            break;
        }
        case DragTool::Rotate: rotateView(d.x(), d.y()); break;
        case DragTool::Pan: pan(dn::viewOptions().reversePan ? -d : d); break;
        case DragTool::ZoomLens:
        case DragTool::DollyZoom: {
            // docs/commands/camera_views.md: up for a longer lens (closer in), down for a wider one; DollyZoom moves the
            // camera too, so what is at the target keeps its size.
            if (!perspective()) break;
            const double f = std::pow(1.01, -d.y());
            const double lens = std::clamp(m_lens * f, 1.0, 10000.0);
            if (m_tool == DragTool::DollyZoom) m_distance = std::clamp(m_distance * lens / m_lens, kMinDistance, kMaxDistance);
            m_lens = lens;
            m_cameraKey.reset();
            break;
        }
        default: break;
        }
        m_lastMouse = e->position();
        update();
        return;
    }
    if (m_rightDown) {
        const QPointF d = e->position() - m_lastMouse;
        if (m_rightDragged || std::hypot(d.x(), d.y()) > 3) {
            if (!m_rightDragged && refuseLocked()) {
                m_rightDragged = true;  // not Enter either
                m_rightDown = false;
                return;
            }
            m_rightDragged = true;
            if (!perspective() || (e->modifiers() & Qt::ShiftModifier)) pan(dn::viewOptions().reversePan ? -d : d);
            else orbit(d.x(), d.y());
            m_lastMouse = e->position();
            m_settleTimer.start();
            update();
        }
    }
    if (m_middleDown && refuseLocked()) m_middleDown = false;
    if (m_middleDown) {
        // Middle-button drag: the same pan as Shift + right-drag.
        const QPointF d = e->position() - m_lastMouse;
        pan(dn::viewOptions().reversePan ? -d : d);  // Settings > View (card document_settings)
        m_lastMouse = e->position();
        m_settleTimer.start();
        update();
    }
    if (m_leftDown && m_gumballPart != dn::GumballPart::None) {
        const QPointF d = e->position() - m_gumballPress;
        if (m_gumballMoved || std::hypot(d.x(), d.y()) > 3) {
            m_gumballMoved = true;
            emit gumballDragged(this, m_gumballPart, m_gumballPress, e->position(), 0);
        }
    } else if (m_leftDown) {
        m_boxEnd = e->position();
        const QPointF d = m_boxEnd - m_boxStart;
        if (m_pointPress) {
            // Pressed on a control point: dragging moves it instead of drawing a box.
            if (m_pointDragging || std::hypot(d.x(), d.y()) > 4) {
                m_pointDragging = true;
                emit pointDragged(this, m_boxStart, e->position(), false);
            }
        } else if (m_stroking) {
            // A stroke: its path, a point every 2 pixels or so (m_boxing marks it as dragged).
            if (m_boxing || std::hypot(d.x(), d.y()) > 4) m_boxing = true;
            if (m_strokePath.isEmpty() || QLineF(m_strokePath.back(), e->position()).length() >= 2) m_strokePath << e->position();
            if (m_boxing) emit strokeMoved(this, m_strokePath);
            update();
        } else if (m_boxing || std::hypot(d.x(), d.y()) > 4) {
            m_boxing = true;
            update();
        }
    }
    if (m_strokeTool == 2) {
        m_hoverAt = e->position();  // the brush's circle follows the cursor
        update();
    }
    if (!m_leftDown && gumballShown()) {
        // Light up the handle under the cursor.
        const dn::GumballPart h = dn::gumballPick(gumballShape(), projector(), ON_2dPoint(e->position().x(), e->position().y()));
        if (h != m_gumballHover) {
            m_gumballHover = h;
            update();
        }
    }
    if (m_gumballPart != dn::GumballPart::None) return;  // a gumball drag: no snapping cursor of its own
    // Turning or panning the view with the mouse: no snapping cursor (nothing to snap to while the view moves; the snap
    // search and the previews it sets in every view cost a big model each move).
    if ((m_rightDown && m_rightDragged) || m_middleDown) return;
    const ON_3dPoint pt = screenToCPlane(e->position());
    if (pt.IsValid() || (m_skyMoves && m_skyMoves())) emit cursorMoved(this, e->position(), pt);
}

void ViewportWidget::wheelEvent(QWheelEvent* e)
{
    // Ctrl (or Cmd) + wheel: offered first (the soft transform's reach, docs/commands/soft_transform.md).
    if (m_wheelHook && (e->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) &&
        m_wheelHook(this, e->angleDelta().y() / 120.0, e->modifiers())) {
        e->accept();
        return;
    }
    if (refuseLocked()) return;
    // Settings > View (card document_settings): the zoom speed, and the wheel the other way round.
    const dn::ViewOptions& vo = dn::viewOptions();
    const double factor = std::pow(1.0015, e->angleDelta().y() * vo.zoomSpeed * (vo.reverseWheel ? -1.0 : 1.0));
    if (perspective()) {
        // Dolly toward or away from the target.
        m_distance = std::clamp(m_distance / factor, kMinDistance, kMaxDistance);
        m_settleTimer.start();
        update();
        return;
    }
    // Zoom about the cursor: keep the point under the cursor fixed on screen.
    const QPointF c = QPointF(width() * 0.5, height() * 0.5);
    const QPointF cursor = e->position();
    const double newScale = std::clamp(m_scale * factor, kMinScale, kMaxScale);
    const double k = newScale / m_scale;
    m_pan = cursor - c - (cursor - c - m_pan) * k;
    m_scale = newScale;
    m_settleTimer.start();
    update();
}

// ---------------------------------------------------------------- Togglehatchscaling (docs/commands/annotation_styles.md)

double ViewportWidget::pixelsPerUnitAt(const ON_Hatch& h) const
{
    if (!perspective()) return m_scale;
    const Camera c = camera();
    const double depth = (h.BoundingBox().Center() - c.eye) * c.forward;
    return depth > 1e-9 ? c.focal / depth : c.focal / m_distance;
}

bool ViewportWidget::fillsSolidPattern(const ON_HatchPattern& p) { return dn::fillsSolid(p); }

// ---------------------------------------------------------------- Lasso, brush, soft transform
// (docs/commands/select_lasso_brush.md, docs/commands/soft_transform.md)

void ViewportWidget::setStrokeTool(int tool, double brushRadius)
{
    if (tool == m_strokeTool && brushRadius == m_brushRadius) return;
    m_strokeTool = tool;
    m_brushRadius = brushRadius;
    if (!tool) m_hoverAt = QPointF(-1, -1);
    update();
}

void ViewportWidget::setSoftMarks(SoftMarks marks)
{
    m_softMarks = std::move(marks);
    update();
}

double ViewportWidget::pixelsFor(const ON_3dPoint& at, double length) const
{
    if (!perspective()) return length * m_scale;
    const Camera c = camera();
    const double depth = (at - c.eye) * c.forward;
    return depth > 1e-9 ? c.focal * length / depth : 0;
}

// Sketch groups as in SketchUp (the user, 2026-11-16: which group is being edited was hard to tell): a selected group a
// box round it in blue; the group being edited a dashed box (the rest of the model faded, see fadedForBlockEdit).
void ViewportWidget::drawSketchGroupBoxes(QPainter& p) const
{
    if (!m_doc || m_capture) return;
    const auto boxOf = [&](const dn::Object& o, const QPen& pen) {
        ON_BoundingBox b = o.geometry->BoundingBox();
        if (!b.IsValid()) return;
        const double pad = 0.02 * b.Diagonal().Length();
        b.m_min -= ON_3dVector(pad, pad, pad);
        b.m_max += ON_3dVector(pad, pad, pad);
        ON_3dPoint c[8];
        b.GetCorners(c);
        const Camera cam = camera();
        for (const auto& pt : c)
            if ((pt - cam.eye) * cam.forward <= 1e-9) return;  // a corner behind the eye: left out
        // GetCorners: 0-3 the bottom (x, y), 4-7 the top.
        static const int edges[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7}, {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        p.setPen(pen);
        for (const auto& e : edges) p.drawLine(worldToScreen(c[e[0]]), worldToScreen(c[e[1]]));
    };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);
    const std::uint64_t editing = m_doc->sketchGroupEdit();
    for (const dn::Object& o : m_doc->objects()) {
        if (!o.geometry || !m_doc->isVisible(o)) continue;
        if (o.id == editing) boxOf(o, QPen(QColor(70, 70, 70), 1.2, Qt::DashLine));
        else if (shownSelected(o.id) && dn::isSketchGroup(o)) boxOf(o, QPen(QColor(31, 111, 235), 1.4));
    }
    p.restore();
}

void ViewportWidget::drawStrokeAndSoft(QPainter& p) const
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    // The soft transform's reach and the points following, deeper the stronger their share.
    if (m_softMarks.radius > 0 && !m_softMarks.centres.empty()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(235, 120, 20, 110), 1.2, Qt::DashLine));
        std::vector<ON_3dPoint> rings = m_softMarks.centres;
        if (rings.size() > 48) {  // many points: one ring round their middle
            ON_3dPoint m = ON_3dPoint::Origin;
            for (const ON_3dPoint& c : rings) m += c;
            rings = {m / double(rings.size())};
        }
        for (const ON_3dPoint& c : rings) {
            if (clippedAway(c)) continue;
            const double r = pixelsFor(c, m_softMarks.radius);
            if (!(r > 0.5) || r > 1e5) continue;
            p.drawEllipse(worldToScreen(c), r, r);
        }
        p.setPen(Qt::NoPen);
        for (const auto& [pt, w] : m_softMarks.weighted) {
            if (clippedAway(pt)) continue;
            p.setBrush(QColor(235, 120, 20, int(40 + 200 * std::clamp(w, 0.0, 1.0))));
            p.drawEllipse(worldToScreen(pt), 3.6, 3.6);
        }
    }
    // A lasso: its loop, closed by a dashed line back to the start; a brush: its swept band and its tip.
    if (m_stroking && m_strokePath.size() > 1) {
        if (m_stroking == 1) {
            p.setBrush(QColor(255, 210, 0, 40));
            p.setPen(Qt::NoPen);
            p.drawPolygon(m_strokePath);
            p.setPen(QPen(QColor(30, 30, 30), 1.2));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(m_strokePath);
            p.setPen(QPen(QColor(30, 30, 30), 1, Qt::DashLine));
            p.drawLine(m_strokePath.back(), m_strokePath.front());
        } else {
            p.setPen(QPen(QColor(255, 200, 0, 70), 2 * m_brushRadius, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(m_strokePath);
        }
    }
    if (m_strokeTool == 2 && m_hoverAt.x() >= 0) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(30, 30, 30), 1));
        p.drawEllipse(m_hoverAt, m_brushRadius, m_brushRadius);
    }
    p.restore();
}

// ---------------------------------------------------------------- Sketch (docs/commands/sketch_draw_infer.md,
// sketch_menu_mode.md)

bool ViewportWidget::toggleSketchProjection()
{
    if (perspective()) {
        m_sketchPerspective = viewState();
        // From the corner the camera looks from (its place round the target).
        const Camera c = camera();
        const ON_3dVector from = -c.forward;
        const QString corner = QString(from.y < 0 ? "south" : "north") + QString(from.x < 0 ? "west" : "east");
        return setIsometric(corner);
    }
    if (!setNamedView(QStringLiteral("Perspective"))) return false;
    if (m_sketchPerspective) {
        ViewState s = *m_sketchPerspective;
        s.mode = m_mode;  // the display mode as it is now
        setViewState(s);
        commitView();
    }
    return true;
}

void ViewportWidget::drawSketchCue(QPainter& p) const
{
    if (!m_preview.sketch || m_capture) return;
    const dn::Preview::SketchCue& cue = *m_preview.sketch;
    auto qc = [](const ON_Color& c, int alpha = 255) { return QColor(c.Red(), c.Green(), c.Blue(), alpha); };
    auto ok = [](const QPointF& s) { return std::isfinite(s.x()) && std::isfinite(s.y()); };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    // The face under the cursor, tinted in its plane's colour.
    if (cue.axisPlane && !cue.tint.empty()) {
        QPainterPath path;
        path.setFillRule(Qt::OddEvenFill);
        bool fine = true;
        for (const auto& loop : cue.tint) {
            for (size_t i = 0; i < loop.size(); ++i) {
                const QPointF s = worldToScreen(loop[i]);
                fine = fine && ok(s);
                if (i == 0) path.moveTo(s);
                else path.lineTo(s);
            }
            path.closeSubpath();
        }
        if (fine) p.fillPath(path, qc(dn::sketchAxisPlaneColor(cue.axisPlane), 46));
    }
    // Axes from the last point (dashed), edges run along (solid, thick).
    for (const auto& l : cue.lines) {
        QPolygonF poly;
        for (const auto& w : l.points) {
            const QPointF s = worldToScreen(w);
            if (ok(s)) poly << s;
        }
        if (poly.size() < 2) continue;
        p.setPen(QPen(qc(l.color), l.dashed ? 1.6 : 3.2, l.dashed ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
        p.drawPolyline(poly);
    }
    // The inference marker and its name.
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.9);
    p.setFont(small);
    const QFontMetricsF fm(small);
    for (const auto& m : cue.marks) {
        const QPointF s = worldToScreen(m.at);
        if (!ok(s)) continue;
        const QColor c = qc(m.color);
        p.setPen(QPen(Qt::white, 1.2));
        p.setBrush(c);
        switch (m.shape) {
        case 0: p.drawEllipse(s, 5.5, 5.5); break;  // endpoint
        case 1: {                                    // midpoint
            const QPolygonF d{s + QPointF(0, -7), s + QPointF(7, 0), s + QPointF(0, 7), s + QPointF(-7, 0)};
            p.drawPolygon(d);
            break;
        }
        case 2: p.drawRect(QRectF(s.x() - 5, s.y() - 5, 10, 10)); break;  // on edge
        case 3: {                                                          // on face
            const QPolygonF d{s + QPointF(0, -5), s + QPointF(5, 0), s + QPointF(0, 5), s + QPointF(-5, 0)};
            p.drawPolygon(d);
            break;
        }
        case 4:  // centre
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c, 2));
            p.drawEllipse(s, 7, 7);
            p.drawLine(s + QPointF(-5, 0), s + QPointF(5, 0));
            p.drawLine(s + QPointF(0, -5), s + QPointF(0, 5));
            break;
        default: break;  // a name only (axes, parallel)
        }
        if (!m.name.empty()) {
            const QString t = qtrAs("snap", m.name.c_str());  // card DCUT-3: the snap's name in the interface's language
            const QRectF box(s + QPointF(10, 8), QSizeF(fm.horizontalAdvance(t) + 8, fm.height() + 2));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 255, 255, 220));
            p.drawRoundedRect(box, 3, 3);
            p.setPen(c.darker(130));
            p.drawText(box, Qt::AlignCenter, t);
        }
    }
    // The world plane the face (or the ground) under the cursor lies in: its two axes, small, beside the cursor.
    const QPointF at = cue.cursor.IsValid() ? worldToScreen(cue.cursor) : QPointF(qQNaN(), qQNaN());
    if (ok(at) && cue.axisPlane) {
        const int axes[3][2] = {{0, 1}, {0, 2}, {1, 2}};
        const QPointF o = at + QPointF(-26, 22);
        for (int a : axes[cue.axisPlane - 1]) {
            QPointF d = axisVector(a);
            const double len = std::hypot(d.x(), d.y());
            if (len < 1e-9) continue;
            d *= 13.0 / len;
            const ON_Color col = a == 0 ? ON_Color(220, 40, 40) : a == 1 ? ON_Color(40, 170, 60) : ON_Color(40, 90, 230);
            p.setPen(QPen(qc(col), 2.2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(o, o + d);
        }
    }
    // The live dimension beside the cursor.
    if (ok(at) && !cue.dimension.empty()) {
        const QString t = QString::fromStdString(cue.dimension);
        const QRectF box(at + QPointF(18, -28), QSizeF(fm.horizontalAdvance(t) + 10, fm.height() + 4));
        p.setPen(QPen(QColor(60, 60, 60), 1));
        p.setBrush(QColor(255, 255, 255, 235));
        p.drawRoundedRect(box, 3, 3);
        p.setPen(QColor(20, 20, 20));
        p.drawText(box, Qt::AlignCenter, t);
    }
    p.restore();
}

// ---------------------------------------------------------------- batch 14, layouts_details card
// (docs/commands/layouts_details.md)

void ViewportWidget::setLayoutRole(int role, const ON_UUID& page, dn::ObjectId detail, double paperWidth, double paperHeight)
{
    m_layoutRole = role;
    m_layoutPage = page;
    m_layoutDetail = detail;
    m_paperW = paperWidth;
    m_paperH = paperHeight;
    if (role == 1) m_title = QStringLiteral("Page");
    update();
}

bool ViewportWidget::layoutWorkedIn() const
{
    if (!m_doc || m_layoutRole == 0) return true;
    if (m_layoutRole == 1) return m_doc->activeDetail() == 0;
    return m_doc->activeDetail() == m_layoutDetail;
}

void ViewportWidget::drawPaper()
{
    // The sheet: white, its shadow a few pixels down and right; cleared in rectangles (the page view looks straight down).
    if (!(m_paperW > 0) || !(m_paperH > 0)) return;
    const QPointF a = worldToScreen(ON_3dPoint(0, 0, 0)), b = worldToScreen(ON_3dPoint(m_paperW, m_paperH, 0));
    if (!std::isfinite(a.x()) || !std::isfinite(b.x())) return;
    const QRectF r = QRectF(a, b).normalized();
    GLint vp[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_VIEWPORT, vp);
    const double sx = double(vp[2]) / std::max(width(), 1), sy = double(vp[3]) / std::max(height(), 1);
    auto fill = [&](const QRectF& q, const QColor& c) {
        const int x0 = std::max(0, int(std::floor(q.left() * sx))), x1 = std::min(vp[2], int(std::ceil(q.right() * sx)));
        const int y0 = std::max(0, vp[3] - int(std::ceil(q.bottom() * sy))), y1 = std::min(vp[3], vp[3] - int(std::floor(q.top() * sy)));
        if (x1 <= x0 || y1 <= y0) return;
        glEnable(GL_SCISSOR_TEST);
        glScissor(vp[0] + x0, vp[1] + y0, x1 - x0, y1 - y0);
        glClearColor(float(c.redF()), float(c.greenF()), float(c.blueF()), 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    };
    fill(r.translated(5, 5), QColor(92, 94, 98));
    fill(r, QColor(255, 255, 255));
}

// ---- Batch 19, views_windows card (docs/commands/views_windows.md): the background bitmap and Picture objects.

void ViewportWidget::setViewBitmap(std::optional<dn::ViewBitmap> b)
{
    if (m_viewBitmap && m_pictures && context()) {  // read again from its file when set again (Refresh)
        makeCurrent();
        m_pictures->forget(QString::fromStdString(m_viewBitmap->path));
        doneCurrent();
    }
    m_viewBitmap = std::move(b);
    m_viewBitmapSize = m_viewBitmap ? QImageReader(QString::fromStdString(m_viewBitmap->path)).size() : QSize();
    update();
}

void ViewportWidget::drawViewBitmap()
{
    if (!m_viewBitmap || m_viewBitmap->hidden || !m_pictures) return;
    GlPictureRenderer::Quad q;
    q.path = QString::fromStdString(m_viewBitmap->path);
    q.gray = m_viewBitmap->gray;
    q.opacity = float(m_viewBitmap->opacity);  // cards 35L-0 / 35L-A
    ON_Xform clip = ON_Xform::IdentityTransformation;
    if (m_viewBitmap->screen) {
        // Fitted into the viewport, its proportions kept; the corners straight in clip space.
        const QSize size = m_viewBitmapSize.isValid() ? m_viewBitmapSize : QSize(width(), height());
        const auto r = dn::fittedRect(size.width(), size.height(), width(), height());
        auto ndc = [this](double x, double y) { return ON_3dPoint(2 * x / std::max(width(), 1) - 1, 1 - 2 * y / std::max(height(), 1), 0); };
        q.corners = {ndc(r[0], r[1] + r[3]), ndc(r[0] + r[2], r[1] + r[3]), ndc(r[0] + r[2], r[1]), ndc(r[0], r[1])};
    } else {
        q.corners = dn::rectangleCorners(m_viewBitmap->plane, m_viewBitmap->width, m_viewBitmap->height);
        clip = clipMatrix(true);
        // Behind everything and never cut by the near and far planes: its depth row emptied (z = 0 in clip space).
        for (int c = 0; c < 4; ++c) clip.m_xform[2][c] = 0;
    }
    glDisable(GL_DEPTH_TEST);
    m_pictures->draw({q}, clip, false);
}

void ViewportWidget::drawPictures(const ON_Xform& clip)
{
    if (!m_doc || !m_pictures) return;
    std::vector<GlPictureRenderer::Quad> quads;
    for (const dn::Object& o : m_doc->objects()) {
        if (!o.geometry || !m_doc->isVisible(o)) continue;
        GlPictureRenderer::Quad q;
        if (!dn::pictureCorners(*o.geometry, q.corners)) continue;
        q.path = QString::fromStdString(dn::picturePath(*o.geometry));
        quads.push_back(std::move(q));
    }
    if (quads.empty()) return;
    glDepthMask(GL_TRUE);
    m_pictures->draw(quads, clip, true);
}

// ---- batch 24 card M (docs/commands/mesh_display_nodes.md): display nodes' marks at a fixed size on the screen.
void ViewportWidget::drawNodeOverlay(QPainter& p) const
{
    const auto& ov = m_nodeOverlay;
    if (ov.empty() || m_layoutRole == 1) return;
    auto q = [](const ON_Color& c) { return QColor(c.Red(), c.Green(), c.Blue(), 255 - c.Alpha()); };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const auto& s : ov.symbols) {
        const QPointF at = worldToScreen(s.at);
        if (!std::isfinite(at.x()) || !std::isfinite(at.y())) continue;
        const double r = s.size / 2;
        p.save();
        p.translate(at);
        p.rotate(-s.rotation);
        const QColor fill = q(s.fill);
        p.setPen(s.hasEdge && s.width > 0 ? QPen(q(s.edge), s.width) : Qt::NoPen);
        p.setBrush(fill);
        switch (s.style) {
        case 1: p.drawRect(QRectF(-r, -r, 2 * r, 2 * r)); break;
        case 2: p.drawPolygon(QPolygonF({QPointF(0, -r), QPointF(r * 0.87, r * 0.5), QPointF(-r * 0.87, r * 0.5)})); break;
        case 3: p.drawPolygon(QPolygonF({QPointF(0, -r), QPointF(r, 0), QPointF(0, r), QPointF(-r, 0)})); break;
        case 4:
        case 5: {
            p.setPen(QPen(fill, std::max(1.5, r / 3), Qt::SolidLine, Qt::RoundCap));
            if (s.style == 4) {
                p.drawLine(QPointF(-r, -r), QPointF(r, r));
                p.drawLine(QPointF(-r, r), QPointF(r, -r));
            } else {
                p.drawLine(QPointF(-r, 0), QPointF(r, 0));
                p.drawLine(QPointF(0, -r), QPointF(0, r));
            }
            break;
        }
        case 6: {
            QPolygonF star;
            for (int k = 0; k < 10; ++k) {
                const double a = -M_PI / 2 + k * M_PI / 5, rr = k % 2 ? r * 0.45 : r;
                star << QPointF(rr * std::cos(a), rr * std::sin(a));
            }
            p.drawPolygon(star);
            break;
        }
        case 7:
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(fill, std::max(1.5, double(s.width) + 1)));
            p.drawEllipse(QPointF(0, 0), r, r);
            break;
        case 8: {
            QRadialGradient g(QPointF(0, 0), r);
            QColor edge = fill;
            edge.setAlpha(0);
            QColor mid = fill;
            mid.setAlpha(fill.alpha() / 2);
            g.setColorAt(0, fill);
            g.setColorAt(0.5, mid);
            g.setColorAt(1, edge);
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(QPointF(0, 0), r, r);
            break;
        }
        default: p.drawEllipse(QPointF(0, 0), r, r); break;
        }
        p.restore();
    }
    for (const auto& t : ov.tags) {
        const QPointF at = worldToScreen(t.at);
        if (!std::isfinite(at.x()) || !std::isfinite(at.y())) continue;
        QFont f = p.font();
        f.setPointSizeF(std::clamp(double(t.size), 5.0, 72.0));
        p.setFont(f);
        const QString text = QString::fromStdString(t.text);
        const QFontMetricsF fm(f);
        if (t.boxed) {
            // A dot: the words centred in a box of its colour, white or black whichever reads.
            const QRectF box(at - QPointF(fm.horizontalAdvance(text) / 2 + 4, fm.height() / 2 + 2), QSizeF(fm.horizontalAdvance(text) + 8, fm.height() + 4));
            p.setPen(Qt::NoPen);
            p.setBrush(q(t.colour));
            p.drawRoundedRect(box, 3, 3);
            const int lum = (t.colour.Red() * 299 + t.colour.Green() * 587 + t.colour.Blue() * 114) / 1000;
            p.setPen(lum > 140 ? Qt::black : Qt::white);
            p.drawText(box, Qt::AlignCenter, text);
        } else {
            p.setPen(q(t.colour));
            p.drawText(at + QPointF(5, -4), text);
        }
    }
    if (!ov.legend.empty()) {
        // The legend: a box in the lower right corner, a swatch and the words on each row.
        QFont f = font();
        p.setFont(f);
        const QFontMetricsF fm(f);
        const double row = std::max(16.0, fm.height() + 4), sw = 14;
        double w = 0;
        for (const auto& r : ov.legend) w = std::max(w, fm.horizontalAdvance(QString::fromStdString(r.text)));
        const double bw = sw + 8 + w + 16, bh = row * double(ov.legend.size()) + 10;
        const QRectF box(width() - bw - 12, height() - bh - 12, bw, bh);
        p.setPen(QPen(QColor(150, 150, 150), 1));
        p.setBrush(QColor(255, 255, 255, 225));
        p.drawRoundedRect(box, 4, 4);
        double y = box.top() + 5;
        for (const auto& r : ov.legend) {
            p.setPen(QPen(QColor(90, 90, 90), 0.8));
            p.setBrush(q(r.colour));
            p.drawRect(QRectF(box.left() + 8, y + (row - sw) / 2, sw, sw));
            p.setPen(QColor(30, 30, 30));
            p.drawText(QRectF(box.left() + 8 + sw + 6, y, w + 4, row), Qt::AlignVCenter | Qt::AlignLeft, QString::fromStdString(r.text));
            y += row;
        }
    }
    p.restore();
}
