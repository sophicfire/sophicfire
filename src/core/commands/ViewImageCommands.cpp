// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19, views_windows card (docs/commands/views_windows.md): Picture, BackgroundBitmap, PerspectiveMatch and
// EarthAnchorPoint. The pictures themselves are drawn by the window; these place them, and match the camera to a photo.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "core/PointInput.h"
#include "core/Command.h"
#include "core/DocSettings.h"
#include "core/ViewImages.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step finished(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

Prompt makePrompt(std::string text, std::vector<OptionState> options = {})
{
    Prompt p;
    p.text = std::move(text);
    p.options = std::move(options);
    return p;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmed(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    s = s.substr(a);
    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

// "Name=Value" or "Name" typed: whether it names `option` (a prefix of two letters or more, any case); `value` gets what
// follows "=".
bool names(const std::string& text, const char* option, std::string* value = nullptr)
{
    const auto eq = text.find('=');
    const std::string word = lower(trimmed(text.substr(0, eq)));
    const std::string full = lower(option);
    if (word.size() < 2 || full.rfind(word, 0) != 0) return false;
    if (value) *value = eq == std::string::npos ? std::string() : trimmed(text.substr(eq + 1));
    return true;
}

std::optional<double> number(const std::string& s)
{
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::string fmt(double v, int decimals = 2)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

// A picture file: given (typed or as the command's options), or asked for in a window. Nothing: still to be typed.
std::optional<std::string> pictureFile(CommandContext& ctx, const std::string& given, bool& cancel)
{
    cancel = false;
    std::string path = trimmed(given);
    if (!path.empty()) return path;
    if (ctx.askImageToOpen && ctx.windows()) {
        const auto p = ctx.askImageToOpen();
        if (!p) cancel = true;
        return p;
    }
    return std::nullopt;
}

// The picture's height over its width (0 when it cannot be told: no reader), or nothing when it cannot be read.
std::optional<double> pictureAspect(CommandContext& ctx, const std::string& path)
{
    if (!ctx.readColourImage) return 0.0;
    const auto img = ctx.readColourImage(path);
    if (!img || img->width <= 0 || img->height <= 0) return std::nullopt;
    return double(img->height) / double(img->width);
}

// Two corners on the construction plane for a picture of `aspect` (both Picture and BackgroundBitmap Place).
struct Corners {
    std::optional<ON_3dPoint> first;
    PreviewPolyline outline(const CommandContext& ctx, const ON_3dPoint& cursor, double aspect) const
    {
        ON_Plane plane;
        double w = 0, h = 0;
        if (!first || !pictureRectangle(ctx.cplane, *first, cursor, aspect, plane, w, h)) return {};
        const auto c = rectangleCorners(plane, w, h);
        return {c[0], c[1], c[2], c[3], c[0], c[2]};  // with a diagonal, as a picture frame
    }
};

// ---------------------------------------------------------------- Picture

class PictureCommand : public Command {
public:
    const char* name() const override { return "Picture"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        bool cancel = false;
        if (const auto p = pictureFile(ctx, args, cancel)) return opened(ctx, *p);
        if (cancel) return cancelled();
        return cont(filePrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_path.empty()) {
            if (in.kind == Input::Kind::Text && !in.text.empty()) return opened(ctx, in.text);
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(filePrompt());
        }
        ON_3dPoint at = in.point;
        if (in.kind == Input::Kind::Text) {
            std::string v;
            if (names(in.text, "KeepAspect", &v)) {
                m_keep = v.empty() ? !m_keep : lower(v).rfind("y", 0) == 0;
                return cont(prompt());
            }
            // Card 77G: a corner typed (x,y,z; run_command types its points) counts as a clicked one.
            const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!p) return cont(prompt(), "Pick a corner, or KeepAspect.");
            at = *p;
            ctx.lastPoint = p;
        } else if (in.kind == Input::Kind::Enter) {
            return cancelled();
        } else if (in.kind != Input::Kind::Point) {
            return cont(prompt());
        }
        if (!m_corners.first) {
            m_corners.first = at;
            return cont(prompt());
        }
        ON_Plane plane;
        double w = 0, h = 0;
        if (!pictureRectangle(ctx.cplane, *m_corners.first, at, aspect(), plane, w, h)) return cont(prompt(), "The corners give no area.");
        std::unique_ptr<ON_Brep> b(newPictureSurface(plane, w, h, m_path));
        if (!b) return cancelled("The picture could not be made.");
        const ObjectId id = ctx.doc.add(*b);
        if (!id) return cancelled("The picture could not be made.");
        ctx.doc.clearSelection();
        ctx.doc.setSelection({id});
        return finished("Picture: " + lengthText(ctx.doc, w) + " x " + lengthText(ctx.doc, h) + ".");
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_corners.first) {
            pv.markers.push_back(*m_corners.first);
            if (auto o = m_corners.outline(ctx, cursor, aspect()); !o.empty()) pv.shapes.push_back(std::move(o));
        }
        return pv;
    }

private:
    double aspect() const { return m_keep ? m_aspect : 0.0; }
    Prompt filePrompt() const { return makePrompt("Picture file to place", {}); }
    Prompt prompt() const
    {
        Prompt p = makePrompt(m_corners.first ? "Other corner of the picture" : "First corner of the picture", {{"KeepAspect", m_keep ? "Yes" : "No"}});
        if (m_corners.first) p.orthoFrom = *m_corners.first;
        return p;
    }
    Step opened(CommandContext& ctx, const std::string& path)
    {
        const std::string p = trimmed(path);
        const auto a = pictureAspect(ctx, p);
        if (!a) return cancelled("The picture " + p + " cannot be read.");
        m_path = p;
        m_aspect = *a;
        m_keep = *a > 0;
        return cont(prompt());
    }
    std::string m_path;
    double m_aspect = 0;
    bool m_keep = true;
    Corners m_corners;
};

// ---------------------------------------------------------------- BackgroundBitmap

class BackgroundBitmapCommand : public Command {
public:
    const char* name() const override { return "BackgroundBitmap"; }
    bool recordsUndo() const override { return false; }  // the viewport's, not the model's
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.viewBitmap || !ctx.setViewBitmap) return cancelled("BackgroundBitmap needs a viewport.");
        if (!trimmed(args).empty()) {
            const std::string a = trimmed(args);
            const auto space = a.find(' ');
            Step s = choose(ctx, a.substr(0, space));
            // Card 39A: Grayscale given with the name (the menu item) switches it and ends; at the prompt it goes on.
            if (space == std::string::npos && s.state == Step::State::Continue && m_mode == Mode::Choose && names(a, "Grayscale") &&
                s.message.empty()) {
                const auto b = ctx.viewBitmap();
                return finished(b && b->gray ? "Background bitmap in grayscale." : "Background bitmap in colour.");
            }
            if (space == std::string::npos || s.state != Step::State::Continue) return s;
            return input(ctx, Input::typed(trimmed(a.substr(space + 1))));
        }
        return cont(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& typedIn) override
    {
        if (typedIn.kind == Input::Kind::Escape) return cancelled();
        // Card 39M2d: where it asks for a point, a typed x,y,z is that point (MCP types its points).
        Input in = typedIn;
        if (in.kind == Input::Kind::Text &&
            (m_mode == Mode::Place || m_mode == Mode::Align || m_mode == Mode::Move || m_mode == Mode::Scale))
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) {
                in = Input::picked(*p);
                ctx.lastPoint = p;
            }
        switch (m_mode) {
        case Mode::Choose:
            if (in.kind == Input::Kind::Text) return choose(ctx, in.text);
            return finished();
        case Mode::File:
            if (in.kind == Input::Kind::Text && !in.text.empty()) return opened(ctx, in.text);
            if (in.kind == Input::Kind::Enter) return cancelled();
            return cont(prompt(ctx));
        case Mode::Place: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            if (!m_corners.first) {
                m_corners.first = in.point;
                return cont(prompt(ctx));
            }
            ViewBitmap b;
            b.path = m_path;
            if (!pictureRectangle(ctx.cplane, *m_corners.first, in.point, m_aspect, b.plane, b.width, b.height))
                return cont(prompt(ctx), "The corners give no area.");
            if (!ctx.setViewBitmap(b)) return cancelled("No viewport to put it in.");
            return finished("Background bitmap placed: " + lengthText(ctx.doc, b.width) + " x " + lengthText(ctx.doc, b.height) + ".");
        }
        case Mode::Move:
        case Mode::Scale: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            m_align.push_back(in.point);
            if (m_align.size() < (m_mode == Mode::Move ? 2u : 3u)) return cont(prompt(ctx));
            auto b = ctx.viewBitmap();
            if (!b || b->screen) return cancelled("No background bitmap on a plane here.");
            if (m_mode == Mode::Move) {
                b->plane.origin = b->plane.origin + (m_align[1] - m_align[0]);
                b->plane.UpdateEquation();
            } else {
                const double from = m_align[0].DistanceTo(m_align[1]), to = m_align[0].DistanceTo(m_align[2]);
                if (!(from > 1e-12) || !(to > 1e-12)) return cancelled("The scale is zero.");
                const double k = to / from;
                const ON_3dPoint base = b->plane.ClosestPointTo(m_align[0]);
                b->plane.origin = base + k * (b->plane.origin - base);
                b->plane.UpdateEquation();
                b->width *= k;
                b->height *= k;
            }
            ctx.setViewBitmap(*b);
            return finished(m_mode == Mode::Move ? "Background bitmap moved." : "Background bitmap scaled.");
        }
        case Mode::Extract: {
            if (in.kind != Input::Kind::Text || in.text.empty()) return cancelled();
            return extractTo(ctx, in.text);
        }
        case Mode::Align: {
            if (in.kind == Input::Kind::Enter) return cancelled();
            if (in.kind != Input::Kind::Point) return cont(prompt(ctx));
            m_align.push_back(in.point);
            if (m_align.size() < 4) return cont(prompt(ctx));
            auto b = ctx.viewBitmap();
            if (!b || b->screen) return cancelled("No background bitmap on a plane here.");
            if (!alignViewBitmap(*b, m_align[0], m_align[1], m_align[2], m_align[3])) return cancelled("The two points on the bitmap are the same.");
            ctx.setViewBitmap(*b);
            return finished("Background bitmap aligned.");
        }
        }
        return cancelled();
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_mode == Mode::Place && m_corners.first) {
            pv.markers.push_back(*m_corners.first);
            if (auto o = m_corners.outline(ctx, cursor, m_aspect); !o.empty()) pv.shapes.push_back(std::move(o));
        }
        if (m_mode == Mode::Move || m_mode == Mode::Scale) {
            for (const ON_3dPoint& p : m_align) pv.markers.push_back(p);
            if (!m_align.empty()) pv.guides.push_back({m_align.front(), cursor});
        }
        if (m_mode == Mode::Align) {
            for (const ON_3dPoint& p : m_align) pv.markers.push_back(p);
            if (m_align.size() == 1 || m_align.size() == 3) pv.guides.push_back({m_align.back(), cursor});
            if (m_align.size() >= 2) pv.guides.push_back({m_align[0], m_align[1]});
        }
        return pv;
    }

