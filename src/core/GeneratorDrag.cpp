// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card GENSLIDER (docs/commands/code_generators.md §10): a code generator's parameter driven by a slider (core/GeneratorDrag.h).
#include "core/GeneratorDrag.h"

#include <chrono>
#include <cmath>

#include "core/Document.h"
#include "core/ToolsFiles.h"

namespace dn::gen {

namespace {

std::string untrustedWhy(const Generator& g)
{
    return "generator " + g.name + ": " + std::string(unchanged(g) ? kWhyForeign : kWhyChanged) +
           ". A slider never runs a script this Sophicfire does not trust: run it once with RunGenerator Id=ID (the person is asked)";
}

}  // namespace

std::string valueLine(const Document& doc, ObjectId id, const std::string& param, const std::string& typed, std::string* why, bool* untrusted)
{
    if (untrusted) *untrusted = false;
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return std::string();
    };
    const Store s = readStore(doc);
    const Run* r = runOfObject(s, doc, id);
    if (!r) return fail("object " + std::to_string(id) + " was not made by a code generator");
    const Generator* g = findGenerator(s, r->generator);
    if (!g) return fail("generator " + r->generator + " is no longer in this model");
    const Param* p = g->param(param);
    if (!p) return fail("generator " + g->name + " has no parameter " + param);
    if (!trusted(*g)) {
        if (untrusted) *untrusted = true;
        return fail(untrustedWhy(*g));
    }
    std::string w, note;
    const auto v = valueOfWord(*p, typed, &w, &note);
    if (!v) return fail(w);
    return "RunGenerator Id=" + std::to_string(id) + " " + p->name + "=" + valueWord(*p, *v);
}

Drag::Drag(Document& doc, RunLine run) : m_doc(doc), m_run(std::move(run)) {}

bool Drag::begin(ObjectId id, const std::string& param, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (m_active) cancel();
    if (!m_run) return fail("no runner for the generator's line");
    if (m_doc.recording()) return fail("a command is still running: finish it first");
    const Store s = readStore(m_doc);
    const Run* r = runOfObject(s, m_doc, id);
    if (!r) return fail("object " + std::to_string(id) + " was not made by a code generator");
    const Generator* g = findGenerator(s, r->generator);
    if (!g) return fail("generator " + r->generator + " is no longer in this model");
    const Param* p = g->param(param);
    if (!p) return fail("generator " + g->name + " has no parameter " + param);
    if (p->type != "number" && p->type != "integer") return fail(p->name + " is a " + p->type + ", not a number: it has no slider");
    if (!trusted(*g)) return fail(untrustedWhy(*g));
    m_id = id;
    m_param = *p;
    m_generator = g->name;
    m_runId = r->id;
    const json::Value* v = r->values.get(p->name);
    m_start = v && v->isNumber() ? v->n : p->value.isNumber() ? p->value.n : 0;
    m_wanted = m_ran = m_start;
    m_seconds = lastRunSeconds(g->name, r->id);
    // Not run here yet (a model just opened): the first value tells (a slow run turns the rest of the drag to on release).
    m_live = m_seconds < 0 || m_seconds < m_liveBelow;
    m_previews = 0;
    m_previewKept = m_lastFailed = m_running = false;
    if (m_actions) {
        m_actions->flush();  // what came before the drag is its own
        m_actionsMark = m_actions->mark();
    }
    m_undoMark = m_doc.undoCount();
    m_active = true;
    return true;
}

double Drag::move(double v)
{
    if (!m_active) return v;
    m_wanted = snapValue(m_param, v);
    return m_wanted;
}

bool Drag::pending() const { return m_active && m_live && !m_running && m_wanted != m_ran; }

bool Drag::pump()
{
    if (!pending()) return false;
    runValue(m_wanted);
    return true;
}

std::string Drag::lineFor(double v) const
{
    return "RunGenerator Id=" + std::to_string(m_id) + " " + m_param.name + "=" + valueWord(m_param, json::Value::number(v));
}

void Drag::takeBack()
{
    if (!m_previewKept) return;
    m_doc.rollbackUndoSince(m_undoMark);
    if (m_actions) m_actions->takeBack(m_actionsMark);
    m_previewKept = false;
    if (m_takenBack) m_takenBack();
}

bool Drag::runValue(double v)
{
    m_running = true;
    takeBack();
    m_ran = v;
    m_lastFailed = false;
    if (v == m_start) {  // back where it started: nothing to run
        m_running = false;
        return true;
    }
    const size_t before = m_doc.undoCount();
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = m_run(lineFor(v));
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    m_previewKept = m_doc.undoCount() > before;
    m_lastFailed = !ok;
    if (ok) {
        ++m_previews;
        m_seconds = took;
        if (took >= m_liveBelow) m_live = false;  // slow after all: the rest of the drag runs on release
    }
    m_running = false;
    return ok;
}

Drag::Result Drag::end()
{
    Result r;
    if (!m_active) return r;
    const double final = m_wanted;
    r.value = final;
    r.previews = m_previews;  // the runs while dragging (the one let go at not counted)
    if (m_previewKept && m_ran == final && !m_lastFailed) {
        r.ran = true;  // the last preview is the value let go at: kept as it is (one step, one line)
    } else if (final == m_start) {
        takeBack();
        r.ran = false;
    } else {
        runValue(final);
        r.ran = m_previewKept;
        r.ok = !m_lastFailed;
    }
    if (m_lastFailed) r.ok = false;
    m_active = false;
    return r;
}

void Drag::cancel()
{
    if (!m_active) return;
    takeBack();
    m_active = false;
}

}  // namespace dn::gen
