// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once

#include <map>
#include <unordered_map>
#include <set>
// A viewport: its construction plane, a simple camera (pan and zoom), the grid, the document's
// objects and the running command's preview. Clicks are turned into points on the construction plane.

#include <QImage>
#include <QTimer>
#include <QPointF>
#include <QPolygonF>
#include <functional>
#include <QOpenGLFunctions>
#include <array>
#include <optional>

#include <QOpenGLWidget>
#include <memory>
#include <vector>

#include "core/Blocks.h"
#include "core/ClippingSection.h"
#include "core/Command.h"
#include "core/nodes/DisplayTags.h"  // batch 24 card M: the node overlay
#include "core/Document.h"
#include "core/GridSettings.h"
#include "core/Gumball.h"
#include "core/Picking.h"

#include "GlLines.h"
#include "GlShaded.h"
#include "GlPictures.h"  // batch 19, views_windows card
#include "core/Make2D.h"

// Drawn with OpenGL: lines (grid, curves, wireframes, previews) on the GPU; markers, labels and the
// title with QPainter on top.
class ViewportWidget : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT
public:
    // While a double click's second click is handled (its clicked signal): true (SketchPushPull, Prompt::doubleClickEnter).
    bool inDoubleClick() const { return m_doubleClick; }
    enum class View { Top, Front, Right, Perspective };
    // Wireframe: edges and curves only. Shaded: surfaces drawn solid and lit, hiding what is behind. The others
    // (docs/commands/display_modes.md): Ghosted, see-through faces; X-Ray, every line over the faces; Arctic, white
    // faces darker in the hollows on white; Monochrome, one grey with black lines; Pen, white faces with black outlines;
    // Sketch, light faces (their backs blue-grey), black edges and a thicker outline over a sky and a ground.
    // docs/commands/display_modes_more.md: Technical, white faces with black outlines, edges and intersections on white;
    // Artistic, the same lines in pencil on paper; Rendered, faces in the objects' colours over a sky, no edges.
    // Balloon (batch 18, docs/commands/balloon.md): the objects' colours under a glossy clear coat reflecting a studio
    // (a display mode only).
    enum class DisplayMode { Wireframe, Shaded, Ghosted, XRay, Arctic, Monochrome, Pen, Sketch, Technical, Artistic, Rendered, Balloon };
    DisplayMode displayMode() const { return m_mode; }
    void setDisplayMode(DisplayMode m);
    // Every mode in menu order, its name ("X-Ray"), and the mode a name means (any case, "XRay" too).
    static const std::vector<DisplayMode>& displayModes();
    static QString displayModeName(DisplayMode m);
    static std::optional<DisplayMode> displayModeNamed(const QString& name);
    // Whether faces are drawn (every mode but Wireframe), and whether they hide what is behind them (not Ghosted or
    // X-Ray, which show it).
    bool facesShown() const { return m_mode != DisplayMode::Wireframe; }
    bool facesHide() const { return facesShown() && m_mode != DisplayMode::Ghosted && m_mode != DisplayMode::XRay; }
    // The background the mode draws on (white for Arctic and Pen, the sky for Sketch).
    QColor backgroundColour() const;
    // Sketch: the sky above the horizon and the ground below it (Perspective), cleared in bands.
    void clearSketchBackground();
    // ---- docs/commands/display_modes_more.md (batch 14 card display_modes_more)
    // The mode an object is drawn in here: its own (SetObjectDisplayMode), else Shaded while ShadeSelected shades it in a
    // wireframe view, else the viewport's.
    DisplayMode modeOf(const dn::Object& o) const;
    // FlatShade: every viewport lights each triangle by its own plane (the mesh's faces show). Not saved.
    static bool flatShade();
    static void setFlatShade(bool on);
    // Shade: the view shaded for a while (true), or back to the mode it had (false); Shade again goes back.
    bool toggleShade();
    bool shadeActive() const { return m_shadeRestore.has_value(); }
    // ShadeSelected: these objects shaded while the view is a wireframe one (empty: none).
    void setShadeSelected(std::set<dn::ObjectId> ids);
    const std::set<dn::ObjectId>& shadeSelected() const { return m_shadeIds; }
    // Technical and Artistic: where the objects drawn so pass through each other (found on their display meshes, kept
    // until those change); the number of lines, for the tests.
    size_t intersectionLineCount() const;
    // ZoomExtents / ZoomSelected (docs/commands/zoom_extents.md): shows `box` filling the view, keeping
    // the view's direction; an invalid box gives back the default view.
    void zoomTo(const ON_BoundingBox& box);
    // Card 77I (B13, batch58_scores 24): the box of the node graph's previewed results here (meshes, curves, points;
    // invalid when none), so ZoomExtents and screenshot fit= frame them with the model.
    ON_BoundingBox nodePreviewBox() const;
    // ---- gumball (docs/commands/gumball.md)
    // Shows the gumball at `center` (unset hides it).
    // `axes`: which way its arrows point (origin unused); unset = this viewport's construction plane.
    void setGumball(const ON_3dPoint& center, bool extrudable = true, const ON_Plane& axes = ON_Plane::UnsetPlane);
    bool gumballShown() const { return m_gumballCenter.IsValid(); }
    // Card 58G (item 24): a screenshot drawn without the gumball (gumball=true in the request keeps it): the view
    // grabbed with it hidden, then shown again as it was.
    QPixmap grabWithoutGumball()
    {
        const ON_3dPoint c = m_gumballCenter;
        const bool ex = m_gumballExtrudable;
        const ON_Plane ax = m_gumballAxes;
        if (!c.IsValid()) return grab();
        setGumball(ON_3dPoint::UnsetPoint, ex, ax);
        QPixmap p = grab();
        setGumball(c, ex, ax);
        return p;
    }
    dn::GumballShape gumballShape() const;
    bool gumballDragging() const { return m_gumballPart != dn::GumballPart::None && m_gumballMoved; }
    void cancelGumballDrag();  // Esc during a drag
    // Which handles show (dn::GumballHandle bits: G / R / S, docs/commands/subd_keys_modes.md).
    void setGumballHandles(unsigned handles);
    unsigned gumballHandles() const { return m_gumballHandles; }
    // SubD vertex mode (docs/commands/subd_select.md, 修正): small marks on every SubD vertex where a click picks it.
    void setSubDVertexMarks(bool on);
    // A gumball drag shown live: the objects `ids` drawn where `xf` takes them (their originals stay too
    // when `copy`), and the gumball moved and turned with them. For a rotation, `wedgeFrom` (unit, across
    // the gumball axis `wedgeAxis`) and `wedgeAngle` (radians) draw the angle swept so far.
    struct LiveDrag {
        bool active = false;
        ON_Xform xf = ON_Xform::IdentityTransformation;
        std::vector<dn::ObjectId> ids;
        bool copy = false;
        bool moveGumball = true;
        ON_3dVector wedgeFrom = ON_3dVector::UnsetVector;
        ON_3dVector wedgeAxis = ON_3dVector::UnsetVector;
        double wedgeAngle = 0;
    };
    void setLiveDrag(LiveDrag drag);
    // The line through a screen position into the scene (the view ray).
    ON_Line viewRay(const QPointF& s) const;
    // How far a point is from the viewer along the view direction (larger is farther).
    double distanceFromViewer(const ON_3dPoint& p) const;
    // Whether a point can be seen at all (not behind the Perspective camera); always true otherwise.
    bool inFrontOfCamera(const ON_3dPoint& p) const { return !perspective() || distanceFromViewer(p) > 1e-6 * m_distance; }

    ViewportWidget(View view, const QString& title, QWidget* parent = nullptr);
    ~ViewportWidget() override;

    View view() const { return m_view; }
    // Everything that sets what the view shows (Markup saves it; --views-from puts it back).
    struct ViewState {
        double scale = 6.0;
        QPointF pan;
        ON_3dPoint target = ON_3dPoint::Origin;
        double distance = 180.0, yaw = -59.0, pitch = 33.0;
        DisplayMode mode = DisplayMode::Wireframe;
        // docs/commands/camera_views.md: the lens (35 mm equivalent), the tilt about the line of sight (degrees), and
        // two-point perspective (the camera kept level, upright lines upright).
        double lens = 50.0, roll = 0.0;
        bool twoPoint = false;
    };
    ViewState viewState() const { return {m_scale, m_pan, m_target, m_distance, m_yaw, m_pitch, m_mode, m_lens, m_roll, m_twoPoint}; }
    void setViewState(const ViewState& s);
    // The Perspective camera as drawn: eye, unit forward and up, focal length in pixels.
    void cameraFrame(ON_3dPoint& eye, ON_3dVector& forward, ON_3dVector& up, double& focal) const
    {
        const Camera c = camera();
        eye = c.eye, forward = c.forward, up = c.up, focal = c.focal;
    }
    QString title() const { return m_title; }
    // Card MEM1: the shaded meshes and wires this view keeps on the card (entries, about how many bytes); releaseGone()
    // lets go of those whose object is gone, also in a view hidden or not drawn since (a frame does it only for itself).
    std::pair<size_t, size_t> cardUse() const;
    size_t releaseGone();
    // The same over every view made (all windows, details, floating views).
    static std::pair<size_t, size_t> cardUseAll();
    // 2026-12-23: the same split, every view: {faces' bytes, wires' bytes}, and how many views hold anything.
    static std::array<size_t, 3> cardSplitAll();
    static size_t releaseGoneAll();
    const ON_Plane& cplane() const { return m_cplane; }
    // Sets the construction plane (docs/commands/cplane.md); `remember`: the old one goes on this viewport's history.
    void setCPlane(const ON_Plane& plane, bool remember = true);
    // Back to the construction plane before (step -1) or forward again (+1); false when there is none.
    bool stepCPlane(int step);
    // Card B-A (docs/commands/buttons_finish.md), Options > Modeling Aids: universal construction planes, one plane
    // shared by every viewport (a change in one is made in all; changing a view keeps it), or standard ones, each
    // viewport its own. Turned on, `from`'s plane goes to the others.
    static void setUniversalCPlanes(bool on, const ViewportWidget* from = nullptr);
    static bool universalCPlanes() { return s_universalCPlanes; }
    // The plane a parallel view looks at (fixed by the view: Top's is the world xy plane); see m_viewPlane.
    const ON_Plane& viewPlane() const { return m_viewPlane; }

    // ---- view commands (docs/commands/view_navigation.md)
    // The view's history: a change is put on it when made (commands) or once the view has stood still half a second
    // (wheel, mouse drags). Back (-1) or forward (+1); false when there is nothing there.
    void commitView();
    bool stepView(int step);
    int viewHistorySize() const { return int(m_viewBack.size()); }
    // A world view by name (Top, Bottom, Front, Back, Right, Left, Perspective): its direction, title and construction
    // plane. `cplaneSide`: the side of the present construction plane instead (CPlane Top ...), its plane kept.
    bool setNamedView(const QString& name, bool cplaneSide = false);
    // Looks straight at the construction plane (Plan).
    void plan();
    // The construction plane this view has as standard: its named world view's (Top: world xy ...), or its kind's.
    ON_Plane standardCPlane() const;
    // Back to the view it was made with: direction, title, construction plane, framing (4View).
    void resetView();

    // ---- named views (docs/commands/named_views.md)
    // This viewport's view as a 3dm view: camera, target, frustum (its lens), parallel or perspective, the construction
    // plane; named `name`.
    ON_3dmView namedView(const QString& name = QString()) const;
    // Puts a saved view on this viewport: a perspective one makes it a Perspective view (from Top and the like too), a
    // parallel one a parallel view looking the same way. The frame is fitted so all the saved one showed shows.
    // `animate`: a smooth change over 0.3 s (when both are perspective, or parallel along the same direction). One step
    // on the view history (UndoView goes back).
    void applyNamedView(const ON_3dmView& v, bool animate);
    bool animating() const { return m_animTimer.isActive(); }

    // ---- isometric views, 1:1 and view capture (docs/commands/iso_views_capture.md)
    // A parallel view from a corner above, by the world axes ("northeast", "northwest", "southeast", "southwest"):
    // turned 45 degrees round and about 35.26 degrees down, so the three axes look equally long. The middle of the view
    // and its size stay; the title is the corner's name; the construction plane is the world's Top; one step on the
    // view history. False for another name.
    bool setIsometric(const QString& corner);
    // Sketch's I (docs/commands/sketch_menu_mode.md): a Perspective view becomes an axonometric one from the corner it
    // looks from (setIsometric), and back to the perspective it was; false when nothing changed.
    bool toggleSketchProjection();
    // Zoom1To1: `pixelsPerUnit` widget pixels to one model unit about the middle of the view (a Perspective view at
    // the depth of the point it turns round).
    void zoomToScale(double pixelsPerUnit);
    double pixelsPerUnit() const;
    // The screen's widget pixels per real millimetre, from its size in pixels and in millimetres; 0 when unknown.
    double screenPixelsPerMm() const;
    // ViewCaptureToFile / ToClipboard: the view drawn again `width` x `height` (each times `scale` in pixels): the same
    // middle, widened to the new shape (never cropped or stretched); objects, control points and annotations, the grid
    // and the axes when asked; no title, axis icon, cursor, snap marker, gumball or command preview. Lines and points
    // grow with the scale, so they look as thick as on the screen. `transparent`: only the model is opaque.
    struct CaptureOptions {
        int width = 0, height = 0;
        int scale = 1;
        bool transparent = false, grid = false, axes = false;
        // AI render (docs/commands/ai_render.md): no selection highlight; another display mode (Arctic for a white
        // model, Technical for line work); another background; or a depth picture (near white, far grey, nothing black).
        bool hideSelection = false;
        std::optional<DisplayMode> mode;
        // AI render's white model: with `mode` Shaded, every object's faces the same light grey and its edges thin and
        // dark (no structure lines, no object, block or paint colours).
        bool whiteModel = false;
        std::optional<QColor> background;
        bool depth = false;
        // Card 39G2 (reference_image op=overlay seams=): Technical also draws where faces join smoothly (a fillet's
        // seams), in this colour (none: left out, as Technical does).
        std::optional<QColor> smoothJoins;
    };
    QImage capture(const CaptureOptions& o, QString* why = nullptr);
    // What a capture of this view would show besides the model itself: its camera, its size and its display mode (AI
    // render's picture is drawn again when this changes).
    std::vector<double> pictureKey() const;
    // Batch 20, render_leftovers card (ShowSafeFrame): whether this view shows the file's safe frame, and where (widget
    // pixels). While shown, a capture is what is inside it.
    bool safeFrameShown() const;
    QRectF safeFrameRect() const;
    // How much a `view`-sized view is enlarged to fill an `out`-sized picture: the smaller of the two ratios (what
    // was seen on the screen all shows, with more round it on the longer side).
    static double captureZoom(QSize view, QSize out);
    // What ViewCaptureToClipboard puts on the clipboard: the picture, and the same as PNG (kept see-through).
    static class QMimeData* clipboardData(const QImage& image);
    // Zoom by a factor about the middle of the view (more than 1: closer).
    void zoomBy(double factor);
    // Fills the view with what is in the screen rectangle (Zoom Window); `target`: its middle becomes the point the
    // Perspective camera turns round (Zoom Target).
    void zoomToRect(const QRectF& r, bool target = false);
    // How far along the view (depth from the eye) the nearest geometry inside the screen rectangle is; nothing there: none.
    std::optional<double> depthInRect(const QRectF& r) const;
    // Turns the view by a drag of (dx, dy) pixels: a Perspective camera orbits; a parallel view turns (title marked *).
    void rotateView(double dx, double dy);
    // Turns a Perspective camera by `degrees` left/right (yaw) or up/down (pitch); a parallel view about its own axes.
    void rotateCamera(double yawDegrees, double pitchDegrees);
    // What a left drag does while a view command waits for one.
    enum class DragTool { None, ZoomWindow, ZoomTarget, ZoomDynamic, Rotate, Pan, ZoomLens, DollyZoom };
    void setDragTool(DragTool t);
    DragTool dragTool() const { return m_tool; }
    void setActive(bool active);
    void setDocument(const dn::Document* doc) { m_doc = doc; update(); }
    const dn::Document* document() const { return m_doc; }
    // Card 39I (docs/commands/callout.md): the window's hand on callouts, given each mouse event first (phase 0 press,
    // 1 move, 2 release, 3 double click); true when it took it.
    void setCalloutMouse(std::function<bool(ViewportWidget*, QMouseEvent*, int)> f) { m_calloutMouse = std::move(f); }
    // Whether a point is hidden from this view by an object's faces (callouts' anchors).
    bool hiddenFromView(const ON_3dPoint& p) const;
    void setPreview(dn::Preview preview);
    // Batch 21, nodes card (docs/commands/nodes.md): the node graph's results, a layer of their own beside the command's
    // preview (meshes shaded in their colour, curves and points as marks); not objects, never picked.
    using NodeWires = std::vector<std::shared_ptr<const std::vector<dn::WireSamples>>>;
    // Card N-A (docs/commands/node_editor_gh.md): a node preview's curves as one wire for each colour, made once for every
    // view (each curve a few starting samples; the graphics card refines them).
    static NodeWires nodePreviewWires(const dn::Preview& preview);
    void setNodePreview(dn::Preview preview, NodeWires wires = {});
    // Batch 24 card M (docs/commands/mesh_display_nodes.md): what display nodes draw at a fixed size on the screen
    // (symbols, tags, the legend).
    void setNodeOverlay(dn::nodes::display::DisplayOverlay overlay);
    // Card 44D (docs/commands/nodes_handles.md): drawn over every viewport after the node overlay (the node handles).
    static void setHandlePainter(std::function<void(const ViewportWidget*, QPainter&)> paint);
    // Card NPICK (docs/commands/node_point_pick.md): drawn over every viewport after the node handles (a Pick Points node's
    // candidates and picks while its pick mode is on).
    static void setPointPickPainter(std::function<void(const ViewportWidget*, QPainter&)> paint);
    // Card 47B (docs/commands/tracery.md section 13): drawn over every viewport after the node handles (a tracery arc's grips).
    static void setTraceryPainter(std::function<void(const ViewportWidget*, QPainter&)> paint);
    // Card 62D (MainWindowFields.cpp): a field object's handles, drawn over every viewport.
    static void setFieldPainter(std::function<void(const ViewportWidget*, QPainter&)> paint);
    // Card 63A (core/Pattern.h): the pattern overlay (segment colours, seams, marks), and this viewport's part in the
    // pattern view: 1 the pattern view (only the 版片 layer shown and picked), 2 the 3D view beside it (all but it), 0 none.
    static void setPatternPainter(std::function<void(const ViewportWidget*, QPainter&)> paint);
    void setPatternRole(int role)
    {
        m_patternRole = role;
        update();
    }
    int patternRole() const { return m_patternRole; }
    // An object-snap marker at a world point, with its name ("End", "Mid" ...); empty name hides it.
    void setSnapMarker(const ON_3dPoint& point, const QString& name);
    // ShowObjectSnapsUnderCursor (docs/commands/panels_named.md): whether the snap's name is written beside the marker
    // (every viewport; on by default), and whether this one writes one now.
    static void setSnapNamesShown(bool on);
    static bool snapNamesShown();
    bool snapLabelShown() const;

    // World point to widget pixels. In Perspective a point behind the camera gives (NaN, NaN).
    QPointF worldToScreen(const ON_3dPoint& p) const;
    // ---- Batch 19, views_windows card (docs/commands/views_windows.md): this viewport's background bitmap (nothing: none),
    // kept in its 3dm view; the picture files it could not read at the last frame.
    void setViewBitmap(std::optional<dn::ViewBitmap> b);
    const std::optional<dn::ViewBitmap>& viewBitmap() const { return m_viewBitmap; }
    QStringList missingPictures() const { return m_pictures ? m_pictures->missing() : QStringList(); }
    // Zoom1To1Calibrate: a screen's pixels per mm as measured (0: the system's own, from the screen's reported size).
    static void setCalibratedPixelsPerMm(const QString& screen, double perMm);
    static double calibratedPixelsPerMm(const QString& screen);
    // worldToScreen as a projector for the core's picking and drawing helpers.
    dn::Projector projector() const;
    ON_3dPoint screenToCPlane(const QPointF& s) const;
    ON_3dPoint screenToViewPlane(const QPointF& s) const;  // parallel views: the point on the view plane
    // The point of the (infinite) line nearest to the mouse ray at screen point `s`.
    ON_3dPoint screenToLine(const ON_Line& line, const QPointF& s) const;
    // Whether the line points (nearly) at the viewer here (see screenToLine).
    bool endOn(const ON_Line& line, const QPointF& s) const;
    // Perspective camera: turn around the target by a mouse drag of (dx, dy) pixels.
    void orbit(double dx, double dy);
    // ---- cameras (docs/commands/camera_views.md). All of these change the view only (one step on the view history
    // each, UndoView goes back) and do nothing in a parallel view unless said.
    // The lens as a 35 mm camera's (the shorter side of the view counts as the film's 24 mm side; across in two-point
    // perspective). `dolly`: the camera moves too, so what is at the target keeps its size (DollyZoom).
    double lensLength() const { return m_lens; }
    void setLensLength(double mm, bool dolly = false);
    // The view angle across the corners of a 35 mm frame (36 x 24 mm) for a lens, and back.
    static double viewAngleForLens(double mm);
    static double lensForViewAngle(double degrees);
    // TiltView: turned about the line of sight (degrees, positive turns the picture anticlockwise).
    double roll() const { return m_roll; }
    void setRoll(double degrees);
    // Set2-PointPerspective: the camera looks level, so upright lines stay upright; the target stays in the middle.
    bool twoPointPerspective() const { return m_twoPoint; }
    void setTwoPointPerspective(bool on);
    // LockViewport: mouse turning, panning and zooming do nothing (lockRefused is sent); a lock shows in the title.
    bool locked() const { return m_locked; }
    void setLocked(bool on);
    // The Perspective camera's place and the point it looks at (a parallel view: a point in front of its middle).
    ON_3dPoint cameraLocation() const;
    ON_3dPoint targetPoint() const { return m_target; }
    // PlaceCameraAndTarget: makes this a Perspective view looking from `eye` at `target` (false when they are the same).
    // `commit`: put on the view history (not while a grip is being dragged).
    bool placeCamera(const ON_3dPoint& eye, const ON_3dPoint& target, bool commit = true);
    // PlaceTarget / MoveTargetToObjects: the camera stays, turned to look at `target`.
    bool placeTarget(const ON_3dPoint& target);
    // WalkAbout: the camera and target moved together: `ahead` along the level line of sight, `aside` to the right, `up`
    // straight up (model units); and turned about the camera itself (degrees).
    void walk(double ahead, double aside, double up);
    void lookAround(double yawDegrees, double pitchDegrees);
    // Turntable: turned about the target, round the world's z axis.
    void turnAboutTarget(double degrees);
    // SynchronizeViews / linked viewports: a parallel view's scale and the point in its middle.
    ON_3dPoint viewCentre() const;
    void setParallelFrame(double scale, const ON_3dPoint& centre);
    // Camera (the display): the Perspective camera drawn in this view, its place and target as grips to drag.
    struct CameraGlyph {
        bool shown = false;
        ON_3dPoint eye, target;
        std::array<ON_3dPoint, 4> corners;  // the view's corners at the target's distance
    };
    void setCameraGlyph(const CameraGlyph& g);
    // ---- clipping planes (docs/commands/clipping_planes.md)
    // This viewport's place in the window (0..3): its lasting id is that one of Document::viewportIds(); the clipping
    // planes on in it clip what it draws.
    void setViewportIndex(int i) { m_viewportIndex = i; }
    ON_UUID viewportId() const;
    // Whether a point is cut away here (by the clipping planes as last drawn): it is not drawn, picked or snapped to.
    bool clippedAway(const ON_3dPoint& p) const;
    // Asked when the left button goes down: true when a drag from there should move control points.
    // Whether the mouse's moves are told (cursorMoved, with an unset point) over the sky too, where its ray does not meet the
    // construction plane: while a command runs, for snaps and faces there (docs/commands/dim_linear.md, section 7).
    void setSkyMoves(std::function<bool()> test) { m_skyMoves = std::move(test); }
    void setPointDragTest(std::function<bool(ViewportWidget*, const QPointF&)> test) { m_pointDragTest = std::move(test); }
    // ---- Lasso and brush selection (docs/commands/select_lasso_brush.md). The tool the next left drag uses: 0 none (a
    // box), 1 a lasso, 2 a brush whose round tip has `brushRadius` pixels (drawn round the cursor while it is on). An
    // Option drag draws a lasso whatever the tool. strokeDragged is sent when the button comes up.
    void setStrokeTool(int tool, double brushRadius = 20);
    int strokeTool() const { return m_strokeTool; }
    // ---- Soft transform (docs/commands/soft_transform.md): its reach (a faint circle of `radius` round each picked
    // point) and the points that follow, coloured by their share (the nearer, the stronger).
    struct SoftMarks {
        double radius = 0;
        std::vector<ON_3dPoint> centres;
        std::vector<std::pair<ON_3dPoint, double>> weighted;
    };
    void setSoftMarks(SoftMarks marks);
    const SoftMarks& softMarks() const { return m_softMarks; }
    // Asked first for a wheel turn with Ctrl (or Cmd) held: true when it took the turn (Ctrl+wheel sizes the soft
    // transform's reach); `steps` is the wheel's turn in notches (positive away from the user).
    void setModifiedWheelHook(std::function<bool(ViewportWidget*, double steps, Qt::KeyboardModifiers)> hook)
    {
        m_wheelHook = std::move(hook);
    }
    // A world length at `at` in pixels on screen.
    double pixelsFor(const ON_3dPoint& at, double length) const;
    // ---- batch 14, layouts_details card (docs/commands/layouts_details.md): role 1, a page layout: its paper (white with
    // a shadow, on grey; no grid, title or axis icon) and the page's objects; role 2, one of its details: the model
    // through it (no grid, title or axis icon; a blue frame while worked in). Each draws the document in its own space
    // (Document::setDrawingSpace). Role 0: a model viewport.
    void setLayoutRole(int role, const ON_UUID& page, dn::ObjectId detail, double paperWidth = 0, double paperHeight = 0);
    int layoutRole() const { return m_layoutRole; }
    const ON_UUID& layoutPage() const { return m_layoutPage; }
    dn::ObjectId layoutDetail() const { return m_layoutDetail; }
    // ---- card grid_snap (docs/commands/grid_snap.md): this viewport's grid (spacing, thick lines, extents, snap step,
    // shown or not), drawn on its construction plane and kept with its view in the 3dm (namedView).
    const dn::GridSettings& grid() const { return m_grid; }
    void setGrid(const dn::GridSettings& g);

