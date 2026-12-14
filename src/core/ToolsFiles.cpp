// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Purge, command files, Rescue3dmFile, SaveACopy and Repeat (docs/commands/tools_files.md).

#include "core/ToolsFiles.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

#include "core/Command.h"
#include "core/File3dm.h"
#include "core/Import.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimmed(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

std::string unquoted(std::string s)
{
    s = trimmed(std::move(s));
    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

std::string counted(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

struct UuidLess {
    bool operator()(const ON_UUID& a, const ON_UUID& b) const { return ON_UuidCompare(a, b) < 0; }
};

// The block definitions and annotation styles the geometry uses (instances and annotations).
void noteUses(const ON_Geometry* g, std::set<ON_UUID, UuidLess>& blocks, std::set<ON_UUID, UuidLess>& styles)
{
    if (!g) return;
    if (const auto* r = ON_InstanceRef::Cast(g)) blocks.insert(r->m_instance_definition_uuid);
    if (const auto* a = ON_Annotation::Cast(g)) styles.insert(a->DimensionStyleId());
}

int purgeLayers(Document& doc)
{
    const auto& L = doc.layers();
    std::vector<bool> keep(L.size(), false);
    for (size_t i = 0; i < L.size(); ++i)
        if (doc.objectsOnLayer(int(i)) > 0) keep[i] = true;
    for (const BlockDefinition& b : doc.blocks())
        for (const BlockMember& m : b.members)
            if (m.object.layer >= 0 && size_t(m.object.layer) < keep.size()) keep[size_t(m.object.layer)] = true;
    if (doc.currentLayer() >= 0 && size_t(doc.currentLayer()) < keep.size()) keep[size_t(doc.currentLayer())] = true;
    if (doc.dimensionLayer() >= 0) keep[size_t(doc.dimensionLayer())] = true;
    // A kept layer keeps the layers it sits in.
    for (size_t i = 0; i < L.size(); ++i)
        if (keep[i])
            for (int p = L[i].parent; p >= 0 && size_t(p) < L.size() && !keep[size_t(p)]; p = L[size_t(p)].parent) keep[size_t(p)] = true;
    int removed = 0;
    // Sublayers first: a layer goes once nothing sits in it any more.
    for (bool progress = true; progress;) {
        progress = false;
        for (int i = int(doc.layers().size()) - 1; i >= 0; --i) {
            if (keep[size_t(i)]) continue;
            const bool parentOfSome = std::any_of(doc.layers().begin(), doc.layers().end(), [&](const Layer& l) { return l.parent == i; });
            if (parentOfSome) continue;
            if (!doc.deleteLayer(i)) continue;
            keep.erase(keep.begin() + i);
            ++removed;
            progress = true;
        }
    }
    return removed;
}

int purgeBlocks(Document& doc)
{
    std::set<ON_UUID, UuidLess> used, styles;
    for (const Object& o : doc.objects()) noteUses(o.geometry.get(), used, styles);
    // Definitions used inside used definitions (nested blocks).
    for (bool grew = true; grew;) {
        grew = false;
        for (const BlockDefinition& b : doc.blocks()) {
            if (!used.count(b.id)) continue;
            for (const BlockMember& m : b.members) {
                const size_t before = used.size();
                noteUses(m.object.geometry.get(), used, styles);
                if (used.size() != before) grew = true;
            }
        }
    }
    std::vector<BlockDefinition> table;
    int removed = 0;
    for (const BlockDefinition& b : doc.blocks()) {
        if (used.count(b.id)) table.push_back(b);
        else ++removed;
    }
    if (removed) doc.setBlocks(std::move(table));
    return removed;
}

int purgeLinetypes(Document& doc)
{
    const size_t n = doc.linetypes().size();
    std::vector<bool> used(n, false);
    auto use = [&](int i) {
        if (i >= 0 && size_t(i) < n) used[size_t(i)] = true;
    };
    for (const Object& o : doc.objects()) use(o.linetype);
    for (const Layer& l : doc.layers()) use(l.linetype);
    for (const BlockDefinition& b : doc.blocks())
        for (const BlockMember& m : b.members) use(m.object.linetype);
    std::vector<int> to(n, -1);
    std::vector<ON_Linetype> table;
    for (size_t i = 0; i < n; ++i)
        if (used[i]) {
            to[i] = int(table.size());
            table.push_back(doc.linetypes()[i]);
        }
    const int removed = int(n - table.size());
    if (!removed) return 0;
    auto mapped = [&](int i) { return i >= 0 && size_t(i) < n ? to[size_t(i)] : i; };
    // Objects, layers and block members point at the new places first (each change undoable), then the table shrinks.
    std::vector<std::pair<ObjectId, int>> moves;
    for (const Object& o : doc.objects())
        if (o.linetype >= 0 && mapped(o.linetype) != o.linetype) moves.emplace_back(o.id, mapped(o.linetype));
    for (const auto& [id, lt] : moves) doc.setObjectLinetype(id, lt);
    for (size_t i = 0; i < doc.layers().size(); ++i) {
        Layer l = doc.layers()[i];
        if (l.linetype < 0 || mapped(l.linetype) == l.linetype) continue;
        l.linetype = mapped(l.linetype);
        doc.setLayer(int(i), l);
    }
    bool membersMoved = false;
    auto blocks = doc.blocks();
    for (BlockDefinition& b : blocks)
        for (BlockMember& m : b.members)
            if (m.object.linetype >= 0 && mapped(m.object.linetype) != m.object.linetype) {
                m.object.linetype = mapped(m.object.linetype);
                membersMoved = true;
            }
    if (membersMoved) doc.setBlocks(std::move(blocks));
    doc.changeLinetypes(std::move(table));
    return removed;
}

int purgeDimStyles(Document& doc)
{
    std::set<ON_UUID, UuidLess> blocks, used;
    for (const Object& o : doc.objects()) noteUses(o.geometry.get(), blocks, used);
    for (const BlockDefinition& b : doc.blocks())
        for (const BlockMember& m : b.members) noteUses(m.object.geometry.get(), blocks, used);
    used.insert(doc.currentDimStyleId());
    // A kept style keeps the style it is made from.
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& s : doc.dimStyles())
            if (s && used.count(s->Id()) && ON_UuidIsNotNil(s->ParentId()) && used.insert(s->ParentId()).second) grew = true;
    }
    std::vector<std::shared_ptr<const ON_DimStyle>> list;
    int removed = 0;
    for (const auto& s : doc.dimStyles()) {
        if (!s || used.count(s->Id())) list.push_back(s);
        else ++removed;
    }
    if (removed) doc.changeDimStyles(std::move(list));
    return removed;
}

}  // namespace

