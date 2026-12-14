// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Page layout templates (LayoutTemplates.h).
#include "core/LayoutTemplates.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

#include "core/Annotation.h"
#include "core/File3dm.h"
#include "core/Layouts.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::filesystem::path toPath(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::string fromPath(const std::filesystem::path& p)
{
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string& folder()
{
    static std::string f;
    return f;
}

std::string scaleCell(double modelPerPaper) { return modelPerPaper > 0 ? scaleText(modelPerPaper) : std::string(); }

// The details of the page fitted to the model: each keeps its place on the paper, its view and display mode; the parallel
// ones share the scale the largest of them needs (as NewLayout's details do). The scale they got.
double fitDetails(Document& doc, const ON_UUID& page)
{
    const ON_BoundingBox frame = modelFrame(doc);
    const auto details = pageDetails(doc, page);
    double scale = 0;
    for (ObjectId id : details) {
        const ON_DetailView& d = *asDetail(doc.find(id)->geometry.get());
        if (!detailParallel(d)) continue;
        const ON_BoundingBox r = detailRect(d);
        const ON_DetailView fit = makeDetail(ON_2dPoint(r.m_min.x, r.m_min.y), ON_2dPoint(r.m_max.x, r.m_max.y), detailViewName(d), frame, doc.units());
        scale = std::max(scale, detailScale(fit));
    }
    for (ObjectId id : details) {
        const ON_DetailView d = *asDetail(doc.find(id)->geometry.get());
        const ON_BoundingBox r = detailRect(d);
        ON_DetailView fit = makeDetail(ON_2dPoint(r.m_min.x, r.m_min.y), ON_2dPoint(r.m_max.x, r.m_max.y), detailViewName(d), frame, doc.units(),
                                       detailParallel(d) ? scale : 0);
        fit = detailWithDisplayMode(fit, detailDisplayMode(d));
        fit = detailWithLock(fit, detailLocked(d));
        fit.m_view.m_vp.ChangeViewportId(d.m_view.m_vp.ViewportId());
        doc.replace(id, fit);
    }
    return scale;
}

int frameLayer(Document& doc)
{
    const std::string name = "图框";
    const int found = layerByFullName(doc, name);
    if (found >= 0) return found;
    Layer l;
    l.name = name;
    l.color = ON_Color::Black;
    return doc.addLayer(l);
}

ObjectId addOnPage(Document& doc, const ON_UUID& page, const ON_Geometry& g, int layer)
{
    const ObjectId id = doc.add(g, layer);
    if (id) doc.setObjectSpace(id, page);
    return id;
}

void addRect(Document& doc, const ON_UUID& page, int layer, double x0, double y0, double x1, double y1)
{
    ON_Polyline pl;
    pl.Append(ON_3dPoint(x0, y0, 0));
    pl.Append(ON_3dPoint(x1, y0, 0));
    pl.Append(ON_3dPoint(x1, y1, 0));
    pl.Append(ON_3dPoint(x0, y1, 0));
    pl.Append(ON_3dPoint(x0, y0, 0));
    addOnPage(doc, page, ON_PolylineCurve(pl), layer);
}

void addLine(Document& doc, const ON_UUID& page, int layer, double x0, double y0, double x1, double y1)
{
    addOnPage(doc, page, ON_LineCurve(ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y1, 0)), layer);
}

void addLabel(Document& doc, const ON_UUID& page, int layer, const std::string& text, double x, double y, double height)
{
    ON_Plane plane = ON_Plane::World_xy;
    plane.SetOrigin(ON_3dPoint(x, y, 0));
    if (auto t = makeText(text, plane, height)) addOnPage(doc, page, *t, layer);
}