private:
    enum class Mode { Choose, File, Place, Align, Move, Scale, Extract };
    Prompt prompt(const CommandContext& ctx) const
    {
        switch (m_mode) {
        case Mode::File: return makePrompt("Background bitmap file", {});
        case Mode::Place: {
            Prompt p = makePrompt(m_corners.first ? "Other corner of the bitmap" : "First corner of the bitmap", {});
            if (m_corners.first) p.orthoFrom = *m_corners.first;
            return p;
        }
        case Mode::Align: {
            static const char* const texts[] = {"Base point on the bitmap", "Reference point on the bitmap", "Base point in the model",
                                                "Reference point in the model"};
            return makePrompt(texts[std::min<size_t>(m_align.size(), 3)], {});
        }
        case Mode::Move: return makePrompt(m_align.empty() ? "Point to move from" : "Point to move to", {});
        case Mode::Scale: {
            static const char* const texts[] = {"Base point", "First reference point", "Second reference point"};
            return makePrompt(texts[std::min<size_t>(m_align.size(), 2)], {});
        }
        case Mode::Extract: return makePrompt("File to save the bitmap to", {});
        case Mode::Choose: break;
        }
        const auto b = ctx.viewBitmap ? ctx.viewBitmap() : std::nullopt;
        Prompt p = makePrompt(b ? "Background bitmap option" : "Background bitmap option (none placed in this viewport)", {{"Place", ""}});
        if (b) {
            p.options.push_back({"Remove", ""});
            p.options.push_back({b->hidden ? "Show" : "Hide", ""});
            if (!b->screen) {
                p.options.push_back({"Move", ""});
                p.options.push_back({"Scale", ""});
                p.options.push_back({"Align", ""});
            }
            p.options.push_back({"Refresh", ""});
            p.options.push_back({"Extract", ""});
            p.options.push_back({"Grayscale", b->gray ? "Yes" : "No"});
        }
        return p;
    }
    Step choose(CommandContext& ctx, const std::string& text)
    {
        auto b = ctx.viewBitmap();
        std::string v;
        if (names(text, "Place")) {
            bool cancel = false;
            m_mode = Mode::File;
            if (const auto p = pictureFile(ctx, "", cancel)) return opened(ctx, *p);
            if (cancel) return cancelled();
            return cont(prompt(ctx));
        }
        // Card 39M2d: nothing to work on; it says what would put one there and ends, rather than waiting at a prompt whose
        // only choice needs a picture file.
        if (!b) return finished("No background bitmap in this viewport: BackgroundBitmap Place <picture file> puts one there.");
        if (names(text, "Remove")) {
            ctx.setViewBitmap(std::nullopt);
            return finished("Background bitmap removed.");
        }
        if (names(text, "Hide") || names(text, "Show")) {
            b->hidden = names(text, "Hide");
            ctx.setViewBitmap(*b);
            return finished(b->hidden ? "Background bitmap hidden." : "Background bitmap shown.");
        }
        if (names(text, "Grayscale", &v)) {
            b->gray = v.empty() ? !b->gray : lower(v).rfind("y", 0) == 0;
            ctx.setViewBitmap(*b);
            return cont(prompt(ctx));
        }
        if (names(text, "Move") || names(text, "Scale")) {
            if (b->screen) return cont(prompt(ctx), "A bitmap fitted to the screen fills the viewport: it is not moved or scaled.");
            m_mode = names(text, "Move") ? Mode::Move : Mode::Scale;
            m_align.clear();
            return cont(prompt(ctx));
        }
        if (names(text, "Refresh")) {
            ctx.setViewBitmap(*b);  // read again from its file
            return finished("Background bitmap read again from " + b->path + ".");
        }
        if (names(text, "Extract")) {
            m_path = b->path;
            if (ctx.askImageFile && ctx.windows()) {
                const auto to = ctx.askImageFile(m_path);
                if (!to) return cancelled();
                return extractTo(ctx, *to);
            }
            m_mode = Mode::Extract;
            return cont(prompt(ctx));
        }
        if (names(text, "Align")) {
            if (b->screen) return cont(prompt(ctx), "A bitmap fitted to the screen is not aligned: it fills the viewport.");
            m_mode = Mode::Align;
            m_align.clear();
            return cont(prompt(ctx));
        }
        return cont(prompt(ctx), "Choose Place, Remove, Hide, Show, Move, Scale, Align, Grayscale, Refresh or Extract.");
    }
    Step extractTo(CommandContext& ctx, const std::string& to)
    {
        const auto b = ctx.viewBitmap();
        if (!b) return cancelled();
        std::string why;
        const std::filesystem::path dest = std::filesystem::path(trimmed(to));
        std::error_code ec;
        if (std::filesystem::equivalent(std::filesystem::path(b->path), dest, ec)) return finished("The bitmap is that file already.");
        std::filesystem::copy_file(std::filesystem::path(b->path), dest, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) return cancelled("The bitmap could not be saved: " + ec.message() + ".");
        return finished("Background bitmap saved as " + trimmed(to) + ".");
    }
    Step opened(CommandContext& ctx, const std::string& path)
    {
        m_path = trimmed(path);
        const auto a = pictureAspect(ctx, m_path);
        if (!a) return cancelled("The picture " + m_path + " cannot be read.");
        m_aspect = *a;
        // A perspective viewport: the picture fills it, fixed to the screen (PerspectiveMatch moves the camera to it).
        const auto cam = ctx.cameraInfo ? ctx.cameraInfo() : std::nullopt;
        if (cam && cam->perspective) {
            ViewBitmap b;
            b.path = m_path;
            b.screen = true;
            if (!ctx.setViewBitmap(b)) return cancelled("No viewport to put it in.");
            return finished("Background bitmap fitted to the viewport (PerspectiveMatch matches the camera to it).");
        }
        m_mode = Mode::Place;
        return cont(prompt(ctx));
    }
    Mode m_mode = Mode::Choose;
    std::string m_path;
    double m_aspect = 0;
    Corners m_corners;
    std::vector<ON_3dPoint> m_align;
};

