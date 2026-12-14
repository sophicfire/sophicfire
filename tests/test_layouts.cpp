// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Page layouts and details (docs/commands/layouts_details.md, section 5). Row 3 (working in a detail, Lock) is the
// viewport's and is in test_viewport.cpp; its core side (Detail Lock / Scale refused while locked) is here.
#include <algorithm>
#include <cmath>
#include <set>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Layouts.h"
#include "testing.h"

namespace {

std::string tempFile(const char* name)
{
    return (std::filesystem::temp_directory_path() / name).string();
}

const ON_DetailView* detailOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? dn::asDetail(o->geometry.get()) : nullptr;
}

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

// A model with a 100 x 60 x 40 box's worth of lines (enough for details to frame).
dn::ObjectId addLine(dn::Document& doc, std::initializer_list<double> a, std::initializer_list<double> b)
{
    const double* p = a.begin();
    const double* q = b.begin();
    return doc.add(ON_LineCurve(ON_3dPoint(p[0], p[1], p[2]), ON_3dPoint(q[0], q[1], q[2])));
}

}  // namespace

TEST(layouts_row1_new_layout_a3_landscape_four_details)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    addLine(doc, {0, 0, 0}, {100, 60, 40});
    run.start("NewLayout", "Size=A3 Orientation=Landscape Details=4");
    CHECK(!run.active());
    CHECK(doc.pages().size() == 1);
    const dn::Page& p = doc.pages()[0];
    CHECK(near(p.width, 420) && near(p.height, 297));
    CHECK(p.name == "Page 1");
    CHECK(doc.currentPage() == p.id);  // the new page is shown
    const auto details = dn::pageDetails(doc, p.id);
    CHECK(details.size() == 4);
    std::set<std::string> views;
    for (auto id : details) {
        const ON_DetailView* d = detailOf(doc, id);
        views.insert(dn::detailViewName(*d));
        const ON_BoundingBox r = dn::detailRect(*d);
        // Inside the paper.
        CHECK(r.m_min.x >= 0 && r.m_min.y >= 0 && r.m_max.x <= 420 && r.m_max.y <= 297);
        CHECK(d->m_view.m_view_type == ON::nested_view_type);
    }
    CHECK(views == std::set<std::string>({"Top", "Front", "Right", "Perspective"}));
    // The parallel ones share a common scale; the perspective one has none.
    double scale = 0;
    for (auto id : details) {
        const double s = dn::detailScale(*detailOf(doc, id));
        if (dn::detailViewName(*detailOf(doc, id)) == "Perspective") CHECK(s == 0);
        else if (scale == 0) scale = s;
        else CHECK(near(s, scale));
    }
    CHECK(std::find(dn::commonScales().begin(), dn::commonScales().end(), scale) != dn::commonScales().end());
    // One undo step: the page and its details gone together.
    CHECK(doc.undoName() == "NewLayout");
    CHECK(doc.undo());
    CHECK(doc.pages().empty() && dn::pageDetails(doc, p.id).empty());
    CHECK(ON_UuidIsNil(doc.currentPage()));
    CHECK(doc.redo());
    CHECK(doc.pages().size() == 1 && dn::pageDetails(doc, doc.pages()[0].id).size() == 4);

    // Interactively: options typed, Enter makes it; portrait A4 with no details.
    run.start("NewLayout");
    CHECK(run.active());
    run.typed("A4");
    run.typed("Portrait");
    run.typed("0");
    run.typed("Name=Sheet B");
    run.input(dn::Input::enter());
    CHECK(doc.pages().size() == 2 && doc.pages()[1].name == "Sheet B");
    CHECK(near(doc.pages()[1].width, 210) && near(doc.pages()[1].height, 297));
    CHECK(dn::pageDetails(doc, doc.pages()[1].id).empty());
    CHECK(dn::paperSizeName(420, 297) == "A3" && dn::paperSizeName(100, 100) == "Custom");
}

