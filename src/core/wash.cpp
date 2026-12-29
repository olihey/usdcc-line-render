#include "core/wash.h"

#include "core/noise.h"

#include <pxr/base/work/loops.h>
#include <pxr/base/work/threadLimits.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <mutex>

using namespace pxr;

namespace usdcc_npr {

namespace {

// A coat is dry after this many steps at the latest.
constexpr int kMostSteps = 320;
// Between two looks at whether somebody wants another picture.
constexpr int kStepsToAsk = 8;
// Less water than this is none.
constexpr float kNoWater = 1e-3f, kNoDamp = 1e-4f;
// The most water that a pixel's film holds.
constexpr float kDeepest = 1.6f;
// How fast water follows its level, and how much of a pixel's water may leave to one side in a step.
constexpr float kFlow = 0.22f, kMostOut = 0.2f;
// How much the paper's height adds to the level: water runs off its bumps, and takes pigment into the hollows.
constexpr float kBumps = 0.08f;
// How much of a sheet's roughness the water feels. All of it makes a wash of speckles.
constexpr float kRough = 0.6f;
// What a step dries, and how many times more at the border of the film, which is as wide as kBorder pixels.
constexpr float kDries = 0.002f, kRim = 8.0f, kBorder = 3.0f;
// How fast the film soaks into the paper, how fast water creeps through the paper, and how damp paper has to be
// for the film to go on over it, as a part of what it can hold.
constexpr float kSoaks = 0.004f, kCreeps = 0.0021f, kOpen = 0.25f;
// How fast pigment in the water evens out between two pixels.
constexpr float kMixes = 0.05f;
// How fast pigment settles, and how much harder it is to lift again. If it settled faster than the water flows,
// none of it would reach the border of a stroke, which is where watercolor is darkest.
constexpr float kSettles = 0.012f, kStains = 4.0f;
// Rounds that tell each place how far it is inside the film, before anything moves.
constexpr int kRounds = 60;
// What an even wash reflects over black, as a part of what it reflects over white: watercolor is transparent.
constexpr double kOverBlack = 0.1;
// How far the border of a stroke goes back where the paper is low, in pixels of the reference.
constexpr double kRagged = 0.8;
// Hairs of a brush that parts: pixels of the reference from one to the next, and how few and how many there are.
constexpr double kHairWidth = 2.4, kFewestHairs = 6.0, kMostHairs = 30.0;

constexpr int kNext[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

float capacityOf(float height) { return 0.3f + 0.5f * height; }

// How much water creeps through the paper to a place from one beside it, for how damp and how high both are.
float creep(float here, float there, float height, float heightThere)
{
    const int hasRoom = (int(there > here) & int(here < capacityOf(height))) |
                        (int(there <= here) & int(there < capacityOf(heightThere)));
    return hasRoom != 0 ? kCreeps * (there - here) : 0.0f;
}

float between(float low, float high, float x) { return float(ease(std::clamp((x - low) / (high - low), 0.0f, 1.0f))); }

// Takes every row through `steps` steps, of which each needs what the rows beside it had before that step. A row
// goes on as soon as those two are as far as it is, so nobody waits for the slowest row of all after each step,
// and two copies of the rows are enough: when a row writes over what it had two steps ago, those beside it are
// done with that. `work` does a step of a row, and says whether there was anything to do. It ends early when there
// was nothing in a whole step. False if it was cancelled.
bool march(size_t rows, int steps, const std::function<bool()>& cancelled,
           const std::function<bool(size_t row, int step)>& work, int* taken)
{
    std::mutex mutex;
    std::condition_variable isFree;
    std::vector<int> done(rows, 0);  // steps
    std::vector<char> isBusy(rows, 0);
    int last = -1, asked = 0;  // the last step that had anything to do, and the one after which cancelled() was asked
    bool isStopped = false, isCancelled = cancelled && cancelled();
    const auto isReady = [&](size_t row) {
        return !isBusy[row] && done[row] < steps && (row == 0 || done[row - 1] >= done[row]) &&
               (row + 1 == rows || done[row + 1] >= done[row]);
    };
    WorkParallelForN(std::min(rows, size_t(WorkGetConcurrencyLimit())), [&](size_t, size_t) {
        std::unique_lock<std::mutex> lock(mutex);
        while (!isStopped && !isCancelled)
        {
            // The row that is furthest behind. If none is ready, others are at work, and one will be.
            size_t row = rows;
            int least = steps;
            for (size_t i = 0; i < rows; ++i)
            {
                least = std::min(least, done[i]);
                if (isReady(i) && (row == rows || done[i] < done[row]))
                    row = i;
            }
            if (least == steps || least > last + 1)
            {
                isStopped = true;
                break;
            }
            if (least >= asked + kStepsToAsk)
            {
                asked = least;
                isCancelled = cancelled && cancelled();
                continue;
            }
            if (row == rows)
            {
                isFree.wait(lock);
                continue;
            }
            const int step = done[row];
            isBusy[row] = 1;
            lock.unlock();
            const bool hadWork = work(row, step);
            lock.lock();
            isBusy[row] = 0;
            done[row] = step + 1;
            if (hadWork)
                last = std::max(last, step);
            isFree.notify_all();
        }
        isFree.notify_all();
    }, 1);
    *taken = last + 1;
    return !isCancelled;
}

// Two or three layers of noise from 0 to 1.
double layers(double x, double y, uint32_t key, int count)
{
    double sum = 0.0, all = 0.0, strength = 1.0;
    for (int i = 0; i < count; ++i, strength *= 0.55, x *= 2.03, y *= 2.03)
    {
        sum += strength * flatNoise(x, y, key + uint32_t(i) * 101u);
        all += strength;
    }
    return sum / all;
}

}  // namespace

Pigment pigmentOf(const GfVec3f& color, float granulation)
{
    Pigment pigment;
    pigment.granulation = std::clamp(granulation, 0.0f, 1.0f);
    for (int i = 0; i < 3; ++i)
    {
        // From what a layer reflects over white and over black, as Curtis and the others have it.
        const double white = std::clamp(double(color[i]), 0.02, 0.98), black = kOverBlack * white;
        const double a = 0.5 * (white + (black - white + 1.0) / black), b = std::sqrt(a * a - 1.0);
        const double x = (b * b - (a - white) * (a - 1.0)) / (b * (1.0 - white));
        const double scatter = 0.5 / b * std::log((x + 1.0) / (x - 1.0));
        pigment.scatter[i] = float(scatter);
        pigment.absorb[i] = float(scatter * (a - 1.0));
    }
    return pigment;
}

void layerOf(double absorb, double scatter, double* reflect, double* through)
{
    *reflect = 0.0;
    *through = 1.0;
    if (!(absorb > 0.0) && !(scatter > 0.0))
        return;
    scatter = std::max(scatter, 1e-7);
    const double a = 1.0 + std::max(absorb, 0.0) / scatter, b = std::sqrt(std::max(a * a - 1.0, 0.0));
    if (b < 1e-6)
    {
        // Nothing is absorbed: what is not scattered back goes through.
        *reflect = scatter / (1.0 + scatter);
        *through = 1.0 / (1.0 + scatter);
        return;
    }
    const double x = std::min(b * scatter, 40.0);
    const double c = a * std::sinh(x) + b * std::cosh(x);
    *reflect = std::sinh(x) / c;
    *through = b / c;
}

Wash::Wash(std::shared_ptr<const Sheet> sheet, int minX, int minY, int maxX, int maxY)
    : _minX(minX), _minY(minY), _width(maxX - minX + 3), _height(maxY - minY + 3),
      _tilesX((_width + kTile - 1) / kTile), _tilesY((_height + kTile - 1) / kTile)
{
    const size_t pixels = size_t(_width) * size_t(_height), tiles = size_t(_tilesX) * size_t(_tilesY);
    _paper.resize(pixels);
    WorkParallelForN(size_t(_height), [&](size_t begin, size_t end) {
        for (size_t row = begin; row < end; ++row)
            for (int column = 0; column < _width; ++column)
            {
                const int x = _minX - 1 + column, y = _minY - 1 + int(row);
                _paper[row * size_t(_width) + size_t(column)] =
                    0.5f + kRough * (float(partBelow(sheet->at(x, y))) - 0.5f);
            }
    });
    for (int i = 0; i < 2; ++i)
    {
        _water[i].assign(pixels, 0.0f);
        _damp[i].assign(pixels, 0.0f);
        _inside[i].assign(pixels, 0.0f);
    }
    _dried.assign(6 * pixels, 0.0f);
    _active.assign(tiles, 0);
    for (std::vector<char>& hasWater : _hasWater)
        hasWater.assign(tiles, 0);
    _used.assign(tiles, 0);
}

void Wash::begin(const std::vector<Pigment>& pigments)
{
    _pigments.assign(pigments.begin(), pigments.begin() + std::min(pigments.size(), kMostPigments));
    for (int i = 0; i < 2; ++i)
        while (_afloat[i].size() < _pigments.size())
        {
            _afloat[i].emplace_back(_water[0].size(), 0.0f);
            _settled[i].emplace_back(_water[0].size(), 0.0f);
        }
}

float Wash::lay(int x, int y, size_t pigment, const Watercolor& look, double strength, const BrushTouch& touch)
{
    if (pigment >= _pigments.size())
        return 0.0f;
    const size_t at = _index(x, y);
    const double height = double(_paper[at]), along = touch.along;
    // What a brush does along its way is as long in any picture: places on it are in pixels of the reference.
    const double scale = std::max(touch.scale, 1e-6), alongBrush = along / scale;
    // The border follows the hand a little, and the paper a little.
    const double ragged = 0.1 * (layers(alongBrush / 9.0, touch.side > 0.0 ? 3.0 : 9.0, touch.key, 2) - 0.5);
    const double half = touch.half * (1.0 + ragged) + kRagged * scale * (height - 1.0);
    const double cover = std::min(touch.coverage, std::clamp(half - touch.distance + 0.5, 0.0, 1.0));
    if (cover <= 0.0)
        return 0.0f;
    // A brush that runs dry touches only what stands up, and in streaks along its hairs.
    const double load = double(look.load) * (1.0 - double(look.runOut) * along / std::max(touch.length, 1.0));
    double touched = 1.0;
    if (load < 1.0)
    {
        const double hair = layers(touch.side / (1.3 * scale), alongBrush / 60.0, touch.key + 5u, 2);
        const double level = (1.0 - load) * (1.15 + 1.1 * (hair - 0.5));
        touched = double(between(float(level - 0.07), float(level + 0.07), float(height)));
    }
    const double across = std::clamp(touch.side / std::max(touch.half, 0.5), -1.0, 1.0);
    // Its hairs part where it gets dry, and leave streaks of bare paper that run along the stroke. They stick
    // together in bundles, some with more pigment in them than others.
    double tone = 1.0;
    if (look.bristles > 0.0f)
    {
        const double bristles = double(look.bristles), usual = std::max(touch.usual, 1.0);
        const double hair = 0.5 * (across + 1.0) * std::clamp(usual / (kHairWidth * scale), kFewestHairs, kMostHairs);
        const double bundle = flatNoise(hair / 3.7, along / (7.0 * usual), touch.key + 13u);
        const double single = flatNoise(hair, along / (3.0 * usual), touch.key + 14u);
        const double level = bristles * (0.2 + 1.1 * std::clamp(1.0 - load, 0.0, 1.0));
        touched *= double(between(float(level - 0.1), float(level + 0.1), float(0.55 * bundle + 0.45 * single + 0.1)));
        tone = 1.0 + 1.3 * bristles * (flatNoise(hair / 5.0, along / (12.0 * usual), touch.key + 15u) - 0.5);
    }
    const double amount = cover * touched * (1.0 - 0.35 * across * across);
    if (amount <= 0.0)
        return 0.0f;
    const double wet = std::clamp(load, 0.0, 1.5);
    _water[_now][at] = std::min(_water[_now][at] + float(amount * wet), kDeepest);
    const float left = float(amount * strength * tone * (0.85 + 0.3 * layers(alongBrush / 40.0, 0.1, touch.key + 9u, 2)));
    _afloat[_now][pigment][at] += left;
    _damp[_now][at] = std::max(_damp[_now][at], float(0.6 * double(capacityOf(float(height))) * touched));
    return left;
}

// How far inside the film each place of a row of tiles is: 0 at the film's border, and more in a wide pool.
void Wash::_relax(size_t tileRow, int now)
{
    const float* const water = _water[_now].data();
    const float* const from = _inside[now].data();
    float* const to = _inside[1 - now].data();
    const size_t width = size_t(_width);
    for (int tileX = 0; tileX < _tilesX; ++tileX)
    {
        if (!_active[tileRow * size_t(_tilesX) + size_t(tileX)])
            continue;
        const int x0 = std::max(1, tileX * kTile), x1 = std::min(_width - 1, (tileX + 1) * kTile);
        const int y0 = std::max(1, int(tileRow) * kTile), y1 = std::min(_height - 1, (int(tileRow) + 1) * kTile);
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                const size_t i = size_t(y) * width + size_t(x);
                to[i] = water[i] > kNoWater ? (from[i + 1] + from[i - 1] + from[i + width] + from[i - width] + 1.0f) /
                                                  (4.0f + 1.0f / (kBorder * kBorder))
                                            : 0.0f;
            }
    }
}

// One step for a row of tiles. Each pixel takes what comes to it and gives what leaves it, from what its
// neighbours held before the step: so the order of the pixels does not matter. This is most of the work of a
// wash, and has no branches within a row of pixels, so that compilers can work on several at once.
void Wash::_step(size_t tileRow, int now, bool isLast)
{
    const size_t width = size_t(_width), count = _pigments.size();
    const ptrdiff_t next[4] = {1, -1, ptrdiff_t(width), -ptrdiff_t(width)};
    constexpr float kEdge = 1.0f / (kBorder * kBorder);
    // The pigment in the water of a tile's pixels and of those around it, for each unit of water.
    constexpr size_t kAround = size_t(kTile) + 2;
    float thickness[kMostPigments][kAround * kAround];
    const ptrdiff_t nextInTile[4] = {1, -1, ptrdiff_t(kAround), -ptrdiff_t(kAround)};

    for (int tileX = 0; tileX < _tilesX; ++tileX)
    {
        const size_t tile = tileRow * size_t(_tilesX) + size_t(tileX);
        _hasWater[1 - now][tile] = 0;
        if (!_active[tile])
            continue;
        const int x0 = std::max(1, tileX * kTile), x1 = std::min(_width - 1, (tileX + 1) * kTile);
        const int y0 = std::max(1, int(tileRow) * kTile), y1 = std::min(_height - 1, (int(tileRow) + 1) * kTile);
        const size_t n = size_t(std::max(x1 - x0, 0));
        for (size_t k = 0; k < count; ++k)
            for (int y = y0 - 1; y <= y1; ++y)
            {
                const size_t at = size_t(y) * width + size_t(x0 - 1);
                const float* const water = &_water[now][at];
                const float* const afloat = &_afloat[now][k][at];
                float* const row = &thickness[k][size_t(y - y0 + 1) * kAround];
                for (size_t i = 0; i < n + 2; ++i)
                    row[i] = afloat[i] / (water[i] > kNoWater ? water[i] : 1.0f);
            }

        int isWetAfter = 0;
        for (int y = y0; y < y1; ++y)
        {
            const size_t at = size_t(y) * width + size_t(x0), inTile = size_t(y - y0 + 1) * kAround + 1;
            const float* const water = &_water[now][at];
            const float* const damp = &_damp[now][at];
            const float* const inside = &_inside[now][at];
            const float* const paper = &_paper[at];
            int isWetHere = (water[-1] > 0.0f) | (water[ptrdiff_t(n)] > 0.0f);
            for (size_t i = 0; i < n; ++i)
                isWetHere |= (water[i] > 0.0f) | (water[next[2] + ptrdiff_t(i)] > 0.0f) |
                             (water[next[3] + ptrdiff_t(i)] > 0.0f);
            if (!isWetHere)
            {
                // No water here and none to come: only the paper dries, and what is damp in it creeps on.
                float dampNext[kTile] = {};
                for (int side = 0; side < 4; ++side)
                {
                    const float* const dampBeside = damp + next[side];
                    const float* const paperThere = paper + next[side];
                    for (size_t i = 0; i < n; ++i)
                        dampNext[i] += creep(damp[i], dampBeside[i], paper[i], paperThere[i]);
                }
                for (size_t i = 0; i < n; ++i)
                    dampNext[i] = std::max(damp[i] + dampNext[i] - 0.12f * kDries, 0.0f);
                if (isLast)
                    std::fill_n(dampNext, n, 0.0f);
                std::copy_n(dampNext, n, &_damp[1 - now][at]);
                std::fill_n(&_water[1 - now][at], n, 0.0f);
                std::fill_n(&_inside[1 - now][at], n, 0.0f);
                for (size_t k = 0; k < count; ++k)
                {
                    const float* const afloat = &_afloat[now][k][at];
                    const float* const settled = &_settled[now][k][at];
                    float* const settledNext = &_settled[1 - now][k][at];
                    for (size_t i = 0; i < n; ++i)
                        settledNext[i] = settled[i] + afloat[i];
                    std::fill_n(&_afloat[1 - now][k][at], n, 0.0f);
                }
                continue;
            }
            // What a pixel gets of each: more water, more damp, and how far inside its neighbours are.
            float moreWater[kTile] = {}, moreDamp[kTile] = {}, around[kTile] = {};
            float flows[4][kTile], mixes[4][kTile];
            for (int side = 0; side < 4; ++side)
            {
                const float* const waterThere = water + next[side];
                const float* const dampBeside = damp + next[side];
                const float* const insideThere = inside + next[side];
                const float* const paperThere = paper + next[side];
                float* const flow = flows[side];
                float* const mix = mixes[side];
                for (size_t i = 0; i < n; ++i)
                {
                    const float here = water[i], there = waterThere[i], dampHere = damp[i], dampThere = dampBeside[i];
                    const float holds = capacityOf(paper[i]), holdsThere = capacityOf(paperThere[i]);
                    // Numbers and not bools: compilers don't mix those with floats when they work on several pixels.
                    const int isWet = here > kNoWater, isWetThere = there > kNoWater;
                    const int isOpen = isWet | int(dampHere > kOpen * holds);
                    const int isOpenThere = isWetThere | int(dampThere > kOpen * holdsThere);
                    // The film runs to where its level is lower, if that place is wet or damp enough.
                    const float fall = (here + kBumps * paper[i]) - (there + kBumps * paperThere[i]);
                    const float out = std::min(kFlow * std::min(5.0f * here, 1.0f) * fall, kMostOut * here);
                    const float in = std::min(kFlow * std::min(5.0f * there, 1.0f) * -fall, kMostOut * there);
                    const float leaves = (int(fall > 0.0f) & isWet & isOpenThere) != 0 ? -out : 0.0f;
                    flow[i] = (int(fall < 0.0f) & isWetThere & isOpen) != 0 ? in : leaves;
                    mix[i] = (isWet & isWetThere) != 0 ? kMixes * std::min(std::min(here, there), 1.0f) : 0.0f;
                    moreWater[i] += flow[i];
                    moreDamp[i] += creep(dampHere, dampThere, paper[i], paperThere[i]);
                    around[i] += insideThere[i];
                }
            }

            float waterNext[kTile], dampNext[kTile], insideNext[kTile];
            for (size_t i = 0; i < n; ++i)
                insideNext[i] = water[i] > kNoWater ? (around[i] + 1.0f) / (4.0f + kEdge) : 0.0f;
            for (size_t i = 0; i < n; ++i)
            {
                // The film dries fastest at its border, and water flows there to make up for it.
                const float rim = 1.0f - std::min(std::max(inside[i] * kEdge, 0.0f), 1.0f);
                const float left = water[i] + moreWater[i] - kDries * (1.0f + kRim * rim);
                const float dampNow = damp[i] + moreDamp[i];
                const float soaks = kSoaks * std::max(left, 0.0f);
                const float room = std::max(capacityOf(paper[i]) - dampNow, 0.0f);
                const float soaked = std::min(soaks, room), waterNow = left - soaked;
                waterNext[i] = waterNow <= kNoWater ? 0.0f : waterNow;
                dampNext[i] = std::max(dampNow + soaked - 0.12f * kDries, 0.0f);
            }
            if (isLast)
            {
                std::fill_n(waterNext, n, 0.0f);
                std::fill_n(dampNext, n, 0.0f);
            }
            for (size_t i = 0; i < n; ++i)
                isWetAfter |= waterNext[i] > 0.0f;

            for (size_t k = 0; k < count; ++k)
            {
                const float granulation = _pigments[k].granulation;
                const float* const own = &thickness[k][inTile];
                const float* const afloat = &_afloat[now][k][at];
                const float* const settled = &_settled[now][k][at];
                float more[kTile] = {};
                for (int side = 0; side < 4; ++side)
                {
                    const float* const there = own + nextInTile[side];
                    const float* const flow = flows[side];
                    const float* const mix = mixes[side];
                    for (size_t i = 0; i < n; ++i)
                        more[i] += flow[i] * (flow[i] > 0.0f ? there[i] : own[i]) + mix[i] * (there[i] - own[i]);
                }
                float afloatNext[kTile], settledNext[kTile];
                for (size_t i = 0; i < n; ++i)
                {
                    const float inWater = std::max(afloat[i] + more[i], 0.0f), height = paper[i];
                    // Pigment sinks to the paper, into its hollows first, and some of it is lifted again.
                    const float down = inWater * (1.0f - height * granulation) * kSettles;
                    const float up = settled[i] * (1.0f + (height - 1.0f) * granulation) * kSettles / kStains;
                    const float sinks = water[i] > kNoWater ? down - up : 0.0f;
                    const float floats = inWater - sinks, lies = settled[i] + sinks;
                    const bool isDry = !(waterNext[i] > 0.0f);
                    settledNext[i] = isDry ? lies + floats : lies;
                    afloatNext[i] = isDry ? 0.0f : floats;
                }
                std::copy_n(afloatNext, n, &_afloat[1 - now][k][at]);
                std::copy_n(settledNext, n, &_settled[1 - now][k][at]);
            }
            std::copy_n(waterNext, n, &_water[1 - now][at]);
            std::copy_n(dampNext, n, &_damp[1 - now][at]);
            std::copy_n(insideNext, n, &_inside[1 - now][at]);
        }
        _hasWater[1 - now][tile] = isWetAfter != 0;
    }
}

// Makes both copies of a tile the same, for one that is left alone from now on.
void Wash::_keep(size_t tile, int now)
{
    const int tileX = int(tile % size_t(_tilesX)), tileY = int(tile / size_t(_tilesX));
    const int x0 = tileX * kTile, x1 = std::min(_width, (tileX + 1) * kTile);
    const int y1 = std::min(_height, (tileY + 1) * kTile);
    const auto copy = [&](const std::vector<float>& from, std::vector<float>* to) {
        for (int y = tileY * kTile; y < y1; ++y)
            std::copy_n(from.data() + size_t(y) * size_t(_width) + size_t(x0), size_t(x1 - x0),
                        to->data() + size_t(y) * size_t(_width) + size_t(x0));
    };
    copy(_water[now], &_water[1 - now]);
    copy(_damp[now], &_damp[1 - now]);
    copy(_inside[now], &_inside[1 - now]);
    for (size_t k = 0; k < _pigments.size(); ++k)
    {
        copy(_afloat[now][k], &_afloat[1 - now][k]);
        copy(_settled[now][k], &_settled[1 - now][k]);
    }
}

// A tile takes part in a step while it or one next to it holds water: nothing else can change.
bool Wash::_wake(size_t tileRow, int now)
{
    bool isAny = false;
    const int row = int(tileRow);
    for (int tileX = 0; tileX < _tilesX; ++tileX)
    {
        bool isNear = false;
        for (int y = std::max(row - 1, 0); y <= std::min(row + 1, _tilesY - 1); ++y)
            for (int x = std::max(tileX - 1, 0); x <= std::min(tileX + 1, _tilesX - 1); ++x)
                isNear = isNear || _hasWater[now][size_t(y) * size_t(_tilesX) + size_t(x)];
        const size_t tile = tileRow * size_t(_tilesX) + size_t(tileX);
        if (_active[tile] && !isNear)
            _keep(tile, now);
        _active[tile] = isNear;
        _used[tile] = _used[tile] || isNear;
        isAny = isAny || isNear;
    }
    return isAny;
}

bool Wash::dry(const std::function<bool()>& cancelled)
{
    const size_t width = size_t(_width);
    const auto tileOf = [&](int tileX, int tileY) { return size_t(tileY) * size_t(_tilesX) + size_t(tileX); };
    // Where the brush was.
    WorkParallelForN(size_t(_tilesY), [&](size_t begin, size_t end) {
        for (size_t tileY = begin; tileY < end; ++tileY)
            for (int tileX = 0; tileX < _tilesX; ++tileX)
            {
                bool isWet = false;
                const int x1 = std::min(_width, (tileX + 1) * kTile), y1 = std::min(_height, (int(tileY) + 1) * kTile);
                for (int y = int(tileY) * kTile; y < y1 && !isWet; ++y)
                    for (int x = tileX * kTile; x < x1 && !isWet; ++x)
                        isWet = _water[_now][size_t(y) * width + size_t(x)] > 0.0f ||
                                _damp[_now][size_t(y) * width + size_t(x)] > 0.0f;
                _hasWater[_now][tileOf(tileX, int(tileY))] = isWet;
            }
    });
    std::fill(_active.begin(), _active.end(), 0);
    bool isWet = false;
    for (size_t row = 0; row < size_t(_tilesY); ++row)
        isWet = _wake(row, _now) || isWet;
    _steps = 0;
    if (isWet)
    {
        // An even number of rounds, so that the last one is the one to read.
        static_assert(kRounds % 2 == 0, "the rounds end in the other copy");
        const auto relax = [&](size_t row, int round) {
            _relax(row, (_now + round) % 2);
            return true;
        };
        const auto step = [&](size_t row, int step) {
            const int now = (_now + step) % 2;
            const bool isAwake = _wake(row, now);
            _step(row, now, step + 1 == kMostSteps);
            return isAwake;
        };
        int rounds = 0;
        if (!march(size_t(_tilesY), kRounds, cancelled, relax, &rounds) ||
            !march(size_t(_tilesY), kMostSteps, cancelled, step, &_steps))
            return false;
        // Tiles that no longer take part are the same in both copies.
        _now = (_now + _steps) % 2;
    }

    // What the coat left stays, and the sheet is dry for the next one.
    WorkParallelForN(size_t(_tilesY), [&](size_t begin, size_t end) {
        for (size_t tileY = begin; tileY < end; ++tileY)
            for (int tileX = 0; tileX < _tilesX; ++tileX)
            {
                const size_t tile = tileOf(tileX, int(tileY));
                if (!_used[tile])
                    continue;
                const int x1 = std::min(_width, (tileX + 1) * kTile), y1 = std::min(_height, (int(tileY) + 1) * kTile);
                for (int y = int(tileY) * kTile; y < y1; ++y)
                    for (int x = tileX * kTile; x < x1; ++x)
                    {
                        const size_t i = size_t(y) * width + size_t(x);
                        for (size_t k = 0; k < _pigments.size(); ++k)
                        {
                            const float amount = _settled[_now][k][i] + _afloat[_now][k][i];
                            for (size_t c = 0; c < 3 && amount > 0.0f; ++c)
                            {
                                _dried[6 * i + c] += amount * _pigments[k].absorb[c];
                                _dried[6 * i + 3 + c] += amount * _pigments[k].scatter[c];
                            }
                            for (int both = 0; both < 2; ++both)
                                _settled[both][k][i] = _afloat[both][k][i] = 0.0f;
                        }
                        for (int both = 0; both < 2; ++both)
                            _water[both][i] = _damp[both][i] = _inside[both][i] = 0.0f;
                    }
                _used[tile] = _active[tile] = _hasWater[0][tile] = _hasWater[1][tile] = 0;
            }
    });
    return true;
}

bool Wash::colorAt(int x, int y, GfVec3f* reflect, GfVec3f* through) const
{
    const float* const dried = &_dried[6 * _index(x, y)];
    if (dried[0] + dried[1] + dried[2] + dried[3] + dried[4] + dried[5] <= 0.0f)
        return false;
    for (int c = 0; c < 3; ++c)
    {
        double r = 0.0, t = 1.0;
        layerOf(double(dried[c]), double(dried[3 + c]), &r, &t);
        (*reflect)[c] = float(r);
        (*through)[c] = float(t);
    }
    return true;
}

float Wash::pigmentAt(int x, int y) const
{
    const float* const dried = &_dried[6 * _index(x, y)];
    return dried[0] + dried[1] + dried[2];
}

}  // namespace usdcc_npr