// ---------------------------------------------------------------- PerspectiveMatch

class PerspectiveMatchCommand : public Command {
public:
    const char* name() const override { return "PerspectiveMatch"; }
    bool recordsUndo() const override { return false; }  // the camera's (UndoView takes it back)
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!ctx.viewBitmap || !ctx.setViewBitmap || !ctx.toScreen || !ctx.viewSize || !ctx.cameraInfo || !ctx.viewAction)
            return cancelled("PerspectiveMatch needs a viewport.");
        const auto cam = ctx.cameraInfo();
        if (!cam || !cam->perspective) return cancelled("Make the active viewport a perspective one first (it is matched to the photo).");
        if (cam->twoPoint) return cancelled("The active viewport is in two-point perspective: turn it off first (Camera, TwoPoint=No).");
        if (cam->locked) return cancelled("The active viewport is locked: unlock it first.");
        const auto b = ctx.viewBitmap();
        if (b && b->screen && !b->hidden) return cont(prompt());
        // No photo filling the viewport yet: asked for (given, or in a window), then put there.
        bool cancel = false;
        if (const auto p = pictureFile(ctx, args, cancel)) return photo(ctx, *p);
        if (cancel) return cancelled();
        m_askingFile = true;
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (m_askingFile) {
            if (in.kind == Input::Kind::Text && !in.text.empty()) return photo(ctx, in.text);
            return cancelled();
        }
        if (in.kind == Input::Kind::Text) {
            if (names(in.text, "Undo")) {
                if (m_world) m_world.reset();
                else if (!m_pairs.empty()) m_pairs.pop_back();
                return cont(prompt());
            }
            return cont(prompt(), "Pick a point, Undo, or Enter to match.");
        }
        if (in.kind == Input::Kind::Enter) {
            if (m_world) return cont(prompt(), "Pick where the model point is on the photo.");
            if (m_pairs.size() < 4) return cont(prompt(), "At least 4 pairs of points are needed (" + std::to_string(m_pairs.size()) + " so far).");
            return match(ctx);
        }
        if (in.kind != Input::Kind::Point) return cont(prompt());
        if (!m_world) {
            m_world = in.point;
            return cont(prompt());
        }
        // On the photo: where the viewport shows the click (the mouse ray's far end, so a click in the sky counts too).
        const ON_3dPoint at = ctx.cursorRay ? ctx.cursorRay->to : in.point;
        const auto s = ctx.toScreen(at);
        if (!s) return cont(prompt(), "Pick the photo's point in the perspective viewport.");
        m_pairs.push_back({*m_world, *s});
        m_world.reset();
        return cont(prompt());
    }
    Preview preview(const CommandContext&, const ON_3dPoint&) const override
    {
        Preview pv;
        for (const MatchPair& p : m_pairs) pv.markers.push_back(p.world);
        if (m_world) pv.markers.push_back(*m_world);
        return pv;
    }

