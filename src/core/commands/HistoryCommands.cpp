// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// History, HistoryUpdate, HistoryPurge, SelObjectsWithHistory, SelChildren, SelParents (docs/commands/history.md).
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/History.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
const char* yesNo(bool b) { return b ? "Yes" : "No"; }

// History: its four switches as options, changed on a copy; Enter keeps them, Escape leaves them as they were.
class HistoryCommand : public Command {
public:
    const char* name() const override { return "History"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s = historySettings();
        // Card 34E (docs/commands/ai_freeform.md, 33E gap 13): "History Record=Yes" typed as one line (the runner holds the
        // options typed with the name and gives them at the first prompt) is done once they are set: the runner presses
        // Enter after them, so the command does not stay waiting and eat the next line.
        if (args.empty() && ctx.optionsWaiting) {
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p);
        }
        if (!args.empty()) {
            // From a macro: "Record=Yes Update=No ..." set at once.
            // "Record Yes" (the History toolbar's buttons, card B-A): a value after the option's name is its value.
            std::vector<std::string> words;
            std::string word;
            std::string msg;
            for (size_t i = 0; i <= args.size(); ++i) {
                if (i == args.size() || std::isspace(static_cast<unsigned char>(args[i]))) {
                    if (!word.empty()) words.push_back(word);
                    word.clear();
                } else {
                    word += args[i];
                }
            }
            for (size_t i = 0; i < words.size(); ++i) {
                std::string w = words[i];
                if (i + 1 < words.size() && w.find('=') == std::string::npos) {
                    const std::string v = lower(words[i + 1]);
                    if (v == "yes" || v == "no" || v == "on" || v == "off" || v == "always") w += "=" + words[++i];
                }
                if (!set(w)) msg = "Unknown option: \"" + w + "\"";
            }
            apply();
            return done(msg.empty() ? summary() : msg);
        }
        return cont(prompt());
    }
    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Enter) {
            apply();
            return done(summary());
        }
        if (in.kind == Input::Kind::Text) {
            if (set(in.text)) return cont(prompt());
            return cont(prompt(), "Unknown option: \"" + in.text + "\"");
        }
        return cont(prompt());
    }

private:
    void apply() const
    {
        historySettings() = m_s;
        historySettingsChanged();
    }
    Prompt prompt() const
    {
        const HistorySettings& s = m_s;
        Prompt p;
        p.text = "History settings. Press Enter when done";
        p.options = {{"Record", s.always ? "Always" : yesNo(s.record)},
                     {"Update", yesNo(s.update)},
                     {"Lock", yesNo(s.lock)},
                     {"BrokenHistoryWarning", yesNo(s.brokenWarning)}};
        return p;
    }
    std::string summary() const
    {
        const HistorySettings& s = m_s;
        return std::string("History: Record=") + (s.always ? "Always" : yesNo(s.record)) + " Update=" + yesNo(s.update) +
               " Lock=" + yesNo(s.lock) + " BrokenHistoryWarning=" + yesNo(s.brokenWarning);
    }
    // "Update" toggles it; "Update=No" sets it. False when it is no option.
    bool set(const std::string& typed)
    {
        std::string t = lower(typed);
        std::string value;
        if (auto eq = t.find('='); eq != std::string::npos) {
            value = t.substr(eq + 1);
            t = t.substr(0, eq);
        }
        if (t.empty()) return false;
        HistorySettings& s = m_s;
        auto apply = [&](bool& flag) {
            if (value.empty()) flag = !flag;
            else if (value == "yes" || value == "y" || value == "on" || value == "true") flag = true;
            else if (value == "no" || value == "n" || value == "off" || value == "false") flag = false;
            else return false;
            return true;
        };
        bool ok = false;
        if (std::string("record").rfind(t, 0) == 0) {
            if (value == "always") {
                s.always = true;
                s.record = true;
                ok = true;
            } else {
                if (s.always && value.empty()) {
                    s.always = false;
                    s.record = false;
                    ok = true;
                } else {
                    ok = apply(s.record);
                    if (ok && !s.record) s.always = false;
                }
            }
        } else if (std::string("update").rfind(t, 0) == 0) ok = apply(s.update);
        else if (std::string("lock").rfind(t, 0) == 0) ok = apply(s.lock);
        else if (std::string("brokenhistorywarning").rfind(t, 0) == 0) ok = apply(s.brokenWarning);
        return ok;
    }
    HistorySettings m_s;
};

