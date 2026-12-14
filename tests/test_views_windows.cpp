// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, views_windows card (docs/commands/views_windows.md, section 5): the model's side. Rows 1-6, 9, 10 and 12;
// the panels (rows 7, 8, 11) are in tests/panel/test_views_windows_panels.cpp.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/DocSettings.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/ViewImages.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }

std::string scratch(const char* name)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_views_windows";
    std::filesystem::create_directories(dir);
    return (dir / name).string();
}

// A runner whose viewport keeps one background bitmap and shows points as a fixed camera would.
struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::optional<dn::ViewBitmap> bitmap;
    bool perspective = false;
    int imageW = 200, imageH = 100;
    Run()
    {
        run.setViewBitmapHooks([this] { return bitmap; },
                               [this](const std::optional<dn::ViewBitmap>& b) {
                                   bitmap = b;
                                   return true;
                               },
                               [](const ON_3dPoint& p) { return std::optional<ON_2dPoint>(ON_2dPoint(p.x, p.y)); });
        run.setColourImageReader([this](const std::string& path) -> std::optional<dn::RgbaImage> {
            if (path.find("missing") != std::string::npos) return std::nullopt;
            dn::RgbaImage img;
            img.width = imageW;
            img.height = imageH;
            return img;
        });
        run.setCameraInfo([this] {
            dn::CommandContext::CameraInfo c;
            c.perspective = perspective;
            c.eye = P(0, -10, 5);
            c.target = P(0, 0, 0);
            return std::optional<dn::CommandContext::CameraInfo>(c);
        });
    }
    void type(const std::string& t) { run.input(dn::Input::typed(t)); }
    void pick(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
};
}  // namespace

TEST(views_windows_1_background_bitmap_place_and_save)
{
    Run r;
    r.run.start("BackgroundBitmap", "Place plan.png");
    CHECK(r.run.active());
    r.pick(P(0, 0));
    r.pick(P(100, 7));  // the height follows the picture's proportions (200 x 100)
    CHECK(!r.run.active());
    CHECK(r.bitmap && !r.bitmap->screen && r.bitmap->path == "plan.png");
    CHECK(r.bitmap && near(r.bitmap->width, 100) && near(r.bitmap->height, 50));
    CHECK(r.bitmap && near(r.bitmap->plane.origin, P(0, 0)));
    // Picked the other way round: the lower left corner is still the lower left.
    r.run.start("BackgroundBitmap", "Place plan.png");
    r.pick(P(100, 50));
    r.pick(P(0, 0));
    CHECK(r.bitmap && near(r.bitmap->plane.origin, P(0, 0)) && near(r.bitmap->height, 50));
    // Grayscale, Hide, Show.
    r.run.start("BackgroundBitmap", "Grayscale");
    r.run.input(dn::Input::enter());
    CHECK(r.bitmap && r.bitmap->gray);
    r.run.start("BackgroundBitmap", "Hide");
    CHECK(r.bitmap && r.bitmap->hidden);
    r.run.start("BackgroundBitmap", "Show");
    CHECK(r.bitmap && !r.bitmap->hidden);
    // Kept in the 3dm as the view's trace image, read back.
    ON_3dmView view;
    view.m_vp = ON_Viewport::DefaultTopViewYUp;
    dn::putViewBitmap(&*r.bitmap, view);
    const auto back = dn::viewBitmapOf(view);
    CHECK(back && back->path == "plan.png" && near(back->width, 100) && back->gray && !back->screen);
    std::vector<ON_3dmView> views(r.doc.viewportIds().size());
    if (!views.empty()) {
        views[0] = view;
        r.doc.setViewportViews(views);
        const std::string path = scratch("bitmap.3dm");
        CHECK(dn::write3dm(r.doc, path));
        dn::Document again;
        CHECK(dn::read3dm(again, path));
        CHECK(!again.viewportViews().empty() && dn::viewBitmapOf(again.viewportViews()[0]) &&
              dn::viewBitmapOf(again.viewportViews()[0])->path == "plan.png");
    }
    // Remove: gone.
    r.run.start("BackgroundBitmap", "Remove");
    CHECK(!r.bitmap);
    // A perspective viewport: the picture fills it, fixed to the screen.
    r.perspective = true;
    r.run.start("BackgroundBitmap", "Place photo.jpg");
    CHECK(!r.run.active() && r.bitmap && r.bitmap->screen);
    dn::putViewBitmap(&*r.bitmap, view);
    CHECK(dn::viewBitmapOf(view) && dn::viewBitmapOf(view)->screen && view.m_trace_image.m_image_file_reference.FullPath().IsEmpty());
    // A picture that cannot be read.
    r.run.start("BackgroundBitmap", "Place missing.png");
    CHECK(!r.run.active());
}

