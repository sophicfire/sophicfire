// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Page layouts and details (docs/commands/layouts_details.md). See Layouts.h.
#include "core/Layouts.h"

#include "core/LayerNames.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

namespace dn {

namespace {

const wchar_t* const kHiddenObjectsKey = L"DNURBS.HiddenInDetail";
const wchar_t* const kHiddenLayersKey = L"DNURBS.LayersHiddenInDetail";

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return std::string(s.Array() ? s.Array() : "");
}

ON_wString wide(const std::string& s) { return ON_wString(s.c_str()); }

struct UuidLess {
    bool operator()(const ON_UUID& a, const ON_UUID& b) const { return ON_UuidCompare(a, b) < 0; }
};

double mmPer(ON::LengthUnitSystem units)
{
    const double s = ON::UnitScale(units, ON::LengthUnitSystem::Millimeters);
    return s > 0 ? s : 1.0;
}

// A view's direction and up by its name.
bool viewAxes(const std::string& name, ON_3dVector& dir, ON_3dVector& up, bool& perspective)
{
    const std::string n = lower(name);
    perspective = false;
    if (n == "top") dir = ON_3dVector(0, 0, -1), up = ON_3dVector(0, 1, 0);
    else if (n == "bottom") dir = ON_3dVector(0, 0, 1), up = ON_3dVector(0, 1, 0);
    else if (n == "front") dir = ON_3dVector(0, 1, 0), up = ON_3dVector(0, 0, 1);
    else if (n == "back") dir = ON_3dVector(0, -1, 0), up = ON_3dVector(0, 0, 1);
    else if (n == "right") dir = ON_3dVector(-1, 0, 0), up = ON_3dVector(0, 0, 1);
    else if (n == "left") dir = ON_3dVector(1, 0, 0), up = ON_3dVector(0, 0, 1);
    else if (n == "perspective") {
        const ON_Viewport& p = ON_Viewport::DefaultPerspectiveViewZUp;
        dir = p.CameraDirection(), up = p.CameraUp();
        perspective = true;
    } else
        return false;
    return true;
}

std::string canonicalViewName(const std::string& name)
{
    for (const std::string& v : detailViewNames())
        if (lower(v) == lower(name)) return v;
    return {};
}

// A parallel view of the model looking along `dir` (up `up`) at `centre`, for a rectangle of w x h paper millimetres at
// `modelPerPaper` model millimetres to one paper millimetre.
void setParallel(ON_DetailView& d, const ON_3dPoint& centre, const ON_3dVector& dir, const ON_3dVector& up, double w, double h,
                 double modelPerPaper, ON::LengthUnitSystem units, double depth)
{
    ON_Viewport& vp = d.m_view.m_vp;
    const double perUnit = mmPer(units);
    const double hw = 0.5 * w * modelPerPaper / perUnit, hh = 0.5 * h * modelPerPaper / perUnit;
    const double back = std::max(1000.0, depth);
    ON_3dVector dn = dir;
    dn.Unitize();
    vp.SetProjection(ON::parallel_view);
    vp.SetCameraLocation(centre - back * dn);
    vp.SetCameraDirection(dn);
    vp.SetCameraUp(up);
    vp.SetFrustum(-hw, hw, -hh, hh, 1e-3 * back, 3 * back);
    vp.SetTargetPoint(centre);
    d.m_page_per_model_ratio = 1.0 / modelPerPaper;
}

double fittedScale(const ON_BoundingBox& frame, const ON_3dVector& dir, const ON_3dVector& up, double w, double h,
                   ON::LengthUnitSystem units)
{
    ON_3dVector x = ON_CrossProduct(dir, up), y = up;
    x.Unitize();
    y.Unitize();
    ON_3dPoint corners[8];
    frame.GetCorners(corners);
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const ON_3dPoint& c : corners) {
        const ON_3dVector v = c - ON_3dPoint::Origin;
        x0 = std::min(x0, v * x), x1 = std::max(x1, v * x);
        y0 = std::min(y0, v * y), y1 = std::max(y1, v * y);
    }
    const double perUnit = mmPer(units);
    const double ex = std::max((x1 - x0) * perUnit, 1e-6), ey = std::max((y1 - y0) * perUnit, 1e-6);
    // The box takes up to 85% of the detail across and up.
    const double need = std::max(ex / (0.85 * w), ey / (0.85 * h));
    return roundedUpScale(need);
}

double depthFor(const ON_BoundingBox& frame) { return frame.IsValid() ? 10 * frame.Diagonal().Length() : 1000.0; }

ON_BoundingBox defaultFrame() { return ON_BoundingBox(ON_3dPoint(-50, -50, 0), ON_3dPoint(50, 50, 50)); }

