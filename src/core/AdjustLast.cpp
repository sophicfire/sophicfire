// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71C: change the options of the step just done (AdjustLast.h).
#include "core/AdjustLast.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <set>

#include "core/History.h"
#include "core/NodeTools.h"
#include "core/PointInput.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && (std::isspace(static_cast<unsigned char>(s[b - 1])) || s[b - 1] == ':')) --b;
    return s.substr(a, b - a);
}

bool wordIn(const std::string& text, const std::string& word);

// "Radius <1.00> ( Diameter )" -> "Radius". A prompt offering alternatives ("Unit cell or X spacing", "Angle or first
// reference point") is labelled by the one a typed number answers: the one naming a measure, else the first that is not a
// point.
std::string promptLabel(const std::string& text)
{
    const size_t cut = text.find_first_of("<(");
    std::string whole = trimmed(cut == std::string::npos ? text : text.substr(0, cut));
    if (const size_t stop = whole.find(". "); stop != std::string::npos) whole = trimmed(whole.substr(0, stop));  // "Height. Press Enter ..."
    std::vector<std::string> alts;
    std::string rest = whole;
    for (;;) {
        size_t at = rest.find(", or ");
        size_t len = 5;
        const size_t plain = rest.find(" or ");
        if (at == std::string::npos || (plain != std::string::npos && plain < at)) at = plain, len = 4;
        if (at == std::string::npos) break;
        alts.push_back(trimmed(rest.substr(0, at)));
        rest = rest.substr(at + len);
    }
    alts.push_back(trimmed(rest));
    if (alts.size() == 1) return whole;
    auto clean = [](std::string a) {
        if (lower(a).rfind("the ", 0) == 0) a = a.substr(4);
        return a;
    };
    static const char* const measures[] = {"spacing", "distance", "angle", "length", "radius", "number", "count", "height",
                                           "size",    "thickness", "width", "depth", "diameter", "degrees", "scale", "factor"};
    for (const std::string& a : alts)
        for (const char* m : measures)
            if (wordIn(a, m)) return clean(a);
    for (const std::string& a : alts)
        if (!wordIn(a, "point") && !wordIn(a, "cell")) return clean(a);
    return whole;
}

// "Number in X direction" -> "NumberInXDirection".
std::string camelKey(const std::string& label)
{
    std::string out;
    bool up = true;
    for (unsigned char c : label) {
        if (!std::isalnum(c)) {
            up = true;
            continue;
        }
        out += up ? char(std::toupper(c)) : char(c);
        up = false;
    }
    return out.empty() ? std::string("Value") : out;
}

bool wordIn(const std::string& text, const std::string& word)
{
    const std::string t = lower(text), w = lower(word);
    for (size_t at = t.find(w); at != std::string::npos; at = t.find(w, at + 1)) {
        const bool startOk = at == 0 || !std::isalnum(static_cast<unsigned char>(t[at - 1]));
        const size_t end = at + w.size();
        const bool endOk = end >= t.size() || !std::isalnum(static_cast<unsigned char>(t[end]));
        if (startOk && endOk) return true;
    }
    return false;
}

std::optional<bool> yesNoValue(const std::string& v)
{
    const std::string l = lower(v);
    if (l == "yes" || l == "true" || l == "on" || l == "y" || l == "1") return true;
    if (l == "no" || l == "false" || l == "off" || l == "n" || l == "0") return false;
    return std::nullopt;
}

bool isYesNo(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "no";
}

// A number typed on its own (not a point "1,2,3", not a word).
bool plainNumber(const std::string& text)
{
    return text.find(',') == std::string::npos && parseNumber(text).has_value();
}

bool sameText(const std::string& a, const std::string& b)
{
    const auto x = parseNumber(a), y = parseNumber(b);
    if (x && y) return std::abs(*x - *y) <= 1e-9 * std::max(1.0, std::abs(*x));
    const auto p = yesNoValue(a), q = yesNoValue(b);
    if (p && q && isYesNo(a)) return *p == *q;
    return lower(a) == lower(b);
}

const OptionState* offered(const Prompt& p, const std::string& name)
{
    for (const OptionState& o : p.options)
        if (lower(o.name) == lower(name) && !o.value.empty()) return &o;
    return nullptr;
}

