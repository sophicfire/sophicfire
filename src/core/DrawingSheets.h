// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Batch 57, card 57C (docs/commands/batch57_plan.md, "57C 图纸"): sheets. A sheet is a piece of paper (A0 to A4, either
// way round) with a border, a title block (project, sheet title, number, scale, date, author, page) and a scale bar, on
// which are placed: card 57A's drawings at their own scale (true scale on paper), card 51D's diagram views fitted into a
// cell (vector, in their own style), and pictures. Laid out by itself (rows from the top left, the title block kept
// clear) unless an item says where it goes. Kept with the drawings in the document text (core/ArchDrawings.h, Set).
//
// A sheet is drawn again from the model each time (its drawings and diagrams are): renderSheet gives core/Print.h's
// PrintSheet, which card 57D writes as PDF pages, SVG files or pictures. No Qt here.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/ArchDrawings.h"
#include "core/Print.h"

namespace dn::drawings {

struct PaperSpec {
    std::string name;      // A0 .. A4
    double width = 841, height = 594;  // mm, landscape
};
const std::vector<PaperSpec>& papers();
const PaperSpec* findPaper(const std::string& name);  // any case

// What the core cannot do itself, given by the window (src/MainWindowDrawings.cpp): read a picture file (rows of RGB
// from the top), and paint a sheet as a PNG file at `dpi`.
using PictureReader = std::function<bool(const std::string& path, int& width, int& height, std::vector<std::uint8_t>& rgb)>;
using PictureWriter = std::function<bool(const PrintSheet& sheet, const std::string& path, int dpi, std::string* why)>;
void setPictureHooks(PictureReader read, PictureWriter write);
const PictureReader& pictureReader();
const PictureWriter& pictureWriter();

struct SheetSources {
    PictureReader image;  // empty: pictureReader()
};

struct PlacedItem {
    std::string name;      // the view's name, or the picture's file name
    std::string kind;      // plan, section, elevation, diagram, image
    ON_BoundingBox rect;   // on the paper, mm (z 0)
    int scale = 0;         // a drawing's 1:n (0: fitted)
    double seconds = 0;    // to draw it
};

struct RenderedSheet {
    PrintSheet page;
    std::vector<PlacedItem> placed;
    std::vector<std::string> notes;    // what could not be placed or drawn, and why ("1F Plan at 1:100 needs ...")
    std::string scaleText;             // the title block's scale ("1:100", or "as shown")
    double seconds = 0;
    bool ok = false;
};

// The sheet drawn now. `index` / `count`: its page number of how many (the title block's "1 / 2").
RenderedSheet renderSheet(const Document& doc, const Set& set, const SheetDef& sheet, const SheetSources& src = {},
                          int index = 0, int count = 1);
// Every sheet of the set (all when `names` is empty), in order.
std::vector<RenderedSheet> renderSheets(const Document& doc, const Set& set, const std::vector<std::string>& names = {},
                                        const SheetSources& src = {});

// A drawing as paper items (lines, fills as filled paths with their holes, words) on `page`, its box's lower left at
// `at` (mm).
void addDrawing(PrintSheet& page, const Drawing& d, const ON_2dPoint& at);

// Card 57C: a sheet put on a page layout (DrawingSheet Layout=): a page named as the sheet (made when missing, its paper
// set), its paper-space objects of an earlier placing taken away, then the sheet's lines as curves with their print
// widths, its fills as solid hatches and its words as text, on the layer "Sheets::<name>". Pictures are left out. The
// page's id.
ON_UUID toLayout(Document& doc, const RenderedSheet& r, const std::string& name, int* objects = nullptr);

// ---- card 57D: written out
// A sheet as SVG: millimetres (its viewBox the paper), lines grouped by what they are (cut, near, far, hidden, dim ...),
// fills even-odd, dashes as dash arrays, words as text, pictures embedded as PNG.
std::string sheetSvg(const PrintSheet& page);
// The sheets written to `path` by its ending: .pdf one page each (vector, true scale); .svg and .png one file each
// ("name-1.svg", "name-2.svg" ... when there are several; .png through pictureWriter() at `dpi`). The files written.
bool writeSheets(const std::vector<RenderedSheet>& sheets, const std::string& path, std::vector<std::string>* written = nullptr,
                 std::string* why = nullptr, int dpi = 100);

// ---- card 57E: the drawings tool's work (MCP drawings, src/McpDrawings.h; tested without a window)
// make_set: a plan of every floor with something cut (or those named), sections across and along the building, the
// elevations asked, a 51D axon diagram view; on sheet A-101 (plans, axon) and A-201 (sections, elevations); the scale the
// largest of 1:50 ... 1:1000 at which each sheet places everything (unless given). Drawings and sheets of the same names
// are replaced.
struct MakeSetOptions {
    std::vector<std::string> levels;   // empty: all
    int sections = 2;
    std::vector<std::string> elevations{"south", "east"};
    bool axon = true;
    std::string paper = "A1";
    int scale = 0;                     // 0: the largest that fits
    bool replace = true;
    std::string project;
    Annotate annotate;
};
struct MadeSet {
    std::vector<std::string> views, diagrams, sheets, notes;
    double seconds = 0;
};
MadeSet makeSet(Document& doc, const MakeSetOptions& o);

struct RequestHooks {
    bool ai = false;  // from MCP: the steps are named "[AI] drawings <op>"
};
struct Reply {
    bool ok = false;
    std::string error, text;
    std::optional<PrintSheet> picture;     // image=true: the drawing or the first sheet
    std::vector<std::string> written;      // the files written
};
// One call of the tool: req is its arguments (op = list, create, change, delete, draw, export, make_set). The changes go
// into the open undo step (the window opens one).
Reply request(Document& doc, const json::Value& req, const RequestHooks& hooks = {});

}  // namespace dn::drawings