// A sheet with a drawing frame (binding edge on the left), a title block in its lower right corner and one Top detail
// above the title block, filling the frame's width.
ON_UUID addTitleBlockPage(Document& doc, const std::string& name, double width, double height, bool bigSheet)
{
    const double bind = 25, edge = bigSheet ? 10 : 5;
    Page page;
    page.name = name;
    page.width = width;
    page.height = height;
    page.left = bind, page.right = edge, page.top = edge, page.bottom = edge;
    const ON_UUID id = addPage(doc, page);
    const int layer = frameLayer(doc);
    const double x0 = bind, y0 = edge, x1 = width - edge, y1 = height - edge;
    addRect(doc, id, layer, x0, y0, x1, y1);  // the frame
    // The title block: 180 x 40 mm, four rows of 10 mm; label columns of 25 mm.
    const double tw = 180, th = 40, row = 10, label = 25, value = 65;
    const double bx = x1 - tw, by = y0;
    addLine(doc, id, layer, bx, by, bx, by + th);
    addLine(doc, id, layer, bx, by + th, x1, by + th);
    for (int r = 1; r < 4; ++r) addLine(doc, id, layer, bx, by + r * row, x1, by + r * row);
    addLine(doc, id, layer, bx + label, by, bx + label, by + th);                               // labels | values
    addLine(doc, id, layer, bx + label + value, by, bx + label + value, by + 2 * row);          // the two lower rows split
    addLine(doc, id, layer, bx + 2 * label + value, by, bx + 2 * label + value, by + 2 * row);  // ... into two pairs
    const double h = 3.5, pad = 2, lift = 0.5 * (row - h);
    addLabel(doc, id, layer, "项目", bx + pad, by + 3 * row + lift, h);
    addLabel(doc, id, layer, "图名", bx + pad, by + 2 * row + lift, h);
    addLabel(doc, id, layer, "比例", bx + pad, by + row + lift, h);
    addLabel(doc, id, layer, "图号", bx + label + value + pad, by + row + lift, h);
    addLabel(doc, id, layer, "日期", bx + pad, by + lift, h);
    addLabel(doc, id, layer, "设计", bx + label + value + pad, by + lift, h);
    // One detail over the title block.
    const double gap = 5;
    const ON_DetailView d =
        makeDetail(ON_2dPoint(x0 + gap, by + th + gap), ON_2dPoint(x1 - gap, y1 - gap), "Top", modelFrame(doc), doc.units());
    if (const ObjectId det = doc.add(d)) doc.setObjectSpace(det, id);
    // The scale the detail got, written in its cell.
    const auto details = pageDetails(doc, id);
    if (!details.empty())
        if (const std::string s = scaleCell(detailScale(*asDetail(doc.find(details.front())->geometry.get()))); !s.empty())
            addLabel(doc, id, layer, s, bx + label + pad, by + row + lift, h);
    return id;
}

ON_UUID addBuiltIn(Document& doc, const std::string& which, const std::string& name)
{
    const PaperSize* a3 = findPaperSize("A3");
    const PaperSize* a1 = findPaperSize("A1");
    const PaperSize* a4 = findPaperSize("A4");
    auto plain = [&](int details) {
        Page page;
        page.name = name;
        page.width = std::max(a3->width, a3->height);
        page.height = std::min(a3->width, a3->height);
        const ON_UUID id = addPage(doc, page);
        addStandardDetails(doc, id, details);
        return id;
    };
    if (which == "a3-1detail") return plain(1);
    if (which == "a3-4details") return plain(4);
    if (which == "a3-titleblock")
        return addTitleBlockPage(doc, name, std::max(a3->width, a3->height), std::min(a3->width, a3->height), false);
    if (which == "a1-titleblock")
        return addTitleBlockPage(doc, name, std::max(a1->width, a1->height), std::min(a1->width, a1->height), true);
    if (which == "a4-titleblock")
        return addTitleBlockPage(doc, name, std::min(a4->width, a4->height), std::max(a4->width, a4->height), false);
    return ON_nil_uuid;
}

}  // namespace

void setLayoutTemplateFolder(const std::string& f) { folder() = f; }
const std::string& layoutTemplateFolder() { return folder(); }