signals:
    void activated(ViewportWidget* self);
    void maximizeToggled(ViewportWidget* self);
    // A view command's drag is done (see setDragTool).
    void dragToolDone(ViewportWidget* self);
    void cursorMoved(ViewportWidget* self, const QPointF& screen, const ON_3dPoint& onCPlane);
    // A left click without dragging: the screen position and the point on the construction plane.
    void clicked(ViewportWidget* self, const QPointF& screen, const ON_3dPoint& onCPlane, Qt::KeyboardModifiers mods);
    // A left-button drag: crossing = dragged from right to left.
    void boxDragged(ViewportWidget* self, const QRectF& screenRect, bool crossing, Qt::KeyboardModifiers mods);
    void enterPressed();  // a right click without dragging
    // Card 77K: a Shift + right click without dragging (a right click alone stays Enter, as in Rhino): the object menu
    // (Save as Asset) for the object under the cursor.
    void objectMenuRequested(ViewportWidget* self, const QPointF& screen);
    // A left double click without dragging (sent after the second click's own `clicked`).
    void doubleClicked(ViewportWidget* self, const QPointF& screen);
    // Dragging a control point (see setPointDragTest): moved to `screen`; finished when `done`.
    void pointDragged(ViewportWidget* self, const QPointF& start, const QPointF& screen, bool done);
    // Dragging a gumball handle from `start` to `screen`. phase: 0 moving, 1 released, 2 cancelled.
    void gumballDragged(ViewportWidget* self, dn::GumballPart part, const QPointF& start, const QPointF& screen, int phase);
    // A click on a gumball handle without dragging (to type a value).
    void gumballClicked(ViewportWidget* self, dn::GumballPart part);
    // docs/commands/camera_views.md: the camera glyph's place (0) or target (1) dragged to `to` (done: let go); the view
    // drawn after it changed (linked viewports); a mouse move refused while locked; the title menu's Unlock.
    void cameraGripDragged(ViewportWidget* self, int which, const ON_3dPoint& to, bool done);
    void viewMoved(ViewportWidget* self);
    void lockRefused(ViewportWidget* self);
    void lockToggled(ViewportWidget* self, bool locked);
    void propertiesAsked(ViewportWidget* self);  // card grid_snap: Viewport Properties... in the title menu
    // A lasso (tool 1) or brush stroke (tool 2) dragged: its path on screen, and the keys held.
    void strokeDragged(ViewportWidget* self, const QPolygonF& path, int tool, Qt::KeyboardModifiers mods);
    // The stroke so far, while it is being dragged (SketchEraser shows what it sweeps).
    void strokeMoved(ViewportWidget* self, const QPolygonF& path);

