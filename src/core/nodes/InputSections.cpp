// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 45C: section titles over a built-in node's inputs (InputSections.h).
#include "core/nodes/InputSections.h"

#include <map>
#include <mutex>

namespace dn::nodes {

namespace {

std::mutex& lock()
{
    static std::mutex m;
    return m;
}

std::map<std::string, InputSections>& table()
{
    static std::map<std::string, InputSections> t;
    return t;
}

}  // namespace

void setInputSections(const std::string& kind, InputSections sections)
{
    std::lock_guard<std::mutex> g(lock());
    table()[kind] = std::move(sections);
}

const InputSections& inputSections(const std::string& kind)
{
    static const InputSections none;
    std::lock_guard<std::mutex> g(lock());
    const auto it = table().find(kind);
    return it == table().end() ? none : it->second;
}

std::string sectionStartingAt(const std::string& kind, const std::string& input)
{
    for (const auto& [first, title] : inputSections(kind))
        if (first == input) return title;
    return {};
}

}  // namespace dn::nodes