TEST(layouts_row2_detail_scale_1_to_50)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    addLine(doc, {0, 0, 0}, {2000, 1000, 0});
    run.start("NewLayout", "Size=A3 Details=0");
    // Detail: two corners on the page, Scale=1:50.
    run.start("Detail");
    CHECK(run.active());
    run.typed("Scale=1:50");
    run.input(dn::Input::picked(ON_3dPoint(20, 20, 0)));
    run.input(dn::Input::picked(ON_3dPoint(220, 170, 0)));
    CHECK(!run.active());
    const auto details = dn::pageDetails(doc, doc.currentPage());
    CHECK(details.size() == 1);
    const ON_DetailView* d = detailOf(doc, details[0]);
    CHECK(near(dn::detailScale(*d), 50));
    CHECK(near(d->m_page_per_model_ratio, 0.02));
    // 1 mm on the paper is 50 mm of the model: the view across the 200 mm detail shows 10 000 mm of the model.
    double l = 0, r = 0, b = 0, t = 0, n = 0, f = 0;
    d->m_view.m_vp.GetFrustum(&l, &r, &b, &t, &n, &f);
    CHECK(near(r - l, 200 * 50, 1e-6) && near(t - b, 150 * 50, 1e-6));
    ON_Xform xf;
    CHECK(dn::modelToPage(*d, doc.units(), xf));
    const ON_3dPoint a = xf * ON_3dPoint(0, 0, 0), c = xf * ON_3dPoint(50, 0, 0);
    CHECK(near(a.DistanceTo(c), 1.0));
    // In metres the same scale still reads paper mm to model mm: 1 m of the model is 20 mm of paper.
    const ON_DetailView m = dn::detailWithScale(*d, 50, ON::LengthUnitSystem::Meters);
    CHECK(dn::modelToPage(m, ON::LengthUnitSystem::Meters, xf));
    CHECK(near((xf * ON_3dPoint(0, 0, 0)).DistanceTo(xf * ON_3dPoint(1, 0, 0)), 20.0));

    // Changing the scale of the selected detail: one undo step; written and read as text.
    doc.setSelection({details[0]});
    run.start("Detail", "Scale=1:100");
    CHECK(near(dn::detailScale(*detailOf(doc, details[0])), 100));
    CHECK(doc.undo());
    CHECK(near(dn::detailScale(*detailOf(doc, details[0])), 50));
    CHECK(dn::scaleText(50) == "1:50" && dn::scaleText(0.5) == "2:1" && dn::scaleMeaning(50) == "1 mm = 50 mm");
    CHECK(dn::parseScale("1:50") && near(*dn::parseScale("1:50"), 50));
    CHECK(dn::parseScale("1 mm = 20 mm") && near(*dn::parseScale("1 mm = 20 mm"), 20));
    CHECK(dn::parseScale("2:1") && near(*dn::parseScale("2:1"), 0.5));
    CHECK(!dn::parseScale("abc"));
    CHECK(near(dn::roundedUpScale(37), 50) && near(dn::roundedUpScale(12000), 20000));
}

TEST(layouts_row3_detail_lock_keeps_scale)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("NewLayout", "Size=A4 Details=1");
    const auto details = dn::pageDetails(doc, doc.currentPage());
    CHECK(details.size() == 1);
    doc.setActiveDetail(details[0]);  // double-clicked into
    CHECK(doc.activeDetail() == details[0]);
    const double before = dn::detailScale(*detailOf(doc, details[0]));
    run.start("Detail", "Lock");
    CHECK(dn::detailLocked(*detailOf(doc, details[0])));
    run.start("Detail", "Scale=1:7");
    CHECK(near(dn::detailScale(*detailOf(doc, details[0])), before));  // refused while locked
    run.start("Detail", "Unlock");
    run.start("Detail", "Scale=1:7");
    CHECK(near(dn::detailScale(*detailOf(doc, details[0])), 7));
    // Disable: back on the page.
    run.start("Detail", "Disable");
    CHECK(doc.activeDetail() == 0 && doc.currentPage() == doc.pages()[0].id);
}