void setPerspective(ON_DetailView& d, const ON_BoundingBox& frame, double w, double h)
{
    // Looking as the standard Perspective view does at the box's middle, from far enough that its sphere fits a lens of
    // about 50 mm (17 degrees from the middle to the shorter edge).
    const ON_BoundingBox box = frame.IsValid() ? frame : defaultFrame();
    const ON_Viewport& standard = ON_Viewport::DefaultPerspectiveViewZUp;
    ON_3dVector dir = standard.CameraDirection();
    dir.Unitize();
    const double radius = std::max(0.5 * box.Diagonal().Length(), 1e-3), half = 0.3;
    const double dist = radius / std::sin(half);
    const ON_3dPoint centre = box.Center();
    ON_Viewport vp;
    vp.SetProjection(ON::perspective_view);
    vp.SetCameraLocation(centre - dist * dir);
    vp.SetCameraDirection(dir);
    vp.SetCameraUp(standard.CameraUp());
    const double n = 0.01 * dist, aspect = w / std::max(h, 1e-9);
    const double hh = aspect >= 1 ? n * std::tan(half) : n * std::tan(half) / aspect, hw = hh * aspect;
    vp.SetFrustum(-hw, hw, -hh, hh, n, dist + 4 * radius);
    vp.SetTargetPoint(centre);
    const ON_UUID id = d.m_view.m_vp.ViewportId();
    d.m_view.m_vp = vp;
    d.m_view.m_vp.ChangeViewportId(ON_UuidIsNil(id) ? ON_CreateId() : id);
    d.m_page_per_model_ratio = 0;
}

std::vector<std::string> splitLines(const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == '\n') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else
            cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

std::string userString(const ON_Object& o, const wchar_t* key)
{
    ON_wString v;
    if (!o.GetUserString(key, v)) return {};
    return utf8(v);
}

// The detail object's geometry replaced, its id and the rest kept (undoable inside a step).
ON_UUID copyId(const ON_UUID& id) { return ON_UuidIsNil(id) ? ON_CreateId() : id; }

}  // namespace

// ---------------------------------------------------------------- paper

const std::vector<PaperSize>& paperSizes()
{
    static const std::vector<PaperSize> sizes = {
        {"A0", 841, 1189}, {"A1", 594, 841},       {"A2", 420, 594},       {"A3", 297, 420},
        {"A4", 210, 297},  {"A5", 148, 210},       {"B4", 250, 353},       {"B5", 176, 250},
        {"Letter", 215.9, 279.4}, {"Legal", 215.9, 355.6}, {"Tabloid", 279.4, 431.8},
    };
    return sizes;
}

const PaperSize* findPaperSize(const std::string& name)
{
    for (const PaperSize& p : paperSizes())
        if (lower(p.name) == lower(name)) return &p;
    return nullptr;
}

std::string paperSizeName(double width, double height)
{
    const double a = std::min(width, height), b = std::max(width, height);
    for (const PaperSize& p : paperSizes())
        if (std::abs(p.width - a) < 0.05 && std::abs(p.height - b) < 0.05) return p.name;
    return "Custom";
}

std::string newPageName(const Document& doc)
{
    for (int n = 1;; ++n) {
        const std::string name = "Page " + std::to_string(n);
        if (std::none_of(doc.pages().begin(), doc.pages().end(), [&](const Page& p) { return lower(p.name) == lower(name); }))
            return name;
    }
}

// ---------------------------------------------------------------- scales

const std::vector<double>& commonScales()
{
    static const std::vector<double> s = {0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 2500, 5000, 10000};
    return s;
}

std::string scaleText(double s)
{
    auto num = [](double v) {
        std::ostringstream o;
        if (std::abs(v - std::round(v)) < 1e-9) o << (long long)std::llround(v);
        else o << v;
        return o.str();
    };
    if (!(s > 0)) return "-";
    if (s >= 1) return "1:" + num(s);
    return num(1 / s) + ":1";
}

std::string scaleMeaning(double s)
{
    if (!(s > 0)) return "-";
    std::ostringstream o;
    o << "1 mm = ";
    if (std::abs(s - std::round(s)) < 1e-9) o << (long long)std::llround(s);
    else o << s;
    o << " mm";
    return o.str();
}

std::optional<double> parseScale(const std::string& text)
{
    std::string t;
    for (char c : lower(text))
        if (!std::isspace(static_cast<unsigned char>(c))) t += c;
    // "1mm=50mm" / "1=50"
    for (const char* unit : {"mm"}) {
        size_t at;
        while ((at = t.find(unit)) != std::string::npos) t.erase(at, 2);
    }
    char sep = 0;
    size_t at = t.find(':');
    if (at != std::string::npos) sep = ':';
    else if ((at = t.find('=')) != std::string::npos) sep = '=';
    try {
        if (!sep) {
            size_t used = 0;
            const double v = std::stod(t, &used);
            if (used != t.size() || !(v > 0)) return std::nullopt;
            return v;
        }
        size_t u1 = 0, u2 = 0;
        const std::string a = t.substr(0, at), b = t.substr(at + 1);
        const double paper = std::stod(a, &u1), model = std::stod(b, &u2);
        if (u1 != a.size() || u2 != b.size() || !(paper > 0) || !(model > 0)) return std::nullopt;
        return model / paper;
    } catch (...) {
        return std::nullopt;
    }
}

