// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OcctOnly.h"

#include <cctype>

#include "core/SolidKernel.h"
#include "core/Tr.h"

namespace dn {

namespace {

bool sameName(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

}  // namespace

bool needsOcct(std::string_view command)
{
    for (std::string_view n : {"OffsetFace", "DraftFace", "Thicken", "RemoveFeature"})
        if (sameName(n, command)) return true;
    return false;
}

std::string occtMissing(std::string_view command)
{
    if (!needsOcct(command) || occtAvailable()) return {};
    return tr("%1 needs OCCT (Open CASCADE), which this build of Sophicfire does not have.", std::string(command));
}

}  // namespace dn