TEST(views_windows_2_background_bitmap_align)
{
    dn::ViewBitmap b;
    b.path = "a.png";
    b.width = 200;
    b.height = 100;
    CHECK(dn::alignViewBitmap(b, P(0, 0), P(100, 0), P(10, 10), P(10, 110)));
    CHECK(near(b.plane.origin, P(10, 10)));
    CHECK(near(ON_3dPoint(b.plane.xaxis), P(0, 1)) && near(ON_3dPoint(b.plane.yaxis), P(-1, 0)));
    CHECK(near(b.width, 200) && near(b.height, 100));
    const auto c = dn::rectangleCorners(b.plane, b.width, b.height);
    CHECK(near(c[1], P(10, 210)));
    // Scaled too: the base point moved off the corner.
    dn::ViewBitmap s;
    s.width = 10;
    s.height = 10;
    CHECK(dn::alignViewBitmap(s, P(5, 5), P(6, 5), P(0, 0), P(2, 0)));
    CHECK(near(s.width, 20) && near(s.plane.origin, P(-10, -10)));
    CHECK(!dn::alignViewBitmap(s, P(1, 1), P(1, 1), P(0, 0), P(1, 0)));
    // Through the command: two points on the bitmap, two in the model.
    Run r;
    r.bitmap = dn::ViewBitmap{};
    r.bitmap->path = "a.png", r.bitmap->width = 200, r.bitmap->height = 100;
    r.run.start("BackgroundBitmap", "Align");
    for (const ON_3dPoint& p : {P(0, 0), P(100, 0), P(10, 10), P(10, 110)}) r.pick(p);
    CHECK(!r.run.active() && r.bitmap && near(r.bitmap->plane.origin, P(10, 10)));
    // Fitting into a viewport.
    const auto f = dn::fittedRect(200, 100, 400, 400);
    CHECK(near(f[0], 0) && near(f[1], 100) && near(f[2], 400) && near(f[3], 200));
}