public:
    // On the view's title (its name and menu): a press there is the title's (its menu; a double click maximizes the view),
    // not a brush's or a lab's that catch viewport presses (the user, 2026-11-17: with Sculpt on, a double click no longer
    // maximized the view).
    bool onTitle(const QPointF& p) const { return titleRect().contains(p.toPoint()); }
    // While capturing these give the picture's size and scale in place of the widget's (they hide QWidget's own, so
    // every drawing and mapping function of this class uses them).
    int width() const { return m_capture ? m_capture->size.width() : QOpenGLWidget::width(); }
    int height() const { return m_capture ? m_capture->size.height() : QOpenGLWidget::height(); }
    qreal devicePixelRatioF() const { return m_capture ? m_capture->scale : QOpenGLWidget::devicePixelRatioF(); }

protected:
    void initializeGL() override;
    void releaseGl();
    void showTitleMenu();
    void paintGL() override;
    // Layout roles (docs/commands/layouts_details.md, see setLayoutRole).
    int m_layoutRole = 0;
    dn::GridSettings m_grid;  // card grid_snap
    ON_UUID m_layoutPage = ON_nil_uuid;
    dn::ObjectId m_layoutDetail = 0;
    double m_paperW = 0, m_paperH = 0;
    void drawPaper();
    bool layoutWorkedIn() const;  // the page (no detail worked in) or the detail worked in

