// A tree of boxes, to find out which things may touch each other. It says so for whole groups of them
// at once, which rays can't.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/gf/vec3f.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace usdcc_npr {

struct Box
{
    pxr::GfVec3f low, high;

    void add(const Box& other)
    {
        for (int i = 0; i < 3; ++i)
        {
            low[i] = std::min(low[i], other.low[i]);
            high[i] = std::max(high[i], other.high[i]);
        }
    }
};

class BoxTree
{
public:
    // The most items a leaf has.
    static constexpr size_t kLeafSize = 8;

    // A node, and the part of order() that is below it.
    struct Node
    {
        size_t index, begin, end;
        size_t size() const { return end - begin; }
        bool isLeaf() const { return size() <= kLeafSize; }
    };

    // The items are known by their place in `boxes`. The same boxes always make the same tree.
    void build(const std::vector<Box>& boxes);

    bool empty() const { return _order.empty(); }
    Node root() const { return {0, 0, _order.size()}; }
    const Box& box(const Node& node) const { return _nodes[node.index]; }
    // Of a node that is no leaf.
    Node first(const Node& node) const { return {node.index + 1, node.begin, _middle(node)}; }
    Node second(const Node& node) const
    {
        return {node.index + 2 * _leaves(_middle(node) - node.begin), _middle(node), node.end};
    }
    const std::vector<uint32_t>& order() const { return _order; }

private:
    // Whole leaves below a node: all but the last one are full.
    static size_t _leaves(size_t count) { return (count + kLeafSize - 1) / kLeafSize; }
    static size_t _middle(const Node& node) { return node.begin + _leaves(node.size()) / 2 * kLeafSize; }

    // A node comes before what is below it, the first half before the second.
    std::vector<Box> _nodes;
    std::vector<uint32_t> _order;
};

}  // namespace usdcc_npr