TEST(layouts_row4_change_space_line_to_page)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto line = addLine(doc, {0, 0, 0}, {500, 0, 0});
    run.start("NewLayout", "Size=A3 Details=0");
    const ON_UUID page = doc.currentPage();
    run.start("Detail", "Scale=1:10");
    run.input(dn::Input::picked(ON_3dPoint(10, 10, 0)));
    run.input(dn::Input::picked(ON_3dPoint(210, 160, 0)));
    const auto detail = dn::pageDetails(doc, page).front();
    doc.setActiveDetail(detail);
    // In the detail, the model's line can be picked; on the page and in the model it is the model's.
    CHECK(doc.isSelectable(*doc.find(line)));
    doc.setSelection({line});
    run.start("ChangeSpace");
    CHECK(!run.active());
    const dn::Object* o = doc.find(line);
    CHECK(o && o->space == page);
    // 500 mm of model at 1:10 is 50 mm on the paper, lying flat on it.
    const ON_BoundingBox box = o->geometry->BoundingBox();
    CHECK(near(box.m_max.x - box.m_min.x, 50, 1e-6) && near(box.m_max.z, 0) && near(box.m_min.z, 0));
    // Only on this page: not in the model, not in the detail, not on another page.
    doc.setActiveDetail(0);
    CHECK(doc.inSpace(*o) && doc.isVisible(*o));
    doc.setCurrentPage(ON_nil_uuid);
    CHECK(!doc.isVisible(*o) && !doc.isSelectable(*o));
    run.start("NewLayout", "Name=Other Details=0");
    CHECK(!doc.isVisible(*doc.find(line)));
    doc.setCurrentPage(page);
    doc.setActiveDetail(detail);
    CHECK(!doc.isVisible(*doc.find(line)));
    // And back to the model through the detail, where it was.
    doc.setActiveDetail(0);
    doc.setSelection({line});
    run.start("ChangeSpace");
    o = doc.find(line);
    CHECK(o && ON_UuidIsNil(o->space));
    const ON_BoundingBox back = o->geometry->BoundingBox();
    CHECK(near(back.m_min.x, 0, 1e-6) && near(back.m_max.x, 500, 1e-6));
    // Drawn on a page, an object goes on that page.
    doc.setCurrentPage(page);
    const auto drawn = addLine(doc, {1, 1, 0}, {5, 5, 0});
    CHECK(doc.find(drawn)->space == page);
    doc.setActiveDetail(detail);
    const auto inModel = addLine(doc, {1, 1, 0}, {5, 5, 0});
    CHECK(ON_UuidIsNil(doc.find(inModel)->space));
}

TEST(layouts_row5_hide_in_detail_only_there)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto a = addLine(doc, {0, 0, 0}, {100, 0, 0});
    const auto b = addLine(doc, {0, 10, 0}, {100, 10, 0});
    run.start("NewLayout", "Size=A3 Details=2");
    const ON_UUID page = doc.currentPage();
    const auto details = dn::pageDetails(doc, page);
    CHECK(details.size() == 2);
    doc.setActiveDetail(details[0]);
    doc.setSelection({a});
    run.start("HideInDetail");
    CHECK(!run.active());
    const dn::Object* oa = doc.find(a);
    CHECK(!oa->hidden);  // the object itself is not hidden
    CHECK(doc.hiddenInDetail(*oa, details[0]) && !doc.hiddenInDetail(*oa, details[1]));
    CHECK(!doc.isVisible(*oa) && doc.isVisible(*doc.find(b)));  // working in that detail
    // Drawing the other detail: there it shows.
    doc.setDrawingSpace(dn::Document::Space{page, details[1]});
    CHECK(doc.isVisible(*oa));
    doc.setDrawingSpace(dn::Document::Space{page, details[0]});
    CHECK(!doc.isVisible(*oa));
    doc.setDrawingSpace(std::nullopt);
    // The model view still has it.
    doc.setCurrentPage(ON_nil_uuid);
    CHECK(doc.isVisible(*oa) && doc.isSelectable(*oa));
    // Undo puts it back in the detail; redo hides it again.
    CHECK(doc.undoName() == "HideInDetail");
    CHECK(doc.undo());
    CHECK(!doc.hiddenInDetail(*doc.find(a), details[0]));
    CHECK(doc.redo());
    CHECK(doc.hiddenInDetail(*doc.find(a), details[0]));

    // ShowSelectedInDetail: the hidden one shown to pick, and only it can be.
    doc.setActiveDetail(details[0]);
    run.start("ShowSelectedInDetail");
    CHECK(run.active() && doc.detailReveal());
    CHECK(doc.isVisible(*doc.find(a)) && doc.isSelectable(*doc.find(a)) && !doc.isSelectable(*doc.find(b)));
    doc.setSelection({a});
    run.input(dn::Input::enter());
    CHECK(!doc.detailReveal() && !doc.hiddenInDetail(*doc.find(a), details[0]));
    // ShowInDetail shows all.
    doc.setSelection({a, b});
    run.start("HideInDetail");
    CHECK(doc.hiddenInDetail(*doc.find(b), details[0]));
    run.start("ShowInDetail");
    CHECK(!doc.hiddenInDetail(*doc.find(a), details[0]) && !doc.hiddenInDetail(*doc.find(b), details[0]));

    // Layers: hidden in this detail only, by picking an object on it or by name; shown again.
    dn::Layer l;
    l.name = "Walls";
    const int walls = doc.addLayer(l);
    doc.setObjectLayer(b, walls);
    doc.setSelection({b});
    run.start("HideLayersInDetail");
    CHECK(doc.hiddenInDetail(*doc.find(b), details[0]) && !doc.hiddenInDetail(*doc.find(a), details[0]));
    CHECK(dn::detailHiddenLayers(*detailOf(doc, details[0])) == std::vector<std::string>{"Walls"});
    CHECK(!doc.hiddenInDetail(*doc.find(b), details[1]));
    CHECK(doc.layers()[size_t(walls)].visible);  // the layer itself stays on
    run.start("ShowLayersInDetail", "Walls");
    CHECK(!doc.hiddenInDetail(*doc.find(b), details[0]));
    run.start("HideLayersInDetail", "Walls");
    CHECK(doc.hiddenInDetail(*doc.find(b), details[0]));
    run.start("ShowLayersInDetail");
    run.input(dn::Input::enter());
    CHECK(!doc.hiddenInDetail(*doc.find(b), details[0]));
    // Not in a detail: the commands say so.
    doc.setActiveDetail(0);
    doc.clearSelection();
    run.start("HideInDetail");
    CHECK(!run.active());
}

