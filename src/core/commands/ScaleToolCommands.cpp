// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-1 (docs/commands/batch66_jewelry_language.md, 66S): PlaceAlong, Pack, Hold and CutFor, the scale-free
// versions of batch 18's GemsOnCurve, Pave, Prongs/Bezel and GemCutter (which stay as they were). Every one takes
// Scale=Auto|Jewelry|Product|Sculpture|Architecture: the scale gives the defaults (data/scales.json), never the method.
// Lengths are in the model's units.
#include "core/commands/ScaleToolCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <sstream>

#include "core/Blocks.h"
#include "core/Boolean.h"
#include "core/Fields.h"
#include "core/PointInput.h"
#include "core/Units.h"

namespace dn::scaletools {

// ---------------------------------------------------------------- shared

std::string lowerWord(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
std::string numText(double v, int decimals)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}
std::pair<std::string, std::string> splitOpt(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::vector<ObjectId> selectedWhere(const Document& doc, const std::function<bool(const Object&)>& want)
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && o->geometry && want(*o)) ids.push_back(id);
    return ids;
}

void ScaleToolCommand::addNum(const std::string& name, const std::string& ask, double min, bool above, bool whole)
{
    NumSpec s;
    s.name = name, s.ask = ask, s.min = min, s.above = above, s.whole = whole;
    m_nums.push_back(s);
}
double ScaleToolCommand::num(const std::string& name, double fallback) const
{
    for (const auto& s : m_nums)
        if (s.name == name) return std::isnan(s.value) ? fallback : s.value;
    return fallback;
}
bool ScaleToolCommand::given(const std::string& name) const
{
    for (const auto& s : m_nums)
        if (s.name == name) return !std::isnan(s.value);
    return false;
}

bool ScaleToolCommand::option(const std::string& text)
{
    m_why.clear();
    const auto [typed, value] = splitOpt(text);
    const std::string t = lowerWord(typed);
    if (t.empty()) return false;
    // The name: exactly, else a unique start.
    std::vector<std::string> names{"Scale"};
    for (const auto& s : m_nums) names.push_back(s.name);
    for (const auto& n : ownOptionNames()) names.push_back(n);
    std::string name;
    int starts = 0;
    for (const auto& n : names) {
        if (lowerWord(n) == t) {
            name = n, starts = 1;
            break;
        }
        if (lowerWord(n).rfind(t, 0) == 0) name = n, ++starts;
    }
    if (starts != 1) return false;
    if (value.empty() && name != "Scale") {
        bool isNum = false;
        for (const auto& s : m_nums) isNum = isNum || s.name == name;
        if (isNum) return m_asking = name, true;
    }
    if (name == "Scale") {
        if (value.empty()) return m_asking = "Scale", true;
        if (lowerWord(value) == "auto") return scaleSetting() = "Auto", true;
        if (const scales::Scale* s = scales::find(value)) return scaleSetting() = s->id, true;
        return m_why = "Scale: Auto, " + scales::names() + ".", true;
    }
    for (auto& s : m_nums) {
        if (s.name != name) continue;
        if (lowerWord(value) == "auto") return s.value = NAN, true;
        const auto d = parseNumber(value);
        if (!d || !std::isfinite(*d) || *d < s.min || (s.above && *d <= s.min))
            return m_why = s.name + " must be a number" + (s.above ? " above " : " not below ") + numText(s.min) + " (or Auto).", true;
        s.value = s.whole ? double(std::lround(*d)) : *d;
        return true;
    }
    return ownOption(name, value);
}

void ScaleToolCommand::options(const std::string& args)
{
    std::istringstream words(args);
    std::string why;
    for (std::string w; words >> w;) {
        option(w);
        if (!m_why.empty()) why = m_why;
    }
    m_why = why;
}

std::vector<OptionState> ScaleToolCommand::promptOptions() const
{
    std::vector<std::string> sc{"Auto"};
    for (const auto& s : scales::all()) sc.push_back(s.id);
    std::vector<OptionState> o{{"Scale", scaleSetting(), sc}};
    for (const auto& s : m_nums) o.push_back({s.name, std::isnan(s.value) ? std::string("Auto") : numText(s.value)});
    for (auto& x : ownOptions()) o.push_back(x);
    return o;
}

std::string ScaleToolCommand::askingText() const
{
    if (m_asking == "Scale") return "Scale (Auto, " + scales::names() + ")";
    for (const auto& s : m_nums)
        if (s.name == m_asking) return s.ask + " (Auto: the scale's)";
    return m_asking;
}

