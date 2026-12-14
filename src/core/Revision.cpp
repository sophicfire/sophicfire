// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60C: the document's revision and the log of what changed (core/Revision.h).
#include "core/Revision.h"

#include <algorithm>

namespace dn {

void RevisionLog::bump(std::string what, int objects, bool byAi)
{
    m_revision = ++m_top;
    m_log.push_back({m_revision, std::move(what), objects, byAi});
    while (m_log.size() > kKept) m_log.pop_front();
}

void RevisionLog::restore(unsigned long revision)
{
    m_revision = revision;
    m_top = std::max(m_top, revision);
    // The changes made since are no longer in the document; nor is anything numbered above what it is now.
    while (!m_log.empty() && m_log.back().revision > revision) m_log.pop_back();
}

std::vector<RevisionChange> RevisionLog::since(unsigned long revision, bool* complete) const
{
    std::vector<RevisionChange> out;
    for (const RevisionChange& c : m_log)
        if (c.revision > revision) out.push_back(c);
    if (complete) {
        // Complete when the first change after `revision` is still kept: the log starts at or before revision + 1, or
        // nothing changed since.
        *complete = revision >= m_revision || (!m_log.empty() && m_log.front().revision <= revision + 1);
    }
    return out;
}

namespace {

std::string plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string listed(const std::vector<RevisionChange>& changes)
{
    // Same names one after another said once: "Move x3: 5 objects".
    std::string s;
    size_t shown = 0;
    for (size_t i = 0; i < changes.size();) {
        size_t j = i;
        int objects = 0;
        while (j < changes.size() && changes[j].what == changes[i].what) objects += changes[j].objects, ++j;
        if (shown == 6) {
            s += ", ...";
            break;
        }
        if (!s.empty()) s += ", ";
        s += changes[i].what.empty() ? std::string("a change") : changes[i].what;
        if (j - i > 1) s += " x" + std::to_string(j - i);
        if (objects > 0) s += ": " + plural(objects, "object", "objects");
        ++shown;
        i = j;
    }
    return s;
}

}  // namespace

std::string revisionChangesText(const RevisionLog& log, unsigned long since)
{
    const unsigned long now = log.current();
    if (since == now) return "nothing changed since revision " + std::to_string(since);
    if (since > now)
        return "revision " + std::to_string(since) + " is not this document's now (it is at revision " + std::to_string(now) +
               "; what made it was taken back, or another file was opened)";
    bool complete = true;
    const std::vector<RevisionChange> changes = log.since(since, &complete);
    std::vector<RevisionChange> user, ai;
    for (const RevisionChange& c : changes) (c.byAi ? ai : user).push_back(c);
    std::string s = "after revision " + std::to_string(since) + " (now " + std::to_string(now) + ")";
    if (!user.empty()) s += " the user made " + plural(int(user.size()), "change", "changes") + " (" + listed(user) + ")";
    if (!ai.empty()) s += std::string(user.empty() ? "" : " and") + " AI clients made " + plural(int(ai.size()), "change", "changes") + " (" + listed(ai) + ")";
    if (user.empty() && ai.empty()) s += " the document changed";
    if (!complete) s += "; older changes are no longer kept";
    return s;
}

}  // namespace dn