double roundedUpScale(double need)
{
    for (double s : commonScales())
        if (s >= need * (1 - 1e-9)) return s;
    // Past the list: 1, 2 or 5 times a power of ten.
    const double p = std::pow(10.0, std::floor(std::log10(need)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * p >= need * (1 - 1e-9)) return m * p;
    return need;
}

// ---------------------------------------------------------------- details

const ON_DetailView* asDetail(const ON_Geometry* g) { return g ? ON_DetailView::Cast(g) : nullptr; }

ON_BoundingBox detailRect(const ON_DetailView& d) { return d.m_boundary.BoundingBox(); }

bool detailParallel(const ON_DetailView& d) { return d.m_view.m_vp.IsParallelProjection(); }

double detailScale(const ON_DetailView& d)
{
    if (!detailParallel(d) || !(d.m_page_per_model_ratio > 0)) return 0;
    return 1.0 / d.m_page_per_model_ratio;
}

ON_3dPoint detailCentre(const ON_DetailView& d)
{
    const ON_Viewport& vp = d.m_view.m_vp;
    double l = 0, r = 0, b = 0, t = 0, n = 0, f = 0;
    vp.GetFrustum(&l, &r, &b, &t, &n, &f);
    const ON_3dPoint target = vp.TargetPoint();
    const ON_3dVector dir = vp.CameraDirection().UnitVector();
    const double depth = target.IsValid() ? (target - vp.CameraLocation()) * dir : 0.5 * (n + f);
    if (!detailParallel(d) && target.IsValid()) return target;
    return vp.CameraLocation() + 0.5 * (l + r) * vp.CameraX() + 0.5 * (b + t) * vp.CameraY() + depth * dir;
}

bool detailLocked(const ON_DetailView& d) { return d.m_view.m_bLockedProjection; }

std::string detailViewName(const ON_DetailView& d) { return utf8(d.m_view.m_name); }

const std::vector<std::string>& detailViewNames()
{
    static const std::vector<std::string> names = {"Top", "Bottom", "Front", "Back", "Right", "Left", "Perspective"};
    return names;
}

ON_DetailView makeDetail(const ON_2dPoint& a, const ON_2dPoint& b, const std::string& view, const ON_BoundingBox& frame,
                         ON::LengthUnitSystem units, double modelPerPaper)
{
    ON_DetailView d;
    const double x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    ON_Polyline rect;
    rect.Append(ON_3dPoint(x0, y0, 0));
    rect.Append(ON_3dPoint(x1, y0, 0));
    rect.Append(ON_3dPoint(x1, y1, 0));
    rect.Append(ON_3dPoint(x0, y1, 0));
    rect.Append(ON_3dPoint(x0, y0, 0));
    ON_PolylineCurve(rect).GetNurbForm(d.m_boundary);
    d.m_view.m_view_type = ON::nested_view_type;
    d.m_view.m_display_mode_id = ON_StandardDisplayModeId::Wireframe;
    d.m_view.m_vp.ChangeViewportId(ON_CreateId());
    const std::string name = canonicalViewName(view).empty() ? std::string("Top") : canonicalViewName(view);
    d.m_view.m_name = wide(name);
    ON_3dVector dir, up;
    bool perspective = false;
    viewAxes(name, dir, up, perspective);
    const ON_BoundingBox box = frame.IsValid() ? frame : defaultFrame();
    const double w = std::max(x1 - x0, 1e-6), h = std::max(y1 - y0, 1e-6);
    if (perspective) {
        setPerspective(d, box, w, h);
        return d;
    }
    const double s = modelPerPaper > 0 ? modelPerPaper : fittedScale(box, dir, up, w, h, units);
    const ON_UUID id = d.m_view.m_vp.ViewportId();
    setParallel(d, box.Center(), dir, up, w, h, s, units, depthFor(box));
    d.m_view.m_vp.ChangeViewportId(id);
    return d;
}

ON_DetailView detailWithScale(const ON_DetailView& d0, double modelPerPaper, ON::LengthUnitSystem units)
{
    ON_DetailView d(d0);
    if (!detailParallel(d) || !(modelPerPaper > 0)) return d;
    const ON_BoundingBox r = detailRect(d);
    const ON_Viewport& vp = d0.m_view.m_vp;
    double l = 0, rr = 0, b = 0, t = 0, n = 0, f = 0;
    vp.GetFrustum(&l, &rr, &b, &t, &n, &f);
    setParallel(d, detailCentre(d0), vp.CameraDirection(), vp.CameraUp(), r.m_max.x - r.m_min.x, r.m_max.y - r.m_min.y, modelPerPaper,
                units, f / 3);
    return d;
}

ON_DetailView detailWithLock(const ON_DetailView& d0, bool locked)
{
    ON_DetailView d(d0);
    d.m_view.m_bLockedProjection = locked;
    return d;
}

ON_DetailView detailWithView(const ON_DetailView& d0, const std::string& view, const ON_BoundingBox& frame, ON::LengthUnitSystem units)
{
    ON_DetailView d(d0);
    const std::string name = canonicalViewName(view);
    if (name.empty()) return d;
    ON_3dVector dir, up;
    bool perspective = false;
    viewAxes(name, dir, up, perspective);
    const ON_BoundingBox r = detailRect(d);
    const double w = std::max(r.m_max.x - r.m_min.x, 1e-6), h = std::max(r.m_max.y - r.m_min.y, 1e-6);
    const ON_BoundingBox box = frame.IsValid() ? frame : defaultFrame();
    const ON_UUID id = copyId(d0.m_view.m_vp.ViewportId());
    if (perspective) {
        setPerspective(d, box, w, h);
    } else {
        const double s = detailScale(d0) > 0 ? detailScale(d0) : fittedScale(box, dir, up, w, h, units);
        setParallel(d, detailParallel(d0) ? detailCentre(d0) : box.Center(), dir, up, w, h, s, units, depthFor(box));
    }
    d.m_view.m_vp.ChangeViewportId(id);
    d.m_view.m_name = wide(name);
    return d;
}

ON_DetailView detailWithCamera(const ON_DetailView& d0, const ON_3dmView& view, double modelPerPaper, ON::LengthUnitSystem units)
{
    ON_DetailView d(d0);
    const ON_UUID id = copyId(d0.m_view.m_vp.ViewportId());
    const ON_BoundingBox r = detailRect(d);
    const double w = std::max(r.m_max.x - r.m_min.x, 1e-6), h = std::max(r.m_max.y - r.m_min.y, 1e-6);
    if (view.m_vp.IsParallelProjection() && modelPerPaper > 0) {
        double l = 0, rr = 0, b = 0, t = 0, n = 0, f = 0;
        view.m_vp.GetFrustum(&l, &rr, &b, &t, &n, &f);
        ON_DetailView tmp;
        tmp.m_view = view;
        setParallel(d, detailCentre(tmp), view.m_vp.CameraDirection(), view.m_vp.CameraUp(), w, h, modelPerPaper, units, f / 3);
    } else {
        d.m_view.m_vp = view.m_vp;
        d.m_page_per_model_ratio = 0;
    }
    d.m_view.m_vp.ChangeViewportId(id);
    return d;
}

std::string detailDisplayMode(const ON_DetailView& d)
{
    const ON_UUID m = d.m_view.m_display_mode_id;
    if (m == ON_StandardDisplayModeId::Shaded) return "Shaded";
    if (m == ON_StandardDisplayModeId::Ghosted) return "Ghosted";
    if (m == ON_StandardDisplayModeId::XrayShade) return "XRay";
    if (m == ON_StandardDisplayModeId::Monochrome) return "Monochrome";
    if (m == ON_StandardDisplayModeId::Pen) return "Pen";
    if (m == ON_StandardDisplayModeId::Technical) return "Technical";
    if (m == ON_StandardDisplayModeId::Artistic) return "Artistic";
    if (m == ON_StandardDisplayModeId::Rendered) return "Rendered";
    return "Wireframe";
}

ON_DetailView detailWithDisplayMode(const ON_DetailView& d0, const std::string& mode)
{
    ON_DetailView d(d0);
    const std::string m = lower(mode);
    d.m_view.m_display_mode_id = m == "shaded"       ? ON_StandardDisplayModeId::Shaded
                                 : m == "ghosted"    ? ON_StandardDisplayModeId::Ghosted
                                 : m == "xray"       ? ON_StandardDisplayModeId::XrayShade
                                 : m == "monochrome" ? ON_StandardDisplayModeId::Monochrome
                                 : m == "pen"        ? ON_StandardDisplayModeId::Pen
                                 : m == "technical"  ? ON_StandardDisplayModeId::Technical
                                 : m == "artistic"   ? ON_StandardDisplayModeId::Artistic
                                 : m == "rendered"   ? ON_StandardDisplayModeId::Rendered
                                                     : ON_StandardDisplayModeId::Wireframe;
    return d;
}

std::vector<ON_UUID> detailHiddenObjects(const ON_DetailView& d)
{
    std::vector<ON_UUID> out;
    for (const std::string& line : splitLines(userString(d, kHiddenObjectsKey))) {
        const ON_UUID id = ON_UuidFromString(line.c_str());
        if (ON_UuidIsNotNil(id)) out.push_back(id);
    }
    return out;
}

std::vector<std::string> detailHiddenLayers(const ON_DetailView& d) { return splitLines(userString(d, kHiddenLayersKey)); }

ON_DetailView detailWithHidden(const ON_DetailView& d0, const std::vector<ON_UUID>& objects, const std::vector<std::string>& layers)
{
    ON_DetailView d(d0);
    std::string a, b;
    std::set<ON_UUID, UuidLess> seen;
    for (const ON_UUID& id : objects) {
        if (!seen.insert(id).second) continue;
        char buf[64] = {};
        ON_UuidToString(id, buf);
        a += buf;
        a += '\n';
    }
    std::set<std::string> names;
    for (const std::string& l : layers)
        if (names.insert(l).second) b += l + '\n';
    d.SetUserString(kHiddenObjectsKey, a.empty() ? nullptr : static_cast<const wchar_t*>(wide(a)));
    d.SetUserString(kHiddenLayersKey, b.empty() ? nullptr : static_cast<const wchar_t*>(wide(b)));
    return d;
}

bool modelToPage(const ON_DetailView& d, ON::LengthUnitSystem units, ON_Xform& xf)
{
    if (!detailParallel(d) || !(d.m_page_per_model_ratio > 0)) return false;
    const ON_Viewport& vp = d.m_view.m_vp;
    ON_3dVector X = vp.CameraX(), Y = vp.CameraY();
    X.Unitize();
    Y.Unitize();
    const ON_3dPoint c = detailCentre(d);
    const ON_3dPoint m = detailRect(d).Center();
    const double s = d.m_page_per_model_ratio * mmPer(units);  // page mm per model unit
    xf = ON_Xform::ZeroTransformation;
    // page = m + s * ((p - c) . X, (p - c) . Y), z = 0
    xf.m_xform[0][0] = s * X.x, xf.m_xform[0][1] = s * X.y, xf.m_xform[0][2] = s * X.z;
    xf.m_xform[0][3] = m.x - s * (X.x * c.x + X.y * c.y + X.z * c.z);
    xf.m_xform[1][0] = s * Y.x, xf.m_xform[1][1] = s * Y.y, xf.m_xform[1][2] = s * Y.z;
    xf.m_xform[1][3] = m.y - s * (Y.x * c.x + Y.y * c.y + Y.z * c.z);
    xf.m_xform[3][3] = 1;
    return true;
}

int layerByFullName(const Document& doc, const std::string& name)
{
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (layerFullName(doc, i) == name) return i;
    return -1;
}

ON_BoundingBox modelFrame(const Document& doc)
{
    ON_BoundingBox box;
    for (const Object& o : doc.objects()) {
        if (ON_UuidIsNotNil(o.space) || o.hidden || !o.geometry || !doc.layerShown(o.layer) || !canShow(*o.geometry)) continue;
        box.Union(o.geometry->BoundingBox());
    }
    return box.IsValid() ? box : defaultFrame();
}

// ---------------------------------------------------------------- whole changes

std::vector<ObjectId> pageObjects(const Document& doc, const ON_UUID& page)
{
    std::vector<ObjectId> out;
    if (ON_UuidIsNil(page)) return out;
    for (const Object& o : doc.objects())
        if (o.space == page) out.push_back(o.id);
    return out;
}

std::vector<ObjectId> pageDetails(const Document& doc, const ON_UUID& page)
{
    std::vector<ObjectId> out;
    for (ObjectId id : pageObjects(doc, page))
        if (const Object* o = doc.find(id); o && isDetail(*o->geometry)) out.push_back(id);
    return out;
}

ON_UUID addPage(Document& doc, Page page)
{
    if (ON_UuidIsNil(page.id)) page.id = ON_CreateId();
    if (page.name.empty()) page.name = newPageName(doc);
    auto list = doc.pages();
    list.push_back(page);
    doc.setPages(std::move(list));
    return page.id;
}

std::vector<ObjectId> addStandardDetails(Document& doc, const ON_UUID& pageId, int count)
{
    std::vector<ObjectId> made;
    const Page* p = doc.page(pageId);
    if (!p || count <= 0) return made;
    const bool noMargins = p->left <= 0 && p->right <= 0 && p->top <= 0 && p->bottom <= 0;
    const double l = noMargins ? 10 : p->left, r = p->width - (noMargins ? 10 : p->right), b = noMargins ? 10 : p->bottom,
                 t = p->height - (noMargins ? 10 : p->top);
    const double gap = 5, mx = 0.5 * (l + r), my = 0.5 * (b + t);
    struct Cell {
        double x0, y0, x1, y1;
        const char* view;
    };
    std::vector<Cell> cells;
    switch (std::min(count, 4)) {
    case 1: cells = {{l, b, r, t, "Top"}}; break;
    case 2: cells = {{l, b, mx - gap / 2, t, "Top"}, {mx + gap / 2, b, r, t, "Front"}}; break;
    case 3:
        cells = {{l, b, mx - gap / 2, t, "Top"}, {mx + gap / 2, my + gap / 2, r, t, "Front"}, {mx + gap / 2, b, r, my - gap / 2, "Perspective"}};
        break;
    default:
        // As the four viewports are laid: Top, Perspective above; Front, Right below.
        cells = {{l, my + gap / 2, mx - gap / 2, t, "Top"},
                 {mx + gap / 2, my + gap / 2, r, t, "Perspective"},
                 {l, b, mx - gap / 2, my - gap / 2, "Front"},
                 {mx + gap / 2, b, r, my - gap / 2, "Right"}};
    }
    const ON_BoundingBox frame = modelFrame(doc);
    // Details of one drawing share one scale: the largest the parallel ones need.
    double scale = 0;
    for (const Cell& c : cells) {
        if (std::string(c.view) == "Perspective") continue;
        const ON_DetailView d = makeDetail(ON_2dPoint(c.x0, c.y0), ON_2dPoint(c.x1, c.y1), c.view, frame, doc.units());
        scale = std::max(scale, detailScale(d));
    }
    for (const Cell& c : cells) {
        const ON_DetailView d = makeDetail(ON_2dPoint(c.x0, c.y0), ON_2dPoint(c.x1, c.y1), c.view, frame, doc.units(), scale);
        const ObjectId id = doc.add(d);
        if (!id) continue;
        doc.setObjectSpace(id, pageId);
        made.push_back(id);
    }
    return made;
}

bool deletePage(Document& doc, const ON_UUID& page)
{
    if (!doc.page(page)) return false;
    for (ObjectId id : pageObjects(doc, page)) doc.remove(id);
    auto list = doc.pages();
    std::erase_if(list, [&](const Page& p) { return p.id == page; });
    doc.setPages(std::move(list));
    return true;
}

ON_UUID duplicatePage(Document& doc, const ON_UUID& page)
{
    const Page* p = doc.page(page);
    if (!p) return ON_nil_uuid;
    Page copy = *p;
    copy.id = ON_CreateId();
    copy.name = p->name + " copy";
    for (int n = 2; std::any_of(doc.pages().begin(), doc.pages().end(), [&](const Page& q) { return lower(q.name) == lower(copy.name); }); ++n)
        copy.name = p->name + " copy " + std::to_string(n);
    auto list = doc.pages();
    const auto at = std::find_if(list.begin(), list.end(), [&](const Page& q) { return q.id == page; });
    list.insert(at + 1, copy);
    doc.setPages(std::move(list));
    for (ObjectId id : pageObjects(doc, page)) {
        const Object o = *doc.find(id);
        std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o.geometry->Duplicate()));
        if (auto* d = ON_DetailView::Cast(g.get())) d->m_view.m_vp.ChangeViewportId(ON_CreateId());  // a detail of its own
        const ObjectId made = doc.add(*g, o.layer, &o.frame, true);
        if (!made) continue;
        doc.setObjectSpace(made, copy.id);
        doc.copyAttributes(made, o.linetype, o.name, o.color);
    }
    return copy.id;
}