// Every word of an option's name ("XNumber": X, Number; "FillAngle": Fill, Angle) is a word of the prompt's label.
bool optionNamesPrompt(const std::string& option, const std::string& label)
{
    std::vector<std::string> words;
    for (char c : option) {
        if (std::isupper(static_cast<unsigned char>(c)) || words.empty()) words.emplace_back();
        words.back() += c;
    }
    if (words.empty()) return false;
    for (const std::string& w : words)
        if (!wordIn(label, w)) return false;
    return true;
}

// Card 77K: a drag that only sets an option (FilletEdge's arrow sets Radius, ChamferEdge's Distance; not one of several
// arrows, "arrow N", which sets that arrow's own value): run again without it, the option given its last value.
bool dragIsOption(const RunRecord& r, const RecordedInput& i)
{
    return i.input.kind == Input::Kind::Drag && (r.name == "FilletEdge" || r.name == "ChamferEdge") && i.input.text.rfind("arrow ", 0) != 0;
}

bool draggedOptions(const RunRecord& r)
{
    for (const RecordedInput& i : r.inputs)
        if (dragIsOption(r, i)) return true;
    return false;
}

bool hasDrags(const RunRecord& r)
{
    for (const RecordedInput& i : r.inputs)
        if ((i.input.kind == Input::Kind::Drag && !dragIsOption(r, i)) || i.input.kind == Input::Kind::Stroke) return true;
    return false;
}

// ---- which commands run again (the declaration). The covered ones are checked by tests/test_adjust_last_71c.cpp: run
// again with a value changed, the result equals the command run fresh with it.
const std::vector<std::string>& covered()
{
    static const std::vector<std::string> names = {
        // solids
        "Box", "Cylinder", "Sphere", "Cone", "Torus",
        // extrusions
        "ExtrudeCrv", "ExtrudeSrf", "ExtrudeCrvTapered",
        // edges
        "FilletEdge", "ChamferEdge",
        // offsets
        "Offset", "OffsetSrf",
        // arrays
        "Array", "ArrayLinear", "ArrayPolar", "ArrayCrv",
        // deformations
        "Bend", "Twist", "Taper",
        // shells and booleans
        "Shell", "BooleanUnion", "BooleanDifference",
        // surfaces from curves
        "Loft", "Sweep1", "Pipe",
        // curves
        "Circle", "Rectangle",
    };
    return names;
}

const std::vector<std::pair<std::string, std::string>>& refused()
{
    // Card 71C's list of commands not run again yet (docs/commands/batch71_blender_unreal.md, "71C 完成").
    static const std::vector<std::pair<std::string, std::string>> names = {
        {"Undo", "undo itself is not a step"},
        {"Redo", "redo itself is not a step"},
        {"AddModifier", "a modifier stays editable on the object itself (EditModifiers, the Properties panel)"},
        {"EditModifiers", "a modifier stays editable on the object itself (EditModifiers, the Properties panel)"},
        {"CollapseModifiers", "collapsing is not a value to change"},
        {"Smooth", "its values are set in its own window while it previews"},
        {"SubDRelax", "its values are set in its own window while it previews"},
        {"ReduceMesh", "its values are set in its own window while it previews"},
        {"QuadRemesh", "its values are set in its own window while it previews"},
        {"VoxelRemesh", "it works in the background"},
        {"TextObject", "its text and font are set in its own window"},
        {"Text", "its words are set in its own window"},
        {"Sculpt", "it takes brush strokes dragged in a viewport"},
        {"Terrain", "it takes brush strokes dragged in a viewport"},
        {"Lasso", "it takes a stroke dragged in a viewport"},
        {"SelBrush", "it takes a stroke dragged in a viewport"},
        {"SketchPushPull", "it is dragged in a viewport"},
        {"MoveFace", "the face is dragged in a viewport (push_face changes it by a value)"},
        {"Gumball", "a gumball drag is not a command"},
        {"Move", "not checked yet: its values are points, which are picked"},
        {"Copy", "not checked yet: its values are points, which are picked"},
        {"Rotate", "not checked yet"},
        {"Scale", "not checked yet"},
        {"Mirror", "not checked yet: its values are points, which are picked"},
    };
    return names;
}

}  // namespace

RerunRule rerunRule(const std::string& command)
{
    // Card 71F: a node tool runs again from its options and the objects it was given.
    if (nodetools::findTool(command)) return {true, {}};
    for (const std::string& n : covered())
        if (lower(n) == lower(command)) return {true, {}};
    for (const auto& [n, why] : refused())
        if (lower(n) == lower(command)) return {false, tr("%1 cannot be adjusted after it ran: %2.", n, why)};
    return {false, tr("%1 cannot be adjusted after it ran yet (not checked to run again with the same input).", command)};
}