std::string PurgeReport::text() const
{
    if (!total()) return "Nothing to purge: everything is in use.";
    std::vector<std::string> parts;
    if (layers) parts.push_back(counted(layers, "layer", "layers"));
    if (blocks) parts.push_back(counted(blocks, "block definition", "block definitions"));
    if (materials) parts.push_back(counted(materials, "material", "materials"));
    if (linetypes) parts.push_back(counted(linetypes, "linetype", "linetypes"));
    if (dimStyles) parts.push_back(counted(dimStyles, "annotation style", "annotation styles"));
    std::string s = "Purged ";
    for (size_t i = 0; i < parts.size(); ++i) s += (i ? ", " : "") + parts[i];
    return s + ".";
}

PurgeReport purgeUnused(Document& doc, const PurgeOptions& o)
{
    PurgeReport r;
    // Blocks first: a definition that goes may free a layer, a linetype or a style its members used.
    if (o.blocks) r.blocks = purgeBlocks(doc);
    if (o.layers) r.layers = purgeLayers(doc);
    if (o.linetypes) r.linetypes = purgeLinetypes(doc);
    if (o.dimStyles) r.dimStyles = purgeDimStyles(doc);
    return r;
}

// ---------------------------------------------------------------- command files

std::vector<CommandLine> commandFileLines(const std::string& text)
{
    std::vector<CommandLine> out;
    int number = 0;
    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        ++number;
        std::string line = trimmed(text.substr(at, end - at));
        if (!line.empty() && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line = trimmed(line.substr(3));  // a UTF-8 mark
        // Card 77G: ';' starts a comment line too (the macro panel and editor say so), as '#' does.
        if (!line.empty() && line.front() != '#' && line.front() != ';') out.push_back({number, line});
        if (end == text.size()) break;
        at = end + 1;
    }
    return out;
}

