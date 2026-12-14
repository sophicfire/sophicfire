// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/Limits.h"

#include <mutex>

#include "core/Tr.h"

namespace dn::nodes {

namespace {
std::mutex& limitsMutex()
{
    static std::mutex m;
    return m;
}
RunLimits& current()
{
    static RunLimits l;
    return l;
}
}  // namespace

RunLimits runLimits()
{
    std::lock_guard<std::mutex> lock(limitsMutex());
    return current();
}

RunLimits setRunLimits(const RunLimits& limits)
{
    std::lock_guard<std::mutex> lock(limitsMutex());
    RunLimits& l = current();
    if (limits.runs > 0) l.runs = limits.runs;
    if (limits.objects > 0) l.objects = limits.objects;
    if (limits.memoryMB > 0) l.memoryMB = limits.memoryMB;
    if (limits.seconds > 0) l.seconds = limits.seconds;
    return l;
}

std::string limitFixes()
{
    return tr("Usual fixes: Graft the input with one item per branch so items pair one to one, Flatten the other input, or give both "
              "inputs the same branches (they then match branch by branch). The limits are under Limits in the node editor (MCP: nodes op=limits).");
}

std::string limitFixesOneObject()
{
    return tr("It comes from one object in one run, so grafting or flattening does not help: give it a smaller object (a coarser "
              "mesh, fewer subdivision levels, a lower resolution), or raise the limit (Limits in the node editor; MCP: nodes op=limits).");
}

bool fitsOneRun(long long values, long long objects, const std::string& what, std::string& error)
{
    const RunLimits l = runLimits();
    if (values > 10 * l.runs) {
        error = tr("%1 would make %2 values, more than the limit of %3 for one node (ten times its results limit). %4", what,
                   std::to_string(values), std::to_string(10 * l.runs), limitFixesOneObject());
        return false;
    }
    if (objects > l.objects) {
        error = tr("%1 would make %2 objects, more than the limit of %3 for one recompute. %4", what, std::to_string(objects),
                   std::to_string(l.objects), limitFixesOneObject());
        return false;
    }
    return true;
}

}  // namespace dn::nodes