bool movePage(Document& doc, const ON_UUID& page, int index)
{
    auto list = doc.pages();
    const auto at = std::find_if(list.begin(), list.end(), [&](const Page& q) { return q.id == page; });
    if (at == list.end()) return false;
    const Page p = *at;
    list.erase(at);
    index = std::clamp(index, 0, int(list.size()));
    list.insert(list.begin() + index, p);
    if (list == doc.pages()) return false;
    doc.setPages(std::move(list));
    return true;
}

ON_UUID importLayout(Document& to, const Document& from, const ON_UUID& pageId)
{
    const Page* p = from.page(pageId);
    if (!p) return ON_nil_uuid;
    Page page = *p;
    if (to.page(page.id)) page.id = ON_CreateId();
    const std::string base = page.name;
    for (int n = 2; std::any_of(to.pages().begin(), to.pages().end(), [&](const Page& q) { return lower(q.name) == lower(page.name); }); ++n)
        page.name = base + " (" + std::to_string(n) + ")";
    auto list = to.pages();
    list.push_back(page);
    to.setPages(std::move(list));
    for (ObjectId id : pageObjects(from, pageId)) {
        const Object& o = *from.find(id);
        // Its layer by full name (made when this model lacks it).
        int layer = layerByFullName(to, layerFullName(from, o.layer));
        if (layer < 0) {
            Layer l = from.layers()[size_t(o.layer)];
            l.parent = -1;
            l.linetype = -1;
            if (layerByFullName(to, l.name) >= 0) layer = layerByFullName(to, l.name);
            else layer = to.addLayer(l);
        }
        std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o.geometry->Duplicate()));
        if (auto* d = ON_DetailView::Cast(g.get())) {
            // A detail keeps its viewport id unless this model has it already.
            bool taken = false;
            for (const Object& q : to.objects())
                if (const auto* qd = asDetail(q.geometry.get()); qd && qd->m_view.m_vp.ViewportId() == d->m_view.m_vp.ViewportId()) taken = true;
            if (taken) d->m_view.m_vp.ChangeViewportId(ON_CreateId());
        }
        const ObjectId made = to.add(*g, layer, &o.frame, true);
        if (!made) continue;
        to.setObjectSpace(made, page.id);
        to.setObjectName(made, o.name);
        to.setObjectColor(made, o.color);
    }
    return page.id;
}