std::vector<std::string> rerunCommands()
{
    std::vector<std::string> v = covered();
    std::sort(v.begin(), v.end());
    return v;
}

std::vector<std::pair<std::string, std::string>> rerunRefusedCommands() { return refused(); }

std::vector<AdjustSlot> adjustSlots(const RunRecord& r)
{
    std::vector<AdjustSlot> answers, options;
    // Typed numbers.
    for (size_t i = 0; i < r.inputs.size(); ++i) {
        const RecordedInput& ri = r.inputs[i];
        if (ri.input.kind != Input::Kind::Text || !plainNumber(ri.input.text)) continue;
        AdjustSlot s;
        s.kind = AdjustSlot::Kind::Answer;
        s.label = promptLabel(ri.before.text);
        s.key = camelKey(s.label);
        // The prompt names one of its number options ("Offset distance" with Distance=1): the number is that option.
        for (const OptionState& o : ri.before.options)
            if (!o.value.empty() && parseNumber(o.value) && wordIn(s.label, o.name)) {
                s.key = o.name;
                break;
            }
        // Typed right after an option's name ("Radius", then "1" at "Fillet radius <1>"): the number is that option.
        if (i > 0) {
            const RecordedInput& prev = r.inputs[i - 1];
            if (prev.input.kind == Input::Kind::Text)
                for (const OptionState& o : prev.before.options)
                    if (lower(o.name) == lower(prev.input.text) && !o.value.empty() && parseNumber(o.value)) {
                        s.key = s.label = o.name;
                        break;
                    }
        }
        s.value = ri.input.text;
        s.number = true;
        s.input = int(i);
        // A later answer to the same value wins (a value typed twice).
        answers.erase(std::remove_if(answers.begin(), answers.end(), [&](const AdjustSlot& a) { return lower(a.key) == lower(s.key); }),
                      answers.end());
        answers.push_back(s);
    }
    // Options, with the value the last prompt offering each showed (or the one typed with the name).
    auto noteOption = [&](const std::string& name, const std::string& value, const std::vector<std::string>& choices) {
        if (value.empty()) return;
        for (AdjustSlot& o : options)
            if (lower(o.key) == lower(name)) {
                o.value = value;
                if (!choices.empty()) o.choices = choices;
                o.yesNo = o.choices.empty() && isYesNo(value);
                o.number = !o.yesNo && o.choices.empty() && plainNumber(value);
                return;
            }
        AdjustSlot s;
        s.kind = AdjustSlot::Kind::Option;
        s.key = s.label = name;
        s.value = value;
        s.choices = choices;
        s.yesNo = choices.empty() && isYesNo(value);
        s.number = !s.yesNo && choices.empty() && plainNumber(value);
        options.push_back(s);
    };
    for (const auto& [n, v] : r.held) noteOption(n, v, {});
    for (const RecordedInput& ri : r.inputs)
        for (const OptionState& o : ri.before.options) noteOption(o.name, o.value, o.choices);
    for (const OptionState& o : r.values) noteOption(o.name, o.value, o.choices);  // card 71F: the values it used
    // An option showing what a typed number answered ("XNumber=3" after "Number in X direction" was answered 3): one
    // value, named as the option (what Name=Value takes), changed as the typed number.
    for (AdjustSlot& a : answers)
        for (const AdjustSlot& o : options)
            if (lower(a.key) != lower(o.key) && o.number && sameText(a.value, o.value) && optionNamesPrompt(o.key, a.label) &&
                std::none_of(answers.begin(), answers.end(), [&](const AdjustSlot& b) { return lower(b.key) == lower(o.key); }))
                a.key = o.key;
    std::vector<AdjustSlot> out = answers;
    for (const AdjustSlot& o : options) {
        const bool dup = std::any_of(answers.begin(), answers.end(), [&](const AdjustSlot& a) { return lower(a.key) == lower(o.key); });
        if (!dup) out.push_back(o);
    }
    for (AdjustSlot& s : out)
        for (const auto& [k, v] : r.viaHistory)
            if (lower(k) == lower(s.key)) s.value = v;
    return out;
}

// ---- AdjustLast ------------------------------------------------------------------------------------------------------

