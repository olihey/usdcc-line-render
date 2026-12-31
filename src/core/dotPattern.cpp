#include "core/dotPattern.h"

#include "core/noise.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <utility>

using namespace pxr;

namespace usdcc_npr {

namespace {

// The first dots of level n are 2^(n+1) apart at least, from each other and from those of higher levels, and the last ones
// 2^n. A square has half of that as its side, so four of them make one of the next level.
constexpr double kSquare = 0.5;
constexpr int64_t kReach = 4;  // squares, for the first ones
// Above it there are none. That is farther apart than anything in a scene.
constexpr int kCoarsest = 24;
// The blocks are kept in so many parts, for as many threads to look at once.
constexpr size_t kShards = 64;
// So many blocks take about 50 MB.
constexpr size_t kMostBlocks = 75000;
// How many squares around a block are looked at with it. What a dot goes by is hardly ever farther away.
constexpr int64_t kMargin = 16;

struct Key
{
    uint32_t sheet;
    int level;
    int64_t x, y;

    bool operator==(const Key& k) const { return sheet == k.sheet && level == k.level && x == k.x && y == k.y; }
};

uint32_t hashOf(const Key& key)
{
    uint32_t hash = scramble(uint32_t(key.level) * 0x9e3779b1u + key.sheet + 0x5bd1e995u);
    for (const int64_t part : {key.x, key.y})
        hash = scramble(hash ^ uint32_t(uint64_t(part))) + scramble(uint32_t(uint64_t(part) >> 32) + 0x9e3779b9u);
    return hash;
}

struct KeyHash
{
    size_t operator()(const Key& key) const { return size_t(hashOf(key)); }
};

// Each square has one place where a dot may be, and it is one if no other is too close that comes before it: one of a
// higher level, or of the same one with a lower order.
struct Candidate
{
    GfVec2d at;
    double apart = 0.0;
    uint32_t order = 0, id = 0;

    bool isBefore(const Candidate& other) const { return std::tie(order, id) < std::tie(other.order, other.id); }
};

// With each step of the order there is room for as many more, so there are always as many for how far apart they are.
double apartOf(int level, uint32_t order)
{
    return std::ldexp(1.0 / std::sqrt(0.25 + 0.75 * double(order) / 4294967296.0), level);
}

Candidate candidateOf(const Key& square)
{
    const uint32_t hash = hashOf(square), order = scramble(hash + 0x2545f491u);
    const double side = DotPattern::sideOf(square.level);
    return {GfVec2d((double(square.x) + unitOf(hash, 1u, 91u)) * side, (double(square.y) + unitOf(hash, 2u, 91u)) * side),
            apartOf(square.level, order), order, hash};
}

int64_t floorOf(int64_t x, int64_t by) { return x >= 0 ? x / by : -((by - 1 - x) / by); }

// Some squares of a level, to find out which of them have a dot.
class Window
{
public:
    static constexpr int64_t kSize = DotPattern::kBlock + 2 * kMargin;

    Window(DotPattern* pattern, const Key& first)
        : _pattern(pattern), _first(first), _candidates(size_t(kSize * kSize)), _states(size_t(kSize * kSize), 0)
    {
    }

    // Only those that someone asks for are worked out.
    const Candidate& at(int64_t x, int64_t y)
    {
        Candidate& one = _candidates[size_t(y * kSize + x)];
        if (!(one.apart > 0.0))
            one = candidateOf({_first.sheet, _first.level, _first.x + x, _first.y + y});
        return one;
    }

    bool isDot(int64_t x, int64_t y)
    {
        if (x < kReach || y < kReach || x >= kSize - kReach || y >= kSize - kReach)
        {
            // Too close to the border to tell from here.
            const int64_t half = kSize / 2;
            const Key first{_first.sheet, _first.level, _first.x + x - half, _first.y + y - half};
            return Window(_pattern, first).isDot(half, half);
        }
        char& state = _states[size_t(y * kSize + x)];
        if (!state)
            state = _isFree(x, y) ? 1 : 2;
        return state == 1;
    }