int changeSpace(Document& doc, const std::vector<ObjectId>& ids, ObjectId detail, bool toPage)
{
    const Object* dobj = doc.find(detail);
    const ON_DetailView* d = dobj ? asDetail(dobj->geometry.get()) : nullptr;
    ON_Xform xf;
    if (!d || !modelToPage(*d, doc.units(), xf)) return 0;
    const ON_UUID page = dobj->space;
    int moved = 0;
    if (toPage) {
        for (ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (!o || ON_UuidIsNotNil(o->space) || isDetail(*o->geometry)) continue;
            std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
            if (!g || !g->Transform(xf)) continue;
            if (!doc.replace(id, *g)) continue;
            doc.setObjectSpace(id, page);
            ++moved;
        }
        return moved;
    }
    // Back to the model: onto the plane through the detail's middle facing its camera.
    const ON_Viewport& vp = d->m_view.m_vp;
    ON_3dVector X = vp.CameraX(), Y = vp.CameraY();
    X.Unitize();
    Y.Unitize();
    const ON_3dPoint c = detailCentre(*d), m = detailRect(*d).Center();
    const double s = d->m_page_per_model_ratio * mmPer(doc.units());
    ON_Xform back = ON_Xform::ZeroTransformation;
    // model = c + ((x - m.x) X + (y - m.y) Y) / s
    for (int r = 0; r < 3; ++r) {
        const double xr = X[r] / s, yr = Y[r] / s;
        back.m_xform[r][0] = xr;
        back.m_xform[r][1] = yr;
        back.m_xform[r][3] = c[r] - xr * m.x - yr * m.y;
    }
    back.m_xform[3][3] = 1;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o || o->space != page || isDetail(*o->geometry)) continue;
        std::unique_ptr<ON_Geometry> g(ON_Geometry::Cast(o->geometry->Duplicate()));
        if (!g || !g->Transform(back)) continue;
        if (!doc.replace(id, *g)) continue;
        doc.setObjectSpace(id, ON_nil_uuid);
        ++moved;
    }
    return moved;
}