bool ScaleToolCommand::common(const Input& in, Step& step, const std::function<Prompt()>& prompt)
{
    if (in.kind == Input::Kind::Escape) {
        if (!m_asking.empty()) {
            m_asking.clear();
            step = {Step::State::Continue, prompt(), {}};
        } else {
            step = {Step::State::Cancelled, {}, {}};
        }
        return true;
    }
    if (!m_asking.empty() && in.kind == Input::Kind::Text) {
        const std::string o = m_asking;
        m_asking.clear();
        option(o + "=" + in.text);
        step = {Step::State::Continue, prompt(), m_why};
        return true;
    }
    if (in.kind == Input::Kind::Text && option(in.text)) {
        step = {Step::State::Continue, prompt(), m_why};
        return true;
    }
    return false;
}

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

bool isCurve(const Object& o) { return ON_Curve::Cast(o.geometry.get()) != nullptr; }
bool isSurfaceLike(const Object& o)
{
    const ON_Geometry* g = o.geometry.get();
    return (ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g)) && !gemOf(*g);
}
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string unitsOf(const Document& doc) { return unitsShort(doc.units()); }

// The piece option: Auto (the scale's own), a default kind, or Pick.
struct PieceChoice {
    std::string word = "Auto";
    bool set(const std::string& v)
    {
        const std::string t = lowerWord(v);
        if (t == "auto" || t == "pick") return word = t == "auto" ? "Auto" : "Pick", true;
        if (const auto k = pieceKindNamed(v)) return word = pieceKindName(*k), true;
        return false;
    }
    std::optional<PieceSource::Kind> kind() const { return pieceKindNamed(word); }
    bool pick() const { return word == "Pick"; }
};

// The piece to place: the object picked, else the scale's own (or the kind asked for).
PieceSource sourceFor(const Document& doc, ObjectId piece, const PieceChoice& choice, const scales::Scale& sc, const ON_Plane& cplane)
{
    if (piece)
        if (auto s = sourceFromObject(doc, piece, cplane)) return *s;
    return defaultSource(sc, mmToDoc(doc), choice.kind());
}

std::string& placeScale()
{
    static std::string s = "Auto";
    return s;
}
std::string& placePiece()
{
    static std::string s = "Auto";
    return s;
}

// ---------------------------------------------------------------- PlaceAlong

class PlaceAlongCommand : public ScaleToolCommand {
public:
    PlaceAlongCommand()
    {
        addNum("Size", "Piece size across", 0, true);
        addNum("SizeTo", "Size at the far end (a gradient)", 0, true);
        addNum("Gap", "Gap between pieces");
        addNum("Count", "How many on each curve", 1, false, true);
        addNum("Sink", "Share of the piece's height below the surface", -1);
        m_piece.set(placePiece());
    }
    const char* name() const override { return "PlaceAlong"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        for (ObjectId id : selectedWhere(ctx.doc, isCurve)) m_curves.push_back(id);
        for (ObjectId id : selectedWhere(ctx.doc, [](const Object& o) { return !isCurve(o); }))
            if (!m_pieceId && m_piece.kind() == std::nullopt) m_pieceId = id;
        if (!m_curves.empty()) {
            ctx.doc.clearSelection();
            m_stage = m_piece.pick() && !m_pieceId ? Stage::Piece : Stage::Surface;
        }
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind == Input::Kind::Curve && in.object && m_stage == Stage::Curves) {
            m_curves.push_back(in.object);
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        switch (m_stage) {
        case Stage::Curves:
            for (ObjectId id : selectedWhere(ctx.doc, isCurve))
                if (std::find(m_curves.begin(), m_curves.end(), id) == m_curves.end()) m_curves.push_back(id);
            if (m_curves.empty()) return cancelled("No curve selected.");
            ctx.doc.clearSelection();
            m_stage = m_piece.pick() && !m_pieceId ? Stage::Piece : Stage::Surface;
            return cont(prompt());
        case Stage::Piece: {
            const auto sel = ctx.doc.selected();
            if (!sel.empty()) m_pieceId = sel.front();
            ctx.doc.clearSelection();
            m_pieceAsked = true;
            m_stage = Stage::Surface;
            return cont(prompt());
        }
        case Stage::Surface: {
            // Piece=Pick given after the curves were taken: the piece first.
            if (m_piece.pick() && !m_pieceId && !m_pieceAsked) {
                m_stage = Stage::Piece;
                return cont(prompt());
            }
            const auto sel = selectedWhere(ctx.doc, isSurfaceLike);
            if (!sel.empty()) m_surface = sel.front();
            ctx.doc.clearSelection();
            if (m_avoidPick) {
                m_stage = Stage::Avoid;
                return cont(prompt());
            }
            return make(ctx);
        }
        case Stage::Avoid:
            m_avoid = ctx.doc.selected();
            ctx.doc.clearSelection();
            return make(ctx);
        }
        return cont(prompt());
    }

private:
    enum class Stage { Curves, Piece, Surface, Avoid };
    Stage m_stage = Stage::Curves;
    std::vector<ObjectId> m_curves, m_avoid;
    ObjectId m_pieceId = 0, m_surface = 0;
    PieceChoice m_piece;
    AlongAt m_at = AlongAt::Along;
    bool m_avoidPick = false, m_pieceAsked = false;

