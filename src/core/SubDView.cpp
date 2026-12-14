// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDView.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <mutex>

namespace dn {

namespace {

SubDView& current()
{
    static SubDView v;
    return v;
}
std::atomic<unsigned> generation{1};

std::mutex& optionsLock()
{
    static std::mutex m;
    return m;
}
std::map<std::string, std::map<std::string, std::string>>& options()
{
    static std::map<std::string, std::map<std::string, std::string>> o;
    return o;
}
std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

}  // namespace

const SubDView& subdView() { return current(); }

void setSubDView(const SubDView& v)
{
    SubDView n = v;
    n.level = std::clamp(n.level, -1, kSubDMaxLevel);
    n.opacity = std::clamp(n.opacity, 0.3, 1.0);
    n.gridLines = std::clamp(n.gridLines, 0, 2);
    if (n.level != current().level) ++generation;
    current() = n;
}

unsigned subdViewGeneration() { return generation.load(); }

std::string rememberedOption(const std::string& command, const std::string& option)
{
    std::lock_guard<std::mutex> lock(optionsLock());
    const auto c = options().find(lower(command));
    if (c == options().end()) return {};
    const auto o = c->second.find(lower(option));
    return o == c->second.end() ? std::string() : o->second;
}

void rememberOption(const std::string& command, const std::string& option, const std::string& value)
{
    std::lock_guard<std::mutex> lock(optionsLock());
    options()[lower(command)][lower(option)] = value;
}

const std::map<std::string, std::map<std::string, std::string>>& rememberedOptions() { return options(); }

}  // namespace dn