const std::vector<LayoutTemplate>& builtInLayoutTemplates()
{
    static const std::vector<LayoutTemplate> list = {
        {"A3-1Detail", "A3 横向，1 个详图（Top）", ""},
        {"A3-4Details", "A3 横向，4 个详图（Top、Perspective、Front、Right）", ""},
        {"A3-TitleBlock", "A3 横向，图框和标题栏，1 个详图", ""},
        {"A1-TitleBlock", "A1 横向，图框和标题栏，1 个详图", ""},
        {"A4-TitleBlock", "A4 竖向，图框和标题栏，1 个详图", ""},
    };
    return list;
}

std::vector<LayoutTemplate> layoutTemplates()
{
    std::vector<LayoutTemplate> list = builtInLayoutTemplates();
    namespace fs = std::filesystem;
    std::error_code ec;
    if (folder().empty() || !fs::is_directory(toPath(folder()), ec)) return list;
    std::vector<LayoutTemplate> own;
    for (const auto& e : fs::directory_iterator(toPath(folder()), ec)) {
        if (!e.is_regular_file() || lower(e.path().extension().string()) != ".3dm") continue;
        const std::string name = fromPath(e.path().stem());
        if (std::any_of(list.begin(), list.end(), [&](const LayoutTemplate& t) { return lower(t.name) == lower(name); })) continue;
        own.push_back({name, "自己存的模版", fromPath(e.path())});
    }
    std::sort(own.begin(), own.end(), [](const LayoutTemplate& a, const LayoutTemplate& b) { return lower(a.name) < lower(b.name); });
    list.insert(list.end(), own.begin(), own.end());
    return list;
}

std::optional<LayoutTemplate> findLayoutTemplate(const std::string& name)
{
    for (const LayoutTemplate& t : layoutTemplates())
        if (lower(t.name) == lower(name)) return t;
    return std::nullopt;
}

ON_UUID addPageFromTemplate(Document& doc, const LayoutTemplate& t, const std::string& pageName, std::string* error)
{
    std::string name = pageName.empty() ? newPageName(doc) : pageName;
    if (std::any_of(doc.pages().begin(), doc.pages().end(), [&](const Page& p) { return lower(p.name) == lower(name); }))
        name = newPageName(doc);
    if (t.path.empty()) {
        const ON_UUID id = addBuiltIn(doc, lower(t.name), name);
        if (ON_UuidIsNil(id) && error) *error = "No built-in template \"" + t.name + "\".";
        return id;
    }
    Document from;
    std::string why;
    if (!read3dm(from, t.path, &why)) {
        if (error) *error = "Could not read " + t.path + (why.empty() ? "" : ": " + why);
        return ON_nil_uuid;
    }
    if (from.pages().empty()) {
        if (error) *error = "The template file has no page layout.";
        return ON_nil_uuid;
    }
    const ON_UUID id = importLayout(doc, from, from.pages().front().id);
    if (ON_UuidIsNil(id)) {
        if (error) *error = "The template's page could not be added.";
        return id;
    }
    auto list = doc.pages();
    for (Page& p : list)
        if (p.id == id) p.name = name;
    doc.setPages(std::move(list));
    fitDetails(doc, id);
    return id;
}

bool saveLayoutTemplate(const Document& doc, const ON_UUID& page, const std::string& path, std::string* error)
{
    if (!doc.page(page)) {
        if (error) *error = "No such page.";
        return false;
    }
    Document out;
    out.setUnits(doc.units());
    if (ON_UuidIsNil(importLayout(out, doc, page))) {
        if (error) *error = "The page could not be copied.";
        return false;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path p = toPath(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    return write3dm(out, path, error);
}

std::string layoutTemplatePath(const std::string& name)
{
    return fromPath(toPath(folder()) / toPath(layoutTemplateFileName(name) + ".3dm"));
}

bool layoutTemplateFileExists(const std::string& path)
{
    std::error_code ec;
    return std::filesystem::exists(toPath(path), ec);
}

std::string layoutTemplateFileName(const std::string& name)
{
    std::string out;
    for (char c : name) out += (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') ? '-' : c;
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    return out.empty() ? std::string("Template") : out;
}

}  // namespace dn