    std::string& scaleSetting() const override { return placeScale(); }
    std::vector<std::string> ownOptionNames() const override { return {"Piece", "At", "Avoid"}; }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        if (name == "Piece") {
            if (value.empty()) return m_asking = "Piece", true;
            if (!m_piece.set(value)) return m_why = "Piece: Auto (the scale's own), Gem, Disc, Dome, Ball or Pick.", true;
            placePiece() = m_piece.word;
            return true;
        }
        if (name == "At") {
            if (value.empty()) return m_asking = "At", true;
            const auto a = alongAtNamed(value);
            if (!a) return m_why = "At: Along, Crossings or Both.", true;
            return m_at = *a, true;
        }
        if (name == "Avoid") {
            m_avoidPick = value.empty() ? !m_avoidPick : lowerWord(value) == "pick" || lowerWord(value) == "yes";
            return true;
        }
        return false;
    }
    std::vector<OptionState> ownOptions() const override
    {
        return {{"Piece", m_piece.word, {"Auto", "Gem", "Disc", "Dome", "Ball", "Pick"}},
                {"At", alongAtName(m_at), {"Along", "Crossings", "Both"}},
                {"Avoid", m_avoidPick ? "Pick" : "None", {"None", "Pick"}}};
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Piece" ? "Piece (Auto, Gem, Disc, Dome, Ball or Pick)" : m_asking == "At" ? "At (Along, Crossings or Both)" : askingText();
            return p;
        }
        p.selectObjects = true;
        switch (m_stage) {
        case Stage::Curves:
            p.text = "Select the curves (one, or a network) the pieces go along. Press Enter when done";
            p.selectKinds = SelectCurves;
            break;
        case Stage::Piece:
            p.text = "Select the piece to place (any object or block). Press Enter for the scale's own";
            break;
        case Stage::Surface:
            p.text = "Select the surface under the curves, or press Enter for the nearest one (none: square to the construction plane)";
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;
            break;
        case Stage::Avoid:
            p.text = "Select objects the pieces keep clear of (windows, doors ...). Press Enter when done";
            break;
        }
        p.options = promptOptions();
        return p;
    }
    // The surface chosen, else a surface-like object the curves lie on (within a piece's size).
    const ON_Geometry* surfaceFor(const Document& doc, double size, ObjectId& id) const
    {
        if (const Object* o = doc.find(m_surface)) return id = m_surface, o->geometry.get();
        const Object* co = m_curves.empty() ? nullptr : doc.find(m_curves.front());
        const auto* c = co ? ON_Curve::Cast(co->geometry.get()) : nullptr;
        if (!c) return nullptr;
        const ON_3dPoint mid = c->PointAt(c->Domain().Mid());
        const ON_Geometry* best = nullptr;
        double bestD = ON_DBL_MAX;
        for (const Object& o : doc.objects()) {
            if (!o.geometry || !doc.isVisible(o) || !isSurfaceLike(o) || o.id == m_pieceId) continue;
            ON_3dPoint q;
            ON_3dVector n;
            if (!surfaceFrameAt(*o.geometry, mid, q, n)) continue;
            if (const double d = q.DistanceTo(mid); d < bestD) bestD = d, best = o.geometry.get(), id = o.id;
        }
        return bestD < size ? best : nullptr;
    }
    Step make(CommandContext& ctx)
    {
        std::vector<const ON_Curve*> curves;
        for (ObjectId id : m_curves)
            if (const Object* o = ctx.doc.find(id))
                if (const auto* c = ON_Curve::Cast(o->geometry.get())) curves.push_back(c);
        if (curves.empty()) return cancelled("The curves are gone.");
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, m_curves);
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        PieceSource src = sourceFor(ctx.doc, m_pieceId, m_piece, sc, ctx.cplane);
        if (given("Sink") || src.kind != PieceSource::Kind::Object) src.sink = num("Sink", src.kind == PieceSource::Kind::Object ? 0 : src.sink);
        AlongSettings s;
        const double own = src.kind == PieceSource::Kind::Object ? src.shape.across() : sc.size * k;
        s.size = num("Size", own), s.sizeTo = num("SizeTo", 0), s.gap = num("Gap", sc.gap * k);
        s.count = int(num("Count", 0)), s.at = m_at, s.tol = std::max(ctx.doc.absoluteTolerance(), 1e-9);
        ObjectId surfaceId = 0;
        const ON_Geometry* surface = surfaceFor(ctx.doc, std::max(s.size, sc.size * k), surfaceId);
        std::vector<const ON_Geometry*> avoid;
        for (ObjectId id : m_avoid)
            if (const Object* o = ctx.doc.find(id); o && o->geometry && id != surfaceId) avoid.push_back(o->geometry.get());
        int left = 0;
        const auto places = placeAlong(curves, surface, s, ctx.cplane.zaxis, avoid, &left);
        if (places.empty()) return cont(prompt(), "Not even one piece fits along the curves (Size, Gap).");
        const auto ids = addPieces(ctx.doc, src, places, "PlaceAlong");
        if (ids.empty()) return cancelled("No piece could be made.");
        ctx.doc.setSelection(ids);
        size_t atCross = 0;
        if (m_at != AlongAt::Along) atCross = std::min(places.size(), crossings(curves, s.tol).size());
        const std::string u = " " + unitsOf(ctx.doc);
        std::string msg = count(ids.size(), "piece", "pieces") + " (" + pieceKindName(src.kind) + ", " + numText(s.size) +
                          (s.sizeTo > 0 ? " to " + numText(s.sizeTo) : std::string()) + u + ", gap " + numText(s.gap) + u + ") " +
                          (m_at == AlongAt::Crossings ? "on the crossings of " : "along ") + count(curves.size(), "curve", "curves");
        if (m_at == AlongAt::Both) msg += ", " + std::to_string(atCross) + " on crossings";
        msg += ". " + scaleWords(sc, guessed, diag, ctx.doc.units()) + ".";
        if (left) msg += " " + count(size_t(left), "piece", "pieces") + " left out near the objects to keep clear of.";
        if (!surface) msg += " No surface under the curves: they stand square to the construction plane.";
        return done(msg);
    }
};

