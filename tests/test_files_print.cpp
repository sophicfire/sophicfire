// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Files and printing (docs/commands/files_print.md, section 5): Duplicate, Rename, MoveTo, SaveAsTemplate with New
// Using Template, ExportWithOrigin, Print to a vector PDF (a page, a viewport in black, a shaded view) and PrintDisplay's
// widths. The windows' side (titles, the print window) is checked in the running program (card section 6).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FileOps.h"
#include "core/Layouts.h"
#include "core/Print.h"
#include "testing.h"

namespace {
namespace fs = std::filesystem;

fs::path scratch(const char* sub)
{
    const fs::path dir = fs::temp_directory_path() / "dnurbs_files_print" / sub;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

ON_Brep* box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                       ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return ON_BrepBox(c);
}

std::string readAll(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

ON_BoundingBox boxOf(const dn::Document& doc)
{
    ON_BoundingBox b;
    for (const dn::Object& o : doc.objects()) o.geometry->GetBoundingBox(b, true);
    return b;
}

// A parallel view looking along `dir`, showing +-half round `target`.
ON_Viewport parallelView(const ON_3dPoint& target, ON_3dVector dir, ON_3dVector up, double half)
{
    ON_Viewport vp;
    vp.SetProjection(ON::view_projection::parallel_view);
    dir.Unitize();
    vp.SetCameraLocation(target - 500 * dir);
    vp.SetCameraDirection(dir);
    vp.SetCameraUp(up);
    vp.SetFrustum(-half, half, -half, half, 1, 2000);
    vp.SetTargetPoint(target);
    return vp;
}

// Distance from p to the nearest point of the sheet's lines.
double nearestLine(const dn::PrintSheet& s, const ON_2dPoint& p)
{
    double d = 1e300;
    for (const auto& path : s.paths)
        for (size_t i = 1; i < path.points.size(); ++i) {
            const ON_2dPoint a = path.points[i - 1], b = path.points[i];
            const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
            double t = len2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0;
            t = std::clamp(t, 0.0, 1.0);
            d = std::min(d, std::hypot(a.x + t * dx - p.x, a.y + t * dy - p.y));
        }
    return d;
}
}  // namespace

// ---- row 1: Duplicate: the same content in a new document; the original untouched.
TEST(files_print_row1_duplicate_copies_everything)
{
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Centimeters);
    std::unique_ptr<ON_Brep> b(box(0, 0, 0, 10, 20, 30));
    doc.add(*b);
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(5, 5, 0)));
    dn::Page page;
    page.name = "Sheet";
    page.width = 420, page.height = 297;
    dn::addPage(doc, page);
    const size_t before = doc.objects().size();
    dn::Document copy;
    std::string error;
    CHECK(dn::copyDocument(doc, copy, &error));
    CHECK(copy.objects().size() == before);
    CHECK(copy.units() == ON::LengthUnitSystem::Centimeters);
    CHECK(copy.pages().size() == 1 && copy.pages()[0].name == "Sheet");
    CHECK(near(boxOf(copy).m_max.z, 30));
    CHECK(doc.objects().size() == before);  // the original as it was
    CHECK(copy.canUndo() == false);         // a new window's undo is empty
}

// ---- row 2: Rename to b.3dm: the file renamed on the disk; saving again writes the new name.
TEST(files_print_row2_rename)
{
    const fs::path dir = scratch("rename");
    dn::Document doc;
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    const std::string a = (dir / "a.3dm").string();
    CHECK(dn::write3dm(doc, a));
    std::string to, error;
    CHECK(dn::renameModelFile(a, "b.3dm", to, &error));
    CHECK(!fs::exists(dir / "a.3dm") && fs::exists(dir / "b.3dm"));
    CHECK(fs::path(to).filename() == "b.3dm");
    // Saving continues into the new name.
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 1, 0)));
    CHECK(dn::write3dm(doc, to));
    dn::Document back;
    CHECK(dn::read3dm(back, to) && back.objects().size() == 2);
    // No extension given: .3dm added; a name taken, a slash: refused.
    CHECK(dn::renameModelFile(to, "c", to, &error) && fs::exists(dir / "c.3dm"));
    CHECK(dn::write3dm(doc, (dir / "d.3dm").string()));
    std::string unused;
    CHECK(!dn::renameModelFile(to, "d.3dm", unused, &error));
    CHECK(!dn::renameModelFile(to, "x/y", unused, &error));
    CHECK(!dn::renameModelFile(to, "  ", unused, &error));
    CHECK(fs::exists(dir / "c.3dm"));
}