std::vector<std::string> macroWords(const std::string& line)
{
    std::vector<std::string> words;
    std::string w;
    bool quoted = false, any = false;
    for (char c : line) {
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (!quoted && (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v')) {
            // ASCII spaces only (修正 2026-11-19): std::isspace in a UTF-8 locale took the byte 0xA0 inside 格 for one.
            if (any) words.push_back(w);
            w.clear();
            any = false;
        } else {
            w += c;
            any = true;
        }
    }
    if (any) words.push_back(w);
    return words;
}

void CommandFilePlayer::play(std::vector<CommandLine> lines, const std::string& file)
{
    if (m_playing) stop("stopped: another file started");
    m_lines = std::move(lines);
    m_file = file;
    m_next = 0;
    m_stoppedAt = 0;
    m_why.clear();
    m_note.clear();
    m_read.clear();
    m_playing = true;
    m_waiting = false;
    m_runner.setRepeatHeld(true);
    say("ReadCommandFile: " + m_file + ", " + counted(int(m_lines.size()), "command", "commands"));
    run();
}

bool CommandFilePlayer::playTyped(const std::string& text)
{
    if (m_playing) stop("stopped: a line was typed");
    // What an MCP client's last run ended with stays as it was: this line is the user's.
    const int stoppedAt = m_stoppedAt;
    const std::string why = m_why, note = m_note;
    m_lines = {CommandLine{1, trimmed(text), {}}};
    m_file.clear();
    m_next = 1;
    m_read.clear();
    m_note.clear();
    m_playing = true;
    m_waiting = false;
    m_typedLine = true;
    m_runner.setRepeatHeld(true);
    const bool ok = runLine(m_lines.front());
    // A command still waiting (a point not typed) is the user's from here, as if its words had been typed one by one.
    if (ok && !m_note.empty()) say(m_note);
    m_playing = m_waiting = false;
    m_runner.setRepeatHeld(false);
    m_typedLine = false;
    m_stoppedAt = stoppedAt;
    m_why = why;
    m_note = note;
    return ok;
}

std::vector<std::string> typedInputWords(const std::string& text, const Prompt& prompt)
{
    if (text.find('"') != std::string::npos) return {};  // quoted text is one input
    const std::vector<std::string> words = macroWords(text);
    if (words.size() < 2) return {};
    auto lowered = [](std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    for (const std::string& w : words) {
        // A number or a point: 5, -2.5, 1e3, 10,0,5, r10,0, @10<45, <45.
        bool digit = false, coordinate = true;
        for (size_t i = 0; i < w.size() && coordinate; ++i) {
            const char c = w[i];
            if (std::isdigit(static_cast<unsigned char>(c))) digit = true;
            else if (i == 0 && (c == 'r' || c == 'R' || c == '@')) continue;
            else if (c != ',' && c != '.' && c != '-' && c != '+' && c != '<' && c != 'e' && c != 'E') coordinate = false;
        }
        if (coordinate && digit) continue;
        if (CommandRunner::optionAssignment(w)) continue;  // Name=Value
        const std::string k = lowered(w);
        if (k == "enter" || k == "esc" || k == "escape") continue;
        bool option = false;
        for (const OptionState& o : prompt.options)
            if (lowered(o.name) == k) option = true;
        if (!option) return {};  // a word of text (a name, a layer's name ...): the whole line is one input
    }
    return words;
}

void CommandFilePlayer::stop(const std::string& why)
{
    if (!m_playing) return;
    m_playing = m_waiting = false;
    m_runner.setRepeatHeld(false);
    if (!why.empty()) say("ReadCommandFile: " + why);
}

void CommandFilePlayer::commandEnded(bool finished)
{
    if (!m_playing) return;
    if (m_feeding) {  // ended while its words were being given: runLine looks
        if (finished) m_endedWhileFeeding = true;
        else m_cancelledWhileFeeding = true;
        return;
    }
    if (!m_waiting) return;
    m_waiting = false;
    if (!finished) {
        const int at = m_lines[m_next - 1].number;
        m_stoppedAt = at;
        m_why = cancelReason(m_lines[m_next - 1]);
        stop("line " + std::to_string(at) + " was cancelled; the lines after it were not run");
        return;
    }
    run();
}

bool CommandFilePlayer::insertLines(std::vector<CommandLine> lines, const std::string& file, std::string& why)
{
    if (!m_playing) {
        why = "nothing is playing";
        return false;
    }
    if (++m_read[file] > 8) {
        why = file + " was read 8 times already (does it read itself?)";
        return false;
    }
    if (m_lines.size() + lines.size() > 100000) {
        why = "more than 100,000 lines in all";
        return false;
    }
    for (CommandLine& l : lines) l.file = file;
    m_lines.insert(m_lines.begin() + std::ptrdiff_t(m_next), lines.begin(), lines.end());
    say("ReadCommandFile: " + file + ", " + counted(int(lines.size()), "command", "commands"));
    return true;
}

bool CommandFilePlayer::resumeIfEnded()
{
    if (!m_playing || !m_waiting || m_feeding || m_runner.active()) return false;
    commandEnded(!m_runner.lastEnded().cancelled);
    return true;
}

std::string CommandFilePlayer::cancelReason(const CommandLine& line) const
{
    // The command's own last words as it was cancelled, when it said why (a Boolean that found nothing ...).
    const auto& e = m_runner.lastEnded();
    const std::string name = e.name.empty() ? line.text.substr(0, line.text.find(' ')) : e.name;
    return e.cancelled && !e.message.empty() ? name + " was cancelled: " + e.message : name + " was cancelled";
}

void CommandFilePlayer::run()
{
    while (m_playing && !m_waiting && m_next < m_lines.size()) {
        const CommandLine line = m_lines[m_next++];  // a copy: ReadCommandFile on it inserts lines (card CMDFIX2)
        if (!runLine(line)) return;
    }
    if (m_playing && !m_waiting) {
        m_stoppedAt = -1;
        stop("done, " + counted(int(m_lines.size()), "line", "lines") + " run");
    }
}

bool CommandFilePlayer::runLine(const CommandLine& line)
{
    auto fail = [&](const std::string& why) {
        m_stoppedAt = line.number;
        m_why = why;
        if (m_runner.active()) m_runner.input(Input::escape());
        if (m_typedLine) {  // card 58F: a line typed on the command line says only why
            stop();
            say(why);
        } else {
            stop("stopped at line " + std::to_string(line.number) + (line.file.empty() ? "" : " of " + line.file) + " (" + line.text + "): " + why);
        }
        return false;
    };
    if (m_runner.active()) m_runner.input(Input::escape());  // a command left running by the user
    std::vector<std::string> words = macroWords(line.text);
    if (words.empty()) return true;
    std::string rest;
    if (const size_t sp = line.text.find_first_of(" \t"); sp != std::string::npos) rest = trimmed(line.text.substr(sp));
    // Card 46A: "Units=Meters" (written as an option is) is Units with Meters.
    if (words.front().size() > 6 && (words.front().rfind("Units=", 0) == 0 || words.front().rfind("units=", 0) == 0 || words.front().rfind("UNITS=", 0) == 0)) {
        const std::string unit = words.front().substr(6);
        words.front() = "Units";
        words.insert(words.begin() + 1, unit);
        rest = rest.empty() ? unit : unit + " " + rest;
    }
    const std::string name = words.front();
    m_feeding = true;
    m_endedWhileFeeding = m_cancelledWhileFeeding = false;
    // The window's own commands (dialogs, panels, files) take the line whole.
    m_refused.clear();
    if (m_start && m_start(name, rest)) {
        m_feeding = false;
        if (!m_refused.empty()) {  // card 37D: the window's command refused the line's words
            const std::string why = m_refused;
            m_refused.clear();
            return fail(why);
        }
        if (m_runner.active()) m_waiting = true;  // it started a runner command that waits for the user
        return true;
    }
    const auto made = createCommand(name);
    if (!made) {
        m_feeding = false;
        return fail("there is no command \"" + name + "\"");
    }
    // Card 75F (F09): a command whose words are its own arguments (ModifierParts <object> <layer> <parameter>) gets them
    // with its start, not one by one as inputs.
    if (made->takesArguments()) {
        m_runner.start(name, rest);
        m_feeding = false;
        if (m_cancelledWhileFeeding && !m_runner.active()) return fail(cancelReason(line));
        if (m_runner.active()) m_waiting = true;
        return true;
    }
    // Batch 27B (docs/commands/mcp_ai_modeling.md): options right after the name (Name=Value) are given at the first
    // prompt that offers them, so options of a later prompt (Copy InPlace=Yes) and of commands that run at once on the
    // selection (ProjectToCPlane DeleteInput=No) are not lost.
    size_t first = 1;
    std::vector<std::pair<std::string, std::string>> options;
    for (; first < words.size(); ++first) {
        const auto nv = CommandRunner::optionAssignment(words[first]);
        if (!nv) break;
        options.push_back(*nv);
    }
    m_runner.holdOptions(std::move(options));
    if (first < words.size()) m_runner.setLineWordsLeft(int(words.size() - first));  // card 77N: start knows that words follow
    m_runner.start(name);
    m_runner.setLineWordsLeft(-1);
    for (size_t i = first; i < words.size(); ++i) {
        if (m_cancelledWhileFeeding) break;
        if (!m_runner.active()) {
            m_feeding = false;
            const std::string hint = m_runner.lastEnded().wordsAfterEnd;  // batch 29A
            // Batch 31C (docs/commands/ai_native_plan_check.md): a command that finished before its last words (Polyline
            // closing itself on its first point, then "Enter") did its work: the words left over are a note, not a
            // failure, and the lines after it still run. A cancelled one stops the file as before.
            if (!m_runner.lastEnded().cancelled && !m_cancelledWhileFeeding) {
                std::string left;
                for (size_t k = i; k < words.size(); ++k) left += (left.empty() ? "" : " ") + words[k];
                if (!m_note.empty()) m_note += " ";
                m_note += name + " had finished before \"" + left + "\" (not used)" + (hint.empty() ? "." : ". " + hint);
                if (m_runner.active()) m_waiting = true;
                return true;
            }
            return fail(name + " had ended before \"" + words[i] + "\"" + (hint.empty() ? "" : ". " + hint));
        }
        const std::string& w = words[i];
        m_runner.setLineWordsLeft(int(words.size() - 1 - i));  // card CMDFIX2 (7)
        if (lower(w) == "enter") m_runner.input(Input::enter());
        else if (lower(w) == "esc" || lower(w) == "escape") m_runner.input(Input::escape());
        else m_runner.typed(w);
        m_runner.setLineWordsLeft(-1);
    }
    m_feeding = false;
    if (m_cancelledWhileFeeding && !m_runner.active()) {
        const std::string why = cancelReason(line);
        return fail(why);
    }
    if (m_runner.active()) m_waiting = true;  // waits for a click; commandEnded goes on
    return true;
}

// ---------------------------------------------------------------- Rescue3dmFile, SaveACopy

bool rescue3dmFile(Document& doc, const std::string& path, std::vector<ObjectId>& ids, int& lost, std::string& report)
{
    lost = 0;
    const std::string file = std::filesystem::path(path).filename().string();
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::u8path(path), ec)) {
        report = "There is no file " + path + ".";
        return false;
    }
    // The object records the file shows (their chunk marks; a truncated file shows those before the cut).
    int records = 0;
    {
        std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const unsigned int code = TCODE_OBJECT_RECORD;
        unsigned char mark[4];
        for (int k = 0; k < 4; ++k) mark[k] = static_cast<unsigned char>((code >> (8 * k)) & 0xFF);
        for (size_t i = 0; i + 4 <= bytes.size(); ++i)
            if (std::memcmp(bytes.data() + i, mark, 4) == 0) ++records;
    }
    Document src;
    std::string error;
    int read = 0, skipped = 0, invalid = 0;
    const bool whole = read3dmDamaged(src, path, &error, &read, &skipped, &invalid);
    const ON_Xform xf = ON_Xform::DiagonalTransformation(unitScale(src.units(), doc.units()));
    addDocumentObjects(doc, src, xf, ids);
    const int rescued = int(ids.size());
    lost = std::max(0, records - read);
    report = "Rescue3dmFile: " + file + ": rescued " + counted(rescued, "object", "objects") + ", " +
             std::to_string(lost) + " lost";
    if (whole) report += " (the file read cleanly).";
    else
        report += ". The file stops making sense part way (" +
                  (error.empty() ? std::string("cut short or damaged") : trimmed(error.substr(0, error.find('\n')))) +
                  "); anything after that point cannot be seen or counted.";
    if (skipped) report += " " + counted(skipped, "object of a kind", "objects of kinds") + " Sophicfire cannot read were skipped.";
    if (invalid) report += " " + counted(invalid, "rescued object is", "rescued objects are") + " not valid (Check tells why).";
    return rescued > 0;
}

