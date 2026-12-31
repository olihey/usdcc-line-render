// Dots all over a plane without an end. They come in an order in which those down to any distance from each other are
// spread evenly: whoever wants them closer gets more in between, and all that were there before.
#pragma once

#include <pxr/base/gf/vec2d.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace usdcc_npr {

// They are worked out where someone asks, and are the same for all who do, in every run and on every machine.
class DotPattern
{
public:
    struct Dot
    {
        pxr::GfVec2d at;
        // It is there for who wants them this far apart or closer. No dot that is there for as much is closer to it.
        double apart;
        uint32_t id;
    };
    // For each square whose side is how far apart they are wanted there are so many.
    static constexpr double kDensity = 0.41;

    // The plane is cut into squares for each level, and so many of them along each side are a block.
    static constexpr int64_t kBlock = 8;
    struct Block
    {
        std::vector<Dot> dots;  // square by square and row by row
        std::array<uint32_t, size_t(kBlock * kBlock) + 1> begins{};
    };

    DotPattern();
    ~DotPattern();

    // The one that all pictures share, as the next one mostly needs the same blocks. It starts again once it has many.
    static std::shared_ptr<DotPattern> shared();

    // The dots of a level are half as far apart as those of the next one. Such as these are for a distance.
    static int levelOf(double apart);
    static double sideOf(int level);  // of its squares
    // The squares from kBlock * x and kBlock * y on, with all dots of this level and those above it. The first square of all
    // goes from 0 to its side. `sheet` is one of any number of such planes. From any thread. It stays as long as this does.
    const Block& block(uint32_t sheet, int level, int64_t x, int64_t y);

private:
    struct Shard;

    void _find(uint32_t sheet, int level, int64_t x, int64_t y, Block* block);

    std::unique_ptr<Shard[]> _shards;
    std::atomic<size_t> _count{0};  // of its blocks
};

}  // namespace usdcc_npr
