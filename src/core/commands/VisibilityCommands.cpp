// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "VisibilityCommands.h"

#include <algorithm>
#include <cctype>

namespace dn {

namespace {
std::string objects(size_t n) { return std::to_string(n) + (n == 1 ? " object" : " objects"); }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
// The window told once when the command has changed every object, not once per object: each telling refreshed the
// gumball and the panels over the whole selection, so hiding 7000 objects took 24 s and showing them 69 s.
struct Held {
    Document& d;
    explicit Held(Document& doc) : d(doc) { d.holdNotify(true); }
    ~Held() { d.holdNotify(false); }
};
}  // namespace

VisibilityCommand::~VisibilityCommand()
{
    if (m_revealing) m_revealing->setReveal(Document::Reveal::None);  // however the command ended
}

const char* VisibilityCommand::name() const
{
    switch (m_kind) {
    case Kind::Hide: return "Hide";
    case Kind::Show: return "Show";
    case Kind::ShowSelected: return "ShowSelected";
    case Kind::HideSwap: return "HideSwap";
    case Kind::Isolate: return "Isolate";
    case Kind::Unisolate: return "Unisolate";
    case Kind::Lock: return "Lock";
    case Kind::Unlock: return "Unlock";
    case Kind::UnlockSelected: return "UnlockSelected";
    case Kind::InvertAndHide: return "InvertandHide";
    }
    return "Hide";
}

Prompt VisibilityCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    switch (m_kind) {
    case Kind::Hide:
        p.text = m_set.empty() ? "Select objects to hide. Press Enter when done"
                               : "Select objects to hide into set " + m_set + ". Press Enter when done";
        break;
    case Kind::Isolate: p.text = "Select objects to keep shown (the rest are hidden). Press Enter when done"; break;
    case Kind::Lock: p.text = "Select objects to lock. Press Enter when done"; break;
    case Kind::ShowSelected: p.text = "Select hidden objects to show. Press Enter when done"; break;
    case Kind::UnlockSelected: p.text = "Select locked objects to unlock. Press Enter when done"; break;
    default: break;
    }
    return p;
}