// ---------------------------------------------------------------- Pack

std::string& packScale()
{
    static std::string s = "Auto";
    return s;
}
std::string& packPiece()
{
    static std::string s = "Auto";
    return s;
}

class PackCommand : public ScaleToolCommand {
public:
    PackCommand()
    {
        addNum("MinSize", "Smallest piece across", 0, true);
        addNum("MaxSize", "Largest piece across", 0, true);
        addNum("Gap", "Gap between pieces");
        addNum("Margin", "Kept free along the edge");
        addNum("Step", "Sizes rounded down to");
        addNum("Sink", "Share of the piece's height below the surface", -1);
        addNum("Face", "Which face (index; Auto: all)", 0, false, true);
        m_piece.set(packPiece());
    }
    const char* name() const override { return "Pack"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        for (ObjectId id : selectedWhere(ctx.doc, [](const Object& o) { return o.geometry && isField(*o.geometry); })) m_field = id;
        for (ObjectId id : selectedWhere(ctx.doc, isSurfaceLike))
            if (!m_target) m_target = id;
            else if (!m_pieceId && m_piece.kind() == std::nullopt) m_pieceId = id;
        for (ObjectId id : selectedWhere(ctx.doc, [](const Object& o) { return o.geometry && gemOf(*o.geometry); }))
            if (!m_pieceId && m_piece.kind() == std::nullopt) m_pieceId = id;
        if (m_target) {
            ctx.doc.clearSelection();
            m_stage = next();
            if (m_stage == Stage::Done && !ctx.optionsWaiting) return make(ctx);
        }
        Prompt p = prompt();
        if (m_stage == Stage::Done) p.enterAfterOptions = true;
        return cont(p, m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        switch (m_stage) {
        case Stage::Target: {
            const auto sel = selectedWhere(ctx.doc, isSurfaceLike);
            for (ObjectId id : selectedWhere(ctx.doc, [](const Object& o) { return o.geometry && isField(*o.geometry); })) m_field = id;
            if (sel.empty()) return cancelled("No surface, polysurface, SubD or mesh selected.");
            m_target = sel.front();
            ctx.doc.clearSelection();
            break;
        }
        case Stage::Piece: {
            const auto sel = ctx.doc.selected();
            if (!sel.empty()) m_pieceId = sel.front();
            ctx.doc.clearSelection();
            m_pieceAsked = true;
            break;
        }
        case Stage::Field: {
            const auto sel = selectedWhere(ctx.doc, [](const Object& o) { return o.geometry && isField(*o.geometry); });
            if (!sel.empty()) m_field = sel.front();
            ctx.doc.clearSelection();
            m_fieldAsked = true;
            break;
        }
        case Stage::Done: break;
        }
        m_stage = next();
        if (m_stage == Stage::Done) return make(ctx);
        return cont(prompt());
    }

private:
    enum class Stage { Target, Piece, Field, Done };
    Stage m_stage = Stage::Target;
    ObjectId m_target = 0, m_pieceId = 0, m_field = 0;
    PieceChoice m_piece;
    int m_mirror = 0;  // 0 none, 1 X, 2 Y
    bool m_flip = false, m_fieldPick = false, m_fieldGrows = false, m_pieceAsked = false, m_fieldAsked = false;

    Stage next() const
    {
        if (!m_target) return Stage::Target;
        if (m_piece.pick() && !m_pieceId && !m_pieceAsked) return Stage::Piece;
        if (m_fieldPick && !m_field && !m_fieldAsked) return Stage::Field;
        return Stage::Done;
    }
    std::string& scaleSetting() const override { return packScale(); }
    std::vector<std::string> ownOptionNames() const override { return {"Piece", "Mirror", "Flip", "Field", "FieldGrows"}; }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        if (name == "Piece") {
            if (value.empty()) return m_asking = "Piece", true;
            if (!m_piece.set(value)) return m_why = "Piece: Auto (the scale's own), Gem, Disc, Dome, Ball or Pick.", true;
            packPiece() = m_piece.word;
            return true;
        }
        if (name == "Mirror") {
            const std::string v = lowerWord(value);
            if (v.empty()) return m_mirror = (m_mirror + 1) % 3, true;
            if (v == "none" || v == "no") return m_mirror = 0, true;
            if (v == "x") return m_mirror = 1, true;
            if (v == "y") return m_mirror = 2, true;
            return m_why = "Mirror: None, X (left and right alike) or Y (front and back alike).", true;
        }
        if (name == "Flip") return m_flip = value.empty() ? !m_flip : lowerWord(value) == "yes", true;
        if (name == "FieldGrows") return m_fieldGrows = value.empty() ? !m_fieldGrows : lowerWord(value) == "yes", true;
        if (name == "Field") {
            const std::string v = lowerWord(value);
            m_fieldPick = v.empty() ? !m_fieldPick : v == "pick" || v == "yes";
            if (v == "none" || v == "no") m_field = 0, m_fieldPick = false;
            return true;
        }
        return false;
    }
    std::vector<OptionState> ownOptions() const override
    {
        return {{"Piece", m_piece.word, {"Auto", "Gem", "Disc", "Dome", "Ball", "Pick"}},
                {"Mirror", m_mirror == 0 ? "None" : m_mirror == 1 ? "X" : "Y", {"None", "X", "Y"}},
                {"Flip", m_flip ? "Yes" : "No", {"Yes", "No"}},
                {"Field", m_field ? "Selected" : m_fieldPick ? "Pick" : "None", {"None", "Pick"}},
                {"FieldGrows", m_fieldGrows ? "Yes" : "No", {"Yes", "No"}}};
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Piece" ? "Piece (Auto, Gem, Disc, Dome, Ball or Pick)" : askingText();
            return p;
        }
        p.selectObjects = true;
        switch (m_stage) {
        case Stage::Target:
            p.text = "Select the surface, polysurface, SubD or mesh to pack (and a field for the sizes). Press Enter when done";
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD | SelectPoints;
            break;
        case Stage::Piece: p.text = "Select the piece to pack (any object or block). Press Enter for the scale's own"; break;
        case Stage::Field:
            p.text = "Select the field that sets the sizes (where it is 1 the pieces are smallest). Press Enter for none";
            p.selectKinds = SelectPoints;
            break;
        case Stage::Done: p.text = "Press Enter to pack"; p.selectObjects = false; break;
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        const Object* to = ctx.doc.find(m_target);
        if (!to || !to->geometry) return cancelled("The surface is gone.");
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, {m_target});
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        PieceSource src = sourceFor(ctx.doc, m_pieceId, m_piece, sc, ctx.cplane);
        if (given("Sink") || src.kind != PieceSource::Kind::Object) src.sink = num("Sink", src.kind == PieceSource::Kind::Object ? 0 : src.sink);
        PackSettings s;
        const double own = src.kind == PieceSource::Kind::Object ? src.shape.across() : sc.size * k;
        s.maxSize = num("MaxSize", own);
        s.minSize = num("MinSize", src.kind == PieceSource::Kind::Object ? own * sc.sizeMin / sc.size : sc.sizeMin * k);
        if (s.minSize > s.maxSize) std::swap(s.minSize, s.maxSize);
        s.gap = num("Gap", sc.gap * k), s.margin = num("Margin", sc.margin * k), s.step = num("Step", sc.step * k);
        s.flip = m_flip, s.tol = std::max(ctx.doc.absoluteTolerance(), 1e-9), s.fieldGrows = m_fieldGrows;
        std::shared_ptr<const FieldDef> field;
        if (const Object* fo = ctx.doc.find(m_field); fo && fo->geometry) field = fieldOf(*fo->geometry);
        s.field = field.get();
        if (m_mirror) {
            s.symmetry = 1;
            s.mirror = ON_Plane(box.Center(), m_mirror == 1 ? ctx.cplane.xaxis : ctx.cplane.yaxis);
        }
        std::string why;
        PackMethod used = PackMethod::Hex;
        const int face = given("Face") ? int(num("Face", -1)) : -1;
        const auto places = pack(*to->geometry, face, nullptr, s, ctx.cplane.xaxis, &why, &used);
        if (places.empty()) return cancelled(why.empty() ? "Nothing fits." : why);
        const auto ids = addPieces(ctx.doc, src, places, "Pack");
        if (ids.empty()) return cancelled("No piece could be made.");
        ctx.doc.setSelection(ids);
        double lo = ON_DBL_MAX, hi = 0;
        for (const auto& p : places) lo = std::min(lo, p.size), hi = std::max(hi, p.size);
        const std::string u = " " + unitsOf(ctx.doc);
        return done(count(ids.size(), "piece", "pieces") + " packed (" + pieceKindName(src.kind) + ", " + numText(lo) +
                    (hi > lo + 1e-9 ? " to " + numText(hi) : std::string()) + u + ", gap " + numText(s.gap) + u + ", " +
                    (used == PackMethod::Hex ? "hexagonal, relaxed, the room filled" : "from a front over the surface") +
                    (field ? ", sizes by the field" : "") + (m_mirror ? ", mirrored" : "") + "). " + scaleWords(sc, guessed, diag, ctx.doc.units()) +
                    ". Hold holds them, CutFor cuts their seats.");
    }
};