// ---------------------------------------------------------------- the file

ON_3dmView pageView(const Page& page, int number)
{
    ON_3dmView v;
    v.m_view_type = ON::page_view_type;
    v.m_name = wide(page.name);
    v.m_page_settings.m_page_number = number;
    v.m_page_settings.m_width_mm = page.width;
    v.m_page_settings.m_height_mm = page.height;
    v.m_page_settings.m_left_margin_mm = page.left;
    v.m_page_settings.m_right_margin_mm = page.right;
    v.m_page_settings.m_top_margin_mm = page.top;
    v.m_page_settings.m_bottom_margin_mm = page.bottom;
    // Looking straight down at the paper.
    ON_Viewport& vp = v.m_vp;
    const ON_3dPoint centre(0.5 * page.width, 0.5 * page.height, 0);
    vp.SetProjection(ON::parallel_view);
    vp.SetCameraLocation(centre + ON_3dVector(0, 0, 1000));
    vp.SetCameraDirection(-ON_3dVector::ZAxis);
    vp.SetCameraUp(ON_3dVector::YAxis);
    const double hw = 0.55 * page.width, hh = 0.55 * page.height;
    vp.SetFrustum(-hw, hw, -hh, hh, 1, 3000);
    vp.SetTargetPoint(centre);
    vp.ChangeViewportId(page.id);
    v.m_display_mode_id = ON_StandardDisplayModeId::Wireframe;
    return v;
}