TEST(views_windows_3_picture)
{
    Run r;
    r.imageW = 400, r.imageH = 300;
    const size_t before = r.doc.objects().size();
    r.run.start("Picture", "/tmp/photo 1.png");
    r.pick(P(0, 0));
    r.pick(P(40, 99));
    CHECK(!r.run.active() && r.doc.objects().size() == before + 1);
    const dn::Object& o = r.doc.objects().back();
    CHECK(dn::picturePath(*o.geometry) == "/tmp/photo 1.png");
    std::array<ON_3dPoint, 4> c;
    CHECK(dn::pictureCorners(*o.geometry, c));
    CHECK(near(c[0], P(0, 0)) && near(c[1], P(40, 0)) && near(c[2], P(40, 30)) && near(c[3], P(0, 30)));
    CHECK(ON_Brep::Cast(o.geometry.get()) != nullptr);
    // Moved: the corners go along.
    std::unique_ptr<ON_Geometry> moved(o.geometry->Duplicate());
    moved->Transform(ON_Xform::TranslationTransformation(5, 0, 0));
    CHECK(dn::pictureCorners(*moved, c) && near(c[0], P(5, 0)));
    // The file keeps it.
    const std::string path = scratch("picture.3dm");
    CHECK(dn::write3dm(r.doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    bool found = false;
    for (const dn::Object& x : again.objects()) found = found || dn::picturePath(*x.geometry) == "/tmp/photo 1.png";
    CHECK(found);
    // Undo: gone in one step.
    CHECK(r.doc.undo());
    CHECK(r.doc.objects().size() == before);
    // KeepAspect=No: the corners as picked.
    r.run.start("Picture", "a.png");
    r.type("KeepAspect=No");
    r.pick(P(0, 0));
    r.pick(P(10, 50));
    CHECK(dn::pictureCorners(*r.doc.objects().back().geometry, c) && near(c[2], P(10, 50)));
    // Not a picture.
    ON_LineCurve line(P(0, 0), P(1, 0));
    CHECK(dn::picturePath(line).empty() && !dn::pictureCorners(line, c));
}

TEST(views_windows_4_perspective_match)
{
    // A known camera sees six points; from a camera well off, the match finds it again.
    dn::MatchCamera truth = dn::matchCameraLooking(P(30, -40, 12), P(2, 3, 1), 35, 4);
    const double w = 1200, h = 800;
    std::vector<dn::MatchPair> pairs;
    for (const ON_3dPoint& p : {P(0, 0), P(10, 0), P(10, 8), P(0, 8), P(0, 0, 6), P(10, 8, 6)}) pairs.push_back({p, dn::projectMatch(truth, p, w, h)});
    const dn::MatchCamera start = dn::matchCameraLooking(P(20, -30, 20), P(5, 4, 0), 50, 0);
    double rms = 1;
    const auto found = dn::matchPerspective(pairs, w, h, start, &rms);
    CHECK(found.has_value());
    if (found) {
        CHECK(near(found->eye, truth.eye, 1e-3));
        CHECK(near(found->lens, 35, 1e-3) && near(found->roll, 4, 1e-3));
        CHECK(rms < 0.01);
    }
    // Four points on the ground (a rectangle) are enough.
    std::vector<dn::MatchPair> four(pairs.begin(), pairs.begin() + 4);
    const auto ground = dn::matchPerspective(four, w, h, start, &rms);
    CHECK(ground.has_value() && rms < 0.05);
    // Three are not.
    four.pop_back();
    CHECK(!dn::matchPerspective(four, w, h, start));
    // A point behind the camera is not seen.
    bool front = true;
    dn::projectMatch(truth, P(60, -80, 24), w, h, &front);
    CHECK(!front);
}

TEST(views_windows_5_earth_anchor_point)
{
    Run r;
    r.run.start("EarthAnchorPoint", "Latitude=31.2 Longitude=121.5 Elevation=4");
    r.pick(P(10, 20, 0));
    r.run.input(dn::Input::enter());
    CHECK(!r.run.active());
    const dn::EarthLocation& loc = r.doc.settings().extras.location;
    CHECK(loc.set && near(loc.latitude, 31.2) && near(loc.longitude, 121.5) && near(loc.elevation, 4) && near(loc.modelPoint, P(10, 20)));
    const std::string path = scratch("earth.3dm");
    CHECK(dn::write3dm(r.doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    const dn::EarthLocation& back = again.settings().extras.location;
    CHECK(back.set && near(back.latitude, 31.2, 1e-9) && near(back.longitude, 121.5, 1e-9) && near(back.modelPoint, P(10, 20)));
    // Out of range: refused, the old value kept.
    r.run.start("EarthAnchorPoint", "");
    r.type("Latitude=95");
    r.run.input(dn::Input::enter());
    CHECK(near(r.doc.settings().extras.location.latitude, 31.2));
    // Asked for alone; one undo step takes it back.
    r.run.start("EarthAnchorPoint", "");
    r.type("Longitude");
    r.type("100");
    r.run.input(dn::Input::enter());
    CHECK(near(r.doc.settings().extras.location.longitude, 100));
    CHECK(r.doc.undo() && near(r.doc.settings().extras.location.longitude, 121.5));
    // Clear.
    r.run.start("EarthAnchorPoint", "");
    r.type("Clear");
    CHECK(!r.doc.settings().extras.location.set);
}

TEST(views_windows_6_calibrate)
{
    CHECK(near(dn::calibratedPixelsPerMm(4, 100, 90), 4 * 100.0 / 90));
    CHECK(dn::calibratedPixelsPerMm(4, 100, 0) == 0 && dn::calibratedPixelsPerMm(0, 100, 90) == 0);
}

TEST(views_windows_9_box_edit)
{
    dn::Document d;
    ON_BoundingBox bb(P(0, 0, 0), P(10, 10, 10));
    ON_3dPoint corners[8];
    bb.GetCorners(corners);
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    const dn::ObjectId id = d.add(*box);
    const ON_BoundingBox b = dn::selectionBox(d, {id});
    CHECK(near(b.Diagonal().x, 10) && near(b.Center(), P(5, 5, 5)));
    const ON_Xform xf = dn::boxEditTransform(b, b.Center(), ON_3dVector(20, 10, 10));
    CHECK(dn::applyBoxEdit(d, {id}, xf) == 1);
    const ON_BoundingBox after = dn::selectionBox(d, {id});
    CHECK(near(after.Diagonal().x, 20) && near(after.Diagonal().y, 10) && near(after.Center(), P(5, 5, 5)));
    CHECK(d.undoName() == "BoxEdit");
    CHECK(d.undo() && near(dn::selectionBox(d, {id}).Diagonal().x, 10));
    // A circle stretched unevenly becomes an ellipse (as NURBS); a flat object keeps its zero size.
    ON_ArcCurve circle(ON_Circle(P(0, 0), 5));
    const dn::ObjectId cid = d.add(circle);
    const ON_BoundingBox cb = dn::selectionBox(d, {cid});
    CHECK(dn::applyBoxEdit(d, {cid}, dn::boxEditTransform(cb, P(1, 2, 3), ON_3dVector(20, 10, 7))) == 1);
    const ON_BoundingBox ca = dn::selectionBox(d, {cid});
    CHECK(near(ca.Diagonal().x, 20, 1e-6) && near(ca.Diagonal().z, 0) && near(ca.Center(), P(1, 2, 3), 1e-6));
    // Nothing to do: no step.
    const size_t n = d.undoCount();
    CHECK(dn::applyBoxEdit(d, {cid}, ON_Xform::IdentityTransformation) == 0 && d.undoCount() == n);
}

TEST(views_windows_10_mesh_repair_report)
{
    // A closed cube: clean.
    ON_Mesh cube;
    const ON_3dPoint v[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
    for (const auto& p : v) cube.SetVertex(cube.VertexCount(), p);
    const int quads[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& q : quads) cube.SetQuad(cube.FaceCount(), q[0], q[1], q[2], q[3]);
    dn::MeshRepairReport r = dn::meshRepairReport(cube);
    CHECK(r.valid && r.clean() && r.closed && r.pieces == 1 && r.faces == 6);
    CHECK(dn::repairSteps(r).empty());
    // One face off (a hole) and one turned over.
    ON_Mesh open = cube;
    open.DeleteComponent(ON_COMPONENT_INDEX(ON_COMPONENT_INDEX::mesh_face, 1));
    open.m_F[0].Flip();
    r = dn::meshRepairReport(open);
    CHECK(r.nakedEdges == 4 && !r.normalsAgree && !r.closed);
    auto steps = dn::repairSteps(r);
    bool fill = false, unify = false;
    for (const auto& s : steps) fill = fill || s.command == "FillMeshHoles", unify = unify || s.command == "UnifyMeshNormals";
    CHECK(fill && unify);
    // A duplicate face, a degenerate one, a second piece.
    ON_Mesh more = cube;
    more.SetQuad(more.FaceCount(), 0, 1, 2, 3);
    more.SetTriangle(more.FaceCount(), 0, 0, 1);
    const int a = more.VertexCount();
    more.SetVertex(a, P(5, 5, 5)), more.SetVertex(a + 1, P(6, 5, 5)), more.SetVertex(a + 2, P(5, 6, 5));
    more.SetTriangle(more.FaceCount(), a, a + 1, a + 2);
    r = dn::meshRepairReport(more);
    CHECK(r.duplicateFaces == 1 && r.degenerateFaces == 1 && r.pieces == 2 && r.nonManifoldEdges > 0);
    steps = dn::repairSteps(r);
    bool split = false, extract = false;
    // Batch 33C: non-manifold edges are mended by ShrinkWrap (ExtractMeshEdges only shows where they are).
    for (const auto& s : steps) split = split || s.command == "SplitDisjointMesh", extract = extract || s.command == "ShrinkWrap";
    CHECK(split && extract);
}

TEST(views_windows_12_export_bitmaps)
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(scratch("x")).parent_path() / "export";
    fs::remove_all(dir);
    const std::string a = scratch("one.png"), b = scratch("two.jpg");
    std::ofstream(a) << "a";
    std::ofstream(b) << "b";
    dn::Document d;
    std::unique_ptr<ON_Brep> pic(dn::newPictureSurface(ON_xy_plane, 4, 3, a));
    d.add(*pic);
    d.add(*pic);  // the same picture twice: listed once
    dn::ViewBitmap vb;
    vb.path = b;
    vb.screen = true;
    const auto files = dn::documentBitmaps(d, {vb});
    CHECK(files.size() == 2);
    std::string why;
    CHECK(dn::exportBitmaps(files, dir.string(), &why) == 2 && why.empty());
    CHECK(fs::exists(dir / "one.png") && fs::exists(dir / "two.jpg"));
    // Again: not overwritten, numbered.
    CHECK(dn::exportBitmaps(files, dir.string()) == 2);
    CHECK(fs::exists(dir / "one (2).png") && fs::exists(dir / "two (2).jpg"));
    // A missing one is said.
    CHECK(dn::exportBitmaps({scratch("gone.png")}, dir.string(), &why) == 0 && !why.empty());
}

TEST(views_windows_8_help_cards)
{
    const std::string text = "# 功能卡：折板壳（FoldedShell）\n\n> 状态：已完成\n> 内部 ID：`surface.folded_shell`\n> 命令：`FoldedShell`、`Convert, Curve to arcs`\n\nbody\n";
    const dn::HelpCard c = dn::helpCardOf("folded_shell.md", text);
    CHECK(c.title == "折板壳（FoldedShell）");
    CHECK(c.commands.size() == 2 && c.commands[0] == "FoldedShell" && c.commands[1] == "Convert");
    CHECK(c.ids.size() == 1 && c.ids[0] == "surface.folded_shell");
    const dn::HelpCard big = dn::helpCardOf("many.md", "# 功能卡：很多\n> 命令：`FoldedShell`、`Box`、`Sphere`、`Cone`\n");
    const std::vector<dn::HelpCard> cards{big, c};
    CHECK(dn::cardForCommand(cards, "foldedshell") == &cards[1]);  // the card most about it
    CHECK(dn::cardForCommand(cards, "surface.folded_shell") == &cards[1]);
    CHECK(dn::cardForCommand(cards, "Box") == &cards[0]);
    CHECK(dn::cardForCommand(cards, "Nope") == nullptr);
    // By a name its id was made from: a card listing only ids.
    const std::vector<dn::HelpCard> idOnly{dn::helpCardOf("a.md", "# 功能卡：标注\n> 内部 ID：`drafting.edit_annotation_styles`\n")};
    CHECK(dn::cardForCommand(idOnly, "EditAnnotationStyles") == &idOnly[0]);
    CHECK(dn::searchCards(cards, "sphere").size() == 1 && dn::searchCards(cards, "").size() == 2);
    // Every card of ours has a title and names its commands (the source's own docs/commands/).
    namespace fs = std::filesystem;
    int read = 0, withCommands = 0;
    for (const auto& e : fs::directory_iterator(fs::path(DNURBS_SOURCE_DIR) / "docs" / "commands")) {
        if (e.path().extension() != ".md") continue;
        std::ifstream in(e.path());
        const std::string t((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const dn::HelpCard h = dn::helpCardOf(e.path().filename().string(), t);
        ++read;
        if (!h.commands.empty() || !h.ids.empty()) ++withCommands;
    }
    CHECK(read > 200 && withCommands > read / 2);
    std::ifstream in(fs::path(DNURBS_SOURCE_DIR) / "docs" / "commands" / "views_windows.md");
    const std::string t((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const dn::HelpCard ours = dn::helpCardOf("views_windows.md", t);
    CHECK(ours.commands.size() == 20 && ours.ids.size() == 20);
}