// ---- row 3: MoveTo another folder: moved there, gone from where it was.
TEST(files_print_row3_move_to)
{
    const fs::path dir = scratch("move");
    fs::create_directories(dir / "other");
    dn::Document doc;
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    const std::string a = (dir / "a.3dm").string();
    CHECK(dn::write3dm(doc, a));
    std::string to, error;
    CHECK(dn::moveModelFile(a, (dir / "other").string(), to, &error));
    CHECK(!fs::exists(dir / "a.3dm") && fs::exists(dir / "other" / "a.3dm"));
    CHECK(fs::path(to) == dir / "other" / "a.3dm");
    // A folder that is not there, or one with a file of that name: refused, nothing moved.
    std::string unused;
    CHECK(!dn::moveModelFile(to, (dir / "nowhere").string(), unused, &error));
    CHECK(dn::write3dm(doc, (dir / "a.3dm").string()));
    CHECK(!dn::moveModelFile((dir / "a.3dm").string(), (dir / "other").string(), unused, &error));
    CHECK(fs::exists(dir / "a.3dm"));
}

// ---- row 4: SaveAsTemplate, then New Using Template: listed; the new model has its units, layers and pages.
TEST(files_print_row4_template)
{
    const fs::path dir = scratch("templates");
    dn::setModelTemplateFolder((dir / "Templates").string());
    CHECK(dn::modelTemplates().empty());
    dn::Document doc;
    doc.setUnits(ON::LengthUnitSystem::Meters);
    dn::Layer walls;
    walls.name = "Walls";
    walls.color = ON_Color(200, 0, 0);
    walls.printWidth = 0.35;
    std::vector<dn::Layer> layers = doc.layers();
    layers.push_back(walls);
    doc.reset(layers, 0);
    dn::Page page;
    page.name = "A3 sheet";
    page.width = 420, page.height = 297;
    dn::addPage(doc, page);
    std::string path, error;
    CHECK(dn::saveAsTemplate(doc, "Architecture", &path, &error));
    CHECK(fs::exists(path));
    const auto list = dn::modelTemplates();
    CHECK(list.size() == 1 && list[0] == "Architecture");
    dn::Document fresh;
    CHECK(dn::newFromTemplate(fresh, "Architecture", &error));
    CHECK(fresh.units() == ON::LengthUnitSystem::Meters);
    bool hasWalls = false;
    for (const dn::Layer& l : fresh.layers())
        if (l.name == "Walls") hasWalls = near(l.printWidth, 0.35) && l.color == ON_Color(200, 0, 0);
    CHECK(hasWalls);
    CHECK(fresh.pages().size() == 1 && fresh.pages()[0].name == "A3 sheet" && near(fresh.pages()[0].width, 420));
    CHECK(!dn::newFromTemplate(fresh, "Nothing", &error));
    CHECK(!dn::saveAsTemplate(doc, "a/b", nullptr, &error));
    dn::setModelTemplateFolder(std::string());
}

// ---- row 5: ExportWithOrigin: a box at (100, 50, 0) with the base point there lands at the origin; the model's box
// stays.
TEST(files_print_row5_export_with_origin)
{
    const fs::path dir = scratch("export_origin");
    dn::Document doc;
    std::unique_ptr<ON_Brep> b(box(100, 50, 0, 110, 60, 10));
    const dn::ObjectId id = doc.add(*b);
    std::string report;
    const std::string file = (dir / "box.3dm").string();
    CHECK(dn::exportWithOrigin(doc, {id}, ON_3dPoint(100, 50, 0), file, report));
    dn::Document back;
    CHECK(dn::read3dm(back, file) && back.objects().size() == 1);
    const ON_BoundingBox e = boxOf(back);
    CHECK(near(e.m_min.x, 0) && near(e.m_min.y, 0) && near(e.m_min.z, 0) && near(e.m_max.x, 10));
    const ON_BoundingBox m = boxOf(doc);  // the model's box did not move
    CHECK(near(m.m_min.x, 100) && near(m.m_min.y, 50));
    CHECK(!doc.canUndo() || doc.objects().size() == 1);
    // STL too (the existing export formats), and a format it does not write refused.
    CHECK(dn::exportWithOrigin(doc, {id}, ON_3dPoint(100, 50, 0), (dir / "box.stl").string(), report));
    CHECK(fs::file_size(dir / "box.stl") > 84);
    CHECK(!dn::exportWithOrigin(doc, {id}, ON_3dPoint(100, 50, 0), (dir / "box.dwg").string(), report));
}