AdjustLast::AdjustLast(Document& doc, CommandRunner& runner) : m_doc(doc), m_runner(runner) { m_runner.setRunTap(this); }

AdjustLast::~AdjustLast()
{
    if (m_runner.runTap() == this) m_runner.setRunTap(nullptr);
}

void AdjustLast::runStarted(const std::string& name, const std::string& args, const std::vector<std::pair<std::string, std::string>>& held,
                            const ON_Plane& cplane)
{
    m_running = true;
    m_open = {};
    m_open.name = name;
    m_open.args = args;
    m_open.held = held;
    m_open.cplane = cplane;
    m_open.selection = m_doc.selectionOrder();
    m_open.edgeParts = m_doc.edgeParts();  // card 71G
    m_open.faceParts = m_doc.faceParts();
    m_open.undoMark = m_doc.undoCount();
}

void AdjustLast::runInput(const Input& in, const Prompt& before)
{
    if (!m_running) return;
    m_open.inputs.push_back({in, before, m_doc.selectionOrder()});
}

void AdjustLast::runValues(const std::vector<OptionState>& values)
{
    if (m_running) m_open.values = values;
}

void AdjustLast::runEnded(const std::string& name, bool done)
{
    if (!m_running) return;
    m_running = false;
    // Only a run that left its own undo step (Undo and Redo make none of their own; a run that changed nothing leaves none).
    if (!done || m_doc.undoCount() != m_open.undoMark + 1 || m_doc.undoName() != name) return;
    m_open.undoEnd = m_doc.undoCount();
    m_open.revision = m_doc.revision();
    m_open.made = m_doc.lastResult();
    m_open.history = false;
    for (ObjectId id : m_open.made)
        if (const Object* o = m_doc.find(id); o && historyOf(*o)) m_open.history = true;
    m_last = std::move(m_open);
    m_open = {};
    m_has = true;
}

const RunRecord* AdjustLast::current() const { return why().empty() ? &m_last : nullptr; }

std::string AdjustLast::why() const
{
    if (!m_has) return tr("No step to adjust: run a command first.");
    if (m_runner.active()) return tr("%1 is running: the last step can be adjusted once it ends.", m_runner.runningName());
    if (m_doc.revision() != m_last.revision || m_doc.undoCount() != m_last.undoEnd)
        return tr("The last %1 step was superseded: the model changed after it (%2). Only the step just done can be adjusted.", m_last.name,
                  m_doc.undoName().empty() ? std::string("undo") : m_doc.undoName());
    if (const RerunRule rule = rerunRule(m_last.name); !rule.ok) return rule.why;
    if (hasDrags(m_last)) return tr("%1 cannot be adjusted after it ran: it took drags in a viewport.", m_last.name);
    return {};
}

std::vector<AdjustSlot> AdjustLast::values() const
{
    const RunRecord* r = current();
    return r ? adjustSlots(*r) : std::vector<AdjustSlot>{};
}

void AdjustLast::restoreSelection(const std::vector<std::pair<ObjectId, long>>& sel)
{
    m_doc.clearSelection();
    std::vector<ObjectId> batch;
    long at = 0;
    bool first = true;
    for (const auto& [id, b] : sel) {
        if (!m_doc.find(id)) continue;
        if (!first && b != at && !batch.empty()) {
            m_doc.selectBatch(batch);
            batch.clear();
        }
        batch.push_back(id);
        at = b;
        first = false;
    }
    if (!batch.empty()) m_doc.selectBatch(batch);
}

