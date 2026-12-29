#include "core/boxtree.h"

#include <pxr/base/work/dispatcher.h>
#include <pxr/base/work/withScopedParallelism.h>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace pxr;

namespace usdcc_npr {

namespace {

// Items below which a node is built by the thread that comes to it.
constexpr size_t kItemsPerTask = 16384;

}  // namespace

void BoxTree::build(const std::vector<Box>& boxes)
{
    _order.resize(boxes.size());
    for (size_t i = 0; i < boxes.size(); ++i)
        _order[i] = uint32_t(i);
    _nodes.resize(boxes.empty() ? 0 : 2 * _leaves(boxes.size()) - 1);
    if (boxes.empty())
        return;

    const auto middleOf = [&](uint32_t item, int axis) { return boxes[item].low[axis] + boxes[item].high[axis]; };
    // Where a node lies in both arrays depends on the counts alone, so no thread waits for another.
    // Outside of the dispatcher's scope, which ends when all of its tasks are done.
    WorkDispatcher* tasks = nullptr;
    const std::function<void(Node)> buildNode = [&](Node node) {
        Box box = boxes[_order[node.begin]];
        GfVec3f low(INFINITY), high(-INFINITY);  // of the middles
        for (size_t i = node.begin; i < node.end; ++i)
        {
            box.add(boxes[_order[i]]);
            for (int axis = 0; axis < 3; ++axis)
            {
                const float middle = middleOf(_order[i], axis);
                low[axis] = std::min(low[axis], middle);
                high[axis] = std::max(high[axis], middle);
            }
        }
        _nodes[node.index] = box;
        if (node.isLeaf())
            return;
        const GfVec3f size = high - low;
        const int axis = size[0] >= size[1] && size[0] >= size[2] ? 0 : size[1] >= size[2] ? 1 : 2;
        std::nth_element(_order.begin() + std::ptrdiff_t(node.begin),
                         _order.begin() + std::ptrdiff_t(_middle(node)),
                         _order.begin() + std::ptrdiff_t(node.end), [&](uint32_t x, uint32_t y) {
                             const float a = middleOf(x, axis), b = middleOf(y, axis);
                             return a != b ? a < b : x < y;
                         });
        if (node.size() > kItemsPerTask)
            tasks->Run([&buildNode, half = first(node)] { buildNode(half); });
        else
            buildNode(first(node));
        buildNode(second(node));
    };
    WorkWithScopedDispatcher([&](WorkDispatcher& dispatcher) {
        tasks = &dispatcher;
        buildNode(root());
    });
}

}  // namespace usdcc_npr
