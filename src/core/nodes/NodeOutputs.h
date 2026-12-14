// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card NODEDRAG (docs/commands/node_benchmark.md): a computed node's outputs, kept once and shared. A node's state is
// copied often (the copy of the graph the computing thread works on, each result coming back to the window, undo); its
// outputs were copied with it, and each was kept twice (as its tree and as the flat list of its items). Now the trees are
// made once, never changed after, and every copy of the state holds the same ones; the flat list of an output is its
// tree's one branch itself, or (a tree of several branches) made the first time it is asked for and kept with the trees.

#include <cstddef>
#include <iterator>
#include <memory>
#include <mutex>
#include <vector>

#include "core/nodes/DataTree.h"

namespace dn::nodes {

// One computed node's outputs: a tree per output. Read only (its flat lists are made under a lock, from any thread).
class OutputBlock {
public:
    explicit OutputBlock(std::vector<Tree> trees);
    const std::vector<Tree>& trees() const { return m_trees; }
    // Output o's items, branch after branch (o must be below trees().size()).
    const Data& flat(size_t o) const;

private:
    std::vector<Tree> m_trees;
    mutable std::mutex m_lock;
    mutable std::vector<std::unique_ptr<const Data>> m_flat;
};

// NodeState::trees: reads as the vector of trees it was; set by assigning one.
class OutputTrees {
public:
    OutputTrees() = default;
    OutputTrees(std::vector<Tree> trees) { *this = std::move(trees); }
    OutputTrees& operator=(std::vector<Tree> trees);
    size_t size() const { return m_block ? m_block->trees().size() : 0; }
    bool empty() const { return size() == 0; }
    const Tree& operator[](size_t i) const { return m_block->trees()[i]; }
    const Tree& at(size_t i) const { return m_block->trees().at(i); }
    const Tree& front() const { return m_block->trees().front(); }
    const Tree& back() const { return m_block->trees().back(); }
    const Tree* begin() const { return m_block ? m_block->trees().data() : nullptr; }
    const Tree* end() const { return m_block ? m_block->trees().data() + size() : nullptr; }
    std::vector<Tree> toVector() const { return m_block ? m_block->trees() : std::vector<Tree>{}; }
    // The shared outputs (null: none set).
    const std::shared_ptr<const OutputBlock>& block() const { return m_block; }

private:
    friend class OutputLists;
    std::shared_ptr<const OutputBlock> m_block;
};

// NodeState::outputs: reads as the vector of flat lists it was (one per output); set by assigning lists (each the plain
// list {0} of its tree) or the state's trees (the same outputs, shared).
class OutputLists {
public:
    OutputLists() = default;
    OutputLists(std::vector<Data> lists) { *this = std::move(lists); }
    OutputLists& operator=(std::vector<Data> lists);
    OutputLists& operator=(const OutputTrees& trees)
    {
        m_block = trees.m_block;
        return *this;
    }
    size_t size() const { return m_block ? m_block->trees().size() : 0; }
    bool empty() const { return size() == 0; }
    const Data& operator[](size_t i) const { return m_block->flat(i); }
    const Data& at(size_t i) const;
    const Data& front() const { return (*this)[0]; }
    const Data& back() const { return (*this)[size() - 1]; }
    std::vector<Data> toVector() const;

    class const_iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = Data;
        using difference_type = std::ptrdiff_t;
        using pointer = const Data*;
        using reference = const Data&;
        const_iterator() = default;
        const_iterator(const OutputLists* o, size_t i) : m_o(o), m_i(i) {}
        reference operator*() const { return (*m_o)[m_i]; }
        pointer operator->() const { return &(*m_o)[m_i]; }
        const_iterator& operator++()
        {
            ++m_i;
            return *this;
        }
        const_iterator operator++(int)
        {
            const_iterator t = *this;
            ++m_i;
            return t;
        }
        bool operator==(const const_iterator& o) const { return m_i == o.m_i; }
        bool operator!=(const const_iterator& o) const { return m_i != o.m_i; }

    private:
        const OutputLists* m_o = nullptr;
        size_t m_i = 0;
    };
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, size()}; }
    const std::shared_ptr<const OutputBlock>& block() const { return m_block; }

private:
    std::shared_ptr<const OutputBlock> m_block;
};

}  // namespace dn::nodes