public:
    // Time spent per stage of painting since the last reset (ms): grid, mesh building, mesh drawing,
    // line building, line drawing, the rest (feedback and overlay). For --bench-orbit.
    std::array<double, 6> m_stageTimes{};
    GlShadedRenderer::DrawStats m_shadedStats;  // card 77K: the last frame's shaded draws (instanced batches)
    int m_frames = 0;

protected:
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    struct Camera {
        ON_3dPoint eye;
        ON_3dVector right, up, forward;  // unit vectors
        double focal;                    // pixels
        double shiftY = 0;               // the middle of the picture below the screen's middle (two-point perspective)
    };
    bool perspective() const { return m_view == View::Perspective; }
    Camera camera() const;
    mutable std::optional<std::array<double, 12>> m_cameraKey;  // the view the cached camera is for
    mutable Camera m_cameraCache;
    mutable int m_outlineOnlyMeshes = 0;  // card 39S: meshes drawn as their outline only for being too dense, this frame
    // Roadmap 15, item 4: the same number counts, in steps of this, the meshes whose edges are drawn in part.
    static constexpr int kThinnedMesh = 1 << 16;
    // Projects a segment, clipping it at the camera's near plane; false if nothing is visible.
    bool projectSegment(const ON_3dPoint& a, const ON_3dPoint& b, QPointF& sa, QPointF& sb) const;
    // The same, also giving the ends as clipped at the near plane (for their depth).
    bool projectSegment(const ON_3dPoint& a, const ON_3dPoint& b, QPointF& sa, QPointF& sb, ON_3dPoint& ca,
                        ON_3dPoint& cb) const;
    void drawSegment(LineBatch& lines, const ON_3dPoint& a, const ON_3dPoint& b) const;
    QPointF axisVector(int axis) const;  // screen direction of a world axis (orthographic views; icon)
    QRect titleRect() const;
    void pan(const QPointF& delta);  // move the view so the model follows the cursor by delta pixels
    void drawGrid(LineBatch& lines, LineBatch& axes) const;
    void drawObjects(LineBatch& lines) const;
    void drawObjectsRest(LineBatch& lines) const;  // control polygons and SubD nets after the objects
    void drawPolyline(LineBatch& lines, const std::vector<ON_3dPoint>& pts) const;
    void drawPoint(LineBatch& lines, const ON_3dPoint& p, const QColor& rim) const;
    // Shaded objects; `analysedOnly`: only those with curvature colours (a wireframe view shows them too).
    // `shaded`: when given, plainly shaded objects go there (drawn from the card, GlShadedRenderer) instead of `meshes`.
    void drawMeshes(MeshBatch& meshes, bool analysedOnly = false, std::vector<GlShadedRenderer::Item>* shaded = nullptr) const;  // Shaded: the document's surfaces, lit
    void drawZebra(ZebraBatch& batch, bool emap) const;   // the objects with zebra stripes on
    void drawCurvatureGraphs(LineBatch& lines) const;  // the objects with a curvature graph on, over everything
    void paintZebra();                         // draws them, in the depth pass already set up
    void updateDepthRange();                  // near and far of everything drawn, for the depth buffer
    float depthOf(const ON_3dPoint& p) const; // normalised depth, -1 near to 1 far
    void drawOverlay(QPainter& p) const;      // control points
    void drawSafeFrame(QPainter& p) const;  // render_leftovers card
    void drawOverlayRest(QPainter& p) const;  // markers, snap marker, box, axis icon, title
    void drawNodeOverlay(QPainter& p) const;  // batch 24 card M: display nodes' symbols, tags and legend
    void drawCallouts(QPainter& p) const;     // card 39I: CalloutView.cpp
    std::function<bool(ViewportWidget*, QMouseEvent*, int)> m_calloutMouse;  // card 39I
    mutable std::map<int, bool> m_calloutHidden;  // card 39I: anchors hidden, for the view and model they were worked out for
    mutable std::array<double, 11> m_calloutHiddenKey{};
    mutable qint64 m_calloutHiddenAt = 0;

    View m_view;
    QString m_title;
    int m_patternRole = 0;  // card 63A
    // A parallel view's own frame: it looks along this plane's normal, its x and y across the screen. The construction
    // plane (where points are put, the grid) starts the same but can be moved and turned apart from it.
    ON_Plane m_viewPlane;
    ON_Plane m_cplane;
    std::vector<ON_Plane> m_cplaneBack, m_cplaneForward;  // construction planes before / undone (newest last)
    void setCPlaneHere(const ON_Plane& plane, bool remember);  // this viewport only
    static std::vector<ViewportWidget*>& peers();             // every viewport made and not yet gone
    static bool s_universalCPlanes;
    bool m_active = false;
    double m_scale = 6.0;    // orthographic views: pixels per unit
    QPointF m_pan{0, 0};     // orthographic views: pixels
    // Perspective camera: looks at m_target from m_distance away, turned by yaw (about world z)
    // and pitch (above the XY plane), in degrees.
    ON_3dPoint m_target = ON_3dPoint::Origin;
    double m_distance = 180.0;
    double m_yaw = -59.0;
    double m_pitch = 33.0;
    // docs/commands/camera_views.md
    double m_lens = 50.0;
    double m_roll = 0.0;
    bool m_twoPoint = false;
    bool m_locked = false;
    CameraGlyph m_glyph;
    int m_glyphDrag = -1;  // the grip being dragged: 0 place, 1 target
    std::array<double, 10> m_lastDrawn{};  // the view as drawn last (viewMoved)
    bool refuseLocked();  // true (and lockRefused sent) when locked
    double focalFor(double w, double h) const;  // the lens in pixels for a view this size
    void drawCameraGlyph(QPainter& p) const;
    // Togglehatchscaling: pixels per model unit where a hatch lies (its middle), and whether a pattern is a solid fill.
    double pixelsPerUnitAt(const ON_Hatch& h) const;
    static bool fillsSolidPattern(const ON_HatchPattern& p);
    const dn::Document* m_doc = nullptr;
    dn::Preview m_preview;
    dn::Preview m_nodePreview;  // batch 21, nodes card
    // Card N-A (docs/commands/node_editor_gh.md): each of m_nodePreview.marks' curves together as one wire (one buffer on
    // the graphics card), made when the preview changes.
    std::vector<std::shared_ptr<const std::vector<dn::WireSamples>>> m_nodeWires;
    dn::nodes::display::DisplayOverlay m_nodeOverlay;  // batch 24 card M
    ON_3dPoint m_snapPoint = ON_3dPoint::UnsetPoint;
    QString m_snapName;

    // right button: click = Enter, drag = pan
    bool m_leftDown = false;
    bool m_boxing = false;
    bool m_pointPress = false;  // the left button went down on a control point
    bool m_pointDragging = false;
    std::function<bool(ViewportWidget*, const QPointF&)> m_pointDragTest;
    std::function<bool()> m_skyMoves;
    QPointF m_boxStart, m_boxEnd;
    // Lasso and brush (setStrokeTool).
    int m_strokeTool = 0;
    double m_brushRadius = 20;
    int m_stroking = 0;  // the tool of the stroke being dragged (0: none)
    QPolygonF m_strokePath;
    QPointF m_hoverAt{-1, -1};
    SoftMarks m_softMarks;
    std::function<bool(ViewportWidget*, double, Qt::KeyboardModifiers)> m_wheelHook;
    void drawStrokeAndSoft(QPainter& p) const;
    void drawSketchGroupBoxes(QPainter& p) const;
    bool m_middleDown = false;  // middle-button drag pans, in every view
    bool m_rightDown = false;
    bool m_rightDragged = false;
    bool m_rightShift = false;  // Shift held as the right button went down: a click is a menu, never Enter
    QPointF m_lastMouse;
    std::unique_ptr<GlLineRenderer> m_lines;
    std::unique_ptr<GlMeshRenderer> m_meshes;
    std::unique_ptr<class GlPointCloudRenderer> m_clouds;
    std::unique_ptr<GlShadedRenderer> m_shaded;  // shaded surfaces and meshes kept on the card
    std::unique_ptr<GlWireRenderer> m_wires;     // solid wires kept on the card
    std::unique_ptr<GlScreenEffects> m_effects;  // Arctic's hollows, Pen's outlines
    // World to the camera's frame: x right, y up, z away from the viewer (the screen effects' positions).
    ON_Xform viewMatrix() const;
    // While the document's objects are drawn: solid wires go here (GlWireRenderer) instead of the LineBatch.
    mutable std::vector<GlWireRenderer::Item>* m_wireOut = nullptr;
    // Card PERF-DWG: each block instance's pieces, kept while its block, its colour and linetype and the layers (shown,
    // colours, linetypes, as this view sees them) stay as they were; worked out again otherwise (not every frame).
    struct InstancePieces {
        std::weak_ptr<const ON_Geometry> geometry;
        std::uint64_t stamp = 0;
        std::vector<dn::BlockPiece> pieces;
        // Its annotations moved where it puts them, with their colours (made the first time a frame draws them).
        std::optional<std::vector<std::pair<std::shared_ptr<const ON_Geometry>, ON_Color>>> annotations;
    };
    mutable std::map<const ON_Geometry*, InstancePieces> m_instancePieces;
    mutable std::optional<std::uint64_t> m_piecesStamp;  // this frame's layers and blocks (reset each frame)
    const std::vector<dn::BlockPiece>& instancePieces(const dn::Object& o) const;
    const std::vector<std::pair<std::shared_ptr<const ON_Geometry>, ON_Color>>& instanceAnnotations(const dn::Object& o) const;
    // Card PERF-DWG: what drawObjects gave last time, reused while nothing it depends on changed (the document, the
    // selection, this view's mode and settings): curves' and instances' lines on the card kept as they were given;
    // what is drawn on the screen's terms (dashed linetypes, hatch patterns, points) drawn again each frame.
    struct KeptObject {
        std::uint64_t key = 0;   // objectKey when made
        std::uint64_t pass = 0;  // the last rebuild that met it
        bool made = false;
        bool again = false;      // drawn again each frame (not kept)
        std::vector<GlWireRenderer::Item> items;
        int outlineOnly = 0;
        // What it was before its last change (undo and redo go back and forth between the two).
        std::uint64_t previousKey = 0;
        std::vector<GlWireRenderer::Item> previousItems;
        int previousOutlineOnly = 0;
    };
    struct ObjectsFrameEntry {
        const dn::Object* object = nullptr;
        bool sel = false;
        bool again = false;
        const KeptObject* kept = nullptr;
    };
    struct ObjectsFrame {
        std::optional<std::uint64_t> key;  // objectsFrameKey
        unsigned long changes = 0;         // the document's change count
        std::vector<ObjectsFrameEntry> entries;
    };
    mutable ObjectsFrame m_objectsFrame;
    mutable std::unordered_map<dn::ObjectId, KeptObject> m_keptObjects;
    mutable std::uint64_t m_keptPass = 0;
    mutable unsigned m_screenDraws = 0;  // drawObject's drawing on the screen's terms (into the LineBatch), counted
    std::uint64_t objectsFrameKey() const;
    std::uint64_t objectKey(const dn::Object& o, bool sel) const;
    // World to clip space, the same as worldToScreen and depthOf (point clouds are drawn on the card with it); `depth`
    // false: everything at the same depth (a wireframe view, no depth test).
    ON_Xform clipMatrix(bool depth) const;
    void drawPointClouds();
    std::unique_ptr<GlZebraRenderer> m_zebra;
    DisplayMode m_mode = DisplayMode::Wireframe;
    std::optional<DisplayMode> m_shadeRestore;  // Shade: the mode to go back to
    std::set<dn::ObjectId> m_shadeIds;          // ShadeSelected
    // Whether any object is drawn with faces here though the view is a wireframe one (its own mode, ShadeSelected).
    bool objectFacesShown() const;
    // The faces of the objects with modes of their own, and their outlines (paintScene).
    void drawOwnModeFaces(std::vector<GlShadedRenderer::Item>& own, const ON_Xform& clip, const ON_3dVector& light);
    void drawModeContours(const std::vector<GlShadedRenderer::Item>& items, DisplayMode mode, const ON_Xform& clip);
    QTimer m_titleMenuTimer;
    // View history (docs/commands/view_navigation.md).
    struct ViewSnapshot {
        ViewState state;
        View view = View::Top;
        QString title;
        ON_Plane viewPlane;
        bool operator==(const ViewSnapshot& o) const;
    };
    ViewSnapshot snapshot() const;
    void restore(const ViewSnapshot& s);
    std::vector<ViewSnapshot> m_viewBack, m_viewForward;
    std::optional<ViewSnapshot> m_settled;  // the view as last put on the history
    // A named view being restored smoothly (applyNamedView): from, to, and the clock.
    QTimer m_animTimer;
    ViewSnapshot m_animFrom, m_animTo;
    qint64 m_animStart = 0;
    void animateStep();
    QTimer m_settleTimer;                   // half a second after a wheel turn or mouse drag
    View m_homeView = View::Top;
    QString m_homeTitle;
    DragTool m_tool = DragTool::None;
    bool m_toolDown = false;
    QPointF m_toolStart;
    ON_3dPoint m_gumballCenter = ON_3dPoint::UnsetPoint;
    bool m_gumballExtrudable = true;
    bool m_controlClick = false;  // a Control-click (sent by macOS as a right click) being handled as a left one
    ON_Plane m_gumballAxes = ON_Plane::UnsetPlane;
    unsigned m_gumballHandles = 7;  // dn::GumballAllHandles
    bool m_subdVertexMarks = false;
    dn::GumballPart m_gumballHover = dn::GumballPart::None;
    dn::GumballPart m_gumballPart = dn::GumballPart::None;  // pressed
    QPointF m_gumballPress;
    bool m_gumballMoved = false;
    LiveDrag m_live;
    std::set<dn::ObjectId> m_liveIds;
    dn::GumballShape gumballShapeAt(const ON_3dPoint& center, const ON_Plane& axes) const;
    // Draws one object's lines (and its point), moved by `xf` when given.
    void drawObject(LineBatch& lines, const dn::Object& o, bool selected, const ON_Xform* xf) const;
    void drawGumball(QPainter& p) const;
    void drawSketchCue(QPainter& p) const;  // Sketch drawing's inference cue (docs/commands/sketch_draw_infer.md)
    std::optional<ViewState> m_sketchPerspective;  // the perspective I left for an axonometric view
    void drawArrows(QPainter& p) const;  // direction arrows and start dots (Dir, ShowDir)  // a single click on the title opens the display menu after this
    void drawDimensions(QPainter& p) const;  // dimensions' arrows and numbers, text and leaders' words
    void drawDots(QPainter& p) const;  // dots: labels a fixed size on the screen
    void drawHatchFills(MeshBatch& fills) const;  // solid hatches' regions
    static QFont annotationFont(const QFont& base);  // the font text, leaders and dimension numbers are drawn in
    bool m_doubleClick = false;  // the button is down for a double click's second press