// Print widths and colours: the object's, else its layer's, else 0.18 mm; never under 0.1; below 0 not printed.
TEST(files_print_pens)
{
    dn::Document doc;
    std::vector<dn::Layer> layers = doc.layers();
    layers[0].color = ON_Color(0, 0, 255);
    layers[0].printColor = ON_Color(0, 128, 0);
    doc.reset(layers, 0);
    const dn::ObjectId id = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    const dn::Object* o = doc.find(id);
    CHECK(near(dn::printPen(doc, *o).width, dn::kDefaultPrintWidth));
    CHECK(dn::printPen(doc, *o).color == ON_Color(0, 128, 0));
    CHECK(dn::printPen(doc, *o, dn::PrintColors::Display).color == ON_Color(0, 0, 255));
    CHECK(dn::printPen(doc, *o, dn::PrintColors::Black).color == ON_Color::Black);
    CHECK(doc.setObjectPrintWidth(id, 0.05));
    CHECK(near(dn::printPen(doc, *doc.find(id)).width, dn::kThinnestPrintWidth));
    doc.setObjectPrintWidth(id, 0.5);
    doc.setObjectPrintColor(id, ON_Color(255, 0, 0));
    CHECK(near(dn::printPen(doc, *doc.find(id)).width, 0.5) && dn::printPen(doc, *doc.find(id)).color == ON_Color(255, 0, 0));
    doc.beginUndo("PrintWidth");
    doc.setObjectPrintWidth(id, -1);
    doc.endUndo();
    CHECK(!dn::printPen(doc, *doc.find(id)).print);
    doc.undo();
    CHECK(near(doc.find(id)->printWidth, 0.5));
    // Kept in the file as Rhino keeps them (plot weight and colour).
    const fs::path dir = scratch("pens");
    CHECK(dn::write3dm(doc, (dir / "p.3dm").string()));
    dn::Document back;
    CHECK(dn::read3dm(back, (dir / "p.3dm").string()));
    CHECK(near(back.objects()[0].printWidth, 0.5) && back.objects()[0].printColor == ON_Color(255, 0, 0));
    CHECK(back.layers()[0].printColor == ON_Color(0, 128, 0));
}

// ---- row 6: an A3 page printed to PDF: one A3 page, the lines as vector paths, 1:1 (and its detail's scale) right.
TEST(files_print_row6_a3_page_pdf)
{
    dn::Document doc;
    // The model: a 500 mm line along x.
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(500, 0, 0)));
    dn::Page page;
    page.name = "A3";
    page.width = 420, page.height = 297;
    const ON_UUID pid = dn::addPage(doc, page);
    doc.setCurrentPage(pid);
    // On the page: a 100 mm line from (20, 20); a Top detail at 1:10 from (50, 50) to (250, 150).
    doc.add(ON_LineCurve(ON_3dPoint(20, 20, 0), ON_3dPoint(120, 20, 0)));
    ON_BoundingBox frame(ON_3dPoint(0, -10, 0), ON_3dPoint(500, 10, 0));
    const dn::ObjectId det = doc.add(dn::makeDetail(ON_2dPoint(50, 50), ON_2dPoint(250, 150), "Top", frame, doc.units(), 10));
    CHECK(det != 0);
    doc.setCurrentPage(ON_nil_uuid);
    dn::PrintOptions o;
    const dn::PrintSheet s = dn::pageSheet(doc, *doc.page(pid), o);
    CHECK(near(s.width, 420) && near(s.height, 297));
    // The page's line at 1:1.
    bool pageLine = false, modelLine = false;
    for (const auto& p : s.paths) {
        if (p.points.size() == 2 && near(p.points[0].x, 20) && near(p.points[0].y, 20) && near(p.points[1].x, 120)) pageLine = true;
        if (p.points.size() == 2 && near(std::abs(p.points[1].x - p.points[0].x), 50, 1e-6) && near(p.points[0].y, 100, 1e-6))
            modelLine = true;  // 500 mm at 1:10: 50 mm, through the detail's middle
        CHECK(p.width >= dn::kThinnestPrintWidth);
    }
    CHECK(pageLine);
    CHECK(modelLine);
    // The detail's border.
    CHECK(nearestLine(s, ON_2dPoint(50, 100)) < 1e-6 && nearestLine(s, ON_2dPoint(250, 100)) < 1e-6);
    // To a PDF: one page of 420 x 297 mm in points; the line a path in millimetres (the page scaled by 72 / 25.4).
    const fs::path dir = scratch("pdf");
    std::string error;
    CHECK(dn::writePdf({s}, (dir / "a3.pdf").string(), &error));
    const std::string pdf = readAll(dir / "a3.pdf");
    CHECK(pdf.rfind("%PDF-1.4", 0) == 0);
    CHECK(pdf.find("/MediaBox [0 0 1190.5512 841.8898]") != std::string::npos);
    CHECK(pdf.find("/Count 1") != std::string::npos);
    CHECK(pdf.find("2.8346 0 0 2.8346 0 0 cm") != std::string::npos);
    CHECK(pdf.find("20 20 m\n120 20 l\nS") != std::string::npos);  // a path, stroked
    CHECK(pdf.find("/Image") == std::string::npos);                 // wireframe: no pictures
    // The cross-reference table points at each object.
    const size_t xref = pdf.rfind("startxref\n");
    CHECK(xref != std::string::npos);
    const size_t at = std::stoul(pdf.substr(xref + 10));
    CHECK(pdf.compare(at, 4, "xref") == 0);
    std::regex entry("(\\d{10}) 00000 n ");
    int checked = 0;
    for (std::sregex_iterator it(pdf.begin() + long(at), pdf.end(), entry), end; it != end; ++it) {
        const size_t off = std::stoul((*it)[1]);
        CHECK(pdf.compare(off, std::to_string(checked + 1).size() + 6, std::to_string(checked + 1) + " 0 obj") == 0);
        ++checked;
    }
    CHECK(checked >= 8);
    // All pages: one sheet per page.
    CHECK(dn::allPageSheets(doc, o).size() == 1);
}