    // The dots of higher levels in a square of the next one.
    std::pair<const DotPattern::Dot*, const DotPattern::Dot*> above(int64_t x, int64_t y)
    {
        constexpr int64_t kBlock = DotPattern::kBlock;
        const int64_t blockX = floorOf(x, kBlock), blockY = floorOf(y, kBlock);
        const DotPattern::Block*& block = _above[size_t(blockX & 3) + 4 * size_t(blockY & 3)];
        if (!block)
            block = &_pattern->block(_first.sheet, _first.level + 1, blockX, blockY);
        const size_t square = size_t((y - blockY * kBlock) * kBlock + x - blockX * kBlock);
        return {block->dots.data() + block->begins[square], block->dots.data() + block->begins[square + 1]};
    }

private:
    bool _isFree(int64_t x, int64_t y)
    {
        const Candidate& one = at(x, y);
        const auto isNear = [&](const GfVec2d& p) { return (p - one.at).GetLengthSq() < one.apart * one.apart; };
        if (_first.level < kCoarsest)
        {
            constexpr int64_t kAbove = kReach / 2;
            const int64_t aboveX = floorOf(_first.x + x, 2), aboveY = floorOf(_first.y + y, 2);
            for (int64_t j = aboveY - kAbove; j <= aboveY + kAbove; ++j)
                for (int64_t i = aboveX - kAbove; i <= aboveX + kAbove; ++i)
                {
                    const auto [begin, end] = above(i, j);
                    if (std::any_of(begin, end, [&](const DotPattern::Dot& dot) { return isNear(dot.at); }))
                        return false;
                }
        }
        // Those that are too close and come before it, the first ones first: they are dots more often. Each has fewer
        // before it, so this comes to an end.
        std::array<std::pair<int64_t, int64_t>, size_t((2 * kReach + 1) * (2 * kReach + 1))> before;
        size_t count = 0;
        for (int64_t j = y - kReach; j <= y + kReach; ++j)
            for (int64_t i = x - kReach; i <= x + kReach; ++i)
                if ((i != x || j != y) && isNear(at(i, j).at) && at(i, j).isBefore(one))
                    before[count++] = {i, j};
        const auto end = before.begin() + ptrdiff_t(count);
        std::sort(before.begin(), end,
                  [&](const auto& a, const auto& b) { return at(a.first, a.second).isBefore(at(b.first, b.second)); });
        return std::none_of(before.begin(), end, [&](const auto& other) { return isDot(other.first, other.second); });
    }

    DotPattern* _pattern;
    Key _first;
    std::vector<Candidate> _candidates;
    std::vector<char> _states;  // 1 with a dot, 2 without one, and 0 if nobody asked yet
    std::array<const DotPattern::Block*, 16> _above{};
};

}  // namespace

struct DotPattern::Shard
{
    struct Entry
    {
        std::once_flag once;
        Block block;
    };
    std::mutex mutex;
    std::unordered_map<Key, Entry, KeyHash> blocks;  // whose places stay the same
};

DotPattern::DotPattern() : _shards(std::make_unique<Shard[]>(kShards)) {}
DotPattern::~DotPattern() = default;

std::shared_ptr<DotPattern> DotPattern::shared()
{
    static std::mutex mutex;
    static std::shared_ptr<DotPattern> pattern;
    const std::lock_guard<std::mutex> lock(mutex);
    if (!pattern || pattern->_count > kMostBlocks)
        pattern = std::make_shared<DotPattern>();
    return pattern;
}

int DotPattern::levelOf(double apart) { return std::min(int(std::floor(std::log2(apart))), kCoarsest); }
double DotPattern::sideOf(int level) { return std::ldexp(kSquare, level); }

const DotPattern::Block& DotPattern::block(uint32_t sheet, int level, int64_t x, int64_t y)
{
    const Key key{sheet, level, x, y};
    Shard& shard = _shards[KeyHash()(key) % kShards];
    Shard::Entry* entry = nullptr;
    {
        const std::lock_guard<std::mutex> lock(shard.mutex);
        entry = &shard.blocks[key];
    }
    // Whoever else wants it waits. This asks for blocks of higher levels alone, so no two wait for each other.
    std::call_once(entry->once, [&] {
        _find(sheet, level, x, y, &entry->block);
        ++_count;
    });
    return entry->block;
}

void DotPattern::_find(uint32_t sheet, int level, int64_t x, int64_t y, Block* block)
{
    const int64_t firstX = x * kBlock, firstY = y * kBlock;
    Window window(this, {sheet, level, firstX - kMargin, firstY - kMargin});
    size_t square = 0;
    for (int64_t j = 0; j < kBlock; ++j)
        for (int64_t i = 0; i < kBlock; ++i)
        {
            if (level < kCoarsest)
            {
                const auto [begin, end] = window.above(floorOf(firstX + i, 2), floorOf(firstY + j, 2));
                const double side = sideOf(level);
                const auto isIn = [&](double p, int64_t in) { return int64_t(std::floor(p / side)) == in; };
                for (const Dot* dot = begin; dot != end; ++dot)
                    if (isIn(dot->at[0], firstX + i) && isIn(dot->at[1], firstY + j))
                        block->dots.push_back(*dot);
            }
            if (window.isDot(kMargin + i, kMargin + j))
            {
                const Candidate& one = window.at(kMargin + i, kMargin + j);
                block->dots.push_back({one.at, one.apart, one.id});
            }
            block->begins[++square] = uint32_t(block->dots.size());
        }
}

}  // namespace usdcc_npr
