// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Shadows and ShadowSettings (docs/commands/shadows.md): the viewports' sun shadows on or off, and the sun's date, time and
// place typed as options (the window opens a small settings window for ShadowSettings given alone).
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>

#include "core/Command.h"
#include "core/PointInput.h"
#include "core/Shadows.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool starts(const std::string& typed, const char* name)
{
    const std::string t = lower(typed), n = lower(name);
    return !t.empty() && n.compare(0, t.size(), t) == 0;
}

std::string onOff(bool b) { return b ? "Yes" : "No"; }

std::string timeText(double hours)
{
    const int m = int(std::lround(hours * 60));
    char b[16];
    std::snprintf(b, sizeof b, "%02d:%02d", (m / 60) % 24, m % 60);
    return b;
}

std::string sunText(const ShadowSettings& s)
{
    double az = 0, alt = 0;
    const bool up = sunDirection(s, &az, &alt).has_value();
    char b[160];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d %s, %.2f N %.2f E, sun %s (azimuth %.0f°, altitude %.0f°)", s.year, s.month, s.day,
                  timeText(s.hours).c_str(), s.latitude, s.longitude, up ? "up" : "below the horizon", az, alt);
    return b;
}

// "Name=Value" or a bare name; false (with `why`) when it is not understood.
bool setOption(ShadowSettings& s, const std::string& text, std::string& why)
{
    const auto eq = text.find('=');
    const std::string name = text.substr(0, eq), value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
    if (starts(name, "Shadows") || starts(name, "On")) {
        s.on = value.empty() ? !s.on : starts(value, "Yes") || starts(value, "On");
        return true;
    }
    if (starts(name, "Ground")) {
        s.ground = value.empty() ? !s.ground : starts(value, "Yes") || starts(value, "On");
        return true;
    }
    if (value.empty()) return why = "Type " + name + "=value.", false;
    if (starts(name, "Time")) {
        int h = 0, m = 0;
        if (std::sscanf(value.c_str(), "%d:%d", &h, &m) >= 1 && h >= 0 && h < 24 && m >= 0 && m < 60) {
            s.hours = h + m / 60.0;
            return true;
        }
        return why = "Type the time as 14:30.", false;
    }
    if (starts(name, "Date")) {
        int y = 0, mo = 0, d = 0;
        if (std::sscanf(value.c_str(), "%d-%d-%d", &y, &mo, &d) == 3 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31) {
            s.year = y, s.month = mo, s.day = d;
            return true;
        }
        return why = "Type the date as 2026-06-21.", false;
    }
    const auto n = parseNumber(value);
    if (!n) return why = "Type a number.", false;
    if (starts(name, "Latitude") && std::abs(*n) <= 90) return s.latitude = *n, true;
    if (starts(name, "Longitude") && std::abs(*n) <= 180) return setLongitude(s, *n), true;  // the time zone follows
    if (starts(name, "TimeZone") && *n >= -12 && *n <= 14) return s.timeZone = *n, true;
    if (starts(name, "Strength") && *n >= 0 && *n <= 100) return s.strength = *n / 100.0, true;
    return why = "Unknown option, or the value is out of range.", false;
}

class ShadowsCommand : public Command {
public:
    const char* name() const override { return "Shadows"; }
    bool takesArguments() const override { return true; }  // card 77G: "Shadows Off" on a line sets it
    Step start(CommandContext&, const std::string& args) override
    {
        ShadowSettings s = shadowSettings();
        const std::string a = lower(args);
        s.on = a.empty() ? !s.on : (a == "on" || a == "yes");
        setShadowSettings(s);
        return {Step::State::Done, {}, s.on ? "Shadows on: " + sunText(s) + "." : std::string("Shadows off.")};
    }
    Step input(CommandContext&, const Input&) override { return {Step::State::Done, {}, {}}; }
};

class ShadowSettingsCommand : public Command {
public:
    const char* name() const override { return "ShadowSettings"; }
    Step start(CommandContext&, const std::string& args) override
    {
        m_s = shadowSettings();
        std::istringstream words(args);
        std::string why;
        for (std::string w; words >> w;)
            if (!setOption(m_s, w, why)) return {Step::State::Cancelled, {}, why};
        // A time zone typed on the line holds, wherever it stands in it.
        std::istringstream again(args);
        for (std::string w; again >> w;)
            if (w.size() > 5 && starts(w.substr(0, w.find('=')), "TimeZone") && lower(w).rfind("timez", 0) == 0) setOption(m_s, w, why);
        if (!args.empty()) return finish();
        return cont();
    }
    Step input(CommandContext&, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return finish();
        if (in.kind == Input::Kind::Text) {
            std::string why;
            if (!setOption(m_s, in.text, why)) return {Step::State::Continue, prompt(), why};
            setShadowSettings(m_s);  // the viewports follow while typing
        }
        return cont();
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Shadow settings. Press Enter when done";
        char lat[32], lon[32], tz[32], st[32];
        std::snprintf(lat, sizeof lat, "%.4g", m_s.latitude);
        std::snprintf(lon, sizeof lon, "%.4g", m_s.longitude);
        std::snprintf(tz, sizeof tz, "%+.4g", m_s.timeZone);
        std::snprintf(st, sizeof st, "%.0f", m_s.strength * 100);
        char date[32];
        std::snprintf(date, sizeof date, "%04d-%02d-%02d", m_s.year, m_s.month, m_s.day);
        p.options = {{"Shadows", onOff(m_s.on)}, {"Date", date},           {"Time", timeText(m_s.hours)},
                     {"Latitude", lat},          {"Longitude", lon},       {"TimeZone", tz},
                     {"Strength", st},           {"Ground", onOff(m_s.ground)}};
        return p;
    }
    Step cont() { return {Step::State::Continue, prompt(), {}}; }
    Step finish()
    {
        setShadowSettings(m_s);
        return {Step::State::Done, {}, "Shadows " + std::string(m_s.on ? "on" : "off") + ": " + sunText(m_s) + "."};
    }
    ShadowSettings m_s;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Shadows", dn::ShadowsCommand())
DN_COMMAND("ShadowSettings", dn::ShadowSettingsCommand())