bool saveACopy(const Document& doc, const std::string& path, std::string& report)
{
    std::string error;
    if (!write3dm(doc, path, &error)) {
        report = "Could not save a copy to " + path + ": " + error;
        return false;
    }
    report = "Saved a copy as " + std::filesystem::path(path).filename().string() + " (this model keeps its own name).";
    return true;
}

// ---------------------------------------------------------------- commands

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// Purge: Layers, BlockDefinitions, Materials, Linetypes, DimensionStyles, each Yes or No (all Yes to begin); Enter purges.
class PurgeCommand : public Command {
public:
    const char* name() const override { return "Purge"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (const std::string& w : macroWords(args)) set(w);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text && !set(in.text)) return cont(prompt(), "Unknown option: " + in.text);
        return cont(prompt());
    }

private:
    PurgeOptions m_o;
    struct Opt {
        const char* name;
        bool PurgeOptions::* field;
    };
    static constexpr Opt kOpts[] = {{"Layers", &PurgeOptions::layers},
                                    {"BlockDefinitions", &PurgeOptions::blocks},
                                    {"Materials", &PurgeOptions::materials},
                                    {"Linetypes", &PurgeOptions::linetypes},
                                    {"DimensionStyles", &PurgeOptions::dimStyles}};
    // "Layers" turns it over; "Layers=No" sets it.
    bool set(const std::string& text)
    {
        const std::string t = lower(trimmed(text));
        const size_t eq = t.find('=');
        const std::string key = eq == std::string::npos ? t : trimmed(t.substr(0, eq));
        for (const Opt& o : kOpts)
            if (lower(o.name) == key) {
                if (eq == std::string::npos) m_o.*o.field = !(m_o.*o.field);
                else {
                    const std::string v = trimmed(t.substr(eq + 1));
                    if (v != "yes" && v != "no") return false;
                    m_o.*o.field = v == "yes";
                }
                return true;
            }
        return false;
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Unused items to purge; press Enter to purge";
        for (const Opt& o : kOpts) p.options.push_back({o.name, m_o.*o.field ? "Yes" : "No"});
        return p;
    }
    Step run(CommandContext& ctx)
    {
        const PurgeReport r = purgeUnused(ctx.doc, m_o);
        std::string msg = r.text();
        if (m_o.materials) msg += " (Sophicfire keeps no material table yet.)";
        return {Step::State::Done, {}, msg};
    }
};

