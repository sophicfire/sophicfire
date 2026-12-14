// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The options and the base of the commands making architecture objects (card 35A: ArchObjectCommands.cpp; batch 53:
// ArchObjectCommands53.cpp). Options are typed Name=Value (or the name, then the value); each command's last values are
// remembered while the program runs; selections of a kind; a polyline's corners.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Tr.h"
#include "core/arch/ArchObject.h"

namespace dn::archcmd {

using arch::Kind;

inline std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
// "storey_height" -> "StoreyHeight"; and back, matched in any case without underscores.
inline std::string camel(const std::string& snake)
{
    std::string out;
    bool up = true;
    for (char c : snake) {
        if (c == '_') {
            up = true;
            continue;
        }
        out += up ? char(std::toupper(static_cast<unsigned char>(c))) : c;
        up = false;
    }
    return out;
}
inline std::string squash(const std::string& s)
{
    std::string out;
    for (char c : s)
        if (c != '_') out += char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
inline std::string number(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}

inline Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
inline Step done(std::string msg = {}) { return {Step::State::Done, {}, std::move(msg)}; }
inline Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

// ---- options

struct Opt {
    enum Type { Number, Choice, YesNo, Text };
    std::string name;  // as typed
    Type type = Number;
    std::string key;   // the parameter it sets ("" none)
    std::string value; // as shown; "" unset (the default applies)
    std::vector<std::string> choices;
    bool remembered = true;
};

// Kept while the program runs: each command's last option values.
inline std::map<std::string, std::string>& memory(const std::string& command)
{
    static std::map<std::string, std::map<std::string, std::string>> m;
    return m[command];
}

class ArchCommand : public Command {
public:
    explicit ArchCommand(const char* name) : m_name(name) {}
    const char* name() const override { return m_name; }

protected:
    void addOpt(Opt o)
    {
        if (o.remembered)
            if (auto it = memory(m_name).find(o.name); it != memory(m_name).end()) o.value = it->second;
        m_opts.push_back(std::move(o));
    }
    Opt* opt(const std::string& name)
    {
        for (auto& o : m_opts)
            if (lower(o.name) == lower(name)) return &o;
        return nullptr;
    }
    const Opt* opt(const std::string& name) const { return const_cast<ArchCommand*>(this)->opt(name); }
    std::vector<OptionState> states() const
    {
        std::vector<OptionState> s;
        for (const auto& o : m_opts) s.push_back({o.name, o.value.empty() ? "Default" : o.value});
        return s;
    }
    // A value set (checked for its type); false with `why`.
    bool setOpt(Opt& o, const std::string& v, std::string& why)
    {
        if (o.type == Opt::Number) {
            if (lower(v) == "default") {
                o.value.clear();
                return true;
            }
            const auto n = parseNumber(v);
            if (!n && !(o.name == "Height" && lower(v) == "storey")) {
                why = tr("%1 takes a number.", o.name);
                return false;
            }
            o.value = n ? number(*n) : "Storey";
        } else if (o.type == Opt::YesNo) {
            const std::string l = lower(v);
            if (l != "yes" && l != "no" && l != "true" && l != "false" && l != "on" && l != "off") {
                why = tr("%1 is Yes or No.", o.name);
                return false;
            }
            o.value = l == "yes" || l == "true" || l == "on" ? "Yes" : "No";
        } else if (o.type == Opt::Choice) {
            for (const auto& c : o.choices)
                if (lower(c) == lower(v)) {
                    o.value = c;
                    goto ok;
                }
            {
                std::string list;
                for (const auto& c : o.choices) list += (list.empty() ? "" : ", ") + c;
                why = tr("%1 is one of %2.", o.name, list);
                return false;
            }
        } else {
            o.value = v;
        }
    ok:
        if (o.remembered) memory(m_name)[o.name] = o.value;
        return true;
    }
    // Typed text as an option: "Name=Value", or a name (the value comes next; Yes/No and choices change at once).
    // nullopt when it is no option; else the message (empty: taken).
    std::optional<std::string> typedOption(const std::string& text)
    {
        if (m_waiting) {
            Opt* o = opt(*m_waiting);
            m_waiting.reset();
            std::string why;
            if (o && !setOpt(*o, text, why)) return why;
            return std::string();
        }
        const size_t eq = text.find('=');
        const std::string name = eq == std::string::npos ? text : text.substr(0, eq);
        Opt* o = opt(name);
        if (!o) return std::nullopt;
        std::string why;
        if (eq != std::string::npos) return setOpt(*o, text.substr(eq + 1), why) ? std::string() : why;
        if (o->type == Opt::YesNo) return setOpt(*o, o->value == "Yes" ? "No" : "Yes", why), std::string();
        if (o->type == Opt::Choice && !o->choices.empty()) {
            auto it = std::find(o->choices.begin(), o->choices.end(), o->value);
            const size_t next = it == o->choices.end() ? 0 : size_t(it - o->choices.begin() + 1) % o->choices.size();
            setOpt(*o, o->choices[next], why);
            return std::string();
        }
        m_waiting = o->name;
        return tr("%1 <%2>:", o->name, o->value.empty() ? "Default" : o->value);
    }
    // The options with a parameter key as parameters.
    json::Value params() const
    {
        json::Value p = json::Value::object();
        for (const auto& o : m_opts) {
            if (o.key.empty() || o.value.empty()) continue;
            if (o.type == Opt::Number) {
                if (o.value == "Storey") p.set(o.key, json::Value::string("storey"));
                else if (auto n = parseNumber(o.value)) p.set(o.key, json::Value::number(*n));
            } else if (o.type == Opt::YesNo) {
                p.set(o.key, json::Value::boolean(o.value == "Yes"));
            } else if (o.type == Opt::Choice) {
                p.set(o.key, json::Value::string(lower(o.value)));
            } else {
                // Option values have no spaces: Level_2 is "Level 2".
                std::string v = o.value;
                if (o.key == "name" || o.key == "use") std::replace(v.begin(), v.end(), '_', ' ');
                p.set(o.key, json::Value::string(v));
            }
        }
        return p;
    }
    Opt num(const char* name, const char* key) { return Opt{name, Opt::Number, key, {}, {}, true}; }
    Opt text(const char* name, const char* key, bool remembered = false) { return Opt{name, Opt::Text, key, {}, {}, remembered}; }
    Opt choice(const char* name, const char* key, std::vector<std::string> c, const char* def)
    {
        return Opt{name, Opt::Choice, key, def, std::move(c), true};
    }
    Opt yesNo(const char* name, const char* key, bool def) { return Opt{name, Opt::YesNo, key, def ? "Yes" : "No", {}, true}; }
    std::optional<ON_3dPoint> pointOf(const CommandContext& ctx, const Input& in) const
    {
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face || in.kind == Input::Kind::Curve) return in.point;
        if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
        return std::nullopt;
    }
    static std::string said(const arch::Report& r)
    {
        std::string s;
        for (const auto& c : r.changes) s += " " + c + ".";
        for (const auto& n : r.notes) s += " " + n;
        return s;
    }

    const char* m_name;
    std::vector<Opt> m_opts;
    std::optional<std::string> m_waiting;
};

// The selected objects of a kind (or kinds).
inline std::vector<ObjectId> selectedOf(Document& doc, std::initializer_list<Kind> kinds)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id))
            if (std::find(kinds.begin(), kinds.end(), arch::kindOf(*o)) != kinds.end()) out.push_back(id);
    return out;
}
// Every selected architecture object, whatever its kind (ArchSet).
inline std::vector<ObjectId> selectedArch(Document& doc)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && arch::isArch(*o)) out.push_back(id);
    return out;
}

// A curve's corners when it is a polyline or a line (closed: the last corner is not repeated).
inline bool cornersOf(const ON_Curve& c, std::vector<ON_3dPoint>& pts, bool& closed)
{
    pts.clear();
    ON_SimpleArray<ON_3dPoint> a;
    if (c.IsPolyline(&a) >= 2) {
        for (int i = 0; i < a.Count(); ++i) pts.push_back(a[i]);
    } else if (c.IsLinear()) {
        pts = {c.PointAtStart(), c.PointAtEnd()};
    } else {
        return false;
    }
    closed = c.IsClosed() && pts.size() >= 4;
    if (closed) pts.pop_back();
    return pts.size() >= 2;
}

inline std::vector<ObjectId> selectedCurves(Document& doc, bool closedOnly)
{
    std::vector<ObjectId> out;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && !arch::isArch(*o))
            if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) {
                std::vector<ON_3dPoint> pts;
                bool closed = false;
                if (cornersOf(*c, pts, closed) && (!closedOnly || closed)) out.push_back(id);
            }
    return out;
}


}  // namespace dn::archcmd
