// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Print and PrintDisplay (docs/commands/files_print.md): what goes on paper. A print is a list of sheets; a sheet is
// what one page of paper shows, in millimetres from its lower left corner: lines (paths), words (text) and pictures (a
// shaded part of a view). It is made here without the screen, then written to a vector PDF (writePdf, here) or drawn
// to a printer by the window.
//
// Lines print with their print width and colour (the object's, else its layer's; the default 0.18 mm, never thinner
// than 0.1 mm). A shaded view's surfaces print as a picture (made by the caller, who can draw them: see ShadedPicture),
// and its edges and curves as lines over it, cut where a surface in front hides them.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/Document.h"

namespace dn {

// ---- print widths and colours
constexpr double kDefaultPrintWidth = 0.18;  // mm: a line with no print width of its own or its layer's
constexpr double kThinnestPrintWidth = 0.1;  // mm: nothing prints thinner

enum class PrintColors { Display, PrintColor, Black };  // "Color", "PrintColor", "BlackWhite"

struct PrintPen {
    ON_Color color = ON_Color::Black;
    double width = kDefaultPrintWidth;  // mm
    bool print = true;                  // false: a print width below 0 (the object's or its layer's) leaves it out
};
// How an object prints: width from the object, else its layer, else 0.18 mm (at least 0.1 mm); colour by `colors`
// (Display: its display colour; PrintColor: its print colour, else its layer's, else its display colour; Black).
PrintPen printPen(const Document& doc, const Object& o, PrintColors colors = PrintColors::PrintColor);
// PrintDisplay (docs/commands/files_print.md): how many screen pixels wide a line of `widthMm` is drawn while the
// viewports show print widths: at `pixelsPerMm` of the screen, times `scale` (thicker to see them better), at least 1.
double printDisplayPixels(double widthMm, double pixelsPerMm, double scale = 1.0);
// PrintDisplay's switch for every viewport (not saved), and its Thickness (how much thicker than on paper).
struct PrintDisplayState {
    bool on = false;
    double thickness = 1.0;
};
PrintDisplayState& printDisplay();

// ---- a sheet
struct PrintPath {
    std::vector<ON_2dPoint> points;  // mm on the sheet
    ON_Color color = ON_Color::Black;
    double width = kDefaultPrintWidth;  // mm
    bool closed = false;
    bool filled = false;  // an arrow head: filled, no outline
    // Batch 57 (docs/commands/batch57_plan.md, 57D): a filled path's other rings (even-odd: a cut wall's door gap), and
    // a stroked path's dashes (on, off ... mm). Empty: as before.
    std::vector<std::vector<ON_2dPoint>> holes;
    std::vector<double> dash;
    std::string layer;  // batch 57: what it is (cut, near, poche, sheet ...): the SVG group it goes in
};
struct PrintText {
    std::string text;  // UTF-8, one line
    ON_2dPoint at;     // the left end of its baseline, mm
    double height = 2.5;  // capital letters' height, mm
    double angle = 0;     // radians, counterclockwise from the sheet's x
    ON_Color color = ON_Color::Black;
    bool bold = false;    // batch 57 (57D): Helvetica-Bold (other scripts drawn a little heavier)
    std::string layer;    // batch 57: the SVG group it goes in
};
struct PrintImage {
    ON_BoundingBox rect;  // where it lies, mm (z unused)
    int width = 0, height = 0;  // pixels
    std::vector<std::uint8_t> rgb;  // width * height * 3, rows from the top
};
struct PrintSheet {
    std::string name;
    double width = 297, height = 210;  // mm, as laid
    std::vector<PrintImage> images;     // drawn first,
    std::vector<PrintPath> paths;       // then the lines,
    std::vector<PrintText> texts;       // then the words
};

// ---- what is printed and how
enum class PrintArea { Window, Extents, Box };  // what the viewport shows; all shown objects; a box of the model (Box)
struct PrintOptions {
    PrintColors colors = PrintColors::PrintColor;
    PrintArea area = PrintArea::Window;
    ON_BoundingBox box;          // PrintArea::Box: two corners of a window on the model (picked in the view)
    double modelPerPaper = 0;    // a parallel view's scale, 1:n as n (model mm per paper mm); 0: fitted to the paper
    double margin = 10;          // mm round the printed view on the paper (a page prints its whole paper)
    int dpi = 300;               // shaded parts' pictures
};

// A picture of the shaded view `vp` (its frustum already the picture's shape), `width` x `height` pixels, as rows of
// RGB from the top. Given by the window (it can draw); none: shaded views print as wireframes.
using ShadedPicture = std::function<bool(const ON_Viewport& vp, const std::string& displayMode, int width, int height,
                                         std::vector<std::uint8_t>& rgb)>;

// A view of the model laid in a rectangle of the sheet: `vp` widened (never cropped) to the rectangle's shape about its
// middle, or set to `modelPerPaper` (parallel views) about its middle. What is printed in it (as the sheet's lines,
// words and picture) is added to `sheet`. `space`: the objects of a page's detail (Document::Space), else the model's.
struct PrintViewSpec {
    ON_Viewport vp;
    ON_BoundingBox rect;               // on the sheet, mm
    double modelPerPaper = 0;
    std::string displayMode = "Wireframe";
    std::optional<Document::Space> space;
};
// The viewport the rectangle shows (frustum shaped like the rectangle; at the scale when one is given).
ON_Viewport fittedViewport(const PrintViewSpec& v, ON::LengthUnitSystem units);
// Where a point of the model lands on the sheet through the fitted viewport (an unset point behind a perspective eye).
ON_2dPoint printProject(const ON_Viewport& fitted, const ON_BoundingBox& rect, const ON_3dPoint& p);
void addView(PrintSheet& sheet, const Document& doc, const PrintViewSpec& v, const PrintOptions& o,
             const ShadedPicture& picture = nullptr);
bool shadedMode(const std::string& displayMode);  // the modes printed as a picture with lines over it

// The current viewport on paper of `paperWidth` x `paperHeight` mm: its view inside the margins, by the options' area
// (Window: what `vp` shows; Extents: all shown objects; Box: the box's corners as seen in `vp`) and scale.
PrintSheet viewportSheet(const Document& doc, const ON_Viewport& vp, const std::string& displayMode, double paperWidth,
                         double paperHeight, const PrintOptions& o, const ShadedPicture& picture = nullptr);
// A page layout on its own paper, 1:1: its objects, and in each detail the model at the detail's scale and display mode.
PrintSheet pageSheet(const Document& doc, const Page& page, const PrintOptions& o, const ShadedPicture& picture = nullptr);
// Every page in tab order.
std::vector<PrintSheet> allPageSheets(const Document& doc, const PrintOptions& o, const ShadedPicture& picture = nullptr);

// ---- vector PDF
// The sheets as a PDF (one page each, its size the sheet's): lines as paths, words as text (Helvetica; other scripts
// in the reader's Chinese font), pictures as compressed images. The file's bytes.
std::string pdfBytes(const std::vector<PrintSheet>& sheets);
bool writePdf(const std::vector<PrintSheet>& sheets, const std::string& pathUtf8, std::string* error = nullptr);

}  // namespace dn