// Rescue3dmFile: the file's path given (the window's dialog), or typed.
class RescueCommand : public Command {
public:
    const char* name() const override { return "Rescue3dmFile"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!unquoted(args).empty()) return run(ctx, unquoted(args));
        Prompt p;
        p.text = "Damaged .3dm file to rescue objects from";
        return cont(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind != Input::Kind::Text) return {Step::State::Cancelled, {}, {}};
        return run(ctx, unquoted(in.text));
    }

private:
    Step run(CommandContext& ctx, const std::string& path)
    {
        std::vector<ObjectId> ids;
        int lost = 0;
        std::string report;
        const bool ok = rescue3dmFile(ctx.doc, path, ids, lost, report);
        if (!ok) return {Step::State::Cancelled, {}, report};
        std::vector<ObjectId> pick;
        for (ObjectId id : ids)
            if (const Object* o = ctx.doc.find(id); o && ctx.doc.isSelectable(*o)) pick.push_back(id);
        ctx.doc.setSelection(pick);
        return {Step::State::Done, {}, report};
    }
};

// Repeat: turns the repeating of commands on or off ("On" / "Off" given: set so).
class RepeatCommand : public Command {
public:
    const char* name() const override { return "Repeat"; }
    bool recordsUndo() const override { return false; }
    bool takesArguments() const override { return true; }  // card 77G: "Repeat Off" on a line sets it
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string a = lower(trimmed(args));
        if (!ctx.repeatMode) return {Step::State::Cancelled, {}, "Repeat: not available here."};
        const bool on = ctx.repeatMode(a == "on" || a == "yes" ? 1 : a == "off" || a == "no" ? 0 : -1);
        return {Step::State::Done, {}, on ? "Repeat on: each command starts again when it ends; Esc stops it."
                                          : "Repeat off."};
    }
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Purge", dn::PurgeCommand())
DN_COMMAND("Rescue3dmFile", dn::RescueCommand())
DN_COMMAND("Repeat", dn::RepeatCommand())
