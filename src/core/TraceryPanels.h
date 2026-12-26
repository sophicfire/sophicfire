// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// What the Tracery commands show while they run (docs/commands/tracery.md section 18): the rows of their right-hand panel
// (PanelSpec; the options stay what is typed, so the command line and scripts are unchanged) and a ghost of the result,
// worked out when an option changes and only placed as the cursor moves.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/Command.h"

namespace dn::tracery {

struct MotifSpec;
struct Graph;

namespace panel {

using Row = PanelSpec::Row;
// `zero`: the option's word for 0 ("Auto"), shown at the slider's left end.
Row slider(const char* option, const char* label, const char* tip, double lo, double hi, int decimals, const char* zero = "");
// A length: from 0 (or a hundredth of `most`) to `most`, with decimals to suit.
Row length(const char* option, const char* label, const char* tip, double most, bool zeroOk, const char* zero = "");
Row choice(const char* option, const char* label, const char* tip, std::vector<std::string> choices, std::vector<std::string> names = {});
Row toggle(const char* option, const char* label, const char* tip);
Row gallery(const char* option, const char* label, const char* tip, std::vector<std::string> choices, std::shared_ptr<const std::vector<Row::Picture>> pictures, std::vector<std::string> names = {});
std::shared_ptr<const PanelSpec> panel(const char* command, const char* title, const char* icon, std::vector<Row> rows, std::string hint);

// The galleries' pictures, drawn by the commands' own constructions (made once).
std::shared_ptr<const std::vector<Row::Picture>> framePictures();
std::shared_ptr<const std::vector<Row::Picture>> motifPictures();
std::shared_ptr<const std::vector<Row::Picture>> motifExamplePictures();
std::shared_ptr<const std::vector<Row::Picture>> archPictures();
std::shared_ptr<const std::vector<Row::Picture>> mouldingPictures();

}  // namespace panel

// The Tracery command's panel as data, shared with the Tracery page of the panel column (docs/commands/tracery.md
// section 19.3; the user, 2026-12-25: the command's panel with its small pictures is the one that reads clearly): its
// rows (`examples`: with the row of examples first), the options that apply to a spec with their values as typed (a
// rectangle has a Height, an arch its Arch, Lights and Jambs ...), and one option's value taken into a spec (false with
// `why` when it is not one or the spec cannot be made with it).
// Roadmap 15, item 5: pictures = false leaves the galleries' pictures out (working them out takes about 80 ms the first
// time; a panel built with the window asks for them when it is shown).
std::vector<panel::Row> designRows(double big, bool examples, bool pictures = true);
// A small picture of a tracery for a list: a design's bars filled (as the galleries draw a motif), another graph's drawn
// curves as lines (its construction left out when it draws anything else). In the graph's own plane.
panel::Row::Picture thumbnail(const Graph& g);
std::vector<OptionState> designOptions(const MotifSpec& s);
bool setDesignOption(MotifSpec& s, const std::string& option, const std::string& value, std::string& why);

// The would-be result: shaded faces and lines.
struct Ghost {
    std::string key;  // what it was made from
    std::string why;  // why there is none
    std::vector<Preview::Mesh> meshes;
    std::vector<PreviewPolyline> lines;
    bool empty() const { return meshes.empty() && lines.empty(); }
    void clear() { *this = {}; }
    void add(const ON_Brep& b, const ON_Color& color);
    void add(const ON_Mesh& m, const ON_Color& color);
    void add(const ON_Curve& c);
    void show(Preview& pv, const ON_Xform* move = nullptr) const;
};
inline const ON_Color kGhostColor(196, 164, 112);

// Objects hidden while their ghost takes their place, and shown again (a cancelled command's own undo shows them too).
class Covered {
public:
    void hide(Document& doc, const std::vector<std::uint64_t>& ids);
    void show(Document& doc);

private:
    std::vector<std::pair<std::uint64_t, bool>> m_ids;  // and whether locked
};

// The command that opens a tracery object again, and its arguments: a design's Tracery, a pattern's TraceryField, a
// solid's TracerySolid (a double click on it); nothing for anything else.
std::optional<std::pair<std::string, std::string>> traceryAgainCommand(const Document& doc, std::uint64_t id);

}  // namespace dn::tracery