// Select objects (or take those selected), press Enter, act on them.
class OnSelectedHistory : public Command {
public:
    enum class Kind { Update, Purge, Children, Parents };
    explicit OnSelectedHistory(Kind k) : m_kind(k) {}
    const char* name() const override
    {
        switch (m_kind) {
        case Kind::Update: return "HistoryUpdate";
        case Kind::Purge: return "HistoryPurge";
        case Kind::Children: return "SelChildren";
        case Kind::Parents: return "SelParents";
        }
        return "";
    }
    bool recordsUndo() const override { return m_kind == Kind::Update || m_kind == Kind::Purge; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        // HistoryUpdate All (the History toolbar's right click, card B-A): every object with history, nothing to select.
        if (m_kind == Kind::Update && lower(args).find("all") != std::string::npos) {
            const std::vector<ObjectId> all = objectsWithHistory(ctx.doc);
            if (all.empty()) return done("No objects with history.");
            ctx.doc.setSelection(all);
            return act(ctx);
        }
        if (!ctx.doc.selected().empty()) return act(ctx);
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind != Input::Kind::Enter) return cont(prompt(), "Select objects in a viewport, then press Enter.");
        if (ctx.doc.selected().empty()) return cancelled();
        return act(ctx);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.selectObjects = true;
        p.text = m_kind == Kind::Update     ? "Select objects to update from their history. Press Enter when done"
                 : m_kind == Kind::Purge    ? "Select objects to take the history off. Press Enter when done"
                 : m_kind == Kind::Children ? "Select parent objects. Press Enter when done"
                                            : "Select child objects. Press Enter when done";
        return p;
    }
    Step act(CommandContext& ctx)
    {
        Document& d = ctx.doc;
        const std::vector<ObjectId> sel = d.selected();
        if (m_kind == Kind::Children || m_kind == Kind::Parents) {
            const std::vector<ObjectId> found = m_kind == Kind::Children ? childrenOf(d, sel) : parentsOf(d, sel);
            d.clearSelection();
            if (found.empty()) return done(m_kind == Kind::Children ? "No children." : "No parents.");
            d.selectBatch(found);
            return done(m_kind == Kind::Children ? plural(found.size(), "child", "children") + " selected."
                                                 : plural(found.size(), "parent", "parents") + " selected.");
        }
        if (m_kind == Kind::Purge) {
            const int n = purgeHistory(d, sel);
            d.clearSelection();
            if (!n) return cancelled("No history on the selected objects.");
            return done("History taken off " + plural(size_t(n), "object", "objects") + ".");
        }
        std::vector<ObjectId> kids;
        for (ObjectId id : sel)
            if (const Object* o = d.find(id); o && hasHistory(*o)) kids.push_back(id);
        if (kids.empty()) return cancelled("No objects with history selected.");
        std::string why;
        const int n = updateHistory(d, kids, &why);
        if (!n) return cancelled("Nothing could be updated: " + why + ".");
        std::string msg = plural(size_t(n), "object", "objects") + " updated.";
        if (!why.empty()) msg += " Not updated: " + why + ".";
        return done(msg);
    }
    Kind m_kind;
};

class SelObjectsWithHistoryCommand : public Command {
public:
    const char* name() const override { return "SelObjectsWithHistory"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        const std::vector<ObjectId> ids = objectsWithHistory(ctx.doc);
        if (ids.empty()) return done("No objects with history.");
        ctx.doc.selectBatch(ids);
        return done(plural(ids.size(), "object", "objects") + " with history selected.");
    }
    Step input(CommandContext&, const Input&) override { return done(); }
};

}  // namespace

}  // namespace dn

DN_COMMAND("History", dn::HistoryCommand())
DN_COMMAND("HistoryUpdate", dn::OnSelectedHistory(dn::OnSelectedHistory::Kind::Update))
DN_COMMAND("HistoryPurge", dn::OnSelectedHistory(dn::OnSelectedHistory::Kind::Purge))
DN_COMMAND("SelChildren", dn::OnSelectedHistory(dn::OnSelectedHistory::Kind::Children))
DN_COMMAND("SelParents", dn::OnSelectedHistory(dn::OnSelectedHistory::Kind::Parents))
DN_COMMAND("SelObjectsWithHistory", dn::SelObjectsWithHistoryCommand())
