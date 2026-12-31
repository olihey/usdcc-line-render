// Work in blocks of a size, which threads share. What comes of it doesn't depend on how many there are: a block is
// the same whichever thread has it, and lists that come from blocks are joined in the order of these.
// A thread that waits for its blocks takes no other work: that could be long, or need a lock that it has.
#pragma once

#include <pxr/pxr.h>
#include <pxr/base/work/loops.h>
#include <pxr/base/work/withScopedParallelism.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

namespace usdcc_npr {

inline size_t blockCount(size_t count, size_t size) { return (count + size - 1) / size; }

// Calls work(block, begin, end) for each block of `count` things.
template <class Work>
void forBlocks(size_t count, size_t size, const Work& work)
{
    const auto some = [&](size_t first, size_t last) {
        for (size_t block = first; block < last; ++block)
            work(block, block * size, std::min(count, (block + 1) * size));
    };
    const size_t blocks = blockCount(count, size);
    if (blocks <= 1)
        some(0, blocks);
    else
        pxr::WorkWithScopedParallelism([&] { pxr::WorkParallelForN(blocks, some, 1); }, false);
}

// Room for things that are all written before they are read. A vector would clear it first, on one thread.
template <class T>
std::unique_ptr<T[]> roomFor(size_t count)
{
    return std::unique_ptr<T[]>(new T[count]);
}

// Where each block's part of a joined list starts, and in the end how long that is. `sizeOf` tells a block's.
template <class SizeOf>
std::vector<size_t> startsOf(size_t blocks, const SizeOf& sizeOf)
{
    std::vector<size_t> starts(blocks + 1, 0);
    for (size_t block = 0; block < blocks; ++block)
        starts[block + 1] = starts[block] + sizeOf(block);
    return starts;
}

// One list of those that `listOf` tells for each block.
template <class T, class ListOf>
void joinBlocks(size_t blocks, const ListOf& listOf, std::vector<T>* joined)
{
    const std::vector<size_t> starts = startsOf(blocks, [&](size_t block) { return listOf(block).size(); });
    joined->resize(starts.back());
    forBlocks(blocks, 1, [&](size_t block, size_t, size_t) {
        const std::vector<T>& list = listOf(block);
        std::copy(list.begin(), list.end(), joined->begin() + std::ptrdiff_t(starts[block]));
    });
}

}  // namespace usdcc_npr