AdjustLast::Result AdjustLast::throughHistory(const RunRecord& rec, const std::vector<AdjustSlot>& list,
                                              const std::map<int, std::string>& newValues)
{
    Result res;
    res.command = rec.name;
    const HistoryRecord* h = nullptr;
    ObjectId child = 0;
    for (ObjectId id : rec.made)
        if (const Object* o = m_doc.find(id))
            if ((h = historyOf(*o))) {
                child = id;
                break;
            }
    if (!h) return res;
    // Every changed value must be one of the history's values (by its name, or named in the prompt's words).
    std::vector<std::pair<std::string, double>> set;
    for (const auto& [i, v] : newValues) {
        const AdjustSlot& s = list[size_t(i)];
        std::string key;
        for (const auto& [k, val] : h->values)
            if (lower(k) == lower(s.key) || wordIn(s.label, k)) key = k;
        if (key.empty()) return res;
        double d = 0;
        if (s.yesNo) d = yesNoValue(v).value_or(false) ? 1 : 0;
        else if (const auto n = parseNumber(v)) d = *n;
        else return res;
        set.emplace_back(key, d);
    }
    m_doc.beginUndo(rec.name);
    for (const auto& [k, d] : set) {
        std::string why;
        if (setHistoryValue(m_doc, child, k, d, &why) == 0) {
            m_doc.cancelUndo();
            res.why = tr("%1: through its history: %2", rec.name, why);
            res.viaHistory = true;
            return res;
        }
    }
    m_doc.endUndo();
    m_doc.mergeUndoSince(rec.undoMark, rec.name);  // still the command's one step
    m_last.undoEnd = m_doc.undoCount();
    m_last.revision = m_doc.revision();
    for (const auto& [i, v] : newValues) {
        const AdjustSlot& s = list[size_t(i)];
        res.changed.push_back(s.key + ": " + s.value + " -> " + v);
        m_last.viaHistory[s.key] = v;
    }
    res.ok = true;
    res.viaHistory = true;
    res.made = m_last.made;
    return res;
}

