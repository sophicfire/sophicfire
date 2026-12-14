// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshEditing.h"

namespace dn {

namespace {

template <class Array>
void copyEntry(Array& a, int count, int source)
{
    if (a.Count() != count) return;
    const auto value = a[source];  // copied first: appending may move the array
    a.Append(value);
}

template <class Array>
void pick(const Array& from, Array& to, int count, const std::vector<int>& sources)
{
    if (from.Count() != count) return;
    to.SetCapacity(int(sources.size()));
    for (int s : sources) to.Append(from[s]);
}

}  // namespace

int appendVertexCopy(ON_Mesh& m, int source)
{
    const int n = m.m_V.Count();
    copyEntry(m.m_dV, n, source);
    copyEntry(m.m_N, n, source);
    copyEntry(m.m_T, n, source);
    copyEntry(m.m_C, n, source);
    copyEntry(m.m_S, n, source);
    copyEntry(m.m_K, n, source);
    copyEntry(m.m_H, n, source);
    copyEntry(m.m_V, n, source);
    return n;
}

ON_3dVector faceNormal(const ON_Mesh& m, int fi)
{
    const ON_MeshFace& f = m.m_F[fi];
    const ON_3dPoint a = m.Vertex(f.vi[0]), b = m.Vertex(f.vi[1]), c = m.Vertex(f.vi[2]), d = m.Vertex(f.vi[3]);
    ON_3dVector n = ON_CrossProduct(c - a, d - b);  // for a triangle d == c: (c - a) x (c - b)
    if (!n.Unitize()) n = ON_3dVector::ZeroVector;
    return n;
}

void freshNormals(ON_Mesh& m)
{
    m.DestroyRuntimeCache(true);
    m.m_N.Destroy();
    m.m_FN.Destroy();
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
}

ON_Mesh meshOfFaces(const ON_Mesh& m, const std::vector<int>& faces)
{
    const int nv = m.m_V.Count();
    std::vector<int> index(size_t(nv), -1), sources;
    ON_Mesh out;
    out.m_F.SetCapacity(int(faces.size()));
    for (int fi : faces) {
        ON_MeshFace f = m.m_F[fi];
        for (int& v : f.vi) {
            int& i = index[size_t(v)];
            if (i < 0) {
                i = int(sources.size());
                sources.push_back(v);
            }
            v = i;
        }
        out.m_F.Append(f);
    }
    pick(m.m_V, out.m_V, nv, sources);
    pick(m.m_dV, out.m_dV, nv, sources);
    pick(m.m_N, out.m_N, nv, sources);
    pick(m.m_T, out.m_T, nv, sources);
    pick(m.m_C, out.m_C, nv, sources);
    pick(m.m_S, out.m_S, nv, sources);
    pick(m.m_K, out.m_K, nv, sources);
    pick(m.m_H, out.m_H, nv, sources);
    if (m.m_FN.Count() == m.m_F.Count())
        for (int fi : faces) out.m_FN.Append(m.m_FN[fi]);
    out.m_srf_domain[0] = m.m_srf_domain[0], out.m_srf_domain[1] = m.m_srf_domain[1];
    out.m_packed_tex_domain[0] = m.m_packed_tex_domain[0], out.m_packed_tex_domain[1] = m.m_packed_tex_domain[1];
    return out;
}

}  // namespace dn
