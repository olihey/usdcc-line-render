#include "core/wash.h"

#include "core/noise.h"

#include <pxr/base/work/loops.h>

#include <algorithm>
#include <cmath>

using namespace pxr;

namespace ulr {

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
constexpr float kSoaks = 0.004f, kCreeps = 0.004f, kOpen = 0.25f;
// How fast pigment in the water evens out between two pixels.
constexpr float kMixes = 0.05f;
// How fast pigment settles, and how much harder it is to lift again. If it settled faster than the water flows,
// none of it would reach the border of a stroke, which is where watercolor is darkest.
constexpr float kSettles = 0.012f, kStains = 4.0f;
// Rounds that tell each place how far it is inside the film, before anything moves.
constexpr int kRounds = 60;
// What an even wash reflects over black, as a part of what it reflects over white: watercolor is transparent.
constexpr double kOverBlack = 0.1;
// How far the border of a stroke goes back where the paper is low, in pixels.
constexpr double kRagged = 0.8;
// Hairs of a brush that parts: pixels from one to the next, and how few and how many there are.
constexpr double kHairWidth = 2.4, kFewestHairs = 6.0, kMostHairs = 30.0;

constexpr int kNext[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

float capacityOf(float height) { return 0.3f + 0.5f * height; }

float between(float low, float high, float x) { return float(ease(std::clamp((x - low) / (high - low), 0.0f, 1.0f))); }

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
    _fibre.resize(pixels);
    WorkParallelForN(size_t(_height), [&](size_t begin, size_t end) {
        for (size_t row = begin; row < end; ++row)
            for (int column = 0; column < _width; ++column)
            {
                const int x = _minX - 1 + column, y = _minY - 1 + int(row);
                _paper[row * size_t(_width) + size_t(column)] =
                    0.5f + kRough * (float(partBelow(sheet->at(x, y))) - 0.5f);
                _fibre[row * size_t(_width) + size_t(column)] =
                    0.15f + 0.85f * between(0.3f, 0.75f, float(layers(x / 2.6, y / 2.6, 4242u, 3)));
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
    _hasWater.assign(tiles, 0);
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
    // The border follows the hand a little, and the paper a little.
    const double ragged = 0.1 * (layers(along / 9.0, touch.side > 0.0 ? 3.0 : 9.0, touch.key, 2) - 0.5);
    const double half = touch.half * (1.0 + ragged) + kRagged * (height - 1.0);
    const double cover = std::min(touch.coverage, std::clamp(half - touch.distance + 0.5, 0.0, 1.0));
    if (cover <= 0.0)
        return 0.0f;
    // A brush that runs dry touches only what stands up, and in streaks along its hairs.
    const double load = double(look.load) * (1.0 - double(look.runOut) * along / std::max(touch.length, 1.0));
    double touched = 1.0;
    if (load < 1.0)
    {
        const double hair = layers(touch.side / 1.3, along / 60.0, touch.key + 5u, 2);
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
        const double hair = 0.5 * (across + 1.0) * std::clamp(usual / kHairWidth, kFewestHairs, kMostHairs);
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
    const float left = float(amount * strength * tone * (0.85 + 0.3 * layers(along / 40.0, 0.1, touch.key + 9u, 2)));
    _afloat[_now][pigment][at] += left;
    _damp[_now][at] = std::max(_damp[_now][at], float(0.6 * double(capacityOf(float(height))) * touched));
    return left;
}

// How far inside the film each place of a row of tiles is: 0 at the film's border, and more in a wide pool.
void Wash::_relax(size_t tileRow)
{
    const float* const water = _water[_now].data();
    const float* const from = _inside[_now].data();
    float* const to = _inside[1 - _now].data();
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
// neighbours held before the step: so the order of the pixels does not matter.
void Wash::_step(size_t tileRow, bool isLast)
{
    const size_t width = size_t(_width), count = _pigments.size();
    const float* const water = _water[_now].data();
    const float* const damp = _damp[_now].data();
    const float* const inside = _inside[_now].data();
    const float* const paper = _paper.data();
    const float* const fibre = _fibre.data();
    float* const waterNext = _water[1 - _now].data();
    float* const dampNext = _damp[1 - _now].data();
    float* const insideNext = _inside[1 - _now].data();
    const float* afloat[kMostPigments];
    const float* settled[kMostPigments];
    float* afloatNext[kMostPigments];
    float* settledNext[kMostPigments];
    for (size_t k = 0; k < count; ++k)
    {
        afloat[k] = _afloat[_now][k].data();
        settled[k] = _settled[_now][k].data();
        afloatNext[k] = _afloat[1 - _now][k].data();
        settledNext[k] = _settled[1 - _now][k].data();
    }
    const ptrdiff_t next[4] = {1, -1, ptrdiff_t(width), -ptrdiff_t(width)};
    const float border = 1.0f / (kBorder * kBorder);

    for (int tileX = 0; tileX < _tilesX; ++tileX)
    {
        const size_t tile = tileRow * size_t(_tilesX) + size_t(tileX);
        if (!_active[tile])
            continue;
        bool hasWater = false;
        const int x0 = std::max(1, tileX * kTile), x1 = std::min(_width - 1, (tileX + 1) * kTile);
        const int y0 = std::max(1, int(tileRow) * kTile), y1 = std::min(_height - 1, (int(tileRow) + 1) * kTile);
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                const size_t i = size_t(y) * width + size_t(x);
                const float here = water[i], dampHere = damp[i], height = paper[i];
                const float holds = capacityOf(height);
                if (here <= kNoWater && dampHere <= kNoDamp)
                {
                    // Nothing here, and nothing arrives unless a neighbour holds water.
                    bool isNear = false;
                    for (const ptrdiff_t n : next)
                        isNear = isNear || water[size_t(ptrdiff_t(i) + n)] > kNoWater ||
                                 damp[size_t(ptrdiff_t(i) + n)] > kNoDamp;
                    if (!isNear)
                    {
                        waterNext[i] = dampNext[i] = insideNext[i] = 0.0f;
                        for (size_t k = 0; k < count; ++k)
                        {
                            settledNext[k][i] = settled[k][i] + afloat[k][i];
                            afloatNext[k][i] = 0.0f;
                        }
                        continue;
                    }
                }
                const bool isOpen = here > kNoWater || dampHere > kOpen * holds;
                float moreWater = 0.0f, moreDamp = 0.0f, around = 0.0f;
                float more[kMostPigments] = {};
                for (const ptrdiff_t n : next)
                {
                    const size_t j = size_t(ptrdiff_t(i) + n);
                    const float there = water[j], dampThere = damp[j], holdsThere = capacityOf(paper[j]);
                    around += inside[j];
                    // The film runs to where its level is lower, if that place is wet or damp enough.
                    const float fall = (here + kBumps * height) - (there + kBumps * paper[j]);
                    if (fall > 0.0f && here > kNoWater)
                    {
                        if (there > kNoWater || dampThere > kOpen * holdsThere)
                        {
                            const float out = std::min(kFlow * std::min(5.0f * here, 1.0f) * fall, kMostOut * here);
                            moreWater -= out;
                            for (size_t k = 0; k < count; ++k)
                                more[k] -= out * afloat[k][i] / here;
                        }
                    }
                    else if (fall < 0.0f && there > kNoWater && isOpen)
                    {
                        const float in = std::min(kFlow * std::min(5.0f * there, 1.0f) * -fall, kMostOut * there);
                        moreWater += in;
                        for (size_t k = 0; k < count; ++k)
                            more[k] += in * afloat[k][j] / there;
                    }
                    if (here > kNoWater && there > kNoWater)
                    {
                        const float mixes = kMixes * std::min(std::min(here, there), 1.0f);
                        for (size_t k = 0; k < count; ++k)
                            more[k] += mixes * (afloat[k][j] / there - afloat[k][i] / here);
                    }
                    // Water creeps through the paper, where its fibres let it.
                    const float open = std::min(fibre[i], fibre[j]);
                    const bool hasRoom = dampThere > dampHere ? dampHere < holds : dampThere < holdsThere;
                    if (hasRoom)
                        moreDamp += kCreeps * open * (dampThere - dampHere);
                }
                float waterNow = here + moreWater;
                insideNext[i] = here > kNoWater ? (around + 1.0f) / (4.0f + border) : 0.0f;
                // The film dries fastest at its border, and water flows there to make up for it.
                const float rim = 1.0f - std::clamp(inside[i] * border, 0.0f, 1.0f);
                waterNow -= kDries * (1.0f + kRim * rim);
                float dampNow = dampHere + moreDamp;
                const float soaked = std::min(kSoaks * std::max(waterNow, 0.0f), std::max(holds - dampNow, 0.0f));
                waterNow -= soaked;
                dampNow = std::max(dampNow + soaked - 0.12f * kDries, 0.0f);
                const bool isDry = waterNow <= kNoWater || isLast;
                for (size_t k = 0; k < count; ++k)
                {
                    const float granulation = _pigments[k].granulation;
                    float inWater = std::max(afloat[k][i] + more[k], 0.0f), onPaper = settled[k][i];
                    if (here > kNoWater)
                    {
                        // Pigment sinks to the paper, into its hollows first, and some of it is lifted again.
                        const float down = inWater * (1.0f - height * granulation) * kSettles;
                        const float up = onPaper * (1.0f + (height - 1.0f) * granulation) * kSettles / kStains;
                        onPaper += down - up;
                        inWater += up - down;
                    }
                    if (isDry)
                    {
                        onPaper += inWater;
                        inWater = 0.0f;
                    }
                    afloatNext[k][i] = inWater;
                    settledNext[k][i] = onPaper;
                }
                waterNext[i] = isDry ? 0.0f : waterNow;
                dampNext[i] = isLast ? 0.0f : dampNow;
                hasWater = hasWater || !isDry;
            }
        _hasWater[tile] = hasWater;
    }
}

// Makes both copies of a tile the same, for one that is left alone from now on.
void Wash::_keep(size_t tile)
{
    const int tileX = int(tile % size_t(_tilesX)), tileY = int(tile / size_t(_tilesX));
    const int x0 = tileX * kTile, x1 = std::min(_width, (tileX + 1) * kTile);
    const int y1 = std::min(_height, (tileY + 1) * kTile);
    const auto copy = [&](const std::vector<float>& from, std::vector<float>* to) {
        for (int y = tileY * kTile; y < y1; ++y)
            std::copy_n(from.data() + size_t(y) * size_t(_width) + size_t(x0), size_t(x1 - x0),
                        to->data() + size_t(y) * size_t(_width) + size_t(x0));
    };
    copy(_water[_now], &_water[1 - _now]);
    copy(_damp[_now], &_damp[1 - _now]);
    copy(_inside[_now], &_inside[1 - _now]);
    for (size_t k = 0; k < _pigments.size(); ++k)
    {
        copy(_afloat[_now][k], &_afloat[1 - _now][k]);
        copy(_settled[_now][k], &_settled[1 - _now][k]);
    }
}

bool Wash::dry(const std::function<bool()>& cancelled)
{
    const size_t width = size_t(_width);
    const auto tileOf = [&](int tileX, int tileY) { return size_t(tileY) * size_t(_tilesX) + size_t(tileX); };
    // A tile takes part while it or one next to it holds water: nothing else can change.
    const auto wake = [&] {
        bool isAny = false;
        for (int tileY = 0; tileY < _tilesY; ++tileY)
            for (int tileX = 0; tileX < _tilesX; ++tileX)
            {
                bool isNear = false;
                for (int y = std::max(tileY - 1, 0); y <= std::min(tileY + 1, _tilesY - 1); ++y)
                    for (int x = std::max(tileX - 1, 0); x <= std::min(tileX + 1, _tilesX - 1); ++x)
                        isNear = isNear || _hasWater[tileOf(x, y)];
                const size_t tile = tileOf(tileX, tileY);
                if (_active[tile] && !isNear)
                    _keep(tile);
                _active[tile] = isNear;
                _used[tile] = _used[tile] || isNear;
                isAny = isAny || isNear;
            }
        return isAny;
    };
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
                _hasWater[tileOf(tileX, int(tileY))] = isWet;
            }
    });
    std::fill(_active.begin(), _active.end(), 0);
    bool isWet = wake();
    _steps = 0;

    // An even number of rounds, so that the last one is the one to read.
    for (int round = 0; isWet && round < kRounds; ++round)
    {
        WorkParallelForN(size_t(_tilesY), [&](size_t begin, size_t end) {
            for (size_t tileY = begin; tileY < end; ++tileY)
                _relax(tileY);
        }, 1);
        std::swap(_inside[0], _inside[1]);
    }
    while (isWet)
    {
        if (_steps % kStepsToAsk == 0 && cancelled && cancelled())
            return false;
        const bool isLast = ++_steps == kMostSteps;
        WorkParallelForN(size_t(_tilesY), [&](size_t begin, size_t end) {
            for (size_t tileY = begin; tileY < end; ++tileY)
                _step(tileY, isLast);
        }, 1);
        _now = 1 - _now;
        isWet = wake();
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
                _used[tile] = _active[tile] = _hasWater[tile] = 0;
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

}  // namespace ulr
