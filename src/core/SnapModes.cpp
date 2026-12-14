// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The snap switches of docs/commands/osnap_more.md: DisableOsnap, ShowOsnap, ProjectOsnap, SmartTrack, SnapToLocked,
// SnapToMeshObject, SnapToSubDObject. Kept here so a command, the status bar and the osnap row all change the same ones.

#include <algorithm>
#include <cctype>
#include <sstream>

#include "core/Snap.h"

namespace dn {

namespace {

struct Switch {
    const char* command;
    bool SnapModes::*flag;
    const char* on;   // the history's line when it is turned on
    const char* off;  // ... and off
};

const Switch kSwitches[] = {
    {"DisableOsnap", &SnapModes::suspended, "物体捕捉已暂停（勾选不变）", "物体捕捉已恢复"},
    {"ShowOsnap", &SnapModes::showBar, "Osnap 面板已显示", "Osnap 面板已隐藏"},
    {"ProjectOsnap", &SnapModes::project, "Project 已打开：捕捉点投到工作平面上", "Project 已关闭"},
    {"SmartTrack", &SnapModes::smartTrack, "SmartTrack 已打开", "SmartTrack 已关闭"},
    {"SnapToLocked", &SnapModes::locked, "锁定的物体可以被捕捉", "锁定的物体不再被捕捉"},
    {"SnapToMeshObject", &SnapModes::mesh, "网格可以被捕捉", "网格不再被捕捉"},
    {"SnapToSubDObject", &SnapModes::subd, "SubD 可以被捕捉", "SubD 不再被捕捉"},
};

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

const Switch* switchFor(const std::string& command)
{
    std::string n = lower(command);
    while (!n.empty() && (n.front() == '\'' || n.front() == '_' || n.front() == ' ')) n.erase(n.begin());  // 'SmartTrack
    while (!n.empty() && n.back() == ' ') n.pop_back();
    for (const Switch& s : kSwitches)
        if (lower(s.command) == n) return &s;
    return nullptr;
}

}  // namespace

SnapModes& snapModes()
{
    static SnapModes m;
    return m;
}

std::function<void()>& onSnapModesChanged()
{
    static std::function<void()> f;
    return f;
}

void applySnapModes(SnapSettings& s, const SnapModes& m)
{
    s.suspended = m.suspended;
    s.project = m.project;
    s.lockedObjects = m.locked;
    s.meshObjects = m.mesh;
    s.subdObjects = m.subd;
}

std::string snapModesText(const SnapModes& m)
{
    std::string out;
    for (const Switch& s : kSwitches) {
        if (!out.empty()) out += ' ';
        out += std::string(s.command) + (m.*(s.flag) ? "=Yes" : "=No");
    }
    return out;
}

bool readSnapModes(const std::string& text, SnapModes& m)
{
    std::istringstream in(text);
    std::string word;
    bool any = false;
    while (in >> word) {
        const auto eq = word.find('=');
        if (eq == std::string::npos) continue;
        const Switch* s = switchFor(word.substr(0, eq));
        const std::string v = lower(word.substr(eq + 1));
        if (!s || (v != "yes" && v != "no")) continue;
        m.*(s->flag) = v == "yes";
        any = true;
    }
    return any;
}

bool isSnapToggle(const std::string& command) { return switchFor(command) != nullptr; }

bool runSnapToggle(const std::string& command, const std::string& args, std::string& message)
{
    const Switch* s = switchFor(command);
    if (!s) return false;
    bool& flag = snapModes().*(s->flag);
    std::istringstream in(lower(args));
    std::string a;
    in >> a;
    if (a == "off" || a == "no" || a == "false" || a == "hide") flag = false;  // ShowOsnap Hide (card B-A)
    else if (a == "on" || a == "yes" || a == "true" || a == "show") flag = true;
    else flag = !flag;
    message = flag ? s->on : s->off;
    if (onSnapModesChanged()) onSnapModesChanged()();
    return true;
}

}  // namespace dn