TEST(layouts_row6_save_and_open)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto a = addLine(doc, {0, 0, 0}, {300, 200, 0});
    run.start("NewLayout", "Size=A3 Details=0 Name=Plan");
    const ON_UUID page = doc.currentPage();
    run.start("Detail", "Scale=1:20");
    run.input(dn::Input::picked(ON_3dPoint(20, 20, 0)));
    run.input(dn::Input::picked(ON_3dPoint(220, 170, 0)));
    const auto detail = dn::pageDetails(doc, page).front();
    doc.setSelection({detail});
    run.start("Detail", "Lock");
    const auto onPage = addLine(doc, {300, 10, 0}, {400, 10, 0});  // drawn on the page
    CHECK(doc.find(onPage)->space == page);
    doc.setActiveDetail(detail);
    doc.setSelection({a});
    run.start("HideInDetail");
    run.start("LayoutProperties", "Left=10 Right=10 Top=12 Bottom=8");
    run.start("NewLayout", "Size=A4 Orientation=Portrait Details=1 Name=\"Detail sheet\"");
    const std::string path = tempFile("dnurbs_layouts_row6.3dm");
    std::string error;
    CHECK(dn::write3dm(doc, path, &error));

    // Read back with openNURBS on its own (as Rhino would read it): page views and a detail object in page space.
    {
        ONX_Model model;
        CHECK(model.Read(path.c_str()));
        int pages = 0, models = 0;
        for (int i = 0; i < model.m_settings.m_views.Count(); ++i) {
            const ON_3dmView& v = model.m_settings.m_views[i];
            if (v.m_view_type == ON::page_view_type) {
                ++pages;
                if (v.m_vp.ViewportId() == page) {
                    CHECK(v.m_name == L"Plan");
                    CHECK(near(v.m_page_settings.m_width_mm, 420) && near(v.m_page_settings.m_height_mm, 297));
                    CHECK(near(v.m_page_settings.m_left_margin_mm, 10) && near(v.m_page_settings.m_top_margin_mm, 12));
                }
            } else if (v.m_view_type == ON::model_view_type)
                ++models;
        }
        CHECK(pages == 2 && models == 4);
        int details = 0, pageObjects = 0;
        ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
        for (const ON_ModelComponent* mc = it.FirstComponent(); mc; mc = it.NextComponent()) {
            const auto* mg = ON_ModelGeometryComponent::Cast(mc);
            const ON_3dmObjectAttributes* at = mg->Attributes(nullptr);
            if (at->m_space == ON::page_space) {
                ++pageObjects;
                if (at->m_viewport_id == page) CHECK(true);
            }
            if (const auto* d = ON_DetailView::Cast(mg->Geometry(nullptr))) {
                ++details;
                CHECK(at->m_space == ON::page_space);
                if (at->m_viewport_id == page) CHECK(near(d->m_page_per_model_ratio, 0.05) && d->m_view.m_bLockedProjection);
            }
        }
        CHECK(details == 2 && pageObjects == 3);
    }

    // Opened again in DNURBS: the pages, their details, scales, the page's line, the hiding.
    dn::Document back;
    CHECK(dn::read3dm(back, path, &error));
    CHECK(back.pages().size() == 2);
    CHECK(back.pages()[0].name == "Plan" && back.pages()[0].id == page && near(back.pages()[0].width, 420));
    CHECK(near(back.pages()[0].left, 10) && near(back.pages()[0].bottom, 8));
    CHECK(back.pages()[1].name == "Detail sheet" && near(back.pages()[1].width, 210) && near(back.pages()[1].height, 297));
    const auto d2 = dn::pageDetails(back, page);
    CHECK(d2.size() == 1);
    const ON_DetailView* d = detailOf(back, d2.front());
    CHECK(d && near(dn::detailScale(*d), 20) && dn::detailLocked(*d));
    CHECK(dn::pageDetails(back, back.pages()[1].id).size() == 1);
    CHECK(dn::pageObjects(back, page).size() == 2);
    const dn::Object* la = back.findUuid(doc.find(a)->uuid);
    CHECK(la && ON_UuidIsNil(la->space) && back.hiddenInDetail(*la, d2.front()));
    // The model views were read as the model's, not the pages.
    CHECK(back.viewportIds().size() == 4);
    for (const ON_UUID& id : back.viewportIds()) CHECK(!back.page(id));
    std::filesystem::remove(path);
}