// ---------------------------------------------------------------- Hold

std::string& holdScale()
{
    static std::string s = "Auto";
    return s;
}
HoldStyle& holdStyle()
{
    static HoldStyle s = HoldStyle::Prongs;
    return s;
}

// The pieces selected: their shapes (gems exact, others from their frame or box).
std::vector<PieceShape> shapesOf(const Document& doc, const std::vector<ObjectId>& ids, const ON_Plane& cplane)
{
    std::vector<PieceShape> out;
    for (ObjectId id : ids)
        if (auto s = objectShape(doc, id, cplane)) out.push_back(*s);
    return out;
}

class HoldCommand : public ScaleToolCommand {
public:
    HoldCommand()
    {
        addNum("Count", "How many prongs on each piece", 1, false, true);
        addNum("Diameter", "Prong (or pin, or rail) diameter", 0, true);
        addNum("Height", "Prongs above the widest section (bezel: the wall's height)");
        addNum("Below", "Prongs below the piece's bottom");
        addNum("Angle", "Turn the prongs by (degrees)", -360);
        addNum("Wall", "Bezel or seat wall", 0, true);
        addNum("Lip", "How far the bezel leans in over the piece");
        addNum("Floor", "Seat floor thickness", 0, true);
    }
    const char* name() const override { return "Hold"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        Prompt p = prompt();
        if (!ctx.doc.selected().empty()) {
            if (!ctx.optionsWaiting) return make(ctx, ctx.doc.selected());
            p.enterAfterOptions = true;
        }
        return cont(p, m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind == Input::Kind::Enter) {
            const auto sel = ctx.doc.selected();
            if (sel.empty()) return cancelled("No piece selected.");
            return make(ctx, sel);
        }
        return cont(prompt());
    }

private:
    ProngShape m_shape = ProngShape::Round;
    bool m_shared = false;