AdjustLast::Result AdjustLast::adjust(const std::vector<std::pair<std::string, std::string>>& values)
{
    Result res;
    if (const std::string w = why(); !w.empty()) {
        res.why = w;
        return res;
    }
    const RunRecord rec = m_last;  // a copy: the run again replaces m_last
    res.command = rec.name;
    const std::vector<AdjustSlot> list = adjustSlots(rec);
    if (values.empty()) {
        res.why = tr("Give the values to change (Name=Value).");
        return res;
    }
    // Each value by key or label, checked.
    std::map<int, std::string> newValues;  // slot index -> value
    for (const auto& [k, v] : values) {
        int found = -1;
        for (size_t i = 0; i < list.size() && found < 0; ++i)
            if (lower(list[i].key) == lower(k) || lower(list[i].label) == lower(k)) found = int(i);
        if (found < 0) {
            std::string keys;
            for (const AdjustSlot& s : list) keys += (keys.empty() ? "" : ", ") + s.key;
            res.why = tr("%1 has no value '%2' to adjust (its values: %3).", rec.name, k, keys.empty() ? std::string("none") : keys);
            return res;
        }
        const AdjustSlot& s = list[size_t(found)];
        std::string val = trimmed(v);
        if (s.yesNo) {
            const auto b = yesNoValue(val);
            if (!b) {
                res.why = tr("%1 is Yes or No (given '%2').", s.key, v);
                return res;
            }
            val = *b ? "Yes" : "No";
        } else if (s.number && !plainNumber(val)) {
            res.why = tr("%1 is a number (given '%2').", s.key, v);
            return res;
        } else if (!s.choices.empty()) {  // card 71F: one of its values
            std::string list, found;
            for (const std::string& c : s.choices) {
                list += (list.empty() ? "" : ", ") + c;
                if (lower(c) == lower(val)) found = c;
            }
            if (found.empty()) {
                res.why = tr("%1 is one of %2 (given '%3').", s.key, list, v);
                return res;
            }
            val = found;
        }
        if (!sameText(s.value, val)) newValues[found] = val;
    }
    if (newValues.empty()) {
        res.ok = true;
        res.made = rec.made;
        return res;  // nothing differs: nothing done
    }
    // Commands with construction history: the values through History when they are its values.
    if (rec.history) {
        Result h = throughHistory(rec, list, newValues);
        if (h.ok || h.viaHistory) return h;
    }
    // Run again: the values changed through History before count as given.
    std::map<int, std::string> answers;                        // input index -> text
    std::vector<std::pair<std::string, std::string>> options;  // option name -> value
    for (size_t i = 0; i < list.size(); ++i) {
        const AdjustSlot& s = list[i];
        std::string v;
        if (const auto it = newValues.find(int(i)); it != newValues.end()) v = it->second;
        else if (rec.viaHistory.count(s.key)) v = rec.viaHistory.at(s.key);
        else continue;
        if (s.kind == AdjustSlot::Kind::Answer) answers[s.input] = v;
        else options.emplace_back(s.key, v);
    }
    // Card 77K: a dragged arrow's size (an option the drag set) is given again as the option, since the drag is not.
    if (draggedOptions(rec))
        for (const AdjustSlot& s : list)
            if (s.kind == AdjustSlot::Kind::Option && s.number &&
                std::none_of(options.begin(), options.end(), [&](const auto& o) { return lower(o.first) == lower(s.key); }))
                options.emplace_back(s.key, s.value);
    std::vector<std::pair<std::string, std::string>> held = rec.held;
    for (auto& [n, v] : held)
        for (const auto& [on, ov] : options)
            if (lower(n) == lower(on)) v = ov;
    // Card 71F: options the command said it used, which no prompt may offer again (a node tool run at once on the
    // selection): changed ones go with its name.
    for (const auto& [on, ov] : options)
        if (std::any_of(rec.values.begin(), rec.values.end(), [&](const OptionState& o) { return lower(o.name) == lower(on); }) &&
            std::none_of(held.begin(), held.end(), [&](const auto& h) { return lower(h.first) == lower(on); }))
            held.emplace_back(on, ov);

    m_rerunning = true;
    const ON_Plane planeBefore = m_runner.cplane();
    const bool recordBefore = historySettings().record;
    if (!m_doc.undo()) {
        m_rerunning = false;
        res.why = tr("The last step could not be undone.");
        return res;
    }
    restoreSelection(rec.selection);
    // Card 71G: the edges and faces it started with (picked before it ran) go back too; clearSelection took them.
    if (!rec.edgeParts.empty()) m_doc.setEdgeParts(rec.edgeParts);
    if (!rec.faceParts.empty()) m_doc.setFaceParts(rec.faceParts);
    m_runner.setCPlane(rec.cplane);
    if (rec.history) historySettings().record = true;  // the run again records history as the step did
    // Card 77K (71C's leftover): which changed options some prompt of the run again offered (or the command said it
    // used): the others did nothing, and the answer says so instead of "changed".
    std::set<std::string> used;
    for (const OptionState& o : rec.values) used.insert(lower(o.name));
    auto giveOptions = [&] {
        for (const auto& [n, v] : options) {
            if (!m_runner.active()) return;
            const OptionState* o = offered(m_runner.prompt(), n);
            if (o) used.insert(lower(n));
            if (o && !sameText(o->value, v)) m_runner.input(Input::typed(o->name + "=" + v));
        }
    };
    m_runner.holdOptions(held);
    m_runner.start(rec.name, rec.args);
    for (size_t i = 0; i < rec.inputs.size() && m_runner.active(); ++i) {
        const RecordedInput& ri = rec.inputs[i];
        if (dragIsOption(rec, ri)) continue;  // card 77K: its size is given as the option instead
        if (ri.before.selectObjects) restoreSelection(ri.selection);
        giveOptions();
        if (!m_runner.active()) break;
        Input in = ri.input;
        if (const auto it = answers.find(int(i)); it != answers.end()) in.text = it->second;
        m_runner.input(in);
    }
    giveOptions();  // the prompt after the last input (a command that ends with Enter still offers its options there)
    std::string failed;
    if (m_runner.active()) {
        failed = tr("%1 still asked \"%2\" after the recorded input.", rec.name, m_runner.prompt().text);
        m_runner.input(Input::escape());
    }
    const CommandRunner::Ended& ended = m_runner.lastEnded();
    if (failed.empty() && (ended.cancelled || m_doc.undoCount() != rec.undoMark + 1))
        failed = ended.message.empty() ? tr("%1 made nothing with these values.", rec.name) : ended.message;
    m_runner.setCPlane(planeBefore);
    historySettings().record = recordBefore;
    if (!failed.empty()) {
        // As it was: the step undone is done again.
        if (m_doc.undoCount() == rec.undoMark) m_doc.redo();
        m_last = rec;
        m_last.revision = m_doc.revision();
        m_last.undoEnd = m_doc.undoCount();
        m_has = true;
        m_rerunning = false;
        res.why = tr("%1 with these values failed: %2 The step is as it was.", rec.name, failed);
        return res;
    }
    m_rerunning = false;
    for (const auto& [i, v] : newValues) {
        const AdjustSlot& s = list[size_t(i)];
        if (s.kind == AdjustSlot::Kind::Option && !used.count(lower(s.key)))
            res.changed.push_back(tr("%1: not used (no prompt of %2 offered it when run again; it stays %3)", s.key, rec.name, s.value));
        else
            res.changed.push_back(s.key + ": " + s.value + " -> " + v);
    }
    res.ok = true;
    res.made = m_has ? m_last.made : std::vector<ObjectId>{};
    return res;
}

}  // namespace dn