// ---- row 7: the current viewport in black and white: every line black.
TEST(files_print_row7_viewport_black)
{
    dn::Document doc;
    std::vector<dn::Layer> layers = doc.layers();
    layers[0].color = ON_Color(255, 0, 0);
    doc.reset(layers, 0);
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(100, 0, 0)));
    const dn::ObjectId c = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 80, 0)));
    doc.setObjectColor(c, ON_Color(0, 0, 255));
    const ON_Viewport vp = parallelView(ON_3dPoint(50, 40, 0), -ON_3dVector::ZAxis, ON_3dVector::YAxis, 100);
    dn::PrintOptions o;
    o.colors = dn::PrintColors::Black;
    const dn::PrintSheet s = dn::viewportSheet(doc, vp, "Wireframe", 297, 210, o);
    CHECK(s.paths.size() == 2);
    for (const auto& p : s.paths) CHECK(p.color == ON_Color::Black);
    const std::string pdf = dn::pdfBytes({s});
    CHECK(pdf.find("0 0 0 RG") != std::string::npos);
    CHECK(pdf.find("1 0 0 RG") == std::string::npos && pdf.find("0 0 1 RG") == std::string::npos);
    // In colour the layer's and the object's colours.
    o.colors = dn::PrintColors::PrintColor;
    const std::string colour = dn::pdfBytes({dn::viewportSheet(doc, vp, "Wireframe", 297, 210, o)});
    CHECK(colour.find("1 0 0 RG") != std::string::npos && colour.find("0 0 1 RG") != std::string::npos);
    // 1:1 on A4 (Top view): the 100 mm line prints 100 mm long, in the middle of the paper.
    o.modelPerPaper = 1;
    const dn::PrintSheet one = dn::viewportSheet(doc, vp, "Wireframe", 297, 210, o);
    bool found = false;
    for (const auto& p : one.paths)
        if (p.points.size() == 2 && near(std::abs(p.points[1].x - p.points[0].x), 100, 1e-6)) found = true;
    CHECK(found);
    // Extents: all objects inside the margins.
    o.modelPerPaper = 0;
    o.area = dn::PrintArea::Extents;
    const dn::PrintSheet ext = dn::viewportSheet(doc, vp, "Wireframe", 297, 210, o);
    for (const auto& p : ext.paths)
        for (const auto& q : p.points) CHECK(q.x >= 10 - 1e-6 && q.x <= 287 + 1e-6 && q.y >= 10 - 1e-6 && q.y <= 200 + 1e-6);
}

// ---- row 8: PrintDisplay: a 0.5 mm print width draws clearly thicker than the default.
TEST(files_print_row8_print_display_width)
{
    const double ppm = 96 / 25.4;  // a screen of 96 pixels per inch
    CHECK(dn::printDisplayPixels(dn::kDefaultPrintWidth, ppm) < 1.01);
    CHECK(dn::printDisplayPixels(0.5, ppm) > 1.8);
    CHECK(dn::printDisplayPixels(0.5, ppm, 2) > 3.6);
    CHECK(dn::printDisplayPixels(0.01, ppm) >= 1);
}