    std::string& scaleSetting() const override { return holdScale(); }
    std::vector<std::string> ownOptionNames() const override { return {"Style", "Shape", "Shared"}; }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        if (name == "Style") {
            if (value.empty()) return m_asking = "Style", true;
            const auto h = holdStyleNamed(value);
            if (!h) return m_why = "Style: Prongs, Bezel, Basket or Seat.", true;
            return holdStyle() = *h, true;
        }
        if (name == "Shape") {
            if (value.empty()) return m_asking = "Shape", true;
            const auto s = prongShapeNamed(value);
            if (!s) return m_why = "Shape: Round, Claw or V.", true;
            return m_shape = *s, true;
        }
        if (name == "Shared") return m_shared = value.empty() ? !m_shared : lowerWord(value) == "yes", true;
        return false;
    }
    std::vector<OptionState> ownOptions() const override
    {
        return {{"Style", holdStyleName(holdStyle()), {"Prongs", "Bezel", "Basket", "Seat"}},
                {"Shape", prongShapeName(m_shape), {"Round", "Claw", "V"}},
                {"Shared", m_shared ? "Yes" : "No", {"Yes", "No"}}};
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Style" ? "Style (Prongs, Bezel, Basket or Seat)" : m_asking == "Shape" ? "Prong shape (Round, Claw or V)" : askingText();
            return p;
        }
        p.text = "Select the pieces to hold (gems, or any object or block). Press Enter when done";
        p.selectObjects = true;
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx, const std::vector<ObjectId>& ids)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, ids);
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), ctx.doc, ids, &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        const auto shapes = shapesOf(ctx.doc, ids, ctx.cplane);
        if (shapes.empty()) return cancelled("None of those can be held (no shape to read).");
        HoldSettings s;
        s.style = holdStyle(), s.count = int(num("Count", 4)), s.diameter = num("Diameter", sc.holder * k);
        s.height = num("Height", 0), s.below = num("Below", -1), s.angle = num("Angle", 0);
        s.wall = num("Wall", sc.wall * k), s.lip = num("Lip", sc.lip * k), s.floor = num("Floor", sc.minThickness * k);
        s.shape = m_shape, s.shared = m_shared;
        std::string why;
        const auto made = hold(shapes, s, &why);
        std::vector<ObjectId> out;
        for (const auto& b : made)
            if (const ObjectId id = ctx.doc.add(*b)) {
                out.push_back(id);
                ctx.doc.setObjectName(id, std::string("Hold / ") + lowerWord(holdStyleName(s.style)));
            }
        if (out.empty()) return cancelled(why.empty() ? "No holder could be made." : why);
        ctx.doc.setSelection(out);
        const std::string u = " " + unitsOf(ctx.doc);
        std::string what = s.style == HoldStyle::Bezel ? "wall " + numText(s.wall) + u + ", lip " + numText(s.lip) + u
                           : s.style == HoldStyle::Seat ? "wall " + numText(s.wall) + u + ", floor " + numText(s.floor) + u
                                                        : std::string(prongShapeName(s.shape)) + " " + numText(s.diameter) + u;
        std::string warn;
        const double thin = s.style == HoldStyle::Prongs || s.style == HoldStyle::Basket ? s.diameter : s.wall;
        const double least = (s.style == HoldStyle::Prongs || s.style == HoldStyle::Basket ? sc.minHolder : sc.minWall) * k;
        if (thin < least - 1e-12) warn = " Thinner than the scale's standard (" + numText(least) + u + ").";
        return done(count(out.size(), "holder", "holders") + " (" + lowerWord(holdStyleName(s.style)) + ", " + what + ") for " +
                    count(shapes.size(), "piece", "pieces") + ". " + scaleWords(sc, guessed, diag, ctx.doc.units()) + "." + warn);
    }
};

