// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "DupEdge.h"

#include "core/CurveTools.h"

namespace dn {

std::vector<std::unique_ptr<ON_Curve>> borderCurves(const ON_Brep& b, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    for (int ei = 0; ei < b.m_E.Count(); ++ei)
        if (b.m_E[ei].m_ti.Count() == 1)
            if (ON_Curve* c = b.m_E[ei].DuplicateCurve()) pieces.push_back(std::unique_ptr<ON_Curve>(c));
    return joinAll(std::move(pieces), tol);
}

std::vector<std::unique_ptr<ON_Curve>> faceBorderCurves(const ON_Brep& b, int face, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (face < 0 || face >= b.m_F.Count()) return out;
    const ON_BrepFace& f = b.m_F[face];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l) continue;
        std::vector<std::unique_ptr<ON_Curve>> pieces;
        for (int ti = 0; ti < l->TrimCount(); ++ti) {
            const ON_BrepTrim* t = l->Trim(ti);
            if (!t || t->m_ei < 0) continue;  // a singular trim (a pole) has no edge
            if (ON_Curve* c = b.m_E[t->m_ei].DuplicateCurve()) pieces.push_back(std::unique_ptr<ON_Curve>(c));
        }
        for (auto& c : joinAll(std::move(pieces), tol)) out.push_back(std::move(c));
    }
    return out;
}

}  // namespace dn
