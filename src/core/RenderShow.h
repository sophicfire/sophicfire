// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card THREE-SHOW (docs/commands/render_window.md): the render window's presentation. A list of stops, each one of the
// document's named views (the views themselves stay in the named views list: a stop only names one) with what the
// render window shows there: a scene, the sun's hour, a layer state (layers it turns off are hidden in the render
// window only), ready materials for some objects, a title and a caption, how long it stays, how the camera gets there
// (a glide, a cut, a fade) and what moves while it stays (a slow turn, a walk forward, the sun going round, or the
// user's own walk). Kept as the document text kShowKey (JSON), changed as an undo step.
#include <optional>
#include <string>
#include <vector>

namespace dn {
class Document;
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

// Layers a layer state turns off (full names, "Parent::Child"); empty when there is no such state.
std::vector<std::string> layersHiddenBy(const Document& doc, const std::string& layerState, bool* found = nullptr);

}  // namespace dn::render