Step VisibilityCommand::start(CommandContext& ctx, const std::string& args)
{
    Document& d = ctx.doc;
    const Held held(d);
    // Card B-A (docs/commands/buttons_finish.md): "Hide A" hides the objects into set A, "Show A" shows only that set's
    // (the Visibility toolbar's A and C buttons). A set is a letter.
    {
        std::string a;
        for (char ch : args)
            if (!std::isspace(static_cast<unsigned char>(ch))) a += char(std::toupper(static_cast<unsigned char>(ch)));
        if ((m_kind == Kind::Hide || m_kind == Kind::Show) && a.size() == 1 && std::isalpha(static_cast<unsigned char>(a[0]))) m_set = a;
    }
    if (m_kind == Kind::Show && !m_set.empty()) {
        auto& sets = d.hideSets();
        std::vector<ObjectId> ids;
        if (auto it = sets.find(m_set); it != sets.end()) {
            for (ObjectId id : it->second)
                if (const Object* o = d.find(id); o && o->hidden) ids.push_back(id);
            sets.erase(it);
        }
        for (ObjectId id : ids) d.setState(id, false, d.find(id)->locked);
        d.clearSelection();
        d.setSelection(ids);
        if (ids.empty()) return done("Set " + m_set + " has no hidden objects.");
        return done(objects(ids.size()) + " of set " + m_set + " shown.");
    }
    switch (m_kind) {
    case Kind::InvertAndHide: {
        // What is not selected hidden; the selection stays (unlike Isolate, nothing to undo with Unisolate: Show).
        if (d.selected().empty()) return done("Nothing selected: nothing hidden.");
        std::vector<ObjectId> others;
        for (const Object& o : d.objects())
            if (d.isVisible(o) && !d.isSelected(o.id)) others.push_back(o.id);
        for (ObjectId id : others) d.setState(id, true, d.find(id)->locked);
        return done(objects(others.size()) + " hidden; " + objects(d.selected().size()) + " left shown and selected.");
    }
    case Kind::Hide:
    case Kind::Isolate:
    case Kind::Lock:
        if (!d.selected().empty()) return apply(ctx);
        return {Step::State::Continue, prompt(), {}};
    case Kind::ShowSelected:
    case Kind::UnlockSelected: {
        const bool hidden = m_kind == Kind::ShowSelected;
        bool any = false;
        for (const Object& o : d.objects()) any = any || (hidden ? o.hidden : o.locked && !o.hidden);
        if (!any) return done(hidden ? "There are no hidden objects." : "There are no locked objects.");
        // The hidden (or locked) objects shown for picking, and only they can be picked.
        d.setReveal(hidden ? Document::Reveal::Hidden : Document::Reveal::Locked);
        m_revealing = &d;
        return {Step::State::Continue, prompt(), {}};
    }
    case Kind::Show:
    case Kind::Unlock: {
        const bool show = m_kind == Kind::Show;
        std::vector<ObjectId> ids;
        for (const Object& o : d.objects())
            if (show ? o.hidden : o.locked) ids.push_back(o.id);
        for (ObjectId id : ids) {
            const Object* o = d.find(id);
            d.setState(id, show ? false : o->hidden, show ? o->locked : false);
        }
        d.clearSelection();
        d.setSelection(ids);  // just shown or unlocked: selected, to deal with at once
        if (ids.empty()) return done(show ? "There are no hidden objects." : "There are no locked objects.");
        return done(objects(ids.size()) + (show ? " shown." : " unlocked."));
    }
    case Kind::HideSwap: {
        std::vector<ObjectId> ids;
        for (const Object& o : d.objects()) ids.push_back(o.id);
        size_t shown = 0;
        for (ObjectId id : ids) {
            const Object* o = d.find(id);
            shown += o->hidden ? 1 : 0;
            d.setState(id, !o->hidden, o->locked);
        }
        d.clearSelection();
        return done(objects(shown) + " shown, " + objects(ids.size() - shown) + " hidden.");
    }
    case Kind::Unisolate: {
        std::vector<ObjectId> ids;
        for (ObjectId id : d.isolated())
            if (const Object* o = d.find(id); o && o->hidden) ids.push_back(id);
        for (ObjectId id : ids) d.setState(id, false, d.find(id)->locked);
        d.isolated().clear();
        d.clearSelection();
        d.setSelection(ids);
        if (ids.empty()) return done("Nothing to show: no objects were hidden by Isolate.");
        return done(objects(ids.size()) + " shown.");
    }
    }
    return done({});
}

Step VisibilityCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) {
        if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, {}};
        return apply(ctx);
    }
    return {Step::State::Continue, prompt(), "Select objects in a viewport, then press Enter."};
}

Step VisibilityCommand::apply(CommandContext& ctx)
{
    Document& d = ctx.doc;
    const Held held(d);
    const std::vector<ObjectId> picked = d.selected();
    switch (m_kind) {
    case Kind::Hide:
        for (ObjectId id : picked) d.setState(id, true, d.find(id)->locked);
        if (!m_set.empty()) {
            auto& set = d.hideSets()[m_set];
            for (ObjectId id : picked)
                if (std::find(set.begin(), set.end(), id) == set.end()) set.push_back(id);
            return done(objects(picked.size()) + " hidden into set " + m_set + " (Show " + m_set + " shows them again).");
        }
        return done(objects(picked.size()) + " hidden.");
    case Kind::Lock:
        for (ObjectId id : picked) d.setState(id, d.find(id)->hidden, true);
        return done(objects(picked.size()) + " locked.");
    case Kind::Isolate: {
        std::vector<ObjectId> others;
        for (const Object& o : d.objects())
            if (d.isVisible(o) && !d.isSelected(o.id)) others.push_back(o.id);
        for (ObjectId id : others) d.setState(id, true, d.find(id)->locked);
        d.isolated() = others;
        return done(objects(others.size()) + " hidden; " + objects(picked.size()) + " left shown.");
    }
    case Kind::ShowSelected:
    case Kind::UnlockSelected: {
        const bool show = m_kind == Kind::ShowSelected;
        d.setReveal(Document::Reveal::None);  // back to normal before changing them (this clears the picks)
        m_revealing = nullptr;
        for (ObjectId id : picked) {
            const Object* o = d.find(id);
            d.setState(id, show ? false : o->hidden, show ? o->locked : false);
        }
        d.setSelection(picked);
        return done(objects(picked.size()) + (show ? " shown." : " unlocked."));
    }
    default: break;
    }
    return done({});
}

}  // namespace dn
