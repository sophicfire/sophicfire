// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 61E: the form languages' ready-made preview pictures (FormPreviews.h).
#include "core/FormPreviews.h"

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "core/FormStyle.h"
#include "core/StyleFit.h"
#include "core/nodes/Json.h"

namespace dn::form::previews {

std::vector<std::string> previewIds()
{
    std::vector<std::string> out;
    for (const std::string& id : dn::style::forms().libraryIds())
        if (id != "neutral") out.push_back(id);
    return out;
}

std::string languageHash(const std::string& id, std::string* why)
{
    Json style;
    std::string w;
    if (!dn::style::forms().resolve(id, style, w)) {
        if (why) *why = w;
        return {};
    }
    const std::string text = json::write(style);
    std::uint64_t h = 1469598103934665603ULL;
    for (unsigned char c : text) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
    return buf;
}

Meta metaOf(const LanguageRun& run, const std::string& hash)
{
    Meta m;
    m.id = run.id.empty() ? run.token : run.id;
    m.hash = hash;
    m.name = run.name;
    m.nameZh = run.nameZh;
    m.made = run.ok && run.result;
    m.why = run.why;
    m.passed = run.fit.passed;
    m.total = run.fit.total();
    m.done = run.done;
    m.steps = run.steps;
    m.gaps = run.gaps;
    for (const auto& r : run.fit.rows)
        if (!r.pass) m.misses.push_back(r.measure + ": " + r.miss);
    m.fit = run.fit.text();
    m.seconds = run.seconds;
    if (m.made) m.measures = measureAll(*run.result, 0.001);
    return m;
}

std::string metaJson(const Meta& m)
{
    Json j = Json::object();
    j.set("id", Json::string(m.id));
    j.set("hash", Json::string(m.hash));
    j.set("name", Json::string(m.name));
    j.set("name_zh", Json::string(m.nameZh));
    j.set("made", Json::boolean(m.made));
    if (!m.why.empty()) j.set("why", Json::string(m.why));
    j.set("passed", Json::number(m.passed));
    j.set("total", Json::number(m.total));
    j.set("done", Json::number(m.done));
    j.set("steps", Json::number(m.steps));
    Json g = Json::array();
    for (const auto& s : m.gaps) g.push(Json::string(s));
    j.set("gaps", g);
    Json mi = Json::array();
    for (const auto& s : m.misses) mi.push(Json::string(s));
    j.set("misses", mi);
    j.set("fit", Json::string(m.fit));
    j.set("seconds", Json::number(std::round(m.seconds)));  // whole seconds (how long it took, roughly)
    std::string text = json::write(j, 1);
    if (!m.measures.empty() && text.size() > 2 && text.back() == '}') {
        // Written by hand with four significant digits (the shared writer keeps every digit of a double); seconds is
        // the last field, so the measures go after it.
        std::string ms = ",\n \"measures\": {";
        for (size_t i = 0; i < m.measures.size(); ++i) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.4g", m.measures[i].second);
            ms += std::string(i ? ",\n  " : "\n  ") + json::write(Json::string(m.measures[i].first)) + ": " + buf;
        }
        ms += "\n }\n}";
        text = text.substr(0, text.find_last_not_of(" \n}") + 1) + ms;
    }
    return text + "\n";
}

bool readMeta(const std::string& text, Meta& out, std::string& why)
{
    const auto j = json::parse(text, &why);
    if (!j || !j->isObject()) {
        if (why.empty()) why = "not a JSON object";
        return false;
    }
    out = Meta{};
    out.id = j->str("id");
    out.hash = j->str("hash");
    out.name = j->str("name");
    out.nameZh = j->str("name_zh");
    if (const Json* v = j->get("made"); v && v->isBool()) out.made = v->b;
    out.why = j->str("why");
    out.passed = int(j->num("passed"));
    out.total = int(j->num("total"));
    out.done = int(j->num("done"));
    out.steps = int(j->num("steps"));
    for (const char* key : {"gaps", "misses"})
        if (const Json* a = j->get(key); a && a->isArray())
            for (const Json& s : a->items) (std::string(key) == "gaps" ? out.gaps : out.misses).push_back(s.s);
    out.fit = j->str("fit");
    out.seconds = j->num("seconds");
    if (const Json* ms = j->get("measures"); ms && ms->isObject())
        for (const auto& [k, v] : ms->fields)
            if (v.isNumber()) out.measures.push_back({k, v.n});
    if (out.id.empty() || out.hash.empty()) return why = "no id or hash", false;
    return true;
}

DiagramRequest previewRequest(const LanguageRun& run)
{
    DiagramRequest rq;
    rq.steps = {tileOf(run)};
    static const DiagramStyle lone = [] {
        DiagramStyle d = formSheetStyle();
        d.drawNumber = false;  // card 58A: one picture alone, not "01"
        return d;
    }();
    rq.style = &lone;
    rq.metersPerUnit = 0.001;
    rq.columns = 1;
    return rq;
}

}  // namespace dn::form::previews