private:
    Prompt prompt() const
    {
        if (m_askingFile) return makePrompt("Photo to match the camera to", {});
        const std::string n = std::to_string(m_pairs.size() + 1);
        Prompt p = makePrompt(m_world ? "Point " + n + " on the photo (in the perspective viewport)"
                         : m_pairs.size() >= 4 ? "Model point " + n + " (Enter matches the camera)" : "Model point " + n + " (at least 4)",
                 {{"Undo", ""}});
        if (m_world) {
            p.wantsRay = true;
            p.noSnap = true;
        }
        return p;
    }
    Step photo(CommandContext& ctx, const std::string& path)
    {
        m_askingFile = false;
        ViewBitmap b;
        b.path = trimmed(path);
        b.screen = true;
        if (!pictureAspect(ctx, b.path)) return cancelled("The picture " + b.path + " cannot be read.");
        if (!ctx.setViewBitmap(b)) return cancelled("No viewport to put the photo in.");
        return cont(prompt(), "The photo fills the viewport: pick a model point, then the same point on the photo.");
    }
    Step match(CommandContext& ctx)
    {
        const auto cam = ctx.cameraInfo();
        const auto [w, h] = ctx.viewSize();
        if (!cam || w <= 0 || h <= 0) return cancelled("No perspective viewport.");
        const MatchCamera start = matchCameraLooking(cam->eye, cam->target, cam->lens, cam->roll);
        double rms = 0;
        const auto c = matchPerspective(m_pairs, double(w), double(h), start, &rms);
        if (!c) return cont(prompt(), "No camera sees the points that way: check the pairs (Undo takes the last back).");
        ON_3dPoint centre = ON_3dPoint::Origin;
        for (const MatchPair& p : m_pairs) centre += p.world;
        centre = centre / double(m_pairs.size());
        const double dist = std::max((centre - c->eye) * matchForward(*c), 1e-3);
        const ON_3dPoint target = c->eye + dist * matchForward(*c);
        char op[256];
        std::snprintf(op, sizeof op, "placecamera:%.12g,%.12g,%.12g,%.12g,%.12g,%.12g", c->eye.x, c->eye.y, c->eye.z, target.x, target.y, target.z);
        if (!ctx.viewAction(op, 0)) return cancelled("The camera could not be moved.");
        ctx.viewAction("lens", c->lens);
        ctx.viewAction("roll", c->roll);
        std::string msg = "Camera matched: lens " + fmt(c->lens, 1) + " mm, error " + fmt(rms, 2) + " pixels.";
        if (rms > 20) msg += " That is large: a pair may be wrong.";
        return finished(msg);
    }
    bool m_askingFile = false;
    std::optional<ON_3dPoint> m_world;
    std::vector<MatchPair> m_pairs;
};

