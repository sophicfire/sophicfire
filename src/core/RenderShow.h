// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-SHOW (docs/commands/render_window.md): the render window's presentation. A list of stops, each one of the
// document's named views (the views themselves stay in the named views list: a stop only names one) with what the
// render window shows there: a scene, the sun's hour, a layer state (layers it turns off are hidden in the render
// window only), ready materials for some objects, a title and a caption, how long it stays, how the camera gets there
// (a glide, a cut, a fade) and what moves while it stays (a slow turn, a walk forward, the sun going round, or the
// user's own walk). Kept as the document text kShowKey (JSON), changed as an undo step.
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace dn {
class Document;
struct ShadowSettings;
}

namespace dn::render {

inline constexpr const char* kShowKey = "sophicfire.render.show";

struct ShowStop {
    std::string view;               // a named view's name
    std::string title, caption;
    double hold = 4;                // seconds it stays (after the camera got there)
    std::string transition = "glide";  // glide, cut, fade
    double glide = 2.5;             // seconds of the glide or the fade
    std::string scene;              // a built-in scene's name; empty: the document's own
    std::optional<double> sun;      // the sun's hour (local time, the Sun settings' day and place); none: as set
    std::optional<double> sunTo;    // with animate=sun: the hour it goes to while it stays
    std::string layerState;         // a saved layer state's name; empty: the layers as they are
    std::vector<std::pair<std::string, std::string>> materials;  // (what: a layer, a name, a word ...; a ready material)
    std::string animate;            // "", spin, dolly, sun
    bool walk = false;              // "walk here": the user walks from the view until they go on
    // Card SHOW-BOARD (docs/commands/presentation_board.md): the section it is in ("Arrival"); stops next to each other
    // with the same name are one section. Empty: none. It changes nothing in how the show plays.
    std::string section;
    bool operator==(const ShowStop&) const = default;
};

struct Show {
    std::vector<ShowStop> stops;
    bool autoplay = true;  // goes on by itself after each stop's hold (keys and clicks go on sooner)
    bool loop = false;     // after the last stop, the first again
    bool operator==(const Show&) const = default;
};

// The words a transition and an animation can be; a stop read from text keeps only these.
bool validTransition(const std::string& t);
bool validAnimate(const std::string& a);

std::string showJson(const Show& s);
// The show in `text`; an empty show for empty text, nothing (and `why`) for text that is not a show.
std::optional<Show> parseShow(const std::string& text, std::string* why = nullptr);
// The document's show (empty when it has none or its text cannot be read).
Show documentShow(const Document& doc);

// One stop's fields set from JSON fields ({"view", "title", "caption", "hold", "transition", "glide", "scene", "sun",
// "sun_to", "layer_state", "materials": {what: material} or [[what, material]], "animate", "walk"}); false and `why`
// for a value of the wrong kind or an unknown word. Fields not given stay as they are.
bool applyStopFields(ShowStop& stop, const std::string& fieldsJson, std::string* why);
std::string stopJson(const ShowStop& stop);

// Card SHOW-BOARD: the show as sections, each a run of stops with the same section name.
struct ShowSection {
    std::string name;  // empty: stops in no section
    int first = 0, count = 0;
    double seconds = 0;
};
std::vector<ShowSection> showSections(const Show& show);
bool hasSections(const Show& show);  // some stop is in a named one
// How long stop `i` takes, and the whole show, as a video of it does (RenderWindow::recordShow): the way there (none for
// the first stop and a cut) and the time it stays, half a second at least.
double stopSeconds(const Show& show, int i);
double showSeconds(const Show& show);
// Stop `from` moved to before stop `before` (0 to the number of stops, counted with the stop still in its place), into
// `section`. False when nothing changes. The answer's place is in `at`.
bool moveStop(Show& show, int from, int before, const std::string& section, int* at = nullptr);
// Section `which` (of showSections) moved whole to before section `before` (0 to their number).
bool moveSection(Show& show, int which, int before);
bool renameSection(Show& show, int which, const std::string& name);
// A section of this name from stop `at` to the end of the section it was in.
bool startSection(Show& show, int at, const std::string& name);

// The sun a stop shows, on `settings`' day and place: the ways to it (page directions: Y up), one for an hour, for
// animate=sun one after another at equal times of the day. Only while it is up: hours with the sun down are left out, and
// with none left `path` is empty (the stop shows the sun as it is without one).
struct StopSun {
    std::vector<std::array<double, 3>> path;
    double from = 0, to = 0;    // the hours `path` starts and ends at
    bool cut = false;           // some of what was asked has the sun down
    std::optional<std::array<double, 2>> up;  // when the sun is up that day: from, to; nothing: never
};
StopSun stopSun(const ShowStop& stop, const ShadowSettings& settings);
// The built-in scene the stop shows when its lights are its own, whatever the sun (Studio, Night); empty: another.
std::string sceneWithoutSun(const Document& doc, const ShowStop& stop);

// What a picture of stop `i` depends on: its settings (not its texts and times), the sun's way then, its named view, the scene's code, the
// layer state and the model (`model`: modelStamp). The same key: the same picture.
std::string stopPictureKey(const Document& doc, const Show& show, int i, const std::string& model);
// A number that changes when what is drawn of the model does: objects, their places, layers, colours and user text.
std::string modelStamp(const Document& doc);

// Layers a layer state turns off (full names, "Parent::Child"); empty when there is no such state.
std::vector<std::string> layersHiddenBy(const Document& doc, const std::string& layerState, bool* found = nullptr);

}  // namespace dn::render