// ---------------------------------------------------------------- CutFor

std::string& cutScale()
{
    static std::string s = "Auto";
    return s;
}

class CutForCommand : public ScaleToolCommand {
public:
    CutForCommand()
    {
        addNum("Clearance", "Clearance round the piece");
        addNum("Above", "How far the cutter reaches past the piece's top");
        addNum("Through", "How far the hole goes on below the piece (0: a pocket)");
        addNum("HoleRatio", "The hole as a share of the piece's outline (1: one straight opening)", 0, true);
    }
    const char* name() const override { return "CutFor"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        if (!ctx.doc.selected().empty()) {
            m_pieces = ctx.doc.selected();
            ctx.doc.clearSelection();
            m_stage = m_cut ? Stage::Target : Stage::Done;
            if (m_stage == Stage::Done && !ctx.optionsWaiting) return make(ctx);
        }
        Prompt p = prompt();
        if (m_stage == Stage::Done) p.enterAfterOptions = true;
        return cont(p, m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_stage == Stage::Pieces) {
            m_pieces = ctx.doc.selected();
            if (m_pieces.empty()) return cancelled("No piece selected.");
            ctx.doc.clearSelection();
            m_stage = m_cut ? Stage::Target : Stage::Done;
            if (m_stage == Stage::Target) return cont(prompt());
        } else if (m_stage == Stage::Done && m_cut) {
            // Cut=Pick given after the pieces (options typed with the command's name arrive after its start).
            m_stage = Stage::Target;
            return cont(prompt());
        } else if (m_stage == Stage::Target) {
            m_targets = selectedWhere(ctx.doc, isSurfaceLike);
            ctx.doc.clearSelection();
        }
        return make(ctx);
    }

private:
    enum class Stage { Pieces, Target, Done };
    Stage m_stage = Stage::Pieces;
    std::vector<ObjectId> m_pieces, m_targets;
    bool m_cut = false;