TEST(layouts_row7_import_layout)
{
    // A file with a page "Sheet" holding a detail and a page line.
    dn::Document src;
    dn::CommandRunner run(src);
    addLine(src, {0, 0, 0}, {100, 100, 0});
    run.start("NewLayout", "Size=A3 Details=1 Name=Sheet");
    addLine(src, {10, 10, 0}, {400, 10, 0});  // a border line on the page
    const std::string path = tempFile("dnurbs_layouts_row7.3dm");
    CHECK(dn::write3dm(src, path));

    dn::Document doc;
    dn::CommandRunner r2(doc);
    addLine(doc, {0, 0, 0}, {50, 50, 0});
    r2.start("NewLayout", "Size=A4 Details=0 Name=Sheet");  // the name is taken here
    r2.start("ImportLayout", path);
    CHECK(!r2.active());
    CHECK(doc.pages().size() == 2);
    const dn::Page& p = doc.pages()[1];
    CHECK(p.name == "Sheet (2)" && near(p.width, 420) && near(p.height, 297));
    CHECK(doc.currentPage() == p.id);
    CHECK(dn::pageDetails(doc, p.id).size() == 1);
    CHECK(dn::pageObjects(doc, p.id).size() == 2);  // the detail and the line
    // One undo step takes it all back.
    CHECK(doc.undoName() == "ImportLayout");
    CHECK(doc.undo());
    CHECK(doc.pages().size() == 1 && dn::pageObjects(doc, p.id).empty());
    // A page by name from a macro.
    r2.start("ImportLayout", path + " Page=Sheet");
    CHECK(doc.pages().size() == 2);
    std::filesystem::remove(path);
}