public:
    // Installs the drawing font's measures for text boxes (dn::setTextMetrics); the window calls it once.
    static void installTextMetrics(const QFont& base);
    // Texts', leaders' and dimensions' words and arrows painted with `p` (the page objects' overlay, docs/commands/layouts_details.md).
    void paintAnnotations(QPainter& p) const { drawDimensions(p); }
    // How this viewport sees the model, for Make2D (its title as the name).
    dn::Make2DView make2DView() const;

private:
    // A capture in progress (see capture()).
    struct CaptureState {
        QSize size;
        qreal scale = 1;
        double focalHeight = 0;  // Perspective: the height the lens is worked out for (the screen view's, enlarged)
        double focalWidth = 0;   // and the width
        bool grid = false, axes = false;
        QColor background;
    };
    std::optional<CaptureState> m_capture;
    bool m_hideSelection = false;  // a capture without the selection's highlight (AI render)
    bool m_whiteModel = false;     // a capture as a white model (CaptureOptions::whiteModel)
    std::optional<QColor> m_smoothJoins;  // card 39G2: a capture in Technical with the smooth joins drawn, in this colour
    bool shownSelected(dn::ObjectId id) const { return !m_hideSelection && m_doc && m_doc->isSelected(id); }
    void paintScene();  // everything paintGL draws, into whatever framebuffer is bound
    mutable float m_depthBias = 0.f;
    LineHide m_lineHide;  // card 77M: this frame's faces hide its lines (the ink modes)
    bool m_lineLift = false;  // lines on objects drawn a hair nearer (see depthOf)  // pulls lines towards the viewer (selected ones)
    bool m_depth = false;            // this frame tests depth (Shaded)
    double m_near = 1, m_far = 1000;  // view depth range of this frame
    std::unique_ptr<GlImageOverlay> m_overlay;
    // ---- Batch 19, views_windows card (docs/commands/views_windows.md): Picture objects and the background bitmap.
    std::unique_ptr<GlPictureRenderer> m_pictures;
    std::optional<dn::ViewBitmap> m_viewBitmap;
    QSize m_viewBitmapSize;  // the picture's pixels (a bitmap fitted to the screen keeps its proportions)
    void drawViewBitmap();
    void drawPictures(const ON_Xform& clip);
    // Clipping planes (docs/commands/clipping_planes.md): the planes on here this frame, and whether the lines drawn
    // now are cut by them (the objects' lines, not the grid, a command's preview or a clipping plane's own).
    int m_viewportIndex = -1;
    std::vector<ON_PlaneEquation> m_clipPlanes;
    mutable bool m_clipOn = false;
    bool clipLine(ON_3dPoint& a, ON_3dPoint& b) const;  // false when cut away whole
    bool clipObject(const dn::Object& o) const;         // an annotation drawn over the picture: cut away at its middle
    // Clipping sections (docs/commands/clipping_sections.md): the planes showing sections here this frame, their caps
    // (solid or a background under a hatch) and their thick outlines and hatch lines.
    std::vector<dn::ActiveSection> m_sections;
    void drawSectionFills(MeshBatch& fills) const;
    void drawSectionLines(LineBatch& lines) const;
};