    std::string& scaleSetting() const override { return cutScale(); }
    std::vector<std::string> ownOptionNames() const override { return {"Cut"}; }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        if (name != "Cut") return false;
        const std::string v = lowerWord(value);
        m_cut = v.empty() ? !m_cut : v == "pick" || v == "yes";
        return true;
    }
    std::vector<OptionState> ownOptions() const override { return {{"Cut", m_cut ? "Pick" : "No", {"No", "Pick"}}}; }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askingText(), p;
        p.selectObjects = true;
        if (m_stage == Stage::Pieces) p.text = "Select the pieces to make cutters for (gems, or any object or block). Press Enter when done";
        else if (m_stage == Stage::Target) {
            p.text = "Select the solids to cut them from. Press Enter when done";
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes;
        } else {
            p.text = "Press Enter to make the cutters";
            p.selectObjects = false;
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, m_pieces);
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), ctx.doc, m_pieces, &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        CutSettings s;
        s.clearance = num("Clearance", sc.clearance * k), s.above = num("Above", sc.above * k), s.through = num("Through", sc.through * k);
        s.holeRatio = num("HoleRatio", sc.holeRatio);
        std::vector<std::unique_ptr<ON_Brep>> cutters;
        for (const PieceShape& p : shapesOf(ctx.doc, m_pieces, ctx.cplane))
            for (auto& b : cutterFor(p, s)) cutters.push_back(std::move(b));
        if (cutters.empty()) return cancelled("No cutter could be made.");
        const std::string u = " " + unitsOf(ctx.doc);
        const std::string tail = " (clearance " + numText(s.clearance) + u + "). " + scaleWords(sc, guessed, diag, ctx.doc.units()) + ".";
        // Cut: taken from the targets at once (the cutters are used up).
        int cut = 0;
        std::string failed;
        if (!m_targets.empty()) {
            std::vector<const ON_Brep*> second;
            for (const auto& c : cutters) second.push_back(c.get());
            for (ObjectId t : m_targets) {
                const Object* o = ctx.doc.find(t);
                std::unique_ptr<ON_Brep> fromExt;
                const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
                if (const auto* e = o ? ON_Extrusion::Cast(o->geometry.get()) : nullptr) fromExt.reset(e->BrepForm()), b = fromExt.get();
                if (!b) continue;
                // One cutter at a time (many disjoint cutters at once do not always join), each only where it reaches.
                const double tol = std::max(ctx.doc.absoluteTolerance(), 1e-9);
                std::vector<std::unique_ptr<ON_Brep>> now;
                now.emplace_back(new ON_Brep(*b));
                int took = 0;
                for (const ON_Brep* c : second) {
                    const ON_BoundingBox cb = c->BoundingBox();
                    std::vector<std::unique_ptr<ON_Brep>> next;
                    for (auto& piece : now) {
                        ON_BoundingBox pb = piece->BoundingBox();
                        if (!pb.Intersection(cb)) {
                            next.push_back(std::move(piece));
                            continue;
                        }
                        BooleanResult r = booleanSolids(*piece, *c, BooleanOp::Difference, tol);
                        if (!r.error.empty()) {
                            failed = r.error;
                            next.push_back(std::move(piece));
                            continue;
                        }
                        took += r.meet ? 1 : 0;
                        for (auto& out : r.breps) next.push_back(std::move(out));
                    }
                    now = std::move(next);
                }
                if (now.empty() || !took) {
                    if (failed.empty()) failed = now.empty() ? "the cutters take the whole solid" : "the cutters do not reach it";
                    continue;
                }
                ctx.doc.replace(t, *now.front());
                for (size_t i = 1; i < now.size(); ++i) ctx.doc.add(*now[i]);
                ++cut;
            }
            if (cut) {
                ctx.doc.setSelection(m_targets);
                return done(count(cutters.size(), "cutter", "cutters") + " taken from " + count(size_t(cut), "solid", "solids") + tail +
                            (failed.empty() ? "" : " Some could not be cut: " + failed + "."));
            }
        }
        std::vector<ObjectId> ids;
        for (const auto& c : cutters)
            if (const ObjectId id = ctx.doc.add(*c)) {
                ids.push_back(id);
                ctx.doc.setObjectName(id, "CutFor / cutter");
            }
        ctx.doc.setSelection(ids);
        return done(count(ids.size(), "cutter", "cutters") + tail +
                    (failed.empty() ? " Take them from the solid with BooleanDifference (or CutFor Cut=Pick)." : " The cut failed (" + failed + "): the cutters are left."));
    }
};

}  // namespace
}  // namespace dn::scaletools

DN_COMMAND("PlaceAlong", dn::scaletools::PlaceAlongCommand())
DN_COMMAND("Pack", dn::scaletools::PackCommand())
DN_COMMAND("Hold", dn::scaletools::HoldCommand())
DN_COMMAND("CutFor", dn::scaletools::CutForCommand())