std::optional<Page> pageFromView(const ON_3dmView& v)
{
    if (v.m_view_type != ON::page_view_type) return std::nullopt;
    Page p;
    p.id = v.m_vp.ViewportId();
    if (ON_UuidIsNil(p.id)) p.id = ON_CreateId();
    p.name = utf8(v.m_name);
    p.width = v.m_page_settings.m_width_mm > 0 ? v.m_page_settings.m_width_mm : 297;
    p.height = v.m_page_settings.m_height_mm > 0 ? v.m_page_settings.m_height_mm : 210;
    p.left = v.m_page_settings.m_left_margin_mm;
    p.right = v.m_page_settings.m_right_margin_mm;
    p.top = v.m_page_settings.m_top_margin_mm;
    p.bottom = v.m_page_settings.m_bottom_margin_mm;
    return p;
}

// ---------------------------------------------------------------- the document's side (declared in Document.h)

struct Document::DetailHideCache {
    struct Entry {
        const ON_Geometry* geometry = nullptr;
        size_t objects = 0, layers = 0;
        std::set<ObjectId> hidden;
        std::vector<bool> hiddenLayers;
    };
    std::map<ObjectId, Entry> entries;
};

const Page* Document::page(const ON_UUID& id) const
{
    if (ON_UuidIsNil(id)) return nullptr;
    for (const Page& p : m_pages)
        if (p.id == id) return &p;
    return nullptr;
}