// ---------------------------------------------------------------- EarthAnchorPoint

class EarthAnchorPointCommand : public Command {
public:
    const char* name() const override { return "EarthAnchorPoint"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_loc = ctx.doc.settings().extras.location;
        if (!m_loc.set) m_loc.north = 90;
        // Options given with the command ("Latitude=31.2 Longitude=121.5"): set, then the prompt.
        std::string a = trimmed(args);
        while (!a.empty()) {
            const auto space = a.find(' ');
            const std::string word = a.substr(0, space);
            a = space == std::string::npos ? std::string() : trimmed(a.substr(space + 1));
            if (word == "Enter" || word == "_Enter") return apply(ctx);
            option(word);
        }
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (!m_asking.empty()) {
            if (in.kind == Input::Kind::Enter) return m_asking.clear(), cont(prompt());
            const std::string name = m_asking;
            m_asking.clear();
            if (in.kind != Input::Kind::Text || !option(name + "=" + in.text)) return cont(prompt(), "Type a number.");
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) return apply(ctx);
        if (in.kind == Input::Kind::Point) {
            m_loc.modelPoint = in.point;
            return cont(prompt(), "Model point " + fmt(in.point.x) + ", " + fmt(in.point.y) + ", " + fmt(in.point.z) + ".");
        }
        if (in.kind == Input::Kind::Text) {
            if (names(in.text, "Clear")) {
                m_loc = EarthLocation{};
                m_cleared = true;
                return apply(ctx);
            }
            if (option(in.text)) return cont(prompt());
            return cont(prompt(), "Pick the model's point, set an option, or Enter.");
        }
        return cont(prompt());
    }

private:
    Prompt prompt() const
    {
        if (!m_asking.empty()) return makePrompt(m_asking, {});
        return makePrompt("Model point at that place on earth (Enter sets it)",
                      {{"Latitude", fmt(m_loc.latitude, 6)},
                       {"Longitude", fmt(m_loc.longitude, 6)},
                       {"Elevation", fmt(m_loc.elevation, 2)},
                       {"North", fmt(m_loc.north, 2)},
                       {"Clear", ""}});
    }
    // "Latitude=31.2" sets it; "Latitude" alone asks for it. False for none of them or a bad number.
    bool option(const std::string& text)
    {
        struct Field {
            const char* name;
            double* value;
            double limit;  // the largest size it can have (0: any)
        };
        const Field all[] = {{"Latitude", &m_loc.latitude, 90}, {"Longitude", &m_loc.longitude, 180}, {"Elevation", &m_loc.elevation, 0},
                             {"North", &m_loc.north, 0}};
        for (const Field& f : all) {
            std::string v;
            if (!names(text, f.name, &v)) continue;
            if (v.empty()) {
                m_asking = f.name;
                return true;
            }
            const auto n = number(v);
            if (!n || (f.limit > 0 && std::abs(*n) > f.limit)) return false;
            *f.value = *n;
            m_cleared = false;
            return true;
        }
        return false;
    }
    Step apply(CommandContext& ctx)
    {
        DocSettings s = ctx.doc.settings();
        m_loc.set = !m_cleared;
        s.extras.location = m_loc;
        ctx.doc.changeSettings(s);
        if (!m_loc.set) return finished("Earth anchor point cleared.");
        return finished("Earth anchor point: latitude " + fmt(m_loc.latitude, 6) + ", longitude " + fmt(m_loc.longitude, 6) + ", elevation " +
                        fmt(m_loc.elevation, 2) + " m, at the model's " + fmt(m_loc.modelPoint.x) + ", " + fmt(m_loc.modelPoint.y) + ", " +
                        fmt(m_loc.modelPoint.z) + ".");
    }
    EarthLocation m_loc;
    bool m_cleared = false;
    std::string m_asking;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Picture", dn::PictureCommand())
DN_COMMAND("BackgroundBitmap", dn::BackgroundBitmapCommand())
DN_COMMAND("PerspectiveMatch", dn::PerspectiveMatchCommand())
DN_COMMAND("EarthAnchorPoint", dn::EarthAnchorPointCommand())
