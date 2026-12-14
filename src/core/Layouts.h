// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Page layouts and details (docs/commands/layouts_details.md): pages of paper (Document::pages) with their own objects
// in page space, and details: windows on the model laid on a page, each looking at it its own way at its own scale.
//
// A detail is an object on its page whose geometry is an ON_DetailView (as Rhino keeps it in the 3dm file): its
// rectangle on the paper (millimetres), the view of the model it shows, and its scale as paper millimetres per model
// millimetre. The objects and layers hidden in one detail only are kept on it too (as user strings of its geometry), so
// hiding there changes nothing on the objects themselves.

#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/LayerNames.h"

namespace dn {

// ---- paper
struct PaperSize {
    std::string name;
    double width = 0, height = 0;  // portrait, mm
};
// A0 to A4, A5, B4, B5, Letter, Legal, Tabloid.
const std::vector<PaperSize>& paperSizes();
const PaperSize* findPaperSize(const std::string& name);  // any case
// The size's name for a page laid either way ("A3"), or "Custom".
std::string paperSizeName(double width, double height);
// "Page 1", "Page 2" ...: the first such name no page has.
std::string newPageName(const Document& doc);

// ---- scales: model millimetres per paper millimetre (1:50 is 50, 2:1 is 0.5)
// The common ones offered in a list: 10:1 ... 1:1 ... 1:10000.
const std::vector<double>& commonScales();
// "1:50", "1:1", "2:1"; the meaning spelled out in the card's way: "1 mm = 50 mm" (scaleMeaning).
std::string scaleText(double modelPerPaper);
std::string scaleMeaning(double modelPerPaper);
// "1:50", "50", "2:1", "1 mm = 50 mm", "1=50": model millimetres per paper millimetre; nullopt when not a scale.
std::optional<double> parseScale(const std::string& text);
// The common scale just at or above `modelPerPaper` (what fits once rounded to a usual one).
double roundedUpScale(double modelPerPaper);

// ---- details
const ON_DetailView* asDetail(const ON_Geometry* g);
inline bool isDetail(const ON_Geometry& g) { return asDetail(&g) != nullptr; }
// Its rectangle on the page.
ON_BoundingBox detailRect(const ON_DetailView& d);
// Model mm per paper mm; 0 for a perspective detail (no scale).
double detailScale(const ON_DetailView& d);
bool detailParallel(const ON_DetailView& d);
// The point of the model in the middle of the detail.
ON_3dPoint detailCentre(const ON_DetailView& d);
bool detailLocked(const ON_DetailView& d);
// Its view's name ("Top", "Front", "Perspective" ...).
std::string detailViewName(const ON_DetailView& d);
// The views a detail can be set to: Top, Bottom, Front, Back, Right, Left, Perspective.
const std::vector<std::string>& detailViewNames();
// A detail between the page points a and b, looking at the model as `view` does, at `frame` (a box of the model, its
// middle in the middle of the detail). `modelPerPaper` 0: the scale that fits the box, rounded up to a common one.
ON_DetailView makeDetail(const ON_2dPoint& a, const ON_2dPoint& b, const std::string& view, const ON_BoundingBox& frame,
                         ON::LengthUnitSystem units, double modelPerPaper = 0);
// The same detail at another scale (its middle kept); a perspective detail is returned as it is.
ON_DetailView detailWithScale(const ON_DetailView& d, double modelPerPaper, ON::LengthUnitSystem units);
ON_DetailView detailWithLock(const ON_DetailView& d, bool locked);
// Looking as another view does (its scale kept, a perspective one fitted to `frame`).
ON_DetailView detailWithView(const ON_DetailView& d, const std::string& view, const ON_BoundingBox& frame,
                             ON::LengthUnitSystem units);
// Its camera taken from a viewport's view (a detail worked in), at `modelPerPaper` (parallel views).
ON_DetailView detailWithCamera(const ON_DetailView& d, const ON_3dmView& view, double modelPerPaper, ON::LengthUnitSystem units);
// Its display mode: "Wireframe", "Shaded" ... (by the standard ids Rhino uses), set and read.
std::string detailDisplayMode(const ON_DetailView& d);
ON_DetailView detailWithDisplayMode(const ON_DetailView& d, const std::string& mode);
// The objects (by their ids) and layers (by full name, "Parent::Child") hidden in this detail only.
std::vector<ON_UUID> detailHiddenObjects(const ON_DetailView& d);
std::vector<std::string> detailHiddenLayers(const ON_DetailView& d);
ON_DetailView detailWithHidden(const ON_DetailView& d, const std::vector<ON_UUID>& objects, const std::vector<std::string>& layers);
// From the model to the page through a parallel detail: the model flattened onto the view's plane, scaled, its middle at
// the detail's middle. False for a perspective detail.
bool modelToPage(const ON_DetailView& d, ON::LengthUnitSystem units, ON_Xform& xf);
// The layer of a full name ("Parent::Child", as LayerNames.h's layerFullName gives it); -1: none.
int layerByFullName(const Document& doc, const std::string& name);
// The box of the model's shown objects (to frame new details); a 100 mm box at the origin when there are none.
ON_BoundingBox modelFrame(const Document& doc);

// ---- whole changes (made inside the document's undo step)
// The page's objects (its details among them), and its details, in document order.
std::vector<ObjectId> pageObjects(const Document& doc, const ON_UUID& page);
std::vector<ObjectId> pageDetails(const Document& doc, const ON_UUID& page);
// Adds the page at the end (an id made when it has none); its id.
ON_UUID addPage(Document& doc, Page page);
// Lays `count` details (0 to 4) out inside the page's margins (10 mm in when it has none): one Top; Top and Front; Top,
// Front and Perspective; Top, Perspective, Front and Right as the four viewports are.
std::vector<ObjectId> addStandardDetails(Document& doc, const ON_UUID& page, int count);
// The page and its objects gone.
bool deletePage(Document& doc, const ON_UUID& page);
// A copy after it ("<name> copy"), with copies of its objects; its id.
ON_UUID duplicatePage(Document& doc, const ON_UUID& page);
// Moves the page to `index` in the tab order.
bool movePage(Document& doc, const ON_UUID& page, int index);
// ImportLayout: a page of `from` added to `to` (named apart when the name is taken) with its objects and details; its id.
ON_UUID importLayout(Document& to, const Document& from, const ON_UUID& page);
// ChangeSpace: objects of the model to the page through the detail (toPage), or objects of the detail's page to the
// model through it. How many moved.
int changeSpace(Document& doc, const std::vector<ObjectId>& ids, ObjectId detail, bool toPage);

// ---- the file: a page as Rhino's page view (its number in the tab order), and back.
ON_3dmView pageView(const Page& page, int number);
std::optional<Page> pageFromView(const ON_3dmView& view);

}  // namespace dn
