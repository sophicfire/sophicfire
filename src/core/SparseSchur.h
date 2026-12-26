// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// A sparse symmetric positive definite system A x = b solved directly (no iteration), for a solve that is asked again
// and again while a few of its unknowns are held at values one after another (QuadRemesh's whole-surface grid: the
// least squares solved, some whole numbers rounded, solved again; docs/commands/quadremesh_speed.md, 2026-12-24).
//
// How (our own code, after the textbook method): the unknowns that may come to be held ("late") are kept out; the rest
// are put in a nested-dissection order (the graph cut in two between two far ends, the cut's unknowns last, each side
// the same way) and eliminated once by a sparse Cholesky factorization made row by row along the elimination tree.
// What that leaves of the late unknowns' own block is a small dense matrix; each solve with some of them held is a
// dense Cholesky of the others' part of it, and every other unknown follows by one back substitution at the end.
// Solving with a new set held costs nothing in the large part.

#include <cstddef>
#include <functional>
#include <vector>

namespace dn {

class SparseSchurSolver {
public:
    enum class Result { Ok, NotPositive, TooLarge, Stopped };

    // The matrix row by row (both triangles; an off-diagonal entry that is exactly 0 is taken as not there);
    // late[i] != 0: unknown i is kept out of the elimination. `maxBytes`: the factor may take that much, else TooLarge
    // (0: any). `go` is asked about ten times a second; false: Stopped.
    Result factor(size_t n, const size_t* start, const int* col, const double* val, const std::vector<char>& late, size_t maxBytes = 0,
                  const std::function<bool()>& go = {});

    // The right side (in the caller's order) taken through the elimination. After factor().
    void reduce(const std::vector<double>& b);

    // The late unknowns, in the order of their indices: how many, and which unknown each is.
    size_t lateCount() const { return m_k; }
    int lateUnknown(size_t i) const { return m_perm[m_nr + i]; }

    // The late unknowns that are not held, given the values of those that are: lateHeld says which are held,
    // lateValue has the held ones' values in and gets the others' out. False: their part is not positive definite.
    bool solveLate(const std::vector<char>& lateHeld, std::vector<double>& lateValue) const;

    // Every unknown (in the caller's order), given all the late ones' values.
    void expand(const std::vector<double>& lateValue, std::vector<double>& x) const;

    size_t factorEntries() const { return m_Li.size(); }
    size_t factorBytes() const;

private:
    void order(const std::vector<size_t>& gStart, const std::vector<int>& gCol, const std::vector<char>& late);

    size_t m_n = 0, m_nr = 0, m_k = 0;  // unknowns: all, eliminated, late
    std::vector<int> m_perm, m_inv;     // m_perm[new] = old, m_inv[old] = new; the late ones last
    std::vector<size_t> m_Lp;           // the factor's columns below the diagonal (eliminated columns), rows ascending
    std::vector<int> m_Li;
    std::vector<double> m_Lx, m_diag;
    std::vector<double> m_S;  // m_k x m_k, lower triangle: what the elimination leaves of the late unknowns' block
    std::vector<double> m_z;  // the right side taken through
};

}  // namespace dn