// ---- row 9: a shaded view: its surfaces a picture, its edges vector lines (those behind the box left out).
TEST(files_print_row9_shaded_view)
{
    dn::Document doc;
    std::unique_ptr<ON_Brep> b(box(0, 0, 0, 10, 10, 10));
    doc.add(*b);
    // Looking down at the box's corner (10, 10, 10): its corner (0, 0, 0) is behind it.
    const ON_Viewport vp = parallelView(ON_3dPoint(5, 5, 5), ON_3dVector(-1, -2, -3), ON_3dVector(0, 0, 1), 12);
    int asked = 0;
    dn::ShadedPicture picture = [&](const ON_Viewport& v, const std::string& mode, int w, int h, std::vector<std::uint8_t>& rgb) {
        ++asked;
        CHECK(mode == "Shaded");
        CHECK(v.IsParallelProjection());
        rgb.assign(size_t(w) * size_t(h) * 3, 200);
        return true;
    };
    dn::PrintOptions o;
    o.dpi = 100;
    const dn::PrintSheet shaded = dn::viewportSheet(doc, vp, "Shaded", 210, 210, o, picture);
    CHECK(asked == 1);
    CHECK(shaded.images.size() == 1);
    CHECK(!shaded.paths.empty());
    // The picture covers the printed area at the dots per inch asked.
    CHECK(shaded.images[0].width == int(std::lround(190 / 25.4 * 100)));
    const ON_Viewport fitted = dn::fittedViewport({vp, shaded.images[0].rect}, doc.units());
    const ON_2dPoint hiddenCorner = dn::printProject(fitted, shaded.images[0].rect, ON_3dPoint(0, 0, 0));
    const ON_2dPoint seenCorner = dn::printProject(fitted, shaded.images[0].rect, ON_3dPoint(10, 10, 0));
    CHECK(nearestLine(shaded, hiddenCorner) > 1.0);   // nothing drawn at the hidden corner
    CHECK(nearestLine(shaded, seenCorner) < 0.01);    // a corner seen
    for (const auto& p : shaded.paths) CHECK(!p.filled);  // no stray dots where a hidden edge starts
    // The same in wireframe: lines meet at the hidden corner too, and no picture.
    const dn::PrintSheet wire = dn::viewportSheet(doc, vp, "Wireframe", 210, 210, o, picture);
    CHECK(wire.images.empty() && asked == 1);
    CHECK(nearestLine(wire, hiddenCorner) < 0.01);
    // In the PDF: a compressed picture drawn, the lines paths.
    const std::string pdf = dn::pdfBytes({shaded});
    CHECK(pdf.find("/Subtype /Image") != std::string::npos && pdf.find("/FlateDecode") != std::string::npos);
    CHECK(pdf.find("/Im1 Do") != std::string::npos);
    CHECK(pdf.find(" l\nS") != std::string::npos);
}

// Words print as text (Helvetica; Chinese in the reader's Chinese font).
TEST(files_print_text)
{
    dn::PrintSheet s;
    s.texts.push_back({"Plan (1:50)", ON_2dPoint(10, 10), 3.5, 0, ON_Color::Black});
    s.texts.push_back({"平面图", ON_2dPoint(10, 20), 5, 0, ON_Color::Black});
    const std::string pdf = dn::pdfBytes({s});
    CHECK(pdf.find("(Plan \\(1:50\\)) Tj") != std::string::npos);
    CHECK(pdf.find("<5E73976256FE> Tj") != std::string::npos);
    CHECK(pdf.find("/STSong-Light") != std::string::npos);
}

// ExportWithOrigin as a command: the selected objects, the base point, the file typed after the command; without a file
// the window gets the objects and the point to ask for one.
TEST(files_print_row5_export_with_origin_command)
{
    const fs::path dir = scratch("export_origin_command");
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::unique_ptr<ON_Brep> b(box(100, 50, 0, 110, 60, 10));
    const dn::ObjectId id = doc.add(*b);
    doc.setSelection({id});
    const std::string file = (dir / "cmd.3dm").string();
    run.start("ExportWithOrigin", "\"" + file + "\"");
    CHECK(run.active());
    run.input(dn::Input::picked(ON_3dPoint(100, 50, 0)));
    CHECK(!run.active());
    dn::Document back;
    CHECK(dn::read3dm(back, file) && near(boxOf(back).m_min.x, 0) && near(boxOf(back).m_min.y, 0));
    CHECK(near(boxOf(doc).m_min.x, 100));
    // No file given: left for the window.
    run.start("ExportWithOrigin", "");
    run.input(dn::Input::typed("100,50,0"));
    CHECK(!run.active());
    CHECK(dn::pendingExportWithOrigin().has_value());
    CHECK(dn::pendingExportWithOrigin()->ids.size() == 1 && near(dn::pendingExportWithOrigin()->base.y, 50));
    dn::pendingExportWithOrigin().reset();
}