TEST(layouts_pages_panel_operations_and_properties)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("NewLayout", "Size=A3 Details=1 Name=One");
    run.start("NewLayout", "Size=A3 Details=0 Name=Two");
    const ON_UUID one = doc.pages()[0].id, two = doc.pages()[1].id;
    // Layout switches by name, number or back to the model.
    run.start("Layout", "One");
    CHECK(doc.currentPage() == one);
    run.start("Layout", "2");
    CHECK(doc.currentPage() == two);
    run.start("Layout", "Model");
    CHECK(ON_UuidIsNil(doc.currentPage()));
    // Layout alone (the View menu's New Layout): a new page, as NewLayout makes it.
    run.start("Layout");
    CHECK(run.active());
    run.typed("Name=Three");
    run.input(dn::Input::enter());
    CHECK(doc.pages().size() == 3 && doc.pages()[2].name == "Three" && doc.currentPage() == doc.pages()[2].id);
    CHECK(doc.undo());
    CHECK(doc.pages().size() == 2);
    // The panel's operations, each one undo step.
    doc.beginUndo("Duplicate layout");
    const ON_UUID copy = dn::duplicatePage(doc, one);
    doc.endUndo();
    CHECK(doc.pages().size() == 3 && doc.pages()[1].id == copy && doc.pages()[1].name == "One copy");
    CHECK(dn::pageDetails(doc, copy).size() == 1);
    doc.beginUndo("Move layout");
    CHECK(dn::movePage(doc, two, 0));
    doc.endUndo();
    CHECK(doc.pages()[0].id == two);
    doc.beginUndo("Delete layout");
    CHECK(dn::deletePage(doc, copy));
    doc.endUndo();
    CHECK(doc.pages().size() == 2 && dn::pageObjects(doc, copy).empty());
    CHECK(doc.undo());
    CHECK(doc.pages().size() == 3 && dn::pageDetails(doc, copy).size() == 1);
    // LayoutProperties: size, orientation, name, margins; undoable.
    run.start("Layout", "One");
    run.start("LayoutProperties");
    run.typed("A1");
    run.typed("Portrait");
    run.typed("Name=Main");
    run.typed("Left=15");
    run.input(dn::Input::enter());
    const dn::Page* p = doc.page(one);
    CHECK(p && p->name == "Main" && near(p->width, 594) && near(p->height, 841) && near(p->left, 15));
    CHECK(doc.undo());
    CHECK(doc.page(one)->name == "One" && near(doc.page(one)->width, 420));
}

// ---- layout templates (docs/commands/layouts_details.md, 修正：模版)
#include "core/LayoutTemplates.h"

TEST(layouts_templates_built_in)
{
    dn::setLayoutTemplateFolder("");
    const auto list = dn::layoutTemplates();
    CHECK(list.size() == dn::builtInLayoutTemplates().size() && list.size() == 5);
    for (const char* n : {"A3-1Detail", "A3-4Details", "A3-TitleBlock", "A1-TitleBlock", "A4-TitleBlock"}) {
        dn::Document doc;
        dn::CommandRunner run(doc);
        addLine(doc, {0, 0, 0}, {10000, 6000, 3000});
        run.start("NewLayout", std::string("Template=") + n);
        CHECK(!run.active());
        CHECK(doc.pages().size() == 1);
        const dn::Page& p = doc.pages()[0];
        CHECK(doc.currentPage() == p.id);
        const auto details = dn::pageDetails(doc, p.id);
        const std::string name = n;
        CHECK(details.size() == (name == "A3-4Details" ? 4u : 1u));
        if (name.rfind("A3", 0) == 0) CHECK(near(p.width, 420) && near(p.height, 297));
        if (name == "A1-TitleBlock") CHECK(near(p.width, 841) && near(p.height, 594));
        if (name == "A4-TitleBlock") CHECK(near(p.width, 210) && near(p.height, 297));
        for (auto id : details) {
            const ON_BoundingBox r = dn::detailRect(*detailOf(doc, id));
            CHECK(r.m_min.x >= 0 && r.m_min.y >= 0 && r.m_max.x <= p.width && r.m_max.y <= p.height);
        }
        const size_t objects = dn::pageObjects(doc, p.id).size();
        if (name.find("TitleBlock") != std::string::npos) {
            // The frame, the title block's lines and its labels (the scale filled in) besides the detail.
            CHECK(objects > 10);
            CHECK(dn::layerByFullName(doc, "图框") >= 0);
            int texts = 0;
            bool scaleWritten = false;
            const std::string scale = dn::scaleText(dn::detailScale(*detailOf(doc, details[0])));
            for (auto id : dn::pageObjects(doc, p.id))
                if (const auto* t = ON_Text::Cast(doc.find(id)->geometry.get())) {
                    ++texts;
                    ON_wString w = t->PlainText();
                    if (std::string(ON_String(w).Array()) == scale) scaleWritten = true;
                }
            CHECK(texts == 7 && scaleWritten);
            // The detail stays above the title block (40 mm tall) and inside the frame.
            const ON_BoundingBox r = dn::detailRect(*detailOf(doc, details[0]));
            CHECK(r.m_min.y > p.bottom + 40 && r.m_min.x > 25);
        } else {
            CHECK(objects == details.size());
        }
        // One undo step.
        CHECK(doc.undoName() == "NewLayout");
        CHECK(doc.undo() && doc.pages().empty());
    }
    // Unknown names are refused; Template alone shows the list, picking from it and Enter makes the page.
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("NewLayout", "Template=Nope");
    CHECK(!run.active() && doc.pages().empty());
    run.start("NewLayout", "Template");
    CHECK(run.active() && run.prompt().options.size() == 6 && run.prompt().options[0].name == "None");
    run.typed("A4-TitleBlock");
    CHECK(run.active());
    bool shown = false;
    for (const auto& o : run.prompt().options)
        if (o.name == "Template") shown = o.value == "A4-TitleBlock";
    CHECK(shown);
    run.typed("");
    CHECK(!run.active() && doc.pages().size() == 1 && near(doc.pages()[0].width, 210));
}

