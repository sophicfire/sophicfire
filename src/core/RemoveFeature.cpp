// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "RemoveFeature.h"

#include <algorithm>
#include <mutex>

#include "core/Tr.h"

namespace dn {

namespace {

std::mutex& lock()
{
    static std::mutex m;
    return m;
}
FeatureRemoval& installed()
{
    static FeatureRemoval f;
    return f;
}
FeatureRemoval current()
{
    std::lock_guard<std::mutex> g(lock());
    return installed();
}

}  // namespace

void setFeatureRemoval(FeatureRemoval f)
{
    std::lock_guard<std::mutex> g(lock());
    installed() = std::move(f);
}

bool featureRemovalAvailable() { return bool(current().remove); }

RemoveFeatureResult removeFeatures(const ON_Brep& b, const std::vector<int>& faces, double tol)
{
    RemoveFeatureResult r;
    const FeatureRemoval f = current();
    if (!f.remove) {
        r.why = tr("RemoveFeature needs OCCT (Open CASCADE), which this build of Sophicfire does not have.");
        return r;
    }
    if (!b.IsSolid()) {
        r.why = tr("RemoveFeature works on closed solids only.");
        return r;
    }
    std::vector<int> picked;
    for (int fi : faces)
        if (fi >= 0 && fi < b.m_F.Count() && std::find(picked.begin(), picked.end(), fi) == picked.end()) picked.push_back(fi);
    if (picked.empty()) {
        r.why = tr("No faces to remove.");
        return r;
    }
    if (int(picked.size()) >= b.m_F.Count()) {
        r.why = tr("Every face is picked: nothing would be left to close the solid (to delete the object use Delete).");
        return r;
    }
    try {
        r = f.remove(b, picked, tol);
    } catch (...) {
        r = {};
        r.why = tr("The faces could not be removed.");
    }
    if (r.brep && (!r.brep->IsValid() || !r.brep->IsSolid())) {
        r.brep.reset();
        if (r.why.empty()) r.why = tr("The result was not a valid closed solid.");
    }
    if (!r.brep && r.failed.empty()) r.failed = picked;
    return r;
}

std::vector<int> filletChain(const ON_Brep& b, int face, double tol)
{
    if (face < 0 || face >= b.m_F.Count()) return {};
    const FeatureRemoval f = current();
    std::vector<int> c;
    if (f.chain) {
        try {
            c = f.chain(b, face, tol);
        } catch (...) {
            c.clear();
        }
    }
    if (std::find(c.begin(), c.end(), face) == c.end()) c.push_back(face);
    std::sort(c.begin(), c.end());
    return c;
}

}  // namespace dn
