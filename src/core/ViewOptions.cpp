// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ViewOptions.h"

namespace dn {

namespace {
ViewOptions& current()
{
    static ViewOptions o;
    return o;
}
}  // namespace

const ViewOptions& viewOptions() { return current(); }
void setViewOptions(const ViewOptions& o) { current() = o; }

}  // namespace dn