TEST(layouts_templates_saved_and_used)
{
    const auto dir = std::filesystem::temp_directory_path() / "dnurbs_layout_templates_test";
    std::filesystem::remove_all(dir);
    dn::setLayoutTemplateFolder(dir.string());
    // A page with a frame and two details, saved as "My sheet".
    dn::Document a;
    dn::CommandRunner runA(a);
    addLine(a, {0, 0, 0}, {100, 60, 40});
    runA.start("NewLayout", "Size=A3 Details=2");
    const ON_UUID page = a.currentPage();
    const auto modelBefore = a.objects().size();
    runA.start("SaveLayoutTemplate", "Name=\"My sheet\"");
    CHECK(!runA.active());
    CHECK(std::filesystem::exists(dir / "My sheet.3dm"));
    CHECK(a.objects().size() == modelBefore && a.currentPage() == page);  // the model not changed
    // Built-in names are refused.
    runA.start("SaveLayoutTemplate", "Name=A3-TitleBlock");
    CHECK(!std::filesystem::exists(dir / "A3-TitleBlock.3dm"));
    // Listed after the built-in ones.
    const auto list = dn::layoutTemplates();
    CHECK(list.size() == 6 && list.back().name == "My sheet" && !list.back().path.empty());
    // Used in another, much larger model: the page and its two details, fitted to that model.
    dn::Document b;
    dn::CommandRunner runB(b);
    addLine(b, {0, 0, 0}, {20000, 10000, 5000});
    runB.start("NewLayout", "Template=\"my sheet\" Name=Plan");
    CHECK(!runB.active());
    CHECK(b.pages().size() == 1 && b.pages()[0].name == "Plan" && near(b.pages()[0].width, 420));
    const auto details = dn::pageDetails(b, b.pages()[0].id);
    CHECK(details.size() == 2);
    const auto aDetails = dn::pageDetails(a, page);
    for (size_t i = 0; i < details.size() && i < aDetails.size(); ++i) {
        const ON_BoundingBox ra = dn::detailRect(*detailOf(a, aDetails[i])), rb = dn::detailRect(*detailOf(b, details[i]));
        CHECK(near(ra.m_min.x, rb.m_min.x) && near(ra.m_max.y, rb.m_max.y));  // the same place on the paper
        CHECK(dn::detailViewName(*detailOf(a, aDetails[i])) == dn::detailViewName(*detailOf(b, details[i])));
    }
    // A larger model, a smaller scale (more model millimetres per paper millimetre).
    CHECK(dn::detailScale(*detailOf(b, details[0])) > dn::detailScale(*detailOf(a, aDetails[0])));
    // Not on a page: refused.
    a.setCurrentPage(ON_nil_uuid);
    runA.start("SaveLayoutTemplate", "Name=Other");
    CHECK(!std::filesystem::exists(dir / "Other.3dm"));
    std::filesystem::remove_all(dir);
    dn::setLayoutTemplateFolder("");
    CHECK(dn::layoutTemplateFileName("a/b:c") == "a-b-c");
}