void Document::setPages(std::vector<Page> list)
{
    if (list == m_pages) return;
    if (m_recording && !m_replaying) {
        Change c{Change::Kind::Pages};
        c.pagesBefore = m_pages;
        c.pagesAfter = list;
        m_current.changes.push_back(std::move(c));
    }
    m_pages = std::move(list);
    notify();
}

ON_UUID Document::currentPage() const { return page(m_currentPage) ? m_currentPage : ON_nil_uuid; }

void Document::setCurrentPage(const ON_UUID& id)
{
    const ON_UUID to = page(id) ? id : ON_nil_uuid;
    if (to == currentPage() && !m_activeDetail) return;
    m_currentPage = to;
    m_activeDetail = 0;
    m_detailReveal = false;
    clearSelection();
    notify();
}

ObjectId Document::activeDetail() const
{
    if (!m_activeDetail) return 0;
    const Object* o = find(m_activeDetail);
    const ON_UUID cur = currentPage();
    return o && ON_UuidIsNotNil(cur) && o->space == cur && isDetail(*o->geometry) ? m_activeDetail : 0;
}

void Document::setActiveDetail(ObjectId detail)
{
    const Object* o = detail ? find(detail) : nullptr;
    if (o && (!isDetail(*o->geometry) || ON_UuidIsNil(o->space))) return;
    if (o && o->space != currentPage()) m_currentPage = o->space;
    if ((o ? detail : 0) == activeDetail()) return;
    m_activeDetail = o ? detail : 0;
    m_detailReveal = false;
    clearSelection();
    notify();
}

Document::Space Document::space() const
{
    if (m_drawingSpace) return *m_drawingSpace;
    return {currentPage(), activeDetail()};
}

bool Document::hiddenInDetail(const Object& o, ObjectId detail) const
{
    const Object* dobj = find(detail);
    const ON_DetailView* d = dobj ? asDetail(dobj->geometry.get()) : nullptr;
    if (!d) return false;
    if (!m_detailHides) m_detailHides = std::make_shared<DetailHideCache>();
    auto& e = m_detailHides->entries[detail];
    if (e.geometry != dobj->geometry.get() || e.objects != m_objects.size() || e.layers != m_layers.size()) {
        e.geometry = dobj->geometry.get();
        e.objects = m_objects.size();
        e.layers = m_layers.size();
        e.hidden.clear();
        std::set<ON_UUID, UuidLess> ids;
        for (const ON_UUID& id : detailHiddenObjects(*d)) ids.insert(id);
        if (!ids.empty())
            for (const Object& q : m_objects)
                if (ids.count(q.uuid)) e.hidden.insert(q.id);
        e.hiddenLayers.assign(m_layers.size(), false);
        for (const std::string& name : detailHiddenLayers(*d))
            if (const int i = layerByFullName(*this, name); i >= 0) e.hiddenLayers[size_t(i)] = true;
    }
    if (e.hidden.count(o.id)) return true;
    for (int i = o.layer, guard = 0; i >= 0 && i < int(e.hiddenLayers.size()) && guard < 64; i = m_layers[size_t(i)].parent, ++guard)
        if (e.hiddenLayers[size_t(i)]) return true;
    return false;
}

bool Document::inSpace(const Object& o) const
{
    if (m_pages.empty() && ON_UuidIsNil(o.space)) return true;  // no pages: everything is the model
    const Space s = space();
    if (ON_UuidIsNil(s.page)) return ON_UuidIsNil(o.space);
    if (!s.detail) return o.space == s.page;
    if (ON_UuidIsNotNil(o.space)) return false;
    if (m_detailReveal && s.detail == activeDetail()) return true;  // ShowSelectedInDetail: the hidden ones shown
    return !hiddenInDetail(o, s.detail);
}

bool Document::setObjectSpace(ObjectId id, const ON_UUID& page)
{
    auto it = locate(id);
    if (it == m_objects.end() || it->space == page) return false;
    record(Change::Kind::Removed, *it);
    it->space = page;
    m_selected.erase(id);
    record(Change::Kind::Added, *it);
    notify();
    return true;
}

void Document::setDetailReveal(bool on)
{
    if (on == m_detailReveal) return;
    m_detailReveal = on;
    clearSelection();
    notify();
}

}  // namespace dn
